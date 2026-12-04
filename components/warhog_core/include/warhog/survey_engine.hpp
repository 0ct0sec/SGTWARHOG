#pragma once

#include "warhog/journal.hpp"
#include "warhog/progression.hpp"

#include <vector>

namespace warhog {

constexpr size_t kDefaultIdentityCapacity = 32768;

enum class ObserveResult : uint8_t { Stored, Duplicate, Invalid, StorageError, LedgerFull };
// Why a durable observation was saved without adding an identity to the ledger.
// Untracked means the ledger was full, so the identity's history is unknown.
enum class ObservationUpdate : uint8_t { None, FirstMapped, FirstFused, ReceiverMoved, RadioChanged, Untracked };

class SurveyEngine {
public:
    explicit SurveyEngine(size_t identityCapacity = kDefaultIdentityCapacity);
    ObserveResult observe(const ScanObservation&, const Position&, const TrustedClock&,
                          uint64_t capturedMs, JournalWriter, void* context, ObservationUpdate* update = nullptr);
    bool reincarnate(JournalWriter, void* context);
    bool selectCosmetic(uint8_t cosmetic, JournalWriter, void* context);
    // Replay strictly ordered valid journal events, from sequence 1. A gap,
    // duplicate, malformed event or capacity mismatch fails without mutation.
    bool replay(const JournalEvent&);
    const Progress& progress() const { return progress_; }
    const Record& lastRecord() const { return lastRecord_; }
    uint64_t sequence() const { return sequence_; }
    uint64_t observationCount() const { return observations_; }
    size_t identityCount() const { return identities_.size(); }
    size_t identityCapacity() const { return capacity_; }
    bool ledgerFull() const { return identities_.size() >= capacity_; }
private:
    struct Identity {
        uint64_t key;
        int32_t latitudeE6 = 0, longitudeE6 = 0;
        uint32_t radioHash = 0;
        bool mapped = false;
    };
    static constexpr size_t kNoIdentity = SIZE_MAX;
    // Position in identities_, or kNoIdentity.
    size_t findIdentity(uint64_t key) const;
    void apply(const JournalEvent&);
    bool validEvent(const JournalEvent&) const;
    // First-seen order. A sorted ledger moved megabytes of PSRAM for every new
    // network, which made replay quadratic in the number of identities.
    std::vector<Identity> identities_;
    // Open-addressed index over identities_, at most half full. A slot holds
    // position + 1; zero is free. Identities are never removed.
    std::vector<uint32_t> slots_;
    size_t capacity_;
    uint64_t sequence_ = 0, observations_ = 0;
    Progress progress_{};
    Record lastRecord_{};
};

} // namespace warhog
