#include "warhog/journal_store.hpp"
#include "warhog/journal.hpp"
#include "batch_files.hpp"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <tuple>
#include <unistd.h>

namespace warhog {
using namespace batch_files;

namespace {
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
bool validReceipt(char state, std::string_view transaction) {
    if (state == '\0' || !strchr("USPDE", state))
        return false;
    if (transaction.empty())
        return state != 'P' && state != 'D';
    return Receipt::validTransaction(transaction);
}
} // namespace

bool Receipt::validTransaction(std::string_view transaction) {
    if (transaction.empty() || transaction.size() > 90 || transaction == "-")
        return false;
    for (const char c : transaction)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '-' || c == '_'))
            return false;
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
    // Files of one length and CRC32 are brought together by sorting one flat list.
    // A tree node for every file came out of the board's internal heap.
    struct Entry {
        size_t bytes;
        uint32_t checksum;
        bool unsubmitted;
        size_t index;
    };
    std::vector<Entry> order;
    order.reserve(files.size());
    for (size_t i = 0; i < files.size(); ++i) {
        receipts.push_back(inventoryReceipt(files[i], evidence, readable));
        if (!readable)
            return false;
        order.push_back({files[i].bytes, files[i].checksum, receipts.back().state == 'N', i});
    }
    // Existing submission evidence takes precedence even when its journal
    // range comes later. Two independent receipts must both stay visible.
    std::sort(order.begin(), order.end(), [](const Entry &a, const Entry &b) {
        return std::tie(a.bytes, a.checksum, a.unsubmitted, a.index) <
               std::tie(b.bytes, b.checksum, b.unsubmitted, b.index);
    });
    std::vector<bool> duplicate(files.size(), false);
    for (size_t at = 0, group = 0; at < order.size(); ++at) {
        if (order[at].bytes != order[group].bytes || order[at].checksum != order[group].checksum)
            group = at;
        if (!order[at].unsubmitted)
            continue;
        // Ahead of it in the group: each file with evidence, then the unsubmitted
        // ones of earlier ranges, of which a copy stands for nothing.
        const auto &file = files[order[at].index];
        for (size_t owner = group; owner < at; ++owner) {
            if (duplicate[order[owner].index])
                continue;
            const auto comparison =
                compareCsv(path(file), path(files[order[owner].index]), file.bytes);
            if (comparison == CsvComparison::ReadFailed)
                return false;
            if (comparison == CsvComparison::Equal) {
                duplicate[order[at].index] = true;
                break;
            }
        }
    }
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
    if (!b.canonical())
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
    const std::string_view id = strcmp(transaction, "-") == 0 ? "" : transaction;
    if (!ioOk || length == sizeof(text) - 1 || fields != 5 || payloadLength <= 0 || consumed < 0 ||
        size_t(consumed + 1) != length || text[consumed] != '\n' ||
        crc32(reinterpret_cast<const uint8_t *>(text), payloadLength) != receiptCrc ||
        !validReceipt(state, id) || bytes != b.bytes || crc != b.checksum) {
        r.state = 'U';
        return r;
    }
    r.state = state;
    r.bytes = size_t(bytes);
    r.checksum = crc;
    r.transaction = id;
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
    if (!validReceipt(r.state, r.transaction))
        return operationFail("INVALID UPLOAD RECEIPT");
    char line[200];
    int used =
        snprintf(line, sizeof(line), "R1 %c %llu %08x %s", r.state, (unsigned long long)b.bytes,
                 unsigned(b.checksum), r.transaction.empty() ? "-" : r.transaction.c_str());
    const auto checksum = crc32(reinterpret_cast<const uint8_t *>(line), used);
    snprintf(line + used, sizeof(line) - used, " %08x\n", unsigned(checksum));
    const bool saved = durableFile(path(b) + ".receipt", line);
    if (auto *known = b.canonical() ? proven(b.first, b.last, false) : nullptr) {
        // A failed replacement leaves the card in a state only a fresh read can describe.
        known->receiptRead = saved && known->bytes == b.bytes && known->checksum == b.checksum;
        if (known->receiptRead)
            known->receipt = Receipt{r.state, r.transaction, b.bytes, b.checksum};
    }
    return saved || operationFail("RECEIPT WRITE FAILED");
}
} // namespace warhog
