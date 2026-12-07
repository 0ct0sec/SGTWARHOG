#pragma once

#include <cstdint>

namespace warhog {

constexpr uint64_t kPositionMaxAgeMs = 2500;
enum class PositionSource : uint8_t { None, Gnss, Fused, DeadReckoning };
enum class TimeSource : uint8_t { None, Ntp, Gnss };
enum class FusionMode : uint8_t { Unknown, Initializing, Active, Suspended, Disabled };
enum class SensorCalibration : uint8_t { Unknown, Uncalibrated, Calibrating, Calibrated };

struct FusionStatus {
    FusionMode mode = FusionMode::Unknown;
    // Lowest calibration level among sensors used in this solution.
    SensorCalibration calibration = SensorCalibration::Unknown;
};

// UTC seconds in the range understood by the clock, journal and export format.
constexpr bool validUtcEpoch(int64_t epoch) {
    return epoch >= 1704067200 && epoch < 4102444800LL; // 2024-01-01 through 2099-12-31.
}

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

const char* positionSourceText(PositionSource source);

} // namespace warhog
