#include "warhog/journal_store.hpp"
#include "batch_files.hpp"
#include "warhog/journal.hpp"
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

bool seekable(uint64_t first) {
    return first != 0 && first - 1 <= uint64_t(LONG_MAX) / kJournalFrameSize;
}
// Every name recovered from the card must refer to a bounded, committed range
// before either the background proof or a requested export can seek into it.
bool validBatchRange(uint64_t first, uint64_t end, uint64_t lastSequence) {
    return seekable(first) && end >= first && end - first < EventsPerBatch && end <= lastSequence;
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
template <typename Append>
JournalRead renderCsv(FILE *source, uint64_t first, uint64_t last, const std::string &header,
                      const Append &append) {
    if (!seekable(first) || fseek(source, long((first - 1) * kJournalFrameSize), SEEK_SET) != 0)
        return JournalRead::Failed;
    bool wroteHeader = false;
    for (uint64_t seq = first; seq <= last; ++seq) {
        JournalEvent event;
        const auto result = readJournal(source, seq, event);
        if (result != JournalRead::Ok)
            return result;
        if (event.type == EventType::Observation) {
            const auto row = wigleRow(event.record);
            if (!row.empty()) {
                if (!wroteHeader) {
                    append(header);
                    wroteHeader = true;
                }
                append(row);
            }
        }
    }
    return JournalRead::Ok;
}

// A CSV keeps the header of the firmware that wrote it. One that starts with none
// of them fails its proof whichever it is held against. Leaves the file at its start.
bool writtenHeader(FILE *file, std::string &header) {
    std::string start;
    for (size_t age = 0; age < kWigleHeaders; ++age) {
        header = wigleHeader(age);
        start.resize(header.size());
        const bool same =
            fread(start.data(), 1, start.size(), file) == start.size() && start == header;
        if (fseek(file, 0, SEEK_SET) != 0)
            return false;
        if (same)
            break;
    }
    return true;
}

bool matchesNextBytes(FILE *file, const std::string &expected) {
    char chunk[512];
    for (size_t offset = 0; offset < expected.size();) {
        const size_t count = std::min(sizeof(chunk), expected.size() - offset);
        if (fread(chunk, 1, count, file) != count ||
            memcmp(chunk, expected.data() + offset, count) != 0)
            return false;
        offset += count;
    }
    return true;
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
    FILE *file = fopen(path(b).c_str(), "rb");
    std::string header = wigleHeader();
    const bool positioned = !file || writtenHeader(file, header);
    bool equal = file != nullptr && positioned;
    const bool canonical = b.name == csvName(b.first, b.last);
    size_t bytes = 0;
    uint32_t checksum = 0;
    // Keep only the current row on the heap. Always finish checking journal frames:
    // damage to the journal takes precedence over a missing or mismatched CSV.
    const auto read = renderCsv(journal_, b.first, b.last, header, [&](const std::string &part) {
        if (!equal)
            return;
        equal = matchesNextBytes(file, part);
        bytes += part.size();
        if (canonical)
            checksum = crc32(reinterpret_cast<const uint8_t *>(part.data()), part.size(), checksum);
    });
    bool readOk = false;
    if (file) {
        if (equal && fgetc(file) != EOF)
            equal = false;
        readOk = positioned && !ferror(file);
        if (fclose(file) != 0)
            readOk = false;
    }
    if (read == JournalRead::Corrupt)
        return Proof::Corrupt;
    if (read != JournalRead::Ok)
        return Proof::ReadFailed;
    if (!readOk)
        return Proof::Unreadable;
    if (!equal || bytes == 0)
        return Proof::Mismatch;
    if (canonical)
        remember(b.first, b.last, false, bytes, checksum);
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
            if (parseCsvName(entry->d_name, range.first, range.last))
                range.marker = false;
            else if (parseMarkerName(entry->d_name, range.first, range.last))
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
        if (!validBatchRange(range.first, range.last, last) || fflush(journal_) != 0)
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
        if (!parseCsvName(ent->d_name, b.first, b.last)) {
            // Note which CSVs have submission files, so the inventory need not
            // probe the card for the four possible names beside every batch.
            const auto csv = evidence ? submissionCsvName(ent->d_name) : std::string();
            Evidence found;
            if (!csv.empty() && parseCsvName(csv.c_str(), found.first, found.last) &&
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
        const auto read = renderCsv(journal_, first, end, wigleHeader(),
                                    [&](const std::string &part) { csv += part; });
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
        if (!validBatchRange(b.first, b.last, last))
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
            if (!parseCsvName(csvName.c_str(), first, end) || !validBatchRange(first, end, last)) {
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
        if (!parseMarkerName(e->d_name, first, end))
            continue;
        if (!validBatchRange(first, end, last)) {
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
        // The receipt beside a missing CSV is for the bytes that were sent, which may
        // carry an earlier header. Under any other header the file would no longer be
        // the one the receipt answers for. Without a receipt that fits, it gets today's.
        Batch restored;
        restored.name = orphan.first;
        restored.first = orphan.second.first;
        restored.last = orphan.second.second;
        size_t headerBytes = wigleHeader().size(), age = 0;
        for (; age < kWigleHeaders; ++age) {
            const auto header = wigleHeader(age);
            csv.replace(0, headerBytes, header);
            headerBytes = header.size();
            restored.bytes = csv.size();
            restored.checksum = crc32(reinterpret_cast<const uint8_t *>(csv.data()), csv.size());
            bool readable = false;
            const bool bound = receipt(restored, &readable).bytes == restored.bytes;
            if (!readable)
                return operationFail("RECEIPT READ FAILED");
            if (bound)
                break;
        }
        if (age == kWigleHeaders)
            csv.replace(0, headerBytes, wigleHeader());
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
        if (!durableFile(root_ + "/" + name, empty ? std::string_view(EmptyMarker) : csv))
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
