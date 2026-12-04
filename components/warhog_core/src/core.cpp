#include "warhog/core.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace warhog {
namespace {
constexpr int64_t kMinEpoch = 1704067200; // 2024-01-01 UTC
constexpr int64_t kMaxEpoch = 4102444800; // 2100-01-01 UTC
constexpr uint64_t kClockHoldMs = 86400000;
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
constexpr std::array<uint32_t, 256> crcTable() {
    std::array<uint32_t, 256> table{};
    for (uint32_t byte = 0; byte < 256; ++byte) {
        uint32_t crc = byte;
        for (unsigned bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        table[byte] = crc;
    }
    return table;
}
// Replay and export checksum every journal byte. One lookup replaces eight shifts.
constexpr auto kCrcTable = crcTable();
uint32_t radioHash(const ScanObservation& s) {
    uint32_t hash = crc32(reinterpret_cast<const uint8_t*>(s.ssid.data()), 33);
    return hash ^ (uint32_t(s.channel) << 16) ^ (uint32_t(s.auth) << 24);
}
std::string csvText(const char* text, size_t length) {
    std::string result = "\"";
    for (size_t i = 0; i < length && text[i]; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '"') result += '"';
        // Preserve CSV structure and prevent control-byte terminal injection.
        result += (c < 32 || c == 127) ? ' ' : static_cast<char>(c);
    }
    result += '"';
    return result;
}
std::string timestamp(int64_t epoch) {
    // Civil date conversion is platform-independent, including 32-bit time_t.
    int64_t z = epoch / 86400 + 719468;
    const int64_t era = z / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = static_cast<int>(yoe + era * 400);
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    const auto seconds = static_cast<unsigned>(epoch % 86400);
    char out[32];
    std::snprintf(out, sizeof(out), "%04d-%02u-%02u %02u:%02u:%02u", y, m, d,
                  seconds / 3600, (seconds / 60) % 60, seconds % 60);
    return out;
}
std::string mac(const ScanObservation& s) {
    char out[18];
    std::snprintf(out, sizeof(out), "%02X:%02X:%02X:%02X:%02X:%02X", s.bssid[0],
                  s.bssid[1], s.bssid[2], s.bssid[3], s.bssid[4], s.bssid[5]);
    return out;
}
uint64_t satAdd(uint64_t a, uint64_t b) {
    return std::numeric_limits<uint64_t>::max() - a < b ?
           std::numeric_limits<uint64_t>::max() : a + b;
}
void put(uint8_t* p, uint64_t value, size_t count) {
    for (size_t i = 0; i < count; ++i) p[i] = static_cast<uint8_t>(value >> (8 * i));
}
uint64_t get(const uint8_t* p, size_t count) {
    uint64_t value = 0;
    for (size_t i = 0; i < count; ++i) value |= uint64_t(p[i]) << (8 * i);
    return value;
}
template <typename T> void putReal(uint8_t* p, T value) {
    if constexpr (sizeof(T) == 4) {
        uint32_t bits;
        std::memcpy(&bits, &value, sizeof(T));
        put(p, bits, sizeof(T));
    } else {
        uint64_t bits;
        std::memcpy(&bits, &value, sizeof(T));
        put(p, bits, sizeof(T));
    }
}
template <typename T> T getReal(const uint8_t* p) {
    T value;
    if constexpr (sizeof(T) == 4) {
        const uint32_t bits = static_cast<uint32_t>(get(p, sizeof(T)));
        std::memcpy(&value, &bits, sizeof(T));
    } else {
        const uint64_t bits = get(p, sizeof(T));
        std::memcpy(&value, &bits, sizeof(T));
    }
    return value;
}
} // namespace

bool ScanObservation::valid() const {
    return bssidKey(*this) != 0 && !(bssid[0] & 1) && ssid[32] == '\0' &&
           channelFrequency(channel) != 0 && rssi >= -127 && rssi <= 0 &&
           static_cast<unsigned>(auth) <= static_cast<unsigned>(Auth::Unknown);
}

