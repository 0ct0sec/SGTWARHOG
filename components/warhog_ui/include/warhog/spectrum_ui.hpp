#pragma once

#include "warhog/spectrum.hpp"
#include "warhog/canvas.hpp"
#include "warhog/mode_menu.hpp"
#include "warhog_battery.h"
#include <array>

namespace warhog::ui {

struct SpectrumSettings {
    int centerMHz = 2412;
    int rateMHz = 20;
    int filterMHz = 0; // 0 selects the receiver's automatic IF filter.
    int fftSize = 512;
    int gainIndex = 0;
    bool autoGain = true;
};

enum class SpectrumAction { None, Reconfigure, Exit, OpenRaw, OpenFpv };
enum class SpectrumReceiver { Ready, Retrying, TuneFailed, Unavailable };

// One task owns both capture submission and rendering. Allocate the history
// with the object, outside the task stack. Rows are successful burst captures.
class SpectrumUi {
public:
    const SpectrumSettings& settings() const { return settings_; }
    static bool supportsCenter(int centerMHz);
    bool setInitialCenter(int centerMHz);
    bool sweeping() const { return sweeping_; }
    const spectrum::Sweep& sweep() const { return sweep_; }
    void finishSweepDwell(const spectrum::Sweep::Dwell* dwell, uint64_t passElapsedMs);
    bool frozen() const { return capture_ == Capture::Frozen || capture_ == Capture::Triggered; }
    bool triggerArmed() const { return capture_ == Capture::Armed; }
    int triggerDbfs() const { return triggerDbfs_; }
    void setGainMax(int value);
    void setFpvInstalled(bool installed) { fpvInstalled_ = installed; }
    void setReducedMotion(bool enabled) { reducedMotion_ = enabled; }
    void setBattery(const warhog_battery_status_t& battery, bool usbHost) {
        battery_ = battery;
        usbHost_ = usbHost;
    }
    void setStatus(const char* error, SpectrumReceiver receiver = SpectrumReceiver::Ready);
    void setTuneFailed();
    void setNotice(const char* message);
    void markGap() { gapPending_ = rows_ != 0; }
    void ingest(const spectrum::Frame& frame);
    void render(Canvas& canvas) const;
    // Exit and OpenRaw come from the mode sheet: WARDRIVE and VISION on it.
    SpectrumAction touch(int x, int y);
    // The mode sheet is up over the instrument, and takes every tap.
    bool choosingMode() const { return modes_.active(); }

private:
    static constexpr int Depth = 32;
    SpectrumSettings settings_;
    warhog_battery_status_t battery_ = WARHOG_BATTERY_UNKNOWN;
    bool usbHost_ = false;
    spectrum::Sweep sweep_;
    uint64_t shownSweepMs_ = 0;
    std::array<spectrum::Frame, Depth> history_{};
    std::array<bool, Depth> gapBefore_{};
    std::array<int8_t, spectrum::Columns> maximum_{};
    int next_ = 0, rows_ = 0, marker_ = -1, historyAge_ = 0;
    int floorDb_ = -90, stepMHz_ = 5, gainMax_ = 0;
    int lastLowMHz_ = 2412, lastHighMHz_ = 5180;
    enum class Capture { Live, Frozen, Armed, Triggered };
    Capture capture_ = Capture::Live;
    int triggerDbfs_ = 0; // Off until the operator selects a negative threshold.
    bool setup_ = false, iso_ = false, hold_ = false, gapPending_ = false, sweeping_ = false;
    bool reducedMotion_ = false;
    bool fpvInstalled_ = false;
    SpectrumReceiver receiver_ = SpectrumReceiver::Ready;
    bool retryMessage_ = false;
    char error_[48]{};
    // The way between modes, from the header's corner on every view.
    ModeMenu modes_{ModeMenu::Place::Header};
    struct ModeLines {
        char vision[40];
        ModeRow rows[ModeCount];
    };

    void modeRows(ModeLines& lines) const;
    int visionMHz() const;
    void drawPage(Canvas& canvas) const;
    void drawAcquisitionStatus(Canvas& canvas) const;
    const spectrum::Frame& row(int age) const;
    void resetCapture();
    SpectrumAction startSweep(bool highBand);
    SpectrumAction openTrace(int peakColumn);
    void drawSweep(Canvas& canvas) const;
    void drawTrace(Canvas& canvas) const;
    void drawHistory(Canvas& canvas) const;
    void drawSetup(Canvas& canvas) const;
    void drawReadouts(Canvas& canvas) const;
    const char* readoutButtonLabel() const;
    int peakColumn(float offsetHz) const;
    int level(int db, int height) const;
};

} // namespace warhog::ui
