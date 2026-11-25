#pragma once
#include "warhog/core.hpp"
#include <cstdio>
#include <string>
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
enum class ExportOutcome { EmptyJournal, NoEligibleRows, UpToDate, Written };
struct ExportReport {
    ExportOutcome outcome = ExportOutcome::EmptyJournal;
    size_t filesWritten = 0; // Includes restored CSVs. Empty-range markers are excluded.
};
class Store {
  public:
    explicit Store(std::string root) : root_(std::move(root)) {}
    ~Store();
    bool open(SurveyEngine &engine);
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
    std::vector<Batch> listBatches(bool &readable, bool withFingerprints) const;
    bool exportJournal(uint64_t lastSequence, ExportReport &report);
    bool fail(const char *message);
    bool operationFail(const char *message);
    // Export/receipt faults must not disable an otherwise durable capture journal.
    std::string root_, journalError_, operationError_;
    FILE *journal_ = nullptr;
    bool journalLoaded_ = false; // Complete replay, including a verified empty journal.
};
bool durableFile(const std::string &path, const std::string &data);
} // namespace warhog
