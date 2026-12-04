#include "spectrum/acquisition.hpp"
#include "warhog/spectrum_ui.hpp"
#include "c5_receiver.h"
#include "esp_log.h"
#include "esp_timer.h"

namespace warhog::analyser {

constexpr int64_t SettleUs = 20000;

BurstResult SpectrumAcquisition::capture(unsigned count, unsigned rateMHz, uint64_t* finishedMs) {
    if (count > sizeof(samples_) / sizeof(samples_[0]) || !c5_receiver_capture(samples_, count))
        return BurstResult::Missed;
    if (finishedMs) *finishedMs = esp_timer_get_time() / 1000;
    return processor_.process(samples_, count, rateMHz * 1000000U, frame_) ? BurstResult::Captured : BurstResult::Missed;
}

void SpectrumAcquisition::tuneSweep(const ui::SpectrumUi& screen) {
    using spectrum::Sweep;
    const auto& sweep = screen.sweep();
    if (sweep.dwellIndex() == 0) sweep_.passStartedUs = esp_timer_get_time();
    const auto& settings = screen.settings();
    sweep_.tuned = c5_receiver_tune(sweep.centerMHz(), Sweep::RateMHz,
                                    settings.autoGain ? -1 : settings.gainIndex, Sweep::FilterMHz);
    sweep_.captureAtUs = esp_timer_get_time() + SettleUs;
}

// Returns true whenever the panorama available for tap-to-tune changes.
bool SpectrumAcquisition::stepSweep(ui::SpectrumUi& screen) {
    using spectrum::Sweep;
    if (!sweep_.captureAtUs) tuneSweep(screen);
    if (esp_timer_get_time() < sweep_.captureAtUs) return false;
    const auto& sweep = screen.sweep();
    const int center = sweep.centerMHz();
    const bool captured = sweep_.tuned && c5_receiver_capture(samples_, Sweep::FftSize) &&
                          processor_.processSweep(samples_, Sweep::FftSize, dwell_);
    if (!captured)
        screen.setStatus(sweep_.tuned ? "SWEEP CAPTURE MISSED" : "SWEEP TUNE FAILED", ui::SpectrumReceiver::Ready);
    const auto finishedUs = esp_timer_get_time();
    const auto elapsedMs = (finishedUs - sweep_.passStartedUs) / 1000;
    ESP_LOGD("spectrum", "Sweep dwell center=%d MHz at_ms=%lld captured=%d",
             center, static_cast<long long>(finishedUs / 1000), int(captured));
    screen.finishSweepDwell(captured ? &dwell_ : nullptr, elapsedMs);
    if (sweep.dwellIndex() == 0) {
        const unsigned misses = unsigned(sweep.missedDwells());
        const unsigned bursts = unsigned(sweep.dwellCount()) - misses;
        ESP_LOGI("spectrum", "Sweep band=%s GHz pass=%u bursts=%u missed=%u span_ms=%lld sampled_us=%.1f",
                 center < 3000 ? "2.4" : "5", sweep.passes(), bursts, misses,
                 static_cast<long long>(elapsedMs), double(bursts) * Sweep::FftSize / Sweep::RateMHz);
    }
    const bool panoramaChanged = !sweep.passes() || sweep.dwellIndex() == 0;
    tuneSweep(screen); // The next dwell settles during paint, input polling and the task delay.
    return panoramaChanged;
}

TickType_t SpectrumAcquisition::waitTicks() const {
    const auto leftUs = sweep_.captureAtUs - esp_timer_get_time();
    // Always yield, even if painting took the whole settling interval.
    return leftUs > 0 ? 1 + pdMS_TO_TICKS(leftUs / 1000) : 1;
}

} // namespace warhog::analyser
