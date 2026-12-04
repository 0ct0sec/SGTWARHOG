#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace warhog {

constexpr uint64_t kPositionMaxAgeMs = 2500;
constexpr size_t kDefaultIdentityCapacity = 32768;
enum class PositionSource : uint8_t { None, Gnss, Fused, DeadReckoning };
enum class TimeSource : uint8_t { None, Ntp, Gnss };
enum class ExportOutcome : uint8_t { EmptyJournal, NoEligibleRows, UpToDate, Written, Failed };
enum class Auth : uint8_t { Open, Wep, Wpa, Wpa2, WpaWpa2, Enterprise, Wpa3, Wpa2Wpa3, Unknown };

struct Position {
    double latitude = 0, longitude = 0;
    float altitudeM = 0, accuracyM = 0, speedMps = 0;
    uint64_t receivedMs = 0;
    uint8_t satellites = 0;
    PositionSource source = PositionSource::None;
    bool valid = false, altitudeValid = false, accuracyEstimated = false;
    bool usable(uint64_t nowMs) const;
};

class TrustedClock {
public:
    // UTC seconds; GNSS is preferred while its last update is recent.
    bool sync(int64_t utc, uint64_t nowMs, TimeSource source, uint16_t fractionMs = 0);
    int64_t utc(uint64_t nowMs) const;
    TimeSource source(uint64_t nowMs) const;
private:
    int64_t epoch_ = 0;
    uint64_t syncMs_ = 0;
    uint16_t fractionMs_ = 0;
    TimeSource source_ = TimeSource::None;
};

class GnssParser {
public:
    // Bounded mixed NMEA / UBX UART stream parser. Returns true for a valid
    // position/time-bearing message, including an explicit loss of fix.
    bool feed(uint8_t byte, uint64_t nowMs);
    // A transport discontinuity invalidates partial frames and cached evidence.
    // Diagnostic counters are retained; the application's trusted clock is separate.
    void resetStream();
    const Position& position() const { return position_; }
    int64_t utc() const { return utc_; }
    uint16_t utcFractionMs() const { return utcFractionMs_; }
    uint64_t utcReceivedMs() const { return utcReceivedMs_; }
    uint32_t validMessages() const { return validMessages_; }
    uint32_t rejectedMessages() const { return rejectedMessages_; }
private:
    bool parseNmea(uint64_t nowMs);
    bool parseUbx(uint64_t nowMs);
    void resetFrame();
    bool updateUtc(int64_t value, uint16_t fractionMs, uint64_t nowMs);
    Position position_{};
    int64_t utc_ = 0;
    uint16_t utcFractionMs_ = 0;
    uint64_t utcReceivedMs_ = 0, lastByteMs_ = 0, frameStartMs_ = 0;
    uint64_t lastUbxPositionMs_ = 0, lastUbxTimeMs_ = 0, ubxEpochReceivedMs_ = 0;
    uint64_t lastUbxMessageMs_ = 0, lastUtcMessageMs_ = 0, lastGgaMessageMs_ = 0;
    uint32_t ubxTow_ = 0, ubxTimeTow_ = 0;
    bool haveUbxPosition_ = false, haveUbxTime_ = false, haveUbxEpoch_ = false, ubxResync_ = false;
    std::array<char, 128> nmea_{};
    size_t nmeaLength_ = 0;
    std::array<uint8_t, 104> ubx_{};
    size_t ubxLength_ = 0, ubxExpected_ = 0, ubxSkipRemaining_ = 0;
    uint32_t validMessages_ = 0, rejectedMessages_ = 0;
    std::array<char, 128> ggaTime_{};
    std::array<char, 2> ggaTalker_{};
    Position gga_{};
};

struct ScanObservation {
    std::array<uint8_t, 6> bssid{};
    std::array<char, 33> ssid{};
    uint16_t channel = 0;
    int16_t rssi = -127;
    Auth auth = Auth::Unknown;
    bool valid() const;
};

struct Record {
    ScanObservation radio{};
    Position position{};
    uint64_t capturedMs = 0;
    int64_t utc = 0;
    TimeSource timeSource = TimeSource::None;
    uint16_t frequencyMhz = 0;
    bool exportable() const;
};

enum Achievement : uint64_t {
    FirstSniff = 1ull << 0, TenNetworks = 1ull << 1, Centurion = 1ull << 2,
    ThousandSnouts = 1ull << 3, FiveThousand = 1ull << 4,
    HighFive = 1ull << 5, BothBands = 1ull << 6, Cartographer = 1ull << 7,
    FusedTrail = 1ull << 8, HiddenSnout = 1ull << 9, Wpa3Spotter = 1ull << 10,
    LevelHundred = 1ull << 11, BornAgain = 1ull << 12
};

struct Progress {
    uint64_t xp = 0, lifetimeXp = 0, achievements = 0;
    uint32_t totalNetworks = 0, networks5G = 0, geoNetworks = 0;
    uint32_t reincarnations = 0, cosmetics = 1;
    uint8_t selectedCosmetic = 0;
    uint8_t level() const;
    uint8_t levelPercent() const;
    const char* title() const;
    static uint64_t xpForLevel(uint8_t level);
};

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
        uint8_t flags = 0;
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

uint16_t channelFrequency(uint16_t channel);
const char* authText(Auth auth);
const char* positionSourceText(PositionSource source);
const char* achievementName(uint64_t singleBit);
const char* cosmeticName(uint8_t cosmetic);
std::string wigleHeader();
// Empty string means ineligible; no later fix/time is backfilled into a record.
std::string wigleRow(const Record&);
std::string diagnosticCsvHeader();
std::string diagnosticCsvRow(const Record&);

// Fixed, versioned, little-endian journal frame with CRC32. No native padding.
constexpr size_t kJournalFrameSize = 144;
std::array<uint8_t, kJournalFrameSize> encodeEvent(const JournalEvent&);
bool decodeEvent(const uint8_t* data, size_t size, JournalEvent& output);
uint32_t crc32(const uint8_t* data, size_t size);
// Continues a checksum: `previous` is the CRC of the bytes that came before.
uint32_t crc32(const uint8_t* data, size_t size, uint32_t previous);

} // namespace warhog
