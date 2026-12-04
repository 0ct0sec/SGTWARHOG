#pragma once
#include "warhog/battery_profile.hpp"
#include <atomic>
#include <cstdint>
#include <string>

namespace warhog {
enum class BatteryMode { Wardrive, Spectrum };

// Single owner on the SD worker. A reboot leaves the final CSV open-ended;
// the operator confirms whether the battery actually reached cutoff.
class BatteryLog {
public:
    BatteryLog(const char* directory, BatteryMode mode);
    // A mode exit may cancel boot-time history recovery. Active samples and
    // the interruption marker still follow the normal durable write path.
    bool sample(uint64_t nowMs, uint16_t freshMv, bool usbHost,
                const std::atomic_bool* stopRecovery = nullptr);
    bool interrupt();
    bool confirm(uint32_t expectedId);
    bool ready() const { return ready_; }
    bool recording() const { return activeId_ && !interrupted_; }
    uint32_t recordingId() const { return recording() ? activeId_ : 0; }
    uint32_t candidateId() const { return initialized_ && candidate_.id > accepted_.id ? candidate_.id : 0; }
    uint32_t candidateSeconds() const { return candidateId() ? candidate_.profile.durationSeconds : 0; }
    const BatteryProfile& profile() const { return accepted_.profile; }

private:
    struct Snapshot {
        BatteryProfile profile{};
        uint32_t id = 0;
        unsigned slot = 0;
    };
    std::string directory_;
    BatteryMode mode_;
    Snapshot candidate_, accepted_;
    uint32_t newestId_ = 0, activeId_ = 0;
    uint64_t startMs_ = 0, lastMs_ = 0;
    bool initialized_ = false, ready_ = false, interrupted_ = false;

    std::string csvPath(uint32_t id) const;
    std::string slotPath(bool accepted, unsigned slot) const;
    bool loadSlots(bool accepted, Snapshot& best);
    bool saveSlot(bool accepted, Snapshot& previous, uint32_t id, const BatteryProfile& profile);
    bool initialize(const std::atomic_bool* stopRecovery);
    bool recover(uint32_t id, const std::string& path, const std::atomic_bool* stopRecovery);
    bool start(uint64_t nowMs, uint16_t mv);
};
} // namespace warhog
