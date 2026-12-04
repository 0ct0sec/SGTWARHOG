#pragma once
#include "warhog/csv_export.hpp"
#include "warhog/survey_engine.hpp"
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace warhog {
struct Batch {
    std::string name;
    uint64_t first = 0, last = 0;
    size_t bytes = 0;
    uint32_t checksum = 0;
};
struct Receipt {
    char state = 'N';
    std::string transaction;
    size_t bytes = 0;
    uint32_t checksum = 0;
};
struct UploadBatch {
    Batch batch;
    Receipt receipt;
};
struct ExportReport {
    ExportOutcome outcome = ExportOutcome::EmptyJournal;
    size_t filesWritten = 0; // Includes restored CSVs. Empty-range markers are excluded.
};
// Receives the share of the journal replayed so far, from 1 to 100.
using LoadProgress = void (*)(unsigned percent, void *context);
class Store {
  public:
    explicit Store(std::string root) : root_(std::move(root)) {}
    ~Store();
    Store(const Store &) = delete;
    Store &operator=(const Store &) = delete;
    bool open(SurveyEngine &engine, LoadProgress progress = nullptr, void *context = nullptr);
    bool journalLoaded() const {
        return journalLoaded_;
    }
    bool ready() const {
        return journalLoaded_ && journalError_.empty();
    }
    const std::string &error() const {
        return journalError_.empty() ? operationError_ : journalError_;
    }
    const std::string &root() const {
        return root_;
    }
    static bool append(const JournalEvent &, void *);
    // A successful export fills the optional report after restoring the journal's append position.
    bool exportBatches(uint64_t lastSequence, ExportReport *report = nullptr);
    // Proves one saved export against the journal per call, so a restarted survey is not
    // held while the whole card is read. Returns true while unproven exports remain.
    // Confirmed journal damage stops appends immediately. exportBatches() proves
    // whatever is left and reports faults in the export files.
    bool proveNextExport(uint64_t lastSequence);
    std::vector<Batch> batches(bool *readable = nullptr) const;
    bool uploadQueue(std::vector<UploadBatch> &queue) const;
    Receipt receipt(const Batch &, bool *readable = nullptr) const;
    bool preserveUploadHistory(const std::vector<UploadBatch> &queue);
    bool beginUpload(const Batch &);
    bool saveReceipt(const Batch &, const Receipt &);
    std::string path(const Batch &b) const {
        return root_ + "/" + b.name;
    }

  private:
    // An export proven against the journal since power-on. Nothing else writes the card
    // while it is mounted, so the proof and its fingerprint hold until the next boot.
    // Re-proving every file on every export made the work grow with the square of the journal.
    struct Proven {
        uint64_t first = 0, last = 0;
        size_t bytes = 0;
        uint32_t checksum = 0;
        bool marker = false;      // An empty-range marker instead of a CSV.
        bool receiptRead = false; // `receipt` mirrors the card.
        Receipt receipt;
    };
    struct Range {
        uint64_t first = 0, last = 0;
        bool marker = false;
    };
    // Submission evidence seen beside a CSV in one directory pass.
    struct Evidence {
        uint64_t first = 0, last = 0;
        bool receipt = false;
    };
    enum class Proof { Proven, Mismatch, Unreadable, ReadFailed, Corrupt };
    std::vector<Batch> listBatches(bool &readable, bool withFingerprints,
                                   std::vector<Evidence> *evidence = nullptr) const;
    bool exportJournal(uint64_t lastSequence, ExportReport &report);
    std::vector<Proven>::iterator proofPosition(uint64_t first, bool marker) const;
    Proven *proven(uint64_t first, uint64_t last, bool marker) const;
    void remember(uint64_t first, uint64_t last, bool marker, size_t bytes, uint32_t checksum);
    Proof proveCsv(const Batch &batch);
    Proof proveMarker(uint64_t first, uint64_t last, const std::string &file);
    Receipt inventoryReceipt(const Batch &, const std::vector<Evidence> &, bool &readable) const;
    bool fail(const char *message);
    bool operationFail(const char *message);
    // Export/receipt faults must not disable an otherwise durable capture journal.
    std::string root_, journalError_, operationError_;
    FILE *journal_ = nullptr;
    bool journalLoaded_ = false; // Complete replay, including a verified empty journal.
    mutable std::vector<Proven> proven_; // Ordered by marker, first, last.
    std::vector<Range> unproven_;        // Work left for proveNextExport().
    size_t nextUnproven_ = 0;
    bool unprovenListed_ = false, proofPassDone_ = false;
};
bool durableFile(const std::string &path, const std::string &data);
} // namespace warhog
