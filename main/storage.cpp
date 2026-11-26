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
    uint32_t crc = 0;
    uint8_t buf[1024];
    size_t n;
    length = 0;
    while ((n = fread(buf, 1, sizeof(buf), f))) {
        length += n;
        crc = crc32(buf, n, crc);
    }
    bool ok = !ferror(f);
    if (fclose(f) != 0)
        ok = false;
    checksum = crc;
    return ok;
}
// The names this firmware writes. Only an exact spelling can reuse an earlier proof.
std::string csvName(uint64_t first, uint64_t last) {
    char name[64];
    snprintf(name, sizeof(name), "survey-%016llx-%016llx.csv", (unsigned long long)first,
             (unsigned long long)last);
    return name;
}
std::string markerName(uint64_t first, uint64_t last) {
    char name[64];
    snprintf(name, sizeof(name), "empty-%016llx-%016llx.end", (unsigned long long)first,
             (unsigned long long)last);
    return name;
}
bool emptyName(const char *name, uint64_t &first, uint64_t &last) {
    unsigned long long a = 0, b = 0;
    int used = 0;
    if (sscanf(name, "empty-%16llx-%16llx.end%n", &a, &b, &used) != 2 || !used ||
        name[used] != '\0')
        return false;
    first = a;
    last = b;
    return true;
}
bool seekable(uint64_t first) {
    return first != 0 && first - 1 <= uint64_t(LONG_MAX) / kJournalFrameSize;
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
bool Store::open(SurveyEngine &engine, LoadProgress progress, void *context) {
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
    struct stat info{};
    const uint64_t totalBytes =
        progress && fstat(fileno(journal_), &info) == 0 && info.st_size > 0 ? uint64_t(info.st_size)
                                                                             : 0;
    unsigned reported = 0;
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
            return fail("JOURNAL CORRUPT / PRESERVED");
        validBytes += frame.size();
        if (totalBytes) {
            const auto percent = unsigned(std::min<uint64_t>(100, validBytes * 100 / totalBytes));
            if (percent != reported)
                progress(reported = percent, context);
        }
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
        return s.fail("SD WRITE FAILED / REBOOT");
    return true;
}
std::vector<Batch> Store::batches(bool *readable) const {
    bool ok = false;
    auto files = listBatches(ok, true);
    if (readable)
        *readable = ok;
    return files;
}
Store::Proven *Store::proven(uint64_t first, uint64_t last, bool marker) const {
    const auto at = std::lower_bound(
        proven_.begin(), proven_.end(), first, [marker](const Proven &item, uint64_t value) {
            return item.marker != marker ? item.marker < marker : item.first < value;
        });
    return at != proven_.end() && at->marker == marker && at->first == first && at->last == last
               ? &*at
               : nullptr;
}
void Store::remember(uint64_t first, uint64_t last, bool marker, size_t bytes, uint32_t checksum) {
    // A second file claiming the same first sequence is never proven: the
    // export pass rejects that overlap before it seals anything.
    const auto at = std::lower_bound(
        proven_.begin(), proven_.end(), first, [marker](const Proven &item, uint64_t value) {
            return item.marker != marker ? item.marker < marker : item.first < value;
        });
    if (at != proven_.end() && at->marker == marker && at->first == first)
        return;
    Proven item;
    item.first = first;
    item.last = last;
    item.marker = marker;
    item.bytes = bytes;
    item.checksum = checksum;
    proven_.insert(at, std::move(item));
}
Store::Proof Store::proveCsv(const Batch &b) {
    std::string expected;
    const auto read = renderCsv(journal_, b.first, b.last, expected);
    if (read == JournalRead::Corrupt)
        return Proof::Corrupt;
    if (read != JournalRead::Ok)
        return Proof::ReadFailed;
    const auto comparison = compareExport(path(b), expected);
    if (comparison == CsvComparison::ReadFailed)
        return Proof::Unreadable;
    if (expected.empty() || comparison != CsvComparison::Equal)
        return Proof::Mismatch;
    if (b.name == csvName(b.first, b.last))
        remember(b.first, b.last, false, expected.size(),
                 crc32(reinterpret_cast<const uint8_t *>(expected.data()), expected.size()));
    return Proof::Proven;
}
Store::Proof Store::proveMarker(uint64_t first, uint64_t last, const std::string &name) {
    constexpr char markerText[] = "NO GEOREFERENCED ROWS\n";
    FILE *marker = fopen((root_ + "/" + name).c_str(), "rb");
    char text[32]{};
    size_t n = marker ? fread(text, 1, sizeof(text) - 1, marker) : 0;
    bool markerOk = marker && !ferror(marker) && n == sizeof(markerText) - 1 &&
                    memcmp(text, markerText, sizeof(markerText) - 1) == 0;
    if (marker && fclose(marker) != 0)
        markerOk = false;
    if (!markerOk)
        return Proof::Unreadable;
    if (fseek(journal_, long((first - 1) * kJournalFrameSize), SEEK_SET) != 0)
        return Proof::ReadFailed;
    for (uint64_t seq = first; seq <= last; ++seq) {
        JournalEvent ev;
        const auto read = readJournal(journal_, seq, ev);
        if (read != JournalRead::Ok)
            return read == JournalRead::Corrupt ? Proof::Corrupt : Proof::ReadFailed;
        if (ev.type == EventType::Observation && ev.record.exportable())
            return Proof::Mismatch;
    }
    if (name == markerName(first, last))
        remember(first, last, true, 0, 0);
    return Proof::Proven;
}
bool Store::proveNextExport(uint64_t last) {
    const auto finish = [this] {
        proofPassDone_ = true;
        std::vector<Range>().swap(unproven_);
        return false;
    };
    if (!ready() || proofPassDone_)
        return false;
    if (!unprovenListed_) {
        unprovenListed_ = true;
        // One directory pass names the work. A fault here is left for the
        // export, which reads the directory again and reports it.
        DIR *dir = opendir(root_.c_str());
        if (!dir)
            return finish();
        while (auto *entry = readdir(dir)) {
            Range range;
            if (batchName(entry->d_name, range.first, range.last))
                range.marker = false;
            else if (emptyName(entry->d_name, range.first, range.last))
                range.marker = true;
            else
                continue;
            if ((range.marker ? markerName(range.first, range.last)
                              : csvName(range.first, range.last)) == entry->d_name)
                unproven_.push_back(range);
        }
        closedir(dir);
        std::sort(unproven_.begin(), unproven_.end(),
                  [](const Range &a, const Range &b) { return a.first < b.first; });
    }
    while (nextUnproven_ < unproven_.size()) {
        const auto range = unproven_[nextUnproven_++];
        if (proven(range.first, range.last, range.marker))
            continue;
        if (!seekable(range.first) || range.last < range.first || range.last - range.first >= 256 ||
            range.last > last || fflush(journal_) != 0)
            return finish();
        Batch batch;
        batch.name = csvName(range.first, range.last);
        batch.first = range.first;
        batch.last = range.last;
        const auto result =
            range.marker ? proveMarker(range.first, range.last, markerName(range.first, range.last))
                         : proveCsv(batch);
        if (result == Proof::Corrupt) {
            fail("JOURNAL CORRUPT / PRESERVED");
            return finish();
        }
        clearerr(journal_);
        if (fseek(journal_, 0, SEEK_END) != 0) {
            fail("JOURNAL SEEK FAILED");
            return finish();
        }
        if (result != Proof::Proven)
            return finish();
        if (nextUnproven_ < unproven_.size())
            return true;
    }
    return finish();
}
std::vector<Batch> Store::listBatches(bool &readable, bool withFingerprints,
                                      std::vector<Evidence> *evidence) const {
    readable = false;
    std::vector<Batch> out;
    DIR *dir = opendir(root_.c_str());
    if (!dir)
        return out;
    bool ok = true;
    errno = 0;
    while (auto *ent = readdir(dir)) {
        Batch b;
        if (!batchName(ent->d_name, b.first, b.last)) {
            // Note which CSVs have submission files, so the inventory need not
            // probe the card for the four possible names beside every batch.
            const auto csv = evidence ? submissionCsvName(ent->d_name) : std::string();
            Evidence found;
            if (!csv.empty() && batchName(csv.c_str(), found.first, found.last) &&
                csv == csvName(found.first, found.last)) {
                found.receipt = csv + ".receipt" == ent->d_name;
                evidence->push_back(found);
            }
            errno = 0;
            continue;
        }
        b.name = ent->d_name;
        const auto *known =
            withFingerprints && b.name == csvName(b.first, b.last) ? proven(b.first, b.last, false)
                                                                   : nullptr;
        if (known) {
            b.bytes = known->bytes;
            b.checksum = known->checksum;
        }
        if (known || !withFingerprints || fingerprint(path(b), b.bytes, b.checksum))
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
            return fail("JOURNAL CORRUPT / PRESERVED");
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
        // Once per power-up is enough: see Proven.
        if (b.name != csvName(b.first, b.last) || !proven(b.first, b.last, false)) {
            switch (proveCsv(b)) {
            case Proof::Proven:
                break;
            case Proof::Corrupt:
                return fail("JOURNAL CORRUPT / PRESERVED");
            case Proof::ReadFailed:
                return operationFail("EXPORT READ FAILED");
            case Proof::Unreadable:
                return operationFail("EXPORT FILE UNREADABLE");
            case Proof::Mismatch:
                return operationFail("CSV JOURNAL MISMATCH");
            }
        }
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
        uint64_t first = 0, end = 0;
        if (!emptyName(e->d_name, first, end))
            continue;
        if (!seekable(first) || end < first || end - first >= 256 || end > last) {
            closedir(dir);
            return operationFail("INVALID EMPTY EXPORT MARKER");
        }
        if (markerName(first, end) != e->d_name || !proven(first, end, true)) {
            const auto proof = proveMarker(first, end, e->d_name);
            if (proof != Proof::Proven) {
                closedir(dir);
                if (proof == Proof::Corrupt)
                    return fail("JOURNAL CORRUPT / PRESERVED");
                return operationFail(proof == Proof::ReadFailed ? "EXPORT READ FAILED"
                                                                : "EMPTY EXPORT PROOF INVALID");
            }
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
            return operationFail("EXPORT GAP / KEEP JOURNAL");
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
        // Bytes rendered from the journal and written by this pass need no second proof.
        if (orphan.first == csvName(orphan.second.first, orphan.second.second))
            remember(orphan.second.first, orphan.second.second, false, csv.size(),
                     crc32(reinterpret_cast<const uint8_t *>(csv.data()), csv.size()));
        ++report.filesWritten;
    }
    while (sealed < last) {
        const uint64_t first = sealed + 1, end = std::min(last, sealed + 256);
        std::string csv;
        if (!render(first, end, csv))
            return false;
        const bool empty = csv.empty();
        const auto name = empty ? markerName(first, end) : csvName(first, end);
        if (!durableFile(root_ + "/" + name, empty ? "NO GEOREFERENCED ROWS\n" : csv))
            return operationFail("EXPORT WRITE FAILED");
        remember(first, end, empty, csv.size(),
                 crc32(reinterpret_cast<const uint8_t *>(csv.data()), csv.size()));
        if (!empty)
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
    std::vector<Evidence> evidence;
    auto files = listBatches(readable, true, &evidence);
    if (!readable)
        return false;
    std::sort(evidence.begin(), evidence.end(),
              [](const Evidence &a, const Evidence &b) { return a.first < b.first; });
    std::vector<Receipt> receipts;
    receipts.reserve(files.size());
    using Fingerprint = std::pair<size_t, uint32_t>;
    std::multimap<Fingerprint, size_t> owners;
    for (size_t i = 0; i < files.size(); ++i) {
        receipts.push_back(inventoryReceipt(files[i], evidence, readable));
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
// The inventory runs after every export. It opens a receipt only when the
// directory pass saw one, and only until this power-up has read it once: each
// open is a linear search of a FAT directory that holds every export ever made.
Receipt Store::inventoryReceipt(const Batch &b, const std::vector<Evidence> &evidence,
                                bool &readable) const {
    readable = true;
    if (b.name != csvName(b.first, b.last))
        return receipt(b, &readable);
    bool submitted = false, hasReceipt = false;
    for (auto at = std::lower_bound(evidence.begin(), evidence.end(), b.first,
                                    [](const Evidence &item, uint64_t first) {
                                        return item.first < first;
                                    });
         at != evidence.end() && at->first == b.first; ++at) {
        if (at->last != b.last)
            continue;
        submitted = true;
        hasReceipt = hasReceipt || at->receipt;
    }
    if (!hasReceipt) {
        Receipt none;
        if (submitted)
            none.state = 'U';
        return none;
    }
    auto *known = proven(b.first, b.last, false);
    const bool bound = known && known->bytes == b.bytes && known->checksum == b.checksum;
    if (bound && known->receiptRead)
        return known->receipt;
    auto read = receipt(b, &readable);
    if (bound && readable) {
        known->receipt = read;
        known->receiptRead = true;
    }
    return read;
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
    const bool saved = durableFile(path(b) + ".receipt", line);
    if (auto *known =
            b.name == csvName(b.first, b.last) ? proven(b.first, b.last, false) : nullptr) {
        // A failed replacement leaves the card in a state only a fresh read can describe.
        known->receiptRead = saved && known->bytes == b.bytes && known->checksum == b.checksum;
        if (known->receiptRead)
            known->receipt = Receipt{r.state, r.transaction, b.bytes, b.checksum};
    }
    return saved || operationFail("RECEIPT WRITE FAILED");
}
} // namespace warhog