bool Position::usable(uint64_t nowMs) const {
    return valid && source != PositionSource::None &&
           static_cast<unsigned>(source) <= static_cast<unsigned>(PositionSource::DeadReckoning) &&
           nowMs >= receivedMs && nowMs - receivedMs <= kPositionMaxAgeMs &&
           std::isfinite(latitude) && std::isfinite(longitude) &&
           latitude >= -90 && latitude <= 90 && longitude >= -180 && longitude <= 180 &&
           std::isfinite(accuracyM) && accuracyM > 0 && accuracyM <= 100 &&
           (!altitudeValid || std::isfinite(altitudeM));
}

bool TrustedClock::sync(int64_t value, uint64_t nowMs, TimeSource source, uint16_t fractionMs) {
    if (value < kMinEpoch || value >= kMaxEpoch || source == TimeSource::None ||
        static_cast<unsigned>(source) > static_cast<unsigned>(TimeSource::Gnss) || fractionMs >= 1000) return false;
    // Synchronization may finish after a newer sample arrived on another
    // task. Use receipt order, not completion order, to retain that sample.
    if (source_ != TimeSource::None && nowMs < syncMs_) return false;
    if (source == TimeSource::Ntp && source_ == TimeSource::Gnss &&
        nowMs >= syncMs_ && nowMs - syncMs_ < 120000) return false;
    epoch_ = value;
    syncMs_ = nowMs;
    fractionMs_ = fractionMs;
    source_ = source;
    return true;
}
int64_t TrustedClock::utc(uint64_t nowMs) const {
    if (!epoch_ || nowMs < syncMs_ || nowMs - syncMs_ > kClockHoldMs) return 0;
    const int64_t value = epoch_ + static_cast<int64_t>((nowMs - syncMs_ + fractionMs_) / 1000);
    return value < kMaxEpoch ? value : 0;
}
TimeSource TrustedClock::source(uint64_t nowMs) const { return utc(nowMs) ? source_ : TimeSource::None; }

bool Record::exportable() const {
    return radio.valid() && position.usable(capturedMs) && utc >= kMinEpoch &&
           utc < kMaxEpoch && timeSource != TimeSource::None && frequencyMhz == channelFrequency(radio.channel);
}

uint64_t Progress::xpForLevel(uint8_t level) {
    const uint64_t n = std::max<unsigned>(1, std::min<unsigned>(100, level)) - 1;
    return 25 * n * (n + 1); // L2 50 XP; L100 247500 XP, no time gates.
}
uint8_t Progress::level() const {
    uint8_t result = 1;
    while (result < 100 && xp >= xpForLevel(result + 1)) ++result;
    return result;
}
uint8_t Progress::levelPercent() const {
    const auto current = level();
    if (current == 100) return 100;
    return static_cast<uint8_t>((xp - xpForLevel(current)) * 100 /
                               (xpForLevel(current + 1) - xpForLevel(current)));
}
const char* Progress::title() const {
    static const char* names[] = {"BOOT PIG", "PACKET PRIVATE", "RF SCOUT", "BSSID CLERK", "SIGNAL SGT",
        "FIELD SCRIBE", "SPECTRUM NCO", "WIRELESS WARRANT", "WARHOG ACTUAL", "BRASS LIABILITY"};
    return names[(level() - 1) / 10];
}

