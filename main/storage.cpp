#include "storage.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <map>
#include <sys/stat.h>
#include <unistd.h>

namespace warhog {
namespace {
bool flush(FILE *f) {
    return fflush(f) == 0 && fsync(fileno(f)) == 0;
}
enum class MarkerResult { Created, Exists, Failed };
MarkerResult createSentMarker(const std::string &csv) {
    // The marker is an empty file. Updating the receipt never replaces it.
    const int fd = ::open((csv + ".sent").c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0)
        return errno == EEXIST ? MarkerResult::Exists : MarkerResult::Failed;
    const bool synced = fsync(fd) == 0;
    const bool closed = close(fd) == 0;
    return synced && closed ? MarkerResult::Created : MarkerResult::Failed;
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
enum class CsvComparison { Equal, Different, ReadFailed };
CsvComparison compareExport(const std::string &path, const std::string &expected) {
    FILE *file = fopen(path.c_str(), "rb");
    if (!file)
        return CsvComparison::ReadFailed;
    size_t offset = 0, count;
    uint8_t chunk[512];
    bool equal = true;
    while ((count = fread(chunk, 1, sizeof(chunk), file)) != 0) {
        if (count > expected.size() - offset || memcmp(chunk, expected.data() + offset, count)) {
            equal = false;
            break;
        }
        offset += count;
    }
    const bool readOk = !ferror(file);
    if (fclose(file) != 0 || !readOk)
        return CsvComparison::ReadFailed;
    return equal && offset == expected.size() ? CsvComparison::Equal : CsvComparison::Different;
}
CsvComparison compareCsv(const std::string &leftPath, const std::string &rightPath, size_t bytes) {
    FILE *left = fopen(leftPath.c_str(), "rb");
    if (!left)
        return CsvComparison::ReadFailed;
    FILE *right = fopen(rightPath.c_str(), "rb");
    if (!right) {
        fclose(left);
        return CsvComparison::ReadFailed;
    }
    CsvComparison result = CsvComparison::Equal;
    uint8_t leftChunk[512], rightChunk[512];
    while (bytes) {
        const size_t count = std::min(bytes, sizeof(leftChunk));
        if (fread(leftChunk, 1, count, left) != count ||
            fread(rightChunk, 1, count, right) != count) {
            result = CsvComparison::ReadFailed;
            break;
        }
        if (memcmp(leftChunk, rightChunk, count) != 0)
            result = CsvComparison::Different;
        bytes -= count;
    }
    if (fgetc(left) != EOF || fgetc(right) != EOF || ferror(left) || ferror(right))
        result = CsvComparison::ReadFailed;
    if (fclose(left) != 0)
        result = CsvComparison::ReadFailed;
    if (fclose(right) != 0)
        result = CsvComparison::ReadFailed;
    return result;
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
JournalRead renderCsv(FILE *source, uint64_t first, uint64_t last, std::string &csv) {
    if (first - 1 > uint64_t(LONG_MAX) / kJournalFrameSize ||
        fseek(source, long((first - 1) * kJournalFrameSize), SEEK_SET) != 0)
        return JournalRead::Failed;
    csv.clear();
    for (uint64_t seq = first; seq <= last; ++seq) {
        JournalEvent event;
        const auto result = readJournal(source, seq, event);
        if (result != JournalRead::Ok)
            return result;
        if (event.type == EventType::Observation) {
            const auto row = wigleRow(event.record);
            if (!row.empty()) {
                if (csv.empty())
                    csv = wigleHeader();
                csv += row;
            }
        }
    }
    return JournalRead::Ok;
}
enum class JournalProof { Match, Mismatch, ReadFailed, Corrupt };
std::string submissionCsvName(const char *filename) {
    const char *ext = strstr(filename, ".csv.");
    if (!ext || strncmp(filename, "survey-", 7) != 0)
        return {};
    const char *suffix = ext + 5;
    for (const char *known : {"receipt", "receipt.tmp", "receipt.bak", "sent"}) {
        if (strcmp(suffix, known) == 0)
            return std::string(filename, size_t(ext + 4 - filename));
    }
    return {};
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
    if (fseek(journal_, 0, SEEK_END) != 0)
        return fail("JOURNAL SEEK FAILED");
    journalLoaded_ = true;
    return true;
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
    bool ok = false;
    auto files = listBatches(ok, true);
    if (readable)
        *readable = ok;
    return files;
}
std::vector<Batch> Store::listBatches(bool &readable, bool withFingerprints) const {
    readable = false;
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
        if (!withFingerprints || fingerprint(path(b), b.bytes, b.checksum))
            out.push_back(b);
        else
            ok = false;
        errno = 0;
    }
    if (errno)
        ok = false;
    if (closedir(dir) != 0)
        ok = false;
    readable = ok;
    std::sort(out.begin(), out.end(),
              [](const Batch &a, const Batch &b) { return a.first < b.first; });
    return out;
}
bool Store::exportBatches(uint64_t last, ExportReport *report) {
    if (!ready())
        return false;
    operationError_.clear();
    struct stat info{};
    if (stat((root_ + "/journal.bin").c_str(), &info) != 0 || !S_ISREG(info.st_mode))
        return operationFail("EXPORT READ FAILED");
    if (fflush(journal_) != 0)
        return operationFail("EXPORT READ FAILED");
    // FatFs gives the open writer exclusive access. The survey owner lends
    // its update stream to export, then restores append position on every exit.
    ExportReport result;
    const bool exported = exportJournal(last, result);
    clearerr(journal_);
    if (fseek(journal_, 0, SEEK_END) != 0)
        return fail("JOURNAL SEEK FAILED");
    if (exported && report)
        *report = result;
    return exported;
}
bool Store::exportJournal(uint64_t last, ExportReport &report) {
    const auto render = [&](uint64_t first, uint64_t end, std::string &csv) {
        const auto read = renderCsv(journal_, first, end, csv);
        if (read == JournalRead::Corrupt)
            return fail("JOURNAL CORRUPT - PRESERVED");
        return read == JournalRead::Ok || operationFail("EXPORT READ FAILED");
    };
    std::vector<std::pair<uint64_t, uint64_t>> intervals;
    bool readable = false;
    const auto exported = listBatches(readable, false);
    if (!readable)
        return operationFail("EXPORT FILE UNREADABLE");
    for (const auto &b : exported) {
        // A filename proves a range, not its contents. Validate even never-
        // submitted CSVs against the authoritative journal before sealing it.
        if (b.last > last || b.last - b.first >= 256 ||
            b.first - 1 > uint64_t(LONG_MAX) / kJournalFrameSize)
            return operationFail("CSV JOURNAL MISMATCH");
        std::string expected;
        if (!render(b.first, b.last, expected))
            return false;
        const auto proof = compareExport(path(b), expected);
        if (proof == CsvComparison::ReadFailed)
            return operationFail("EXPORT FILE UNREADABLE");
        if (expected.empty() || proof != CsvComparison::Equal)
            return operationFail("CSV JOURNAL MISMATCH");
        intervals.emplace_back(b.first, b.last);
    }
    // A missing CSV can still have proof of a submission. Restore its exact
    // name and bounds before exporting new observations under a new name.
    std::map<std::string, std::pair<uint64_t, uint64_t>> missing;
    // Empty ranges have durable markers so unlocated observations do not get
    // repeatedly rescanned, and never appear as uploadable CSVs.
    DIR *dir = opendir(root_.c_str());
    if (!dir)
        return operationFail("EXPORT DIRECTORY UNREADABLE");
    errno = 0;
    while (auto *e = readdir(dir)) {
        const auto csvName = submissionCsvName(e->d_name);
        if (!csvName.empty()) {
            uint64_t first = 0, end = 0;
            if (!batchName(csvName.c_str(), first, end) || end - first >= 256 || end > last) {
                closedir(dir);
                return operationFail("INVALID SUBMISSION RANGE");
            }
            const auto batch = std::lower_bound(exported.begin(), exported.end(), first,
                [](const Batch &b, uint64_t seq) { return b.first < seq; });
            if (batch == exported.end() || batch->name != csvName)
                missing.emplace(csvName, std::make_pair(first, end));
            errno = 0;
            continue;
        }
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
        JournalProof proof =
            fseek(journal_, long((first - 1) * kJournalFrameSize), SEEK_SET) == 0
                ? JournalProof::Match
                : JournalProof::ReadFailed;
        for (uint64_t seq = first; proof == JournalProof::Match && seq <= end; ++seq) {
            JournalEvent ev;
            const auto read = readJournal(journal_, seq, ev);
            if (read != JournalRead::Ok)
                proof = read == JournalRead::Corrupt ? JournalProof::Corrupt
                                                     : JournalProof::ReadFailed;
            else if (ev.type == EventType::Observation && ev.record.exportable())
                proof = JournalProof::Mismatch;
        }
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
    for (const auto &orphan : missing)
        intervals.push_back(orphan.second);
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
    const bool newEvents = sealed < last;
    for (const auto &orphan : missing) {
        std::string csv;
        if (!render(orphan.second.first, orphan.second.second, csv))
            return false;
        if (csv.empty())
            return operationFail("CSV JOURNAL MISMATCH");
        if (!durableFile(root_ + "/" + orphan.first, csv))
            return operationFail("EXPORT WRITE FAILED");
        ++report.filesWritten;
    }
    while (sealed < last) {
        const uint64_t first = sealed + 1, end = std::min(last, sealed + 256);
        std::string csv;
        if (!render(first, end, csv))
            return false;
        char name[80];
        if (!csv.empty())
            snprintf(name, sizeof(name), "/survey-%016llx-%016llx.csv", (unsigned long long)first,
                     (unsigned long long)end);
        else
            snprintf(name, sizeof(name), "/empty-%016llx-%016llx.end", (unsigned long long)first,
                     (unsigned long long)end);
        if (!durableFile(root_ + name, csv.empty() ? "NO GEOREFERENCED ROWS\n" : csv))
            return operationFail("EXPORT WRITE FAILED");
        if (!csv.empty())
            ++report.filesWritten;
        sealed = end;
    }
    if (report.filesWritten)
        report.outcome = ExportOutcome::Written;
    else if (last == 0)
        report.outcome = ExportOutcome::EmptyJournal;
    else if (newEvents || exported.empty())
        report.outcome = ExportOutcome::NoEligibleRows;
    else
        report.outcome = ExportOutcome::UpToDate;
    return true;
}
bool Store::uploadQueue(std::vector<UploadBatch> &queue) const {
    queue.clear();
    bool readable = false;
    auto files = batches(&readable);
    if (!readable)
        return false;
    std::vector<Receipt> receipts;
    receipts.reserve(files.size());
    using Fingerprint = std::pair<size_t, uint32_t>;
    std::multimap<Fingerprint, size_t> owners;
    for (size_t i = 0; i < files.size(); ++i) {
        receipts.push_back(receipt(files[i], &readable));
        if (!readable)
            return false;
        if (receipts.back().state != 'N')
            owners.emplace(Fingerprint{files[i].bytes, files[i].checksum}, i);
    }
    // Existing submission evidence takes precedence even when its journal
    // range comes later. Two independent receipts must both stay visible.
    std::vector<bool> duplicate(files.size(), false);
    for (size_t i = 0; i < files.size(); ++i) {
        if (receipts[i].state != 'N')
            continue;
        const auto &file = files[i];
        const Fingerprint key{file.bytes, file.checksum};
        const auto candidates = owners.equal_range(key);
        for (auto it = candidates.first; it != candidates.second; ++it) {
            const auto comparison = compareCsv(path(file), path(files[it->second]), file.bytes);
            if (comparison == CsvComparison::ReadFailed)
                return false;
            if (comparison == CsvComparison::Equal) {
                duplicate[i] = true;
                break;
            }
        }
        if (!duplicate[i])
            owners.emplace(key, i);
    }
    owners.clear();
    queue.reserve(std::count(duplicate.begin(), duplicate.end(), false));
    for (size_t i = 0; i < files.size(); ++i) {
        if (!duplicate[i])
            queue.push_back({std::move(files[i]), std::move(receipts[i])});
    }
    return true;
}
Receipt Store::receipt(const Batch &b, bool *readable) const {
    if (readable)
        *readable = true;
    Receipt r;
    auto p = path(b) + ".receipt";
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) {
        bool ok = errno == ENOENT;
        if (ok) {
            for (const auto &artifact : {path(b) + ".sent", p + ".bak", p + ".tmp"}) {
                if (access(artifact.c_str(), F_OK) == 0) {
                    r.state = 'U';
                    break;
                }
                if (errno != ENOENT) {
                    ok = false;
                    break;
                }
            }
        }
        if (!ok) {
            r.state = 'U';
            if (readable)
                *readable = false;
        }
        return r;
    }
    char text[200] = {}, state = 0, transaction[96] = {};
    const size_t length = fread(text, 1, sizeof(text) - 1, f);
    bool ioOk = !ferror(f);
    if (fclose(f) != 0)
        ioOk = false;
    if (readable)
        *readable = ioOk;
    unsigned long long bytes = 0;
    unsigned crc = 0, receiptCrc = 0;
    int payloadLength = 0, consumed = 0;
    int fields = sscanf(text, "R1 %c %llu %x %95s%n %x%n", &state, &bytes, &crc, transaction,
                        &payloadLength, &receiptCrc, &consumed);
    if (!ioOk || length == sizeof(text) - 1 || fields != 5 || payloadLength <= 0 || consumed < 0 ||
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
bool Store::preserveUploadHistory(const std::vector<UploadBatch> &queue) {
    // Cards from older firmware may have only the receipt or its recovery files.
    for (const auto &item : queue) {
        if (item.receipt.state != 'N' && createSentMarker(path(item.batch)) == MarkerResult::Failed)
            return operationFail("SENT MARKER WRITE FAILED");
    }
    return true;
}
bool Store::beginUpload(const Batch &b) {
    bool readable;
    const auto previous = receipt(b, &readable);
    if (!readable)
        return operationFail("RECEIPT READ FAILED");
    if (previous.state != 'N')
        return operationFail("FILE ALREADY HELD");
    const auto marker = createSentMarker(path(b));
    if (marker == MarkerResult::Exists)
        return operationFail("FILE ALREADY HELD");
    if (marker == MarkerResult::Failed)
        return operationFail("SENT MARKER WRITE FAILED");
    Receipt intent;
    intent.state = 'S';
    return saveReceipt(b, intent);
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
