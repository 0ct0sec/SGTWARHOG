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
class Store {
  public:
    explicit Store(std::string root) : root_(std::move(root)) {}
    ~Store();
    bool open(SurveyEngine &engine);
    bool ready() const {
        return journal_ && error_.empty();
    }
    const std::string &error() const {
        return error_;
    }
    const std::string &root() const {
        return root_;
    }
    static bool append(const JournalEvent &, void *);
    bool exportBatches(uint64_t lastSequence);
    std::vector<Batch> batches(bool *readable = nullptr) const;
    Receipt receipt(const Batch &) const;
    bool saveReceipt(const Batch &, const Receipt &);
    std::string path(const Batch &b) const {
        return root_ + "/" + b.name;
    }

  private:
    bool fail(const char *message);
    std::string root_, error_;
    FILE *journal_ = nullptr;
};
bool durableFile(const std::string &path, const std::string &data);
} // namespace warhog
