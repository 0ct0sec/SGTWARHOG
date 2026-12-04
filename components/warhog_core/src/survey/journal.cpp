#include "warhog/journal.hpp"

#include <algorithm>
#include <cstring>
#include <type_traits>

namespace warhog {

namespace {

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

// Byte offsets in a WHJ1 frame. The same layout drives encoding and decoding.
namespace offset {
enum : size_t {
    Version = 4, Type = 5, Cosmetic = 6, RewardEligible = 7,
    Sequence = 8, CapturedMs = 16, Utc = 24, TimeSource = 32, Auth = 33,
    Channel = 34, FrequencyMhz = 36, Rssi = 38, Bssid = 40, Ssid = 46,
    PositionFlags = 79, PositionSource = 80, Satellites = 81, Reserved = 82,
    ReceivedMs = 84, Latitude = 92, Longitude = 100, AltitudeM = 108,
    AccuracyM = 112, SpeedMps = 116, ReservedTail = 120, Checksum = 140
};
} // namespace offset

static_assert(offset::Checksum + sizeof(uint32_t) == kJournalFrameSize);
static_assert(sizeof(double) == 8 && sizeof(float) == 4);
static_assert(offset::Bssid + ScanObservation{}.bssid.size() == offset::Ssid);
static_assert(offset::Ssid + ScanObservation{}.ssid.size() == offset::PositionFlags);

void put(uint8_t* bytes, uint64_t value, size_t count) {
    for (size_t i = 0; i < count; ++i) bytes[i] = static_cast<uint8_t>(value >> (8 * i));
}

uint64_t get(const uint8_t* bytes, size_t count) {
    uint64_t value = 0;
    for (size_t i = 0; i < count; ++i) value |= uint64_t(bytes[i]) << (8 * i);
    return value;
}

template <typename T>
using RealBits = std::conditional_t<sizeof(T) == 4, uint32_t, uint64_t>;

template <typename T> void putReal(uint8_t* bytes, T value) {
    RealBits<T> bits;
    std::memcpy(&bits, &value, sizeof(value));
    put(bytes, bits, sizeof(value));
}

template <typename T> T getReal(const uint8_t* bytes) {
    const auto bits = static_cast<RealBits<T>>(get(bytes, sizeof(T)));
    T value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

} // namespace

uint32_t crc32(const uint8_t* data, size_t size) {
    return crc32(data, size, 0);
}

uint32_t crc32(const uint8_t* data, size_t size, uint32_t previous) {
    uint32_t crc = ~previous;
    for (size_t i = 0; i < size; ++i) crc = (crc >> 8) ^ kCrcTable[(crc ^ data[i]) & 0xffu];
    return ~crc;
}

std::array<uint8_t, kJournalFrameSize> encodeEvent(const JournalEvent& event) {
    std::array<uint8_t, kJournalFrameSize> frame{};
    auto* bytes = frame.data();
    const auto& record = event.record;
    const auto& radio = record.radio;
    const auto& position = record.position;

    std::memcpy(bytes, "WHJ1", 4);
    bytes[offset::Version] = 1;
    bytes[offset::Type] = static_cast<uint8_t>(event.type);
    bytes[offset::Cosmetic] = event.cosmetic;
    bytes[offset::RewardEligible] = event.rewardEligible;
    put(bytes + offset::Sequence, event.sequence, 8);
    put(bytes + offset::CapturedMs, record.capturedMs, 8);
    put(bytes + offset::Utc, static_cast<uint64_t>(record.utc), 8);
    bytes[offset::TimeSource] = static_cast<uint8_t>(record.timeSource);

    bytes[offset::Auth] = static_cast<uint8_t>(radio.auth);
    put(bytes + offset::Channel, radio.channel, 2);
    put(bytes + offset::FrequencyMhz, record.frequencyMhz, 2);
    put(bytes + offset::Rssi, static_cast<uint16_t>(radio.rssi), 2);
    std::memcpy(bytes + offset::Bssid, radio.bssid.data(), radio.bssid.size());
    std::memcpy(bytes + offset::Ssid, radio.ssid.data(), radio.ssid.size());

    bytes[offset::PositionFlags] = uint8_t(position.valid) | (uint8_t(position.altitudeValid) << 1) |
                                   (uint8_t(position.accuracyEstimated) << 2);
    bytes[offset::PositionSource] = static_cast<uint8_t>(position.source);
    bytes[offset::Satellites] = position.satellites;
    put(bytes + offset::ReceivedMs, position.receivedMs, 8);
    putReal(bytes + offset::Latitude, position.latitude);
    putReal(bytes + offset::Longitude, position.longitude);
    putReal(bytes + offset::AltitudeM, position.altitudeM);
    putReal(bytes + offset::AccuracyM, position.accuracyM);
    putReal(bytes + offset::SpeedMps, position.speedMps);
    put(bytes + offset::Checksum, crc32(bytes, offset::Checksum), 4);
    return frame;
}

bool decodeEvent(const uint8_t* bytes, size_t size, JournalEvent& output) {
    if (!bytes || size != kJournalFrameSize || std::memcmp(bytes, "WHJ1", 4) ||
        bytes[offset::Version] != 1) return false;

    const auto type = bytes[offset::Type];
    const auto flags = bytes[offset::PositionFlags];
    if (type < static_cast<uint8_t>(EventType::Observation) || type > static_cast<uint8_t>(EventType::Cosmetic) ||
        bytes[offset::RewardEligible] > 1 || (flags & ~7u)) return false;
    const auto nonzero = [](uint8_t byte) { return byte != 0; };
    if (std::any_of(bytes + offset::Reserved, bytes + offset::ReceivedMs, nonzero) ||
        std::any_of(bytes + offset::ReservedTail, bytes + offset::Checksum, nonzero) ||
        get(bytes + offset::Checksum, 4) != crc32(bytes, offset::Checksum)) return false;

    JournalEvent event;
    auto& record = event.record;
    auto& radio = record.radio;
    auto& position = record.position;

    event.type = static_cast<EventType>(type);
    event.cosmetic = bytes[offset::Cosmetic];
    event.rewardEligible = bytes[offset::RewardEligible] != 0;
    event.sequence = get(bytes + offset::Sequence, 8);
    record.capturedMs = get(bytes + offset::CapturedMs, 8);
    record.utc = static_cast<int64_t>(get(bytes + offset::Utc, 8));
    record.timeSource = static_cast<TimeSource>(bytes[offset::TimeSource]);

    radio.auth = static_cast<Auth>(bytes[offset::Auth]);
    radio.channel = static_cast<uint16_t>(get(bytes + offset::Channel, 2));
    record.frequencyMhz = static_cast<uint16_t>(get(bytes + offset::FrequencyMhz, 2));
    radio.rssi = static_cast<int16_t>(get(bytes + offset::Rssi, 2));
    std::memcpy(radio.bssid.data(), bytes + offset::Bssid, radio.bssid.size());
    std::memcpy(radio.ssid.data(), bytes + offset::Ssid, radio.ssid.size());

    position.valid = flags & 1;
    position.altitudeValid = flags & 2;
    position.accuracyEstimated = flags & 4;
    position.source = static_cast<PositionSource>(bytes[offset::PositionSource]);
    position.satellites = bytes[offset::Satellites];
    position.receivedMs = get(bytes + offset::ReceivedMs, 8);
    position.latitude = getReal<double>(bytes + offset::Latitude);
    position.longitude = getReal<double>(bytes + offset::Longitude);
    position.altitudeM = getReal<float>(bytes + offset::AltitudeM);
    position.accuracyM = getReal<float>(bytes + offset::AccuracyM);
    position.speedMps = getReal<float>(bytes + offset::SpeedMps);

    output = event;
    return true;
}

} // namespace warhog
