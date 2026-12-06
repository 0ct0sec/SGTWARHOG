#include "warhog/survey_engine.hpp"

#include <algorithm>
#include <cmath>

namespace warhog {

namespace {

uint64_t bssidKey(const ScanObservation& s) {
    uint64_t key = 0;
    for (auto byte : s.bssid) key = (key << 8) | byte;
    return key;
}
// BSSIDs share vendor prefixes and count upward. Spread them across the index.
size_t identitySlot(uint64_t key, size_t mask) {
    key ^= key >> 33;
    key *= 0xff51afd7ed558ccdull;
    key ^= key >> 33;
    key *= 0xc4ceb9fe1a85ec53ull;
    key ^= key >> 33;
    return static_cast<size_t>(key) & mask;
}

uint32_t radioHash(const ScanObservation& s) {
    uint32_t hash = crc32(reinterpret_cast<const uint8_t*>(s.ssid.data()), s.ssid.size());
    return hash ^ (uint32_t(s.channel) << 16) ^ (uint32_t(s.auth) << 24);
}

} // namespace

SurveyEngine::SurveyEngine(size_t capacity) : capacity_(std::min<size_t>(capacity, 1048576)) {
    identities_.reserve(capacity_);
    size_t slots = 16;
    while (slots < capacity_ * 2) slots *= 2;
    slots_.assign(slots, 0);
}
size_t SurveyEngine::findIdentity(uint64_t key) const {
    const size_t mask = slots_.size() - 1;
    for (size_t slot = identitySlot(key, mask);; slot = (slot + 1) & mask) {
        const uint32_t entry = slots_[slot];
        if (!entry) return kNoIdentity;
        if (identities_[entry - 1].key == key) return entry - 1;
    }
}
ObserveResult SurveyEngine::observe(const ScanObservation& scan, const Position& position,
                                   const TrustedClock& clock, uint64_t nowMs,
                                   JournalWriter writer, void* context, ObservationUpdate* update) {
    if (update) *update = ObservationUpdate::None;
    if (!scan.valid() || sequence_ == UINT64_MAX) return ObserveResult::Invalid;
    const uint64_t key = bssidKey(scan);
    const size_t index = findIdentity(key);
    const bool existing = index != kNoIdentity;
    JournalEvent event;
    event.rewardEligible = existing || !ledgerFull();
    ObservationUpdate reason = event.rewardEligible ? ObservationUpdate::None : ObservationUpdate::Untracked;
    event.sequence = sequence_ + 1;
    event.record.radio = scan;
    event.record.capturedMs = nowMs;
    event.record.frequencyMhz = channelFrequency(scan.channel);
    event.record.utc = clock.utc(nowMs);
    event.record.timeSource = clock.source(nowMs);
    const bool havePosition = position.usable(nowMs);
    if (havePosition) event.record.position = position;
    if (existing) {
        const auto& identity = identities_[index];
        bool moved = false;
        if (havePosition && identity.mapped) {
            const double dy = position.latitude - identity.latitudeE6 / 1e6;
            const double longitudeDelta = std::abs(position.longitude - identity.longitudeE6 / 1e6);
            const double dx = std::min(longitudeDelta, 360.0 - longitudeDelta) *
                              std::cos(position.latitude * 0.017453292519943295);
            moved = (dx * dx + dy * dy) * 111320.0 * 111320.0 >= 625.0;
        }
        const bool exportable = event.record.exportable();
        const bool newlyLocated = exportable && !identity.mapped;
        // A stationary receiver may acquire fusion after this BSSID was
        // mapped. Keep that first proof so its achievement can be durable.
        const bool newlyFused = exportable &&
            event.record.position.source == PositionSource::Fused && !(progress_.achievements & FusedTrail);
        if (newlyLocated) reason = ObservationUpdate::FirstMapped;
        else if (newlyFused) reason = ObservationUpdate::FirstFused;
        else if (moved) reason = ObservationUpdate::ReceiverMoved;
        else if (identity.radioHash != radioHash(scan)) reason = ObservationUpdate::RadioChanged;
        else return ObserveResult::Duplicate;
    }
    if (!writer || !writer(event, context)) return ObserveResult::StorageError;
    apply(event);
    if (update) *update = reason;
    return ObserveResult::Stored;
}
bool SurveyEngine::validEvent(const JournalEvent& e) const {
    if (sequence_ == UINT64_MAX || e.sequence != sequence_ + 1) return false;
    if (e.type == EventType::Reincarnation) return progress_.level() == 100 && progress_.reincarnations < UINT32_MAX;
    if (e.type == EventType::Cosmetic) return e.cosmetic < 8 && (progress_.cosmetics & (1u << e.cosmetic));
    if (e.type != EventType::Observation || !e.record.radio.valid() ||
        e.record.frequencyMhz != channelFrequency(e.record.radio.channel) ||
        static_cast<unsigned>(e.record.timeSource) > static_cast<unsigned>(TimeSource::Gnss)) return false;
    if (e.record.utc && (!validUtcEpoch(e.record.utc) || e.record.timeSource == TimeSource::None)) return false;
    if (!e.record.utc && e.record.timeSource != TimeSource::None) return false;
    if (e.record.position.valid && !e.record.position.usable(e.record.capturedMs)) return false;
    const bool existing = findIdentity(bssidKey(e.record.radio)) != kNoIdentity;
    return existing || !e.rewardEligible || !ledgerFull();
}
bool SurveyEngine::replay(const JournalEvent& e) {
    if (!validEvent(e)) return false;
    apply(e);
    return true;
}
void SurveyEngine::apply(const JournalEvent& e) {
    sequence_ = e.sequence;
    if (e.type == EventType::Reincarnation) {
        progress_.startNextLife();
        return;
    }
    if (e.type == EventType::Cosmetic) { progress_.selectedCosmetic = e.cosmetic; return; }
    ++observations_;
    lastRecord_ = e.record;
    const auto& s = e.record.radio;
    const uint64_t key = bssidKey(s);
    size_t index = findIdentity(key);
    const bool fresh = index == kNoIdentity;
    // The index stays at most half full, so every probe ends at a free slot.
    if (fresh && (!e.rewardEligible || ledgerFull())) return;
    if (fresh) {
        Identity identity{};
        identity.key = key;
        index = identities_.size();
        identities_.push_back(identity);
        const size_t mask = slots_.size() - 1;
        size_t slot = identitySlot(key, mask);
        while (slots_[slot]) slot = (slot + 1) & mask;
        slots_[slot] = static_cast<uint32_t>(index + 1);
        progress_.rewardDiscovery(e.record);
    }
    auto& identity = identities_[index];
    identity.radioHash = radioHash(s);
    if (e.record.exportable()) {
        if (!identity.mapped) ++progress_.geoNetworks;
        identity.mapped = true;
        identity.latitudeE6 = static_cast<int32_t>(std::llround(e.record.position.latitude * 1e6));
        identity.longitudeE6 = static_cast<int32_t>(std::llround(e.record.position.longitude * 1e6));
        if (e.record.position.source == PositionSource::Fused) progress_.achievements |= FusedTrail;
    }
    progress_.updateUnlocks();
}
bool SurveyEngine::reincarnate(JournalWriter writer, void* context) {
    JournalEvent e;
    e.sequence = sequence_ + 1;
    e.type = EventType::Reincarnation;
    if (!validEvent(e) || !writer || !writer(e, context)) return false;
    apply(e);
    return true;
}
bool SurveyEngine::selectCosmetic(uint8_t cosmetic, JournalWriter writer, void* context) {
    if (cosmetic == progress_.selectedCosmetic) return true;
    JournalEvent e;
    e.sequence = sequence_ + 1;
    e.type = EventType::Cosmetic;
    e.cosmetic = cosmetic;
    if (!validEvent(e) || !writer || !writer(e, context)) return false;
    apply(e);
    return true;
}

} // namespace warhog
