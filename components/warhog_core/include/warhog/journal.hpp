#pragma once

#include "warhog/observation.hpp"

#include <cstddef>

namespace warhog {

enum class EventType : uint8_t { Observation = 1, Reincarnation = 2, Cosmetic = 3 };
struct JournalEvent {
    uint64_t sequence = 0;
    EventType type = EventType::Observation;
    Record record{};
    uint8_t cosmetic = 0;
    // Unknown identities beyond the in-memory bound remain recorded, but
    // cannot earn rewards. Persist this decision for deterministic replay.
    bool rewardEligible = true;
};

// The writer must durably append the complete event before returning true.
// A false result changes neither progression nor the identity ledger. Stop
// writes after ambiguous I/O until replay/recovery reconciles the journal.
using JournalWriter = bool (*)(const JournalEvent&, void*);

// Fixed, versioned, little-endian journal frame with CRC32. No native padding.
constexpr size_t kJournalFrameSize = 144;
std::array<uint8_t, kJournalFrameSize> encodeEvent(const JournalEvent&);
bool decodeEvent(const uint8_t* data, size_t size, JournalEvent& output);
uint32_t crc32(const uint8_t* data, size_t size);
// Continues a checksum: `previous` is the CRC of the bytes that came before.
uint32_t crc32(const uint8_t* data, size_t size, uint32_t previous);

} // namespace warhog
