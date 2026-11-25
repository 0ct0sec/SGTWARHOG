#pragma once

#include "warhog/spectrum.hpp"
#include "warhog/ui.hpp"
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

enum class SpectrumAction { None, Reconfigure, Exit };

// One task owns both capture submission and rendering. Allocate the history
// with the object, outside the task stack. Rows are successful burst captures.
class SpectrumUi {
public:
    const SpectrumSettings& settings() const { return settings_; }
    bool frozen() const { return frozen_; }
    void setGainMax(int value);
    void setStatus(const char* error);
    void markGap() { gapPending_ = rows_ != 0; }
    void ingest(const spectrum::Frame& frame);
    void render(Canvas& canvas) const;
    SpectrumAction touch(int x, int y);

private:
    static constexpr int Depth = 32;
    using Row = std::array<int8_t, spectrum::Columns>;
    SpectrumSettings settings_;
    spectrum::Frame latest_{};
    std::array<Row, Depth> history_{};
    std::array<bool, Depth> gapBefore_{};
    Row maximum_{};
    int next_ = 0, rows_ = 0, marker_ = -1;
    int floorDb_ = -90, stepMHz_ = 5, gainMax_ = 0;
    int lastLowMHz_ = 2412, lastHighMHz_ = 5180;
    bool setup_ = false, iso_ = false, frozen_ = false, hold_ = false, gapPending_ = false;
    char error_[48]{};

    const Row& row(int age) const;
    void resetCapture();
    void drawTrace(Canvas& canvas) const;
    void drawHistory(Canvas& canvas) const;
    void drawSetup(Canvas& canvas) const;
    void drawReadouts(Canvas& canvas) const;
    int peakColumn(float offsetHz) const;
    int level(int db, int height) const;
};

} // namespace warhog::ui