uint16_t channelFrequency(uint16_t channel) {
    if (channel >= 1 && channel <= 13) return static_cast<uint16_t>(2407 + channel * 5);
    if (channel == 14) return 2484;
    // 20 MHz primary channels. Scan scheduling must also obey country policy.
    if ((channel >= 36 && channel <= 64 && channel % 4 == 0) ||
        (channel >= 100 && channel <= 144 && channel % 4 == 0) ||
        (channel >= 149 && channel <= 177 && (channel - 149) % 4 == 0))
        return static_cast<uint16_t>(5000 + channel * 5);
    return 0;
}
const char* authText(Auth auth) {
    // Scan records retain authentication modes, not pairwise/group ciphers.
    // Do not manufacture CCMP/TKIP capabilities in exported observations.
    switch (auth) {
        case Auth::Open: return "[ESS]";
        case Auth::Wep: return "[WEP][ESS]";
        case Auth::Wpa: return "[WPA-PSK][ESS]";
        case Auth::Wpa2: return "[WPA2-PSK][ESS]";
        case Auth::WpaWpa2: return "[WPA-PSK][WPA2-PSK][ESS]";
        case Auth::Enterprise: return "[WPA2-EAP][ESS]";
        case Auth::Wpa3: return "[WPA3-SAE][ESS]";
        case Auth::Wpa2Wpa3: return "[WPA2-PSK][WPA3-SAE][ESS]";
        default: return "[UNKNOWN][ESS]";
    }
}
const char* positionSourceText(PositionSource source) {
    switch (source) {
        case PositionSource::Gnss: return "GNSS";
        case PositionSource::Fused: return "FUSED";
        case PositionSource::DeadReckoning: return "DR";
        default: return "NO FIX";
    }
}
const char* cosmeticName(uint8_t id) {
    static const char* names[] = {"CLASSIC", "ROSE", "ICE", "GOLD", "FEDORA", "HYPE", "STAR CROWN", "ASCENDED"};
    return id < 8 ? names[id] : "LOCKED";
}
const char* achievementName(uint64_t flag) {
    switch (flag) {
        case FirstSniff: return "FIRST SNIFF"; case TenNetworks: return "TEN LITTLE SIGNALS";
        case Centurion: return "CENTURION"; case ThousandSnouts: return "THOUSAND SNOUTS";
        case FiveThousand: return "SILICON PIG"; case HighFive: return "HIGH FIVE GHz";
        case BothBands: return "BOTH SIDES OF BACON"; case Cartographer: return "CARTOGRAPHER";
        case FusedTrail: return "FUSED TRAIL"; case HiddenSnout: return "HIDDEN SNOUT";
        case Wpa3Spotter: return "WPA3 SPOTTER"; case LevelHundred: return "B4C0NM4NC3R";
        case BornAgain: return "BORN AGAIN"; default: return "UNKNOWN";
    }
}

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
    if (position.usable(nowMs)) event.record.position = position;
    if (existing) {
        const auto& identity = identities_[index];
        bool moved = false;
        if (position.usable(nowMs) && (identity.flags & 1)) {
            const double dy = position.latitude - identity.latitudeE6 / 1e6;
            const double dx = (position.longitude - identity.longitudeE6 / 1e6) *
                              std::cos(position.latitude * 0.017453292519943295);
            moved = (dx * dx + dy * dy) * 111320.0 * 111320.0 >= 625.0;
        }
        const bool newlyLocated = event.record.exportable() && !(identity.flags & 1);
        // A stationary receiver may acquire fusion after this BSSID was
        // mapped. Keep that first proof so its achievement can be durable.
        const bool newlyFused = event.record.exportable() &&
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
    if (e.record.utc && (e.record.utc < kMinEpoch || e.record.utc >= kMaxEpoch || e.record.timeSource == TimeSource::None)) return false;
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
        ++progress_.reincarnations;
        progress_.xp = 0;
        progress_.achievements |= BornAgain;
        const uint8_t cosmetic = static_cast<uint8_t>(std::min<uint32_t>(7, 3 + progress_.reincarnations));
        progress_.cosmetics |= 1u << cosmetic;
        progress_.selectedCosmetic = cosmetic;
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
        ++progress_.totalNetworks;
        uint64_t award = 10;
        if (e.record.frequencyMhz >= 5000) { ++progress_.networks5G; award += 5; progress_.achievements |= HighFive; }
        if (!s.ssid[0]) { award += 2; progress_.achievements |= HiddenSnout; }
        if (s.auth == Auth::Wpa3 || s.auth == Auth::Wpa2Wpa3) { award += 3; progress_.achievements |= Wpa3Spotter; }
        progress_.xp = satAdd(progress_.xp, award);
        progress_.lifetimeXp = satAdd(progress_.lifetimeXp, award);
    }
    auto& identity = identities_[index];
    identity.radioHash = radioHash(s);
    if (e.record.exportable()) {
        if (!(identity.flags & 1)) ++progress_.geoNetworks;
        identity.flags |= 1;
        identity.latitudeE6 = static_cast<int32_t>(std::llround(e.record.position.latitude * 1e6));
        identity.longitudeE6 = static_cast<int32_t>(std::llround(e.record.position.longitude * 1e6));
        if (e.record.position.source == PositionSource::Fused) progress_.achievements |= FusedTrail;
    }
    if (progress_.totalNetworks >= 1) progress_.achievements |= FirstSniff;
    if (progress_.totalNetworks >= 10) progress_.achievements |= TenNetworks;
    if (progress_.totalNetworks >= 100) progress_.achievements |= Centurion;
    if (progress_.totalNetworks >= 1000) progress_.achievements |= ThousandSnouts;
    if (progress_.totalNetworks >= 5000) progress_.achievements |= FiveThousand;
    if (progress_.networks5G > 0 && progress_.totalNetworks > progress_.networks5G) progress_.achievements |= BothBands;
    if (progress_.geoNetworks >= 100) progress_.achievements |= Cartographer;
    if (progress_.level() >= 10) progress_.cosmetics |= 1u << 1;
    if (progress_.level() >= 25) progress_.cosmetics |= 1u << 2;
    if (progress_.level() >= 50) progress_.cosmetics |= 1u << 3;
    if (progress_.level() == 100) progress_.achievements |= LevelHundred;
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

