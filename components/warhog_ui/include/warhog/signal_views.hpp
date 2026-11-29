#pragma once

#include "warhog/signal_plot.hpp"
#include "warhog/ui.hpp"

namespace warhog::ui {

class SignalViews {
public:
    using Bssid = signal::Bssid;

    void open();
    bool active() const { return view_ != View::Closed; }
    bool wantsTargets() const { return view_ == View::Targets; }
    void render(Canvas& canvas, const signal::Snapshot& snapshot, const signal::TargetList& list);
    // A target tap returns the identity from the last rendered list.
    bool touch(int x, int y, Bssid& selected);
    void selectionResult(bool accepted);

private:
    enum class View { Closed, Targets, Thru, Rad };
    static constexpr unsigned PageSize = 4;
    View view_ = View::Closed, lastPlot_ = View::Rad, candidate_ = View::Closed;
    unsigned page_ = 0, pages_ = 0, rows_ = 0;
    bool expired_ = false, automatic_ = true;
    uint32_t candidateEpoch_ = 0;
    uint64_t candidateSinceMs_ = 0, candidateLastMs_ = 0;
    std::array<Bssid, PageSize> shown_{};

    void drawTargets(Canvas& canvas, const signal::Snapshot& snapshot, const signal::TargetList& list);
    void updatePosture(const signal::Snapshot& snapshot);
};

} // namespace warhog::ui
