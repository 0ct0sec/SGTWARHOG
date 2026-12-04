#pragma once

#include "warhog/spectrum.hpp"
#include "freertos/FreeRTOS.h"

namespace warhog::ui { class SpectrumUi; }

namespace warhog::analyser {

enum class BurstResult { Captured, Missed, GainLockFailed };

// The FFT scratch space and current frame live in the instrument's PSRAM allocation.
class SpectrumAcquisition {
public:
    BurstResult capture(unsigned count, unsigned rateMHz, uint64_t* finishedMs = nullptr);
    const spectrum::Frame& frame() const { return frame_; }

    void resetSweep() { sweep_ = {}; }
    bool stepSweep(ui::SpectrumUi& screen);
    TickType_t waitTicks() const;

private:
    void tuneSweep(const ui::SpectrumUi& screen);

    spectrum::Processor processor_;
    spectrum::Frame frame_{};
    spectrum::Sweep::Dwell dwell_{};
    uint32_t samples_[1024]{};
    struct {
        bool tuned = false;
        int64_t captureAtUs = 0, passStartedUs = 0;
    } sweep_;
};

} // namespace warhog::analyser
