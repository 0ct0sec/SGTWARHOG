#pragma once

#include "warhog/signal_plot.hpp"
#include "warhog/raw_vision.hpp"
#include "warhog/ui.hpp"

namespace warhog::ui {

enum class RawAction { None, Spectrum, Recon };

class SignalViews {
public:
    using Bssid = signal::Bssid;

    void open();
    void openRaw();
    void setReducedMotion(bool enabled) { reducedMotion_ = enabled; }
    bool active() const { return view_ != View::Closed; }
    bool wantsTargets() const { return view_ == View::Targets; }
    void render(Canvas& canvas, const signal::Snapshot& snapshot, const signal::TargetList& list,
                bool rawAvailable = false, const char* notice = nullptr);
    void renderRaw(Canvas& canvas, const signal::RawSnapshot& snapshot, const char* captureError = nullptr);
    RawAction touchRaw(int x, int y);
    uint16_t takeRawChannel();
    // A target tap returns the identity from the last rendered list.
    bool touch(int x, int y, Bssid& selected);
    void selectionResult(bool accepted);

private:
    enum class View { Closed, Targets, Thru, Rad };
    static constexpr unsigned PageSize = 4;
    View view_ = View::Closed, lastPlot_ = View::Rad, candidate_ = View::Closed;
    unsigned page_ = 0, pages_ = 0, rows_ = 0;
    bool expired_ = false, automatic_ = true, reducedMotion_ = false;
    uint16_t shownChannel_ = 0, requestedChannel_ = 0;
    uint32_t candidateEpoch_ = 0;
    uint64_t candidateSinceMs_ = 0, candidateLastMs_ = 0;
    std::array<Bssid, PageSize> shown_{};

    void drawTargets(Canvas& canvas, const signal::Snapshot& snapshot, const signal::TargetList& list);
    void updatePosture(const signal::DirectionPlot& plot);
    void choosePlot(View chosen);
};

} // namespace warhog::ui
