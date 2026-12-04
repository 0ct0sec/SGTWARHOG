#include "warhog/journal_store.hpp"
#include "batch_files.hpp"
#include "warhog/csv_export.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>
#include <dirent.h>
#include <map>
#include <sys/stat.h>

namespace warhog {
using namespace batch_files;

namespace {
constexpr uint64_t EventsPerBatch = 256;
constexpr char EmptyMarker[] = "NO GEOREFERENCED ROWS\n";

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

std::vector<Batch> Store::batches(bool *readable) const {
    bool ok = false;
    auto files = listBatches(ok, true);
    if (readable)
        *readable = ok;
    return files;
}
std::vector<Store::Proven>::iterator Store::proofPosition(uint64_t first, bool marker) const {
    return std::lower_bound(
        proven_.begin(), proven_.end(), first, [marker](const Proven &item, uint64_t value) {
            return item.marker != marker ? item.marker < marker : item.first < value;
        });
}
Store::Proven *Store::proven(uint64_t first, uint64_t last, bool marker) const {
    const auto at = proofPosition(first, marker);
    return at != proven_.end() && at->marker == marker && at->first == first && at->last == last
               ? &*at
               : nullptr;
}
void Store::remember(uint64_t first, uint64_t last, bool marker, size_t bytes, uint32_t checksum) {
    // A second file claiming the same first sequence is never proven: the
    // export pass rejects that overlap before it seals anything.
    const auto at = proofPosition(first, marker);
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
    FILE *marker = fopen((root_ + "/" + name).c_str(), "rb");
    char text[32]{};
    size_t n = marker ? fread(text, 1, sizeof(text) - 1, marker) : 0;
    bool markerOk = marker && !ferror(marker) && n == sizeof(EmptyMarker) - 1 &&
                    memcmp(text, EmptyMarker, sizeof(EmptyMarker) - 1) == 0;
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
        if (!seekable(range.first) || range.last < range.first || range.last - range.first >= EventsPerBatch ||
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
        if (b.last > last || b.last - b.first >= EventsPerBatch ||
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
            if (!batchName(csvName.c_str(), first, end) || end - first >= EventsPerBatch || end > last) {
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
        if (!seekable(first) || end < first || end - first >= EventsPerBatch || end > last) {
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
        const uint64_t first = sealed + 1, end = std::min(last, sealed + EventsPerBatch);
        std::string csv;
        if (!render(first, end, csv))
            return false;
        const bool empty = csv.empty();
        const auto name = empty ? markerName(first, end) : csvName(first, end);
        if (!durableFile(root_ + "/" + name, empty ? EmptyMarker : csv))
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
} // namespace warhog