std::string wigleHeader() {
    return "WigleWifi-1.6,appRelease=SGT-WARHOG-0.1,model=ESP32-C5-Touch-LCD-2.8,release=0.1,device=SGT-WARHOG,display=240x320,board=ESP32-C5,brand=Waveshare,star=Sol,body=3,subBody=0\r\n"
           "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude,AltitudeMeters,AccuracyMeters,RCOIs,MfgrId,Type\r\n";
}
std::string wigleRow(const Record& record) {
    if (!record.exportable()) return {};
    char values[224], altitude[32] = "";
    if (record.position.altitudeValid) std::snprintf(altitude, sizeof(altitude), "%.1f", double(record.position.altitudeM));
    std::snprintf(values, sizeof(values), ",%u,%u,%d,%.7f,%.7f,%s,%.1f,,,WIFI\r\n",
        record.radio.channel, record.frequencyMhz, record.radio.rssi, record.position.latitude,
        record.position.longitude, altitude, double(record.position.accuracyM));
    return mac(record.radio) + ',' + csvText(record.radio.ssid.data(), 32) + ',' +
           authText(record.radio.auth) + ',' + timestamp(record.utc) + values;
}
std::string diagnosticCsvHeader() {
    return "MAC,SSID,Channel,Frequency,RSSI,UTC,Latitude,Longitude,PositionSource,AccuracyMeters,AccuracyEstimated,TimeSource,CapturedMonotonicMs,Exportable\r\n";
}
std::string diagnosticCsvRow(const Record& record) {
    char values[96], location[160] = ",,,,,";
    std::snprintf(values, sizeof(values), ",%u,%u,%d,", record.radio.channel, record.frequencyMhz, record.radio.rssi);
    std::string row = mac(record.radio) + ',' + csvText(record.radio.ssid.data(), 32) + values;
    if (record.utc) row += timestamp(record.utc);
    if (record.position.usable(record.capturedMs)) std::snprintf(location, sizeof(location), ",%.7f,%.7f,%s,%.1f,",
        record.position.latitude, record.position.longitude, positionSourceText(record.position.source), double(record.position.accuracyM));
    row += location;
    std::snprintf(values, sizeof(values), "%u,%u,%llu,%u\r\n", unsigned(record.position.accuracyEstimated),
        unsigned(record.timeSource), static_cast<unsigned long long>(record.capturedMs), unsigned(record.exportable()));
    return row + values;
}
uint32_t crc32(const uint8_t* data, size_t size) { return crc32(data, size, 0); }
uint32_t crc32(const uint8_t* data, size_t size, uint32_t previous) {
    uint32_t crc = ~previous;
    for (size_t i = 0; i < size; ++i) crc = (crc >> 8) ^ kCrcTable[(crc ^ data[i]) & 0xffu];
    return ~crc;
}
std::array<uint8_t, kJournalFrameSize> encodeEvent(const JournalEvent& e) {
    std::array<uint8_t, kJournalFrameSize> out{};
    auto* b = out.data();
    std::memcpy(b, "WHJ1", 4);
    b[4] = 1; b[5] = static_cast<uint8_t>(e.type); b[6] = e.cosmetic; b[7] = uint8_t(e.rewardEligible);
    put(b + 8, e.sequence, 8); put(b + 16, e.record.capturedMs, 8); put(b + 24, uint64_t(e.record.utc), 8);
    b[32] = uint8_t(e.record.timeSource); b[33] = uint8_t(e.record.radio.auth);
    put(b + 34, e.record.radio.channel, 2); put(b + 36, e.record.frequencyMhz, 2);
    put(b + 38, uint16_t(e.record.radio.rssi), 2);
    std::memcpy(b + 40, e.record.radio.bssid.data(), 6); std::memcpy(b + 46, e.record.radio.ssid.data(), 33);
    const auto& p = e.record.position;
    b[79] = uint8_t(p.valid) | (uint8_t(p.altitudeValid) << 1) | (uint8_t(p.accuracyEstimated) << 2);
    b[80] = uint8_t(p.source); b[81] = p.satellites;
    put(b + 84, p.receivedMs, 8); putReal(b + 92, p.latitude); putReal(b + 100, p.longitude);
    putReal(b + 108, p.altitudeM); putReal(b + 112, p.accuracyM); putReal(b + 116, p.speedMps);
    put(b + 140, crc32(b, 140), 4);
    return out;
}
bool decodeEvent(const uint8_t* b, size_t size, JournalEvent& output) {
    if (!b || size != kJournalFrameSize || std::memcmp(b, "WHJ1", 4) || b[4] != 1 ||
        b[5] < 1 || b[5] > 3 || b[7] > 1 || b[82] || b[83] || (b[79] & ~7u) ||
        get(b + 140, 4) != crc32(b, 140)) return false;
    for (size_t i = 120; i < 140; ++i) if (b[i]) return false;
    JournalEvent e;
    e.type = EventType(b[5]); e.cosmetic = b[6]; e.rewardEligible = b[7] != 0; e.sequence = get(b + 8, 8);
    e.record.capturedMs = get(b + 16, 8); e.record.utc = static_cast<int64_t>(get(b + 24, 8));
    e.record.timeSource = TimeSource(b[32]); e.record.radio.auth = Auth(b[33]);
    e.record.radio.channel = uint16_t(get(b + 34, 2)); e.record.frequencyMhz = uint16_t(get(b + 36, 2));
    e.record.radio.rssi = static_cast<int16_t>(get(b + 38, 2));
    std::memcpy(e.record.radio.bssid.data(), b + 40, 6); std::memcpy(e.record.radio.ssid.data(), b + 46, 33);
    auto& p = e.record.position;
    p.valid = b[79] & 1; p.altitudeValid = b[79] & 2; p.accuracyEstimated = b[79] & 4;
    p.source = PositionSource(b[80]); p.satellites = b[81]; p.receivedMs = get(b + 84, 8);
    p.latitude = getReal<double>(b + 92); p.longitude = getReal<double>(b + 100);
    p.altitudeM = getReal<float>(b + 108); p.accuracyM = getReal<float>(b + 112); p.speedMps = getReal<float>(b + 116);
    output = e;
    return true;
}
} // namespace warhog
