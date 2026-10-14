#include "storage.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace warhog {
namespace {
bool flush(FILE *f) {
    return fflush(f) == 0 && fsync(fileno(f)) == 0;
}
bool receiptState(char state) {
    return state != '\0' && strchr("USPDE", state);
}
bool transactionName(const std::string &transaction) {
    if (transaction.size() > 90 || transaction == "-")
        return false;
    for (const char c : transaction)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_'))
            return false;
    return true;
}
bool batchName(const char *name, uint64_t &first, uint64_t &last) {
    unsigned long long a = 0, b = 0;
    int used = 0;
    if (sscanf(name, "survey-%16llx-%16llx.csv%n", &a, &b, &used) != 2 || used == 0 ||
        name[used] != '\0' || a == 0 || b < a)
        return false;
    first = a;
    last = b;
    return true;
}
bool fingerprint(const std::string &path, size_t &length, uint32_t &checksum) {
    FILE *f = fopen(path.c_str(), "rb");
    if (!f)
        return false;
    uint32_t crc = ~0u;
    uint8_t buf[1024];
    size_t n;
    length = 0;
    while ((n = fread(buf, 1, sizeof(buf), f))) {
        length += n;
        for (size_t i = 0; i < n; ++i) {
            crc ^= buf[i];
            for (int j = 0; j < 8; ++j)
                crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1)));
        }
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0)
        ok = false;
    checksum = ~crc;
    return ok;
}
enum class JournalRead { Ok, Failed, Corrupt };
JournalRead readJournal(FILE *source, uint64_t sequence, JournalEvent &event) {
    std::array<uint8_t, kJournalFrameSize> frame{};
    const size_t bytes = fread(frame.data(), 1, frame.size(), source);
    if (ferror(source))
        return JournalRead::Failed;
    // A clean EOF inside a committed range proves lost journal data; an I/O
    // failure alone does not prove that the authoritative bytes are corrupt.
    if (bytes != frame.size() || !decodeEvent(frame.data(), frame.size(), event) ||
        event.sequence != sequence)
        return JournalRead::Corrupt;
    return JournalRead::Ok;
}
enum class JournalProof { Match, Mismatch, ReadFailed, Corrupt };
JournalProof matchesJournal(const std::string &journal, const Batch &batch) {
    if (batch.first == 0 || batch.last < batch.first || batch.last - batch.first >= 256 ||
        batch.first - 1 > uint64_t(LONG_MAX) / kJournalFrameSize)
        return JournalProof::Mismatch;
    FILE *source = fopen(journal.c_str(), "rb");
    if (!source)
        return JournalProof::ReadFailed;
    JournalProof proof = fseek(source, long((batch.first - 1) * kJournalFrameSize), SEEK_SET) == 0
                             ? JournalProof::Match
                             : JournalProof::ReadFailed;
    std::string expected = wigleHeader();
    size_t rows = 0;
    for (uint64_t seq = batch.first; proof == JournalProof::Match && seq <= batch.last; ++seq) {
        JournalEvent event;
        const auto read = readJournal(source, seq, event);
        if (read != JournalRead::Ok) {
            proof = read == JournalRead::Corrupt ? JournalProof::Corrupt
                                                 : JournalProof::ReadFailed;
            break;
        }
        if (event.type == EventType::Observation) {
            auto row = wigleRow(event.record);
            if (!row.empty()) {
                expected += row;
                ++rows;
            }
        }
    }
    if (fclose(source) != 0 && proof != JournalProof::Corrupt)
        proof = JournalProof::ReadFailed;
    if (proof == JournalProof::Match &&
        (rows == 0 || expected.size() != batch.bytes ||
         crc32(reinterpret_cast<const uint8_t *>(expected.data()), expected.size()) !=
             batch.checksum))
        proof = JournalProof::Mismatch;
    return proof;
}
} // namespace
bool durableFile(const std::string &path, const std::string &data) {
    const auto tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f)
        return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size() && flush(f);
    if (fclose(f) != 0)
        ok = false;
    if (!ok)
        return false;
    // Newlib FAT rename cannot replace a destination. Keep old receipt as .bak
    // until the replacement is durable; a missing primary is read as unknown.
    auto bak = path + ".bak";
    remove(bak.c_str());
    bool existed = access(path.c_str(), F_OK) == 0;
    if (existed && rename(path.c_str(), bak.c_str()) != 0)
        return false;
    if (rename(tmp.c_str(), path.c_str()) != 0) {
        if (existed)
            rename(bak.c_str(), path.c_str());
        return false;
    }
    remove(bak.c_str());
    return true;
}
Store::~Store() {
    if (journal_)
        fclose(journal_);
}
bool Store::fail(const char *message) {
    journalError_ = message;
    return false;
}
bool Store::operationFail(const char *message) {
    operationError_ = message;
    return false;
}
bool Store::open(SurveyEngine &engine) {
    if (journal_)
        return false;
    journalError_.clear();
    operationError_.clear();
    if (mkdir(root_.c_str(), 0700) != 0 && errno != EEXIST)
        return fail("SD DIRECTORY FAILED");
    auto path = root_ + "/journal.bin";
    journal_ = fopen(path.c_str(), "r+b");
    if (!journal_ && errno == ENOENT)
        journal_ = fopen(path.c_str(), "w+b");
    if (!journal_)
        return fail("JOURNAL OPEN FAILED");
    std::array<uint8_t, kJournalFrameSize> frame{};
    uint64_t validBytes = 0;
    while (true) {
        size_t n = fread(frame.data(), 1, frame.size(), journal_);
        if (n == 0) {
            if (ferror(journal_))
                return fail("JOURNAL READ FAILED");
            break;
        }
        if (n < frame.size()) {
            if (ferror(journal_))
                return fail("JOURNAL READ FAILED");
            if (ftruncate(fileno(journal_), validBytes) != 0 || !flush(journal_))
                return fail("TAIL RECOVERY FAILED");
            break;
        }
        JournalEvent ev;
        if (!decodeEvent(frame.data(), frame.size(), ev) || !engine.replay(ev))
            return fail("JOURNAL CORRUPT - PRESERVED");
        validBytes += frame.size();
    }
    return fseek(journal_, 0, SEEK_END) == 0 || fail("JOURNAL SEEK FAILED");
}
bool Store::append(const JournalEvent &ev, void *ctx) {
    auto &s = *static_cast<Store *>(ctx);
    if (!s.ready())
        return false;
    const auto frame = encodeEvent(ev);
    if (fwrite(frame.data(), 1, frame.size(), s.journal_) != frame.size() || !flush(s.journal_))
        return s.fail("SD WRITE FAILED - REBOOT");
    return true;
}
std::vector<Batch> Store::batches(bool *readable) const {
    if (readable)
        *readable = false;
    std::vector<Batch> out;
    DIR *dir = opendir(root_.c_str());
    if (!dir)
        return out;
    bool ok = true;
    errno = 0;
    while (auto *ent = readdir(dir)) {
        Batch b;
        if (!batchName(ent->d_name, b.first, b.last))
            continue;
        b.name = ent->d_name;
        if (fingerprint(path(b), b.bytes, b.checksum))
            out.push_back(b);
        else
            ok = false;
        errno = 0;
    }
    if (errno)
        ok = false;
    if (closedir(dir) != 0)
        ok = false;
    if (readable)
        *readable = ok;
    std::sort(out.begin(), out.end(),
              [](const Batch &a, const Batch &b) { return a.first < b.first; });
    return out;
}
bool Store::exportBatches(uint64_t last) {
    if (!ready())
        return false;
    operationError_.clear();
    std::vector<std::pair<uint64_t, uint64_t>> intervals;
    bool readable = false;
    const auto exported = batches(&readable);
    if (!readable)
        return operationFail("EXPORT FILE UNREADABLE");
    for (const auto &b : exported) {
        // A filename proves a range, not its contents. Validate even never-
        // submitted CSVs against the authoritative journal before sealing it.
        if (b.last > last)
            return operationFail("CSV JOURNAL MISMATCH");
        const auto proof = matchesJournal(root_ + "/journal.bin", b);
        if (proof == JournalProof::Corrupt)
            return fail("JOURNAL CORRUPT - PRESERVED");
        if (proof == JournalProof::ReadFailed)
            return operationFail("EXPORT READ FAILED");
        if (proof != JournalProof::Match)
            return operationFail("CSV JOURNAL MISMATCH");
        intervals.emplace_back(b.first, b.last);
    }
    // Empty ranges have durable markers so unlocated observations do not get
    // repeatedly rescanned, and never appear as uploadable CSVs.
    DIR *dir = opendir(root_.c_str());
    if (!dir)
        return operationFail("EXPORT DIRECTORY UNREADABLE");
    errno = 0;
    while (auto *e = readdir(dir)) {
        unsigned long long first, end;
        int used = 0;
        if (sscanf(e->d_name, "empty-%16llx-%16llx.end%n", &first, &end, &used) != 2 || !used ||
            e->d_name[used] != '\0')
            continue;
        if (first == 0 || end < first || end - first >= 256 || end > last ||
            first - 1 > uint64_t(LONG_MAX) / kJournalFrameSize) {
            closedir(dir);
            return operationFail("INVALID EMPTY EXPORT MARKER");
        }
        constexpr char markerText[] = "NO GEOREFERENCED ROWS\n";
        FILE *marker = fopen((root_ + "/" + e->d_name).c_str(), "rb");
        char text[32]{};
        size_t n = marker ? fread(text, 1, sizeof(text) - 1, marker) : 0;
        bool markerOk = marker && !ferror(marker) && n == sizeof(markerText) - 1 &&
                        memcmp(text, markerText, sizeof(markerText) - 1) == 0;
        if (marker && fclose(marker) != 0)
            markerOk = false;
        if (!markerOk) {
            closedir(dir);
            return operationFail("EMPTY EXPORT PROOF INVALID");
        }
        FILE *source = fopen((root_ + "/journal.bin").c_str(), "rb");
        JournalProof proof =
            source && fseek(source, long((first - 1) * kJournalFrameSize), SEEK_SET) == 0
                ? JournalProof::Match
                : JournalProof::ReadFailed;
        for (uint64_t seq = first; proof == JournalProof::Match && seq <= end; ++seq) {
            JournalEvent ev;
            const auto read = readJournal(source, seq, ev);
            if (read != JournalRead::Ok)
                proof = read == JournalRead::Corrupt ? JournalProof::Corrupt
                                                     : JournalProof::ReadFailed;
            else if (ev.type == EventType::Observation && ev.record.exportable())
                proof = JournalProof::Mismatch;
        }
        if (source && fclose(source) != 0 && proof != JournalProof::Corrupt)
            proof = JournalProof::ReadFailed;
        if (proof != JournalProof::Match) {
            closedir(dir);
            if (proof == JournalProof::Corrupt)
                return fail("JOURNAL CORRUPT - PRESERVED");
            return operationFail(proof == JournalProof::ReadFailed ? "EXPORT READ FAILED"
                                                                 : "EMPTY EXPORT PROOF INVALID");
        }
        intervals.emplace_back(first, end);
        errno = 0;
    }
    const bool directoryReadOk = errno == 0;
    const bool directoryCloseOk = closedir(dir) == 0;
    if (!directoryReadOk || !directoryCloseOk)
        return operationFail("EXPORT DIRECTORY READ FAILED");
    std::sort(intervals.begin(), intervals.end());
    uint64_t sealed = 0;
    for (const auto &interval : intervals) {
        if (interval.first != sealed + 1 || interval.second < interval.first)
            return operationFail("EXPORT GAP - KEEP JOURNAL");
        sealed = interval.second;
    }
    if (sealed > last)
        return operationFail("EXPORT AHEAD OF JOURNAL");
    if (sealed > uint64_t(LONG_MAX) / kJournalFrameSize)
        return operationFail("EXPORT SEEK FAILED");
    FILE *src = fopen((root_ + "/journal.bin").c_str(), "rb");
    if (!src)
        return operationFail("EXPORT OPEN FAILED");
    if (fseek(src, long(sealed * kJournalFrameSize), SEEK_SET) != 0) {
        fclose(src);
        return operationFail("EXPORT SEEK FAILED");
    }
    bool ok = true;
    while (sealed < last && ok) {
        const uint64_t first = sealed + 1, end = std::min(last, sealed + 256);
        std::string csv = wigleHeader();
        size_t rows = 0;
        for (uint64_t seq = first; seq <= end; ++seq) {
            JournalEvent ev;
            const auto read = readJournal(src, seq, ev);
            if (read != JournalRead::Ok) {
                ok = read == JournalRead::Corrupt ? fail("JOURNAL CORRUPT - PRESERVED")
                                                 : operationFail("EXPORT READ FAILED");
                break;
            }
            if (ev.type == EventType::Observation) {
                auto row = wigleRow(ev.record);
                if (!row.empty()) {
                    csv += row;
                    ++rows;
                }
            }
        }
        if (!ok)
            break;
        char name[80];
        if (rows)
            snprintf(name, sizeof(name), "/survey-%016llx-%016llx.csv", (unsigned long long)first,
                     (unsigned long long)end);
        else
            snprintf(name, sizeof(name), "/empty-%016llx-%016llx.end", (unsigned long long)first,
                     (unsigned long long)end);
        ok = durableFile(root_ + name, rows ? csv : "NO GEOREFERENCED ROWS\n");
        if (!ok)
            operationFail("EXPORT WRITE FAILED");
        sealed = end;
    }
    if (fclose(src) != 0 && ok)
        return operationFail("EXPORT READ FAILED");
    return ok;
}
Receipt Store::receipt(const Batch &b) const {
    Receipt r;
    auto p = path(b) + ".receipt";
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) {
        const bool missing = errno == ENOENT;
        const auto provenAbsent = [](const std::string &file) {
            return access(file.c_str(), F_OK) != 0 && errno == ENOENT;
        };
        if (!missing || !provenAbsent(p + ".bak") || !provenAbsent(p + ".tmp"))
            r.state = 'U';
        return r;
    }
    char text[200] = {}, state = 0, transaction[96] = {};
    const size_t length = fread(text, 1, sizeof(text) - 1, f);
    bool ioOk = !ferror(f) && length < sizeof(text) - 1;
    if (fclose(f) != 0)
        ioOk = false;
    unsigned long long bytes = 0;
    unsigned crc = 0, receiptCrc = 0;
    int payloadLength = 0, consumed = 0;
    int fields = sscanf(text, "R1 %c %llu %x %95s%n %x%n", &state, &bytes, &crc, transaction,
                        &payloadLength, &receiptCrc, &consumed);
    if (!ioOk || fields != 5 || payloadLength <= 0 || consumed < 0 ||
        size_t(consumed + 1) != length || text[consumed] != '\n' ||
        crc32(reinterpret_cast<const uint8_t *>(text), payloadLength) != receiptCrc ||
        !receiptState(state) || bytes != b.bytes || crc != b.checksum ||
        (strcmp(transaction, "-") != 0 && !transactionName(transaction)) ||
        ((state == 'P' || state == 'D') && strcmp(transaction, "-") == 0)) {
        r.state = 'U';
        return r;
    }
    r.state = state;
    r.bytes = size_t(bytes);
    r.checksum = crc;
    r.transaction = strcmp(transaction, "-") ? transaction : "";
    return r;
}
bool Store::saveReceipt(const Batch &b, const Receipt &r) {
    operationError_.clear();
    if (!receiptState(r.state) || !transactionName(r.transaction) ||
        ((r.state == 'P' || r.state == 'D') && r.transaction.empty()))
        return operationFail("INVALID UPLOAD RECEIPT");
    char line[200];
    int used =
        snprintf(line, sizeof(line), "R1 %c %llu %08x %s", r.state, (unsigned long long)b.bytes,
                 unsigned(b.checksum), r.transaction.empty() ? "-" : r.transaction.c_str());
    const auto checksum = crc32(reinterpret_cast<const uint8_t *>(line), used);
    snprintf(line + used, sizeof(line) - used, " %08x\n", unsigned(checksum));
    return durableFile(path(b) + ".receipt", line) || operationFail("RECEIPT WRITE FAILED");
}
} // namespace warhog
