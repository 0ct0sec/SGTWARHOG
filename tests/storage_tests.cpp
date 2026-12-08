#include "warhog/journal_store.hpp"
#include "warhog/survey_engine.hpp"
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <new>
#include <sys/resource.h>
#include <unistd.h>

using namespace warhog;
namespace fs = std::filesystem;
// During the lock regression, emulate FatFs denying a second open of the
// journal while Store owns its read/write handle.
static std::string writeLockedJournal;
static std::string blockedRenameSource;
// Each open is a linear directory search on the card, and a CSV open is
// followed by reading the whole file.
static unsigned csvOpens, receiptOpens;
// A CSV that opens this many more times and then fails, as a card fault would.
static std::string failingCsv;
static int failingCsvOpens;
static bool endsWith(const std::string &text, const char *suffix) {
    const auto length = strlen(suffix);
    return text.size() >= length && text.compare(text.size() - length, length, suffix) == 0;
}
extern "C" FILE *__real_fopen(const char *, const char *);
extern "C" FILE *__wrap_fopen(const char *path, const char *mode) {
    if (writeLockedJournal == path) {
        errno = EACCES;
        return nullptr;
    }
    if (failingCsv == path && failingCsvOpens-- <= 0) {
        errno = EIO;
        return nullptr;
    }
    csvOpens += endsWith(path, ".csv");
    receiptOpens += endsWith(path, ".receipt");
    return __real_fopen(path, mode);
}
extern "C" int __real_rename(const char *, const char *);
extern "C" int __wrap_rename(const char *source, const char *destination) {
    if (blockedRenameSource == source) {
        errno = EIO;
        return -1;
    }
    return __real_rename(source, destination);
}
// On the board an allocation under 4 KiB comes out of the internal heap, which the
// radio and TLS also need (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL). Count those.
static size_t smallLive, smallPeak;
constexpr size_t SmallLimit = 4096, SizeHeader = 16;
void *operator new(size_t size) {
    auto *block = static_cast<size_t *>(std::malloc(size + SizeHeader));
    if (!block)
        throw std::bad_alloc();
    *block = size;
    if (size < SmallLimit) {
        smallLive += size;
        smallPeak = std::max(smallPeak, smallLive);
    }
    return reinterpret_cast<char *>(block) + SizeHeader;
}
void operator delete(void *memory) noexcept {
    if (!memory)
        return;
    auto *block = reinterpret_cast<size_t *>(static_cast<char *>(memory) - SizeHeader);
    if (*block < SmallLimit)
        smallLive -= *block;
    std::free(block);
}
void operator delete(void *memory, size_t) noexcept {
    operator delete(memory);
}
static ScanObservation network(int n) {
    ScanObservation s;
    s.bssid = {2, 0, 0, 0, uint8_t(n >> 8), uint8_t(n)};
    strcpy(s.ssid.data(), "pig,\"house\"");
    s.channel = 36;
    s.rssi = -42;
    s.auth = Auth::Wpa2;
    return s;
}
static Position fix() {
    Position p;
    p.valid = true;
    p.latitude = 52;
    p.longitude = 21;
    p.accuracyM = 5;
    p.altitudeM = 100;
    p.altitudeValid = true;
    p.source = PositionSource::Gnss;
    p.receivedMs = 1000;
    p.satellites = 9;
    return p;
}
static std::string contents(const std::string &path) {
    std::ifstream file(path, std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
static void captureContinues(SurveyEngine &engine, Store &store, const TrustedClock &clock) {
    assert(store.ready());
    const auto before = engine.sequence();
    assert(engine.observe(network(int(before + 1000)), fix(), clock, 1000, Store::append,
                          &store) == ObserveResult::Stored);
    assert(engine.sequence() == before + 1);
}
static void restoreSubmittedCsv(const std::string &root, const TrustedClock &clock) {
    for (const std::string evidence : {".receipt", ".receipt.tmp", ".receipt.bak", ".sent"}) {
        const auto target = root + "/missing-csv" + evidence;
        std::string originalName, originalCsv;
        {
            SurveyEngine engine;
            Store store(target);
            assert(store.open(engine));
            captureContinues(engine, store, clock);
            assert(store.exportBatches(engine.sequence()));
            const auto batch = store.batches().front();
            originalName = batch.name();
            const auto file = store.path(batch);
            originalCsv = contents(file);
            if (evidence == ".receipt") {
                assert(store.saveReceipt(batch, Receipt{'D', "prior-upload"}));
                assert(!fs::exists(file + ".sent")); // Existing cards have only the R1 receipt.
            } else {
                // Even interrupted evidence reserves the original range.
                assert(durableFile(file + evidence, ""));
            }
            assert(fs::remove(file));
            captureContinues(engine, store, clock);
        }
        SurveyEngine recovered;
        Store store(target);
        assert(store.open(recovered));
        ExportReport report;
        assert(store.exportBatches(recovered.sequence(), &report));
        assert(report.outcome == ExportOutcome::Written && report.filesWritten == 2);
        const auto batches = store.batches();
        assert(batches.size() == 2 && batches[0].name() == originalName);
        assert(contents(store.path(batches[0])) == originalCsv);
        if (evidence == ".receipt")
            assert(store.receipt(batches[0]).state == 'D');
        else
            assert(store.receipt(batches[0]).state == 'U');
        assert(fs::exists(store.path(batches[0]) + evidence));
        assert(batches[1].first == 2 && batches[1].last == 2);
        assert(store.receipt(batches[1]).state == 'N');
        assert(store.exportBatches(recovered.sequence(), &report));
        assert(report.outcome == ExportOutcome::UpToDate && report.filesWritten == 0);
        assert(store.batches().size() == 2);
    }
    {
        SurveyEngine engine;
        Store store(root + "/conflicting-submissions");
        assert(store.open(engine));
        captureContinues(engine, store, clock);
        captureContinues(engine, store, clock);
        assert(store.exportBatches(engine.sequence()));
        const auto batch = store.batches().front(); // Existing range 1..2.
        assert(durableFile(store.root() + "/survey-1-1.csv.receipt", ""));
        assert(!store.exportBatches(engine.sequence()) && store.ready());
        assert(store.error() == "EXPORT GAP / KEEP JOURNAL");
        assert(store.batches().size() == 1 && store.batches().front().name() == batch.name());
    }
    {
        SurveyEngine engine;
        Store store(root + "/out-of-range-submission");
        assert(store.open(engine));
        captureContinues(engine, store, clock);
        assert(durableFile(store.root() + "/survey-1-2.csv.sent", ""));
        assert(!store.exportBatches(engine.sequence()) && store.ready());
        assert(store.error() == "INVALID SUBMISSION RANGE" && store.batches().empty());
    }
}
static uint32_t crcOf(const std::string &bytes) {
    return crc32(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size());
}
// A card from before the WiGLE device field was renamed holds CSVs with the header
// of that firmware, and receipts for the bytes that were sent.
static void earlierHeader(const std::string &root, const TrustedClock &clock) {
    const auto target = root + "/earlier-header";
    const auto today = wigleHeader(), before = wigleHeader(1);
    assert(today != before && today.size() != before.size());
    std::string file, sent;
    Batch sentBatch;
    {
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        captureContinues(engine, store, clock);
        assert(store.exportBatches(engine.sequence()));
        sentBatch = store.batches().front();
        file = store.path(sentBatch);
        const auto csv = contents(file);
        assert(csv.compare(0, today.size(), today) == 0);
        // What the earlier firmware wrote for this journal, and its receipt.
        sent = before + csv.substr(today.size());
        sentBatch.bytes = sent.size();
        sentBatch.checksum = crcOf(sent);
        assert(durableFile(file, sent));
        assert(store.saveReceipt(sentBatch, Receipt{'D', "sent-before-rename"}));
    }
    const auto receipt = contents(file + ".receipt");
    {
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine) && engine.sequence() == 1);
        csvOpens = 0;
        while (store.proveNextExport(engine.sequence())) {
        }
        captureContinues(engine, store, clock);
        ExportReport report;
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::Written && report.filesWritten == 1);
        assert(csvOpens == 1); // Proven by the step above, not read again by the export.
        std::vector<UploadBatch> queue;
        assert(store.uploadQueue(queue) && queue.size() == 2);
        assert(queue[0].batch.bytes == sent.size() && queue[0].batch.checksum == crcOf(sent));
        assert(queue[0].receipt.state == 'D' && queue[1].receipt.state == 'N');
        assert(queue[0].receipt.transaction == "sent-before-rename");
        assert(contents(file) == sent && contents(file + ".receipt") == receipt);
        // New work carries today's header.
        assert(contents(store.path(queue[1].batch)).compare(0, today.size(), today) == 0);
    }
    const auto reopenAndExport = [&](const char *error) {
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine) && engine.sequence() == 2);
        ExportReport report;
        if (error) {
            assert(!store.exportBatches(engine.sequence(), &report) && store.ready());
            assert(store.error() == error);
            return 'U';
        }
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::Written && report.filesWritten == 1);
        std::vector<UploadBatch> queue;
        assert(store.uploadQueue(queue) && queue.size() == 2);
        assert(queue[0].batch.name() == sentBatch.name());
        return queue[0].receipt.state;
    };
    // A deleted CSV comes back as the bytes its receipt was written for.
    assert(fs::remove(file));
    assert(reopenAndExport(nullptr) == 'D');
    assert(contents(file) == sent && contents(file + ".receipt") == receipt);
    // A receipt that cannot be read does not let the file come back as other bytes.
    assert(fs::remove(file));
    fs::rename(file + ".receipt", file + ".receipt.held");
    assert(fs::create_directory(file + ".receipt")); // fopen succeeds; fread reports EISDIR.
    reopenAndExport("RECEIPT READ FAILED");
    assert(!fs::exists(file));
    assert(fs::remove(file + ".receipt"));
    fs::rename(file + ".receipt.held", file + ".receipt");
    assert(reopenAndExport(nullptr) == 'D' && contents(file) == sent);
    // A receipt for bytes neither header gives says nothing about the header.
    assert(fs::remove(file));
    {
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        auto other = sentBatch;
        ++other.bytes;
        assert(store.saveReceipt(other, Receipt{'D', "another-file"}));
    }
    assert(reopenAndExport(nullptr) == 'U');
    assert(contents(file) == today + sent.substr(before.size()));
    // A header this firmware never wrote is still a changed file.
    auto edited = sent;
    edited[edited.find("device=SGT-WARHOG") + 7] = 's';
    assert(durableFile(file, edited));
    reopenAndExport("CSV JOURNAL MISMATCH");
    assert(contents(file) == edited);
}
// A card holds hundreds of exports. What an export, the inventory after it and the
// list a sync keeps take in small pieces must not grow with their number.
static void smallAllocations(const std::string &root, const TrustedClock &clock) {
    struct Use {
        size_t exportPeak, inventoryPeak, held;
    };
    const auto measure = [&](int files) {
        const auto target = root + "/small-" + std::to_string(files);
        {
            SurveyEngine engine(1000);
            Store store(target);
            assert(store.open(engine));
            for (int i = 0; i < files; ++i) {
                captureContinues(engine, store, clock);
                assert(store.exportBatches(engine.sequence()));
            }
            const auto saved = store.batches();
            assert(saved.size() == size_t(files));
            assert(fs::exists(target + "/survey-000000000000000a-000000000000000a.csv"));
            // WiGLE's transaction IDs are 14 characters, as here.
            for (int i = 0; i < files; i += 2) {
                char id[24];
                snprintf(id, sizeof(id), "20261208-%05d", i);
                assert(store.saveReceipt(saved[i], Receipt{'D', id}));
            }
        }
        SurveyEngine engine(1000);
        Store store(target);
        assert(store.open(engine) && engine.sequence() == uint64_t(files));
        Use use{};
        const auto before = smallLive;
        // No file is proven yet, so this export reads the whole card with its list held.
        smallPeak = smallLive;
        assert(store.exportBatches(engine.sequence()));
        use.exportPeak = smallPeak - before;
        smallPeak = smallLive;
        std::vector<UploadBatch> queue;
        assert(store.uploadQueue(queue) && queue.size() == size_t(files));
        use.inventoryPeak = smallPeak - before;
        // A sync keeps the queue for as long as it is connected.
        use.held = smallLive - before;
        assert(queue[0].receipt.state == 'D' && queue[1].receipt.state == 'N');
        return use;
    };
    const auto few = measure(100), many = measure(400);
    std::cout << "small allocations, 100 and 400 files: export peak " << few.exportPeak << " "
              << many.exportPeak << ", inventory peak " << few.inventoryPeak << " "
              << many.inventoryPeak << ", held by the queue " << few.held << " " << many.held
              << std::endl;
    assert(many.exportPeak < few.exportPeak + 1024);
    assert(many.inventoryPeak < few.inventoryPeak + 1024);
    assert(many.held < few.held + 1024);
}
// A CSV under a spelling this firmware would not write keeps its own name.
static void oddName(const std::string &root, const TrustedClock &clock) {
    const auto target = root + "/odd-name";
    SurveyEngine engine(10);
    Store store(target);
    assert(store.open(engine));
    captureContinues(engine, store, clock);
    assert(store.exportBatches(engine.sequence()));
    const auto usual = store.batches();
    assert(usual.size() == 1 && usual[0].canonical());
    assert(store.path(usual[0]) == target + "/survey-0000000000000001-0000000000000001.csv");
    fs::rename(store.path(usual[0]), target + "/survey-1-1.csv");
    const auto odd = store.batches();
    assert(odd.size() == 1 && !odd[0].canonical() && odd[0].name() == "survey-1-1.csv");
    assert(store.path(odd[0]) == target + "/survey-1-1.csv");
    assert(odd[0].bytes == usual[0].bytes && odd[0].checksum == usual[0].checksum);
    ExportReport report;
    assert(store.exportBatches(engine.sequence(), &report) && store.error().empty());
    assert(report.outcome == ExportOutcome::UpToDate);
    assert(store.saveReceipt(odd[0], Receipt{'D', "20261208-00001"}));
    assert(fs::exists(target + "/survey-1-1.csv.receipt"));
    std::vector<UploadBatch> queue;
    assert(store.uploadQueue(queue) && queue.size() == 1);
    assert(queue[0].batch.name() == "survey-1-1.csv" && queue[0].receipt.state == 'D');
}
// Files with the same contents share one upload. A file with evidence owns its copies,
// whatever its range. Without evidence the earliest range does.
static void copies(const std::string &root) {
    const auto target = root + "/copies";
    fs::create_directories(target);
    Store store(target);
    const auto file = [&](unsigned range) {
        char name[64];
        snprintf(name, sizeof(name), "/survey-%016x-%016x.csv", range, range);
        return target + name;
    };
    // The fourth has the length of the others and another CRC32.
    for (unsigned range = 1; range <= 4; ++range)
        assert(durableFile(file(range), range == 4 ? "other" : "same!"));
    const auto firsts = [&] {
        std::vector<UploadBatch> queue;
        assert(store.uploadQueue(queue));
        std::string text;
        for (const auto &item : queue)
            text += char('0' + item.batch.first), text += item.receipt.state;
        return text;
    };
    assert(firsts() == "1N4N");
    const auto all = store.batches();
    assert(all.size() == 4 && all[0].bytes == all[3].bytes && all[0].checksum != all[3].checksum);
    assert(store.saveReceipt(all[2], Receipt{'D', "20261208-00003"}));
    assert(firsts() == "3D4N");
    // Two receipts for the same contents both stay in view.
    assert(store.saveReceipt(all[1], Receipt{'P', "20261208-00002"}));
    assert(firsts() == "2P3D4N");
    assert(fs::remove(file(2) + ".receipt") && fs::remove(file(3) + ".receipt"));
    assert(firsts() == "1N4N");
    // A copy that cannot be read again leaves the queue unknown, not longer.
    failingCsv = file(1);
    failingCsvOpens = 1;
    std::vector<UploadBatch> queue;
    assert(!store.uploadQueue(queue) && queue.empty());
    failingCsv.clear();
    assert(firsts() == "1N4N");
}
int main() {
    char temp[] = "/tmp/sgtwarhog-storage-XXXXXX";
    assert(mkdtemp(temp));
    const std::string root = temp;
    TrustedClock clock;
    assert(clock.sync(1791882000, 1000, TimeSource::Gnss));
    restoreSubmittedCsv(root, clock);
    earlierHeader(root, clock);
    smallAllocations(root, clock);
    oddName(root, clock);
    copies(root);
    {
        const auto target = root + "/fat-lock";
        SurveyEngine engine;
        Store store(target);
        assert(store.open(engine));
        writeLockedJournal = target + "/journal.bin";
        assert(engine.observe(network(1), {}, clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        assert(store.exportBatches(1));
        captureContinues(engine, store, clock);
        assert(store.exportBatches(2));
        captureContinues(engine, store, clock);
        assert(store.exportBatches(3));
        assert(store.batches().size() == 2);
        writeLockedJournal.clear();
    }
    {
        // A card edited while the power was off fails its proof before EOF.
        // The next append must still land after the last frame.
        const auto target = root + "/fat-lock";
        SurveyEngine engine;
        Store store(target);
        assert(store.open(engine) && engine.sequence() == 3);
        writeLockedJournal = target + "/journal.bin";
        const auto batch = store.batches().front();
        const auto csv = contents(store.path(batch));
        const auto journal = contents(writeLockedJournal);
        assert(durableFile(store.path(batch), csv + "changed\n"));
        assert(!store.exportBatches(3) && store.error() == "CSV JOURNAL MISMATCH");
        captureContinues(engine, store, clock);
        const auto extended = contents(writeLockedJournal);
        assert(extended.size() == journal.size() + kJournalFrameSize);
        assert(extended.compare(0, journal.size(), journal) == 0);
        assert(durableFile(store.path(batch), csv));
        assert(store.exportBatches(4));
        writeLockedJournal.clear();
    }
    {
        SurveyEngine engine(500);
        Store store(root);
        assert(store.open(engine));
        for (int i = 1; i <= 260; ++i)
            assert(engine.observe(network(i), fix(), clock, 1000, Store::append, &store) ==
                   ObserveResult::Stored);
        assert(engine.progress().totalNetworks == 260);
        assert(store.exportBatches(engine.sequence()));
        auto b = store.batches();
        assert(b.size() == 2 && b[0].first == 1 && b[0].last == 256 && b[1].last == 260);
        assert(store.exportBatches(engine.sequence()));
        assert(store.batches().size() == 2);
        assert(store.receipt(b[0]).state == 'N');
        Receipt r;
        r.state = 'S';
        assert(store.saveReceipt(b[0], r));
        assert(store.receipt(b[0]).state == 'S');
        r.state = 'P';
        r.transaction = "1234-5678";
        assert(store.saveReceipt(b[0], r));
        assert(store.receipt(b[0]).transaction == r.transaction);
        r.state = 'D';
        assert(store.saveReceipt(b[0], r));
        assert(store.receipt(b[0]).state == 'D');
        // Reject values that cannot round-trip through the receipt grammar,
        // without replacing an already durable acknowledgement.
        Receipt invalid = r;
        invalid.state = '\0';
        assert(!store.saveReceipt(b[0], invalid));
        assert(store.error() == "INVALID UPLOAD RECEIPT" && store.ready());
        assert(store.receipt(b[0]).state == 'D');
        for (const auto &id : {std::string("-"), std::string("bad/id"), std::string(91, 'a')}) {
            invalid = r;
            invalid.transaction = id;
            assert(!store.saveReceipt(b[0], invalid));
            assert(store.receipt(b[0]).state == 'D');
        }
        for (const std::string &id : {std::string("bad/id"), std::string(91, 'a')}) {
            char line[200];
            const int used = snprintf(line, sizeof(line), "R1 P %llu %08x %s",
                                      (unsigned long long)b[0].bytes, unsigned(b[0].checksum),
                                      id.c_str());
            const auto checksum = crc32(reinterpret_cast<const uint8_t *>(line), used);
            snprintf(line + used, sizeof(line) - used, " %08x\n", unsigned(checksum));
            assert(durableFile(store.path(b[0]) + ".receipt", line));
            assert(store.receipt(b[0]).state == 'U');
        }
        assert(store.saveReceipt(b[0], r));
        {
            std::fstream corruptReceipt(store.path(b[0]) + ".receipt",
                                        std::ios::in | std::ios::out | std::ios::binary);
            corruptReceipt.seekp(3);
            corruptReceipt.put('P');
        }
        assert(store.receipt(b[0]).state == 'U');
        assert(store.saveReceipt(b[0], r));
    }
    {
        std::ofstream tail(root + "/journal.bin", std::ios::binary | std::ios::app);
        tail << "TORN TAIL";
    }
    {
        SurveyEngine engine(500);
        Store store(root);
        assert(store.open(engine));
        assert(engine.sequence() == 260);
        assert(store.journalLoaded()); // Full replay, including repair of the torn tail.
        assert(engine.progress().totalNetworks == 260);
        assert(fs::file_size(root + "/journal.bin") == 260 * kJournalFrameSize);
        assert(engine.observe(network(1), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::Duplicate);
        auto b = store.batches();
        assert(store.receipt(b[0]).state == 'D');
        std::ofstream tmp(store.path(b[1]) + ".receipt.tmp");
        tmp << "S";
        tmp.close();
        assert(store.receipt(b[1]).state == 'U');
        std::ofstream changed(store.path(b[0]), std::ios::app);
        changed << "tampered\n";
        changed.close();
        auto changedB = store.batches();
        assert(store.receipt(changedB[0]).state == 'U');
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "CSV JOURNAL MISMATCH");
        assert(store.ready());
    }
    {
        std::fstream corrupt(root + "/journal.bin",
                             std::ios::in | std::ios::out | std::ios::binary);
        corrupt.seekp(kJournalFrameSize + 30);
        corrupt.put('\xff');
    }
    {
        SurveyEngine engine(500);
        Store store(root);
        assert(!store.open(engine));
        assert(engine.sequence() == 1); // Only a prefix replayed before the corrupt frame.
        assert(!store.journalLoaded() && !store.ready());
        assert(fs::file_size(root + "/journal.bin") == 260 * kJournalFrameSize);
    }
    const auto empty = root + "/empty";
    {
        SurveyEngine engine;
        Store store(empty);
        assert(!store.journalLoaded());
        writeLockedJournal = empty + "/journal.bin";
        assert(!store.open(engine) && !store.journalLoaded());
        writeLockedJournal.clear();
        assert(store.open(engine));
        assert(store.journalLoaded() && engine.sequence() == 0);
        ExportReport report;
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::EmptyJournal && report.filesWritten == 0);
        Position none;
        assert(engine.observe(network(7), none, clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::NoEligibleRows && report.filesWritten == 0);
        assert(store.batches().empty());
        assert(fs::exists(empty + "/empty-0000000000000001-0000000000000001.end"));
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::NoEligibleRows && report.filesWritten == 0);
        assert(engine.observe(network(7), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::Written && report.filesWritten == 1);
        assert(store.batches().size() == 1 && store.batches()[0].first == 2);
        assert(engine.observe(network(8), fix(), TrustedClock{}, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::NoEligibleRows && report.filesWritten == 0);
        assert(store.exportBatches(engine.sequence(), &report));
        assert(report.outcome == ExportOutcome::UpToDate && report.filesWritten == 0);
    }
    {
        const auto target = root + "/bad-marker";
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        assert(engine.observe(network(1), {}, clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        std::ofstream marker(target + "/empty-0000000000000001-0000000000000001.end");
        marker << "TRUNCATED";
        marker.close();
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "EMPTY EXPORT PROOF INVALID");
        assert(fs::file_size(target + "/journal.bin") == kJournalFrameSize);
        captureContinues(engine, store, clock);
    }
    {
        const auto target = root + "/false-marker";
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        assert(engine.observe(network(1), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        std::ofstream marker(target + "/empty-0000000000000001-0000000000000001.end");
        marker << "NO GEOREFERENCED ROWS\n";
        marker.close();
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "EMPTY EXPORT PROOF INVALID");
        assert(fs::file_size(target + "/journal.bin") == kJournalFrameSize);
        captureContinues(engine, store, clock);
    }
    {
        const auto target = root + "/gap";
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        assert(engine.observe(network(1), {}, clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        assert(engine.observe(network(2), {}, clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        std::ofstream marker(target + "/empty-0000000000000002-0000000000000002.end");
        marker << "NO GEOREFERENCED ROWS\n";
        marker.close();
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "EXPORT GAP / KEEP JOURNAL");
        assert(fs::file_size(target + "/journal.bin") == 2 * kJournalFrameSize);
        captureContinues(engine, store, clock);
    }
    {
        const auto target = root + "/unreadable";
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        assert(engine.observe(network(1), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        const auto bad = target + "/survey-0000000000000001-0000000000000001.csv";
        fs::create_directory(bad);
        bool readable = true;
        assert(store.batches(&readable).empty() && !readable);
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "EXPORT FILE UNREADABLE");
        assert(fs::is_directory(bad));
        assert(fs::file_size(target + "/journal.bin") == kJournalFrameSize);
        captureContinues(engine, store, clock);
        assert(fs::remove(bad));
        assert(store.exportBatches(engine.sequence()));
        assert(store.error().empty());
    }
    for (const auto mode : {"empty-csv", "truncated-csv", "changed-csv"}) {
        const auto target = root + "/" + mode;
        std::string file;
        size_t exportedBytes = 0;
        {
            SurveyEngine engine(10);
            Store store(target);
            assert(store.open(engine));
            assert(engine.observe(network(1), fix(), clock, 1000, Store::append, &store) ==
                   ObserveResult::Stored);
            assert(store.exportBatches(engine.sequence()));
            const auto batch = store.batches().front();
            assert(store.receipt(batch).state == 'N');
            file = store.path(batch);
            exportedBytes = batch.bytes;
        }
        // Nothing but this firmware writes a mounted card. A file damaged while
        // the power was off is found by the proof after the next power-up.
        if (!strcmp(mode, "changed-csv")) {
            std::fstream changed(file, std::ios::in | std::ios::out | std::ios::binary);
            changed.seekp(0);
            changed.put('X');
        } else {
            fs::resize_file(file, !strcmp(mode, "empty-csv") ? 0 : exportedBytes - 1);
        }
        const auto damagedBytes = fs::file_size(file);
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine) && engine.sequence() == 1);
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "CSV JOURNAL MISMATCH");
        assert(fs::file_size(file) == damagedBytes); // Preserve evidence for repair.
        assert(fs::file_size(target + "/journal.bin") == kJournalFrameSize);
        captureContinues(engine, store, clock);
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "CSV JOURNAL MISMATCH" && store.ready());
        assert(fs::file_size(file) == damagedBytes);
    }
    {
        const auto target = root + "/output-retry";
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        captureContinues(engine, store, clock);
        const auto blocked = target + "/survey-0000000000000001-0000000000000001.csv.tmp";
        assert(fs::create_directory(blocked));
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "EXPORT WRITE FAILED" && store.ready());
        assert(fs::is_directory(blocked));
        captureContinues(engine, store, clock);
        assert(fs::remove(blocked));
        assert(store.exportBatches(engine.sequence()));
        assert(store.error().empty() && store.ready());
        const auto batches = store.batches();
        assert(batches.size() == 1 && batches[0].first == 1 && batches[0].last == 2);
    }
    {
        const auto target = root + "/receipt-retry";
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        captureContinues(engine, store, clock);
        assert(store.exportBatches(engine.sequence()));
        const auto batch = store.batches().front();
        Receipt accepted{'D', "confirmed-transaction", batch.bytes, batch.checksum};
        assert(store.saveReceipt(batch, accepted));
        const auto receiptPath = store.path(batch) + ".receipt";
        const auto original = contents(receiptPath);
        Receipt submitted;
        submitted.state = 'S';
        for (const std::string suffix : {".tmp", ".bak"}) {
            assert(fs::create_directory(receiptPath + suffix));
            assert(!store.saveReceipt(batch, submitted));
            assert(store.error() == "RECEIPT WRITE FAILED" && store.ready());
            assert(fs::is_directory(receiptPath + suffix));
            assert(contents(receiptPath) == original && store.receipt(batch).state == 'D');
            assert(fs::remove(receiptPath + suffix));
        }
        fs::rename(receiptPath, receiptPath + ".bak");
        assert(fs::create_directory(receiptPath));
        assert(!store.saveReceipt(batch, submitted));
        assert(fs::is_directory(receiptPath) && contents(receiptPath + ".bak") == original);
        assert(fs::remove(receiptPath));
        // A reboot between the two FAT renames leaves only the previous backup.
        // If a later promotion also fails, preserve that last committed receipt.
        blockedRenameSource = receiptPath + ".tmp";
        assert(!store.saveReceipt(batch, submitted));
        blockedRenameSource.clear();
        assert(!fs::exists(receiptPath) && contents(receiptPath + ".bak") == original);
        assert(store.receipt(batch).state == 'U');
        captureContinues(engine, store, clock);
        assert(store.saveReceipt(batch, accepted));
        assert(store.error().empty());
        assert(contents(receiptPath) == original && !fs::exists(receiptPath + ".bak"));
    }
    // The SD directory may lose the journal entry while its handle remains
    // open. A missing or non-file name must prevent export until restored.
    for (const auto exported : {"new", "csv", "empty"}) {
        for (const auto failure : {"missing", "read-error"}) {
            const auto target = root + "/reader-retry-" + exported + "-" + failure;
            SurveyEngine engine(10);
            Store store(target);
            assert(store.open(engine));
            assert(engine.observe(network(1), !strcmp(exported, "empty") ? Position{} : fix(),
                                  clock, 1000, Store::append, &store) == ObserveResult::Stored);
            if (strcmp(exported, "new"))
                assert(store.exportBatches(engine.sequence()));
            const auto journal = target + "/journal.bin";
            fs::rename(journal, journal + ".held");
            const bool readError = !strcmp(failure, "read-error");
            if (readError)
                assert(fs::create_directory(journal)); // fopen succeeds; fread reports EISDIR.
            assert(!store.exportBatches(engine.sequence()));
            assert(store.error() == "EXPORT READ FAILED");
            captureContinues(engine, store, clock);
            if (readError)
                assert(fs::remove(journal));
            fs::rename(journal + ".held", journal);
            assert(store.exportBatches(engine.sequence()));
            assert(store.error().empty() && store.ready());
            assert(fs::file_size(journal) == 2 * kJournalFrameSize);
        }
    }
    // The operation/capture split must never turn proved journal damage into a
    // retryable export fault. Every path must preserve the damaged bytes.
    const auto damageJournal = [](const std::string &journal, const char *damage) {
        if (!strcmp(damage, "truncated")) {
            fs::resize_file(journal, kJournalFrameSize - 1);
            return;
        }
        auto bytes = contents(journal);
        if (!strcmp(damage, "crc")) {
            bytes[30] ^= 0x7f;
        } else {
            JournalEvent event;
            assert(decodeEvent(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size(),
                               event));
            event.sequence = 2;
            const auto frame = encodeEvent(event);
            bytes.assign(reinterpret_cast<const char *>(frame.data()), frame.size());
        }
        std::ofstream file(journal, std::ios::binary | std::ios::trunc);
        file.write(bytes.data(), bytes.size());
        assert(file.good());
    };
    // Frames that no export has sealed yet are read by the next export.
    for (const auto damage : {"crc", "truncated", "sequence"}) {
        const auto target = root + "/fatal-new-" + damage;
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        assert(engine.observe(network(1), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::Stored);
        const auto journal = target + "/journal.bin";
        damageJournal(journal, damage);
        const auto damaged = contents(journal);
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "JOURNAL CORRUPT / PRESERVED" && !store.ready());
        assert(engine.observe(network(2), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::StorageError);
        assert(engine.sequence() == 1 && contents(journal) == damaged);
    }
    {
        // A bad CSV header must not hide a corrupt later journal frame while
        // the incremental proof compares rows as it reads them.
        const auto target = root + "/csv-and-journal-damage";
        {
            SurveyEngine engine(10);
            Store store(target);
            assert(store.open(engine));
            captureContinues(engine, store, clock);
            captureContinues(engine, store, clock);
            assert(store.exportBatches(engine.sequence()));
            assert(durableFile(store.path(store.batches().front()), "bad header"));
        }
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine) && engine.sequence() == 2);
        const auto journal = target + "/journal.bin";
        auto damaged = contents(journal);
        damaged[kJournalFrameSize + 30] ^= 0x7f;
        std::ofstream(journal, std::ios::binary).write(damaged.data(), damaged.size());
        assert(!store.proveNextExport(engine.sequence()));
        assert(!store.ready() && store.error() == "JOURNAL CORRUPT / PRESERVED");
        assert(contents(journal) == damaged);
    }
    // If a committed frame disappears after replay, even the incremental
    // check must stop appends before the survey starts its next dwell.
    for (bool csv : {true, false}) {
        const auto target = root + (csv ? "/proof-csv-lost-frame" : "/proof-marker-lost-frame");
        const auto journal = target + "/journal.bin";
        {
            SurveyEngine engine(10);
            Store store(target);
            assert(store.open(engine));
            assert(engine.observe(network(1), csv ? fix() : Position{}, clock, 1000,
                                  Store::append, &store) == ObserveResult::Stored);
            assert(store.exportBatches(engine.sequence()));
        }
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine) && engine.sequence() == 1);
        fs::resize_file(journal, 0);
        assert(!store.proveNextExport(engine.sequence()));
        assert(!store.ready() && store.error() == "JOURNAL CORRUPT / PRESERVED");
        assert(engine.observe(network(2), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::StorageError);
        assert(engine.sequence() == 1 && fs::file_size(journal) == 0);
    }
    // Sealed frames are proven once per power-up, so damage to them is found
    // when the next power-up replays the journal and proves its exports.
    for (const auto exported : {"csv", "empty"}) {
        for (const auto damage : {"crc", "truncated", "sequence"}) {
            const auto target = root + "/fatal-" + exported + "-" + damage;
            const auto journal = target + "/journal.bin";
            const bool csv = !strcmp(exported, "csv");
            {
                SurveyEngine engine(10);
                Store store(target);
                assert(store.open(engine));
                assert(engine.observe(network(1), csv ? fix() : Position{}, clock, 1000,
                                      Store::append, &store) == ObserveResult::Stored);
                assert(store.exportBatches(engine.sequence()));
            }
            damageJournal(journal, damage);
            const auto damaged = contents(journal);
            SurveyEngine engine(10);
            Store store(target);
            if (!strcmp(damage, "truncated")) {
                // A short final frame is a torn tail. The export it once fed
                // now claims frames the journal no longer holds.
                assert(store.open(engine) && engine.sequence() == 0);
                assert(fs::file_size(journal) == 0);
                assert(!store.exportBatches(engine.sequence()) && store.ready());
                assert(store.error() ==
                       (csv ? "CSV JOURNAL MISMATCH" : "INVALID EMPTY EXPORT MARKER"));
                while (store.proveNextExport(engine.sequence())) {
                }
                assert(store.ready() && store.batches().size() == (csv ? 1u : 0u));
                continue;
            }
            assert(!store.open(engine));
            assert(store.error() == "JOURNAL CORRUPT / PRESERVED" && !store.ready());
            assert(!store.proveNextExport(engine.sequence()));
            assert(engine.observe(network(2), fix(), clock, 1000, Store::append, &store) ==
                   ObserveResult::StorageError);
            assert(engine.sequence() == 0 && contents(journal) == damaged);
            if (csv) {
                const auto batch = store.batches().front();
                Receipt accepted{'D', "confirmed-transaction", batch.bytes, batch.checksum};
                assert(store.saveReceipt(batch, accepted));
                assert(store.error() == "JOURNAL CORRUPT / PRESERVED" && !store.ready());
            }
        }
    }
    {
        // Sealed exports are proven against the journal once per power-up.
        // Re-reading every CSV and probing for every receipt on each export
        // held the survey for longer every time the journal grew.
        const auto target = root + "/sealed-once";
        std::string first;
        {
            SurveyEngine engine(1000);
            Store store(target);
            assert(store.open(engine));
            for (int i = 1; i <= 600; ++i)
                assert(engine.observe(network(i), fix(), clock, 1000, Store::append, &store) ==
                       ObserveResult::Stored);
            ExportReport report;
            assert(store.exportBatches(engine.sequence(), &report) && report.filesWritten == 3);
            csvOpens = receiptOpens = 0;
            assert(store.exportBatches(engine.sequence(), &report));
            assert(report.outcome == ExportOutcome::UpToDate);
            std::vector<UploadBatch> queue;
            assert(store.uploadQueue(queue) && queue.size() == 3);
            assert(csvOpens == 0 && receiptOpens == 0);
            for (const auto &item : queue) {
                // The fingerprint kept from the proof is the one the card would give.
                const auto bytes = contents(store.path(item.batch));
                assert(item.batch.bytes == bytes.size() && item.receipt.state == 'N');
                assert(item.batch.checksum ==
                       crc32(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()));
            }
            assert(queue[0].batch.first == 1 && queue[0].batch.last == 256);
            assert(queue[2].batch.first == 513 && queue[2].batch.last == 600);
            // New work is rendered and written without reading the sealed files.
            csvOpens = 0;
            captureContinues(engine, store, clock);
            assert(store.exportBatches(engine.sequence(), &report) && report.filesWritten == 1);
            assert(store.uploadQueue(queue) && queue.size() == 4);
            assert(csvOpens == 0 && receiptOpens == 0);
            // A receipt this firmware wrote is known without reading it back.
            first = store.path(queue[0].batch);
            assert(store.saveReceipt(queue[0].batch, Receipt{'P', "transaction-1"}));
            assert(durableFile(store.path(queue[1].batch) + ".sent", ""));
            receiptOpens = 0;
            assert(store.uploadQueue(queue) && queue.size() == 4);
            assert(queue[0].receipt.state == 'P');
            assert(queue[0].receipt.transaction == "transaction-1");
            assert(queue[0].receipt.bytes == queue[0].batch.bytes);
            assert(queue[1].receipt.state == 'U' && queue[2].receipt.state == 'N');
            assert(csvOpens == 0 && receiptOpens == 0);
            // A failed replacement is read back from the card, not assumed.
            assert(fs::create_directory(first + ".receipt.tmp"));
            assert(!store.saveReceipt(queue[0].batch, Receipt{'D', "transaction-1"}));
            assert(fs::remove(first + ".receipt.tmp"));
            assert(store.uploadQueue(queue) && queue[0].receipt.state == 'P');
            assert(receiptOpens == 1);
        }
        // The next power-up proves each file again, one per step, so the
        // survey can scan between steps instead of waiting for the whole card.
        SurveyEngine engine(1000);
        Store store(target);
        assert(store.open(engine) && engine.sequence() == 601);
        csvOpens = receiptOpens = 0;
        unsigned steps = 0;
        while (store.proveNextExport(engine.sequence())) {
            ++steps;
            assert(csvOpens == steps);
            // Capture goes on between steps and lands after the last frame.
            captureContinues(engine, store, clock);
        }
        assert(steps == 3 && csvOpens == 4 && store.error().empty());
        assert(!store.proveNextExport(engine.sequence()));
        assert(fs::file_size(target + "/journal.bin") == 604 * kJournalFrameSize);
        ExportReport report;
        assert(store.exportBatches(engine.sequence(), &report) && report.filesWritten == 1);
        assert(csvOpens == 4);
        std::vector<UploadBatch> queue;
        assert(store.uploadQueue(queue) && queue.size() == 5);
        assert(queue[0].receipt.state == 'P' && queue[1].receipt.state == 'U');
        assert(csvOpens == 4 && receiptOpens == 1);
        assert(store.uploadQueue(queue) && receiptOpens == 1);
        SurveyEngine replayed(1000);
        Store reopened(target + "-copy");
        fs::create_directories(target + "-copy");
        fs::copy_file(target + "/journal.bin", target + "-copy/journal.bin");
        assert(reopened.open(replayed) && replayed.sequence() == 604);
    }
    {
        // The stepwise proof stops quietly at a damaged file. The export that
        // follows it reports the fault, and capture is unaffected.
        const auto target = root + "/stepwise-fault";
        std::string second;
        {
            SurveyEngine engine(1000);
            Store store(target);
            assert(store.open(engine));
            for (int i = 1; i <= 600; ++i)
                assert(engine.observe(network(i), fix(), clock, 1000, Store::append, &store) ==
                       ObserveResult::Stored);
            assert(store.exportBatches(engine.sequence()));
            second = store.path(store.batches()[1]);
        }
        const auto original = contents(second);
        {
            std::fstream changed(second, std::ios::in | std::ios::out | std::ios::binary);
            changed.seekp(200);
            changed.put('X');
        }
        SurveyEngine engine(1000);
        Store store(target);
        assert(store.open(engine));
        assert(store.proveNextExport(engine.sequence()));
        assert(!store.proveNextExport(engine.sequence()));
        assert(store.error().empty() && store.ready());
        assert(!store.exportBatches(engine.sequence()) && store.ready());
        assert(store.error() == "CSV JOURNAL MISMATCH");
        captureContinues(engine, store, clock);
        assert(contents(second) != original);
        assert(durableFile(second, original));
        assert(store.exportBatches(engine.sequence()) && store.error().empty());
    }
    {
        // A load reports how much of the journal has been replayed.
        const auto target = root + "/sealed-once";
        SurveyEngine engine(1000);
        Store store(target);
        std::vector<unsigned> reported;
        const auto record = [](unsigned percent, void *context) {
            static_cast<std::vector<unsigned> *>(context)->push_back(percent);
        };
        assert(store.open(engine, record, &reported));
        assert(reported.size() == 100 && reported.front() == 1 && reported.back() == 100);
        assert(std::is_sorted(reported.begin(), reported.end()));
    }
    {
        const auto target = root + "/append-failure";
        SurveyEngine engine(10);
        Store store(target);
        assert(store.open(engine));
        captureContinues(engine, store, clock);
        // Force the real journal flush to fail without changing production I/O.
        // Restore the process limit and signal handler before asserting results.
        struct rlimit original;
        assert(getrlimit(RLIMIT_FSIZE, &original) == 0);
        auto limited = original;
        limited.rlim_cur = kJournalFrameSize;
        const auto previousSignal = std::signal(SIGXFSZ, SIG_IGN);
        assert(previousSignal != SIG_ERR);
        assert(setrlimit(RLIMIT_FSIZE, &limited) == 0);
        const auto result = engine.observe(network(2), fix(), clock, 1000, Store::append, &store);
        assert(setrlimit(RLIMIT_FSIZE, &original) == 0);
        std::signal(SIGXFSZ, previousSignal);
        assert(result == ObserveResult::StorageError);
        assert(!store.ready() && store.error() == "SD WRITE FAILED / REBOOT");
        assert(store.journalLoaded()); // The failed append did not invalidate known totals.
        assert(engine.sequence() == 1);
        assert(engine.observe(network(3), fix(), clock, 1000, Store::append, &store) ==
               ObserveResult::StorageError);
        assert(!store.exportBatches(engine.sequence()));
        assert(store.error() == "SD WRITE FAILED / REBOOT");
    }
    fs::remove_all(root);
    std::cout << "storage replay, torn-tail recovery, immutable exports, receipt ambiguity and "
                 "content binding, recoverable export faults and fatal journal faults passed\n";
}
