#pragma once

#include "warhog/signal_plot.hpp"
#include "warhog/raw_vision.hpp"
#include "warhog/beacon_vision.hpp"
#include "warhog/canvas.hpp"
#include "warhog/modal.hpp"
#include "warhog/mode_menu.hpp"
#include <optional>

namespace warhog::ui {

// In the instrument image, Targets starts discovery, Plot resumes the previous measurement
// and Select tunes a network from the last displayed list. Recon restarts into Wardrive.
enum class RawAction { None, Spectrum, Recon, Targets, Plot, Select, Fpv };

class SignalViews {
public:
    using Bssid = signal::Bssid;

    void open();
    void openRaw();
    void setReducedMotion(bool enabled) { reducedMotion_ = enabled; }
    // Whether a pick restarts the unit into the Spectrum image, where no survey runs.
    // While it does, the list asks before it takes a pick. Set it before each render,
    // with the survey task's activity, which a question shows while the way is closed.
    void setHandoff(bool available, const char* activity = nullptr) {
        handoff_ = available;
        activity_ = activity;
    }
    // The mode sheet's rows as the survey image words them for a Vision page, and whether
    // a restart would interrupt a running survey. Set them before rendering the list or plot.
    void setModes(const ModeRow* rows, bool spectrumAsks);
    // A restart requested from the survey list/plot, once the operator has confirmed it.
    std::optional<Mode> takeMode();
    void setFpvInstalled(bool installed) { modeRows_[unsigned(Mode::Fpv)] = fpvModeRow(installed); }
    // A question is up over the list or a plot. It takes every tap until it is answered.
    bool asking() const { return question_.active(); }
    // The mode sheet is up over the page, and takes every tap as a question does.
    bool choosingMode() const { return modes_.active(); }
    bool active() const { return view_ != View::Closed; }
    bool wantsTargets() const { return view_ == View::Targets || view_ == View::TargetsFromPlot; }
    // rawAvailable puts the way into the Spectrum image's Vision beside a plot drawn here.
    // A reserved launch replaces navigation until the survey owner releases it.
    void render(Canvas& canvas, const signal::Snapshot& snapshot, const signal::TargetList& list,
                bool rawAvailable = false, const char* notice = nullptr, std::optional<Mode> opening = std::nullopt);
    // The Spectrum image's Vision. Its mode sheet leads back to the survey image or on to
    // the trace, and TARGETS in its rail opens the instrument's local list.
    // With a watched network it is one page for two readings
    // taken in the same sweep: that network's beacons and the raw power of its channel.
    // One of them is the heat and the marks, the other keeps its lock on the plot as an
    // open box, and the panel reads both. Without a network the page is raw I/Q alone.
    void renderRaw(Canvas& canvas, const signal::RawSnapshot& snapshot, const char* captureError = nullptr,
                   const signal::BeaconSnapshot* network = nullptr);
    void renderRawTargets(Canvas& canvas, const signal::TargetList& list,
                          const ScanObservation* current = nullptr, const char* notice = nullptr);
    RawAction touchRaw(int x, int y, ScanObservation* selected = nullptr);
    uint16_t takeRawChannel();
    // A target tap returns the identity from the last rendered list. One that would leave
    // Wardrive returns it only once the question it raises has been answered with a yes.
    bool touch(int x, int y, Bssid& selected);
    void selectionResult(signal::TargetPick result);
    void selectionResult(bool accepted) {
        selectionResult(accepted ? signal::TargetPick::Selected : signal::TargetPick::Expired);
    }

private:
    enum class View { Closed, Targets, TargetsFromPlot, Thru, Rad };
    static constexpr unsigned PageSize = 4;
    View view_ = View::Closed, lastPlot_ = View::Rad, candidate_ = View::Closed;
    unsigned page_ = 0, pages_ = 0, rows_ = 0;
    const char* selectionError_ = nullptr;
    bool automatic_ = true, reducedMotion_ = false;
    bool launchPending_ = false;
    // Which of the two readings is plotted, and whether the last page drawn offered the choice.
    bool plotNetwork_ = true, bothShown_ = false;
    uint16_t shownChannel_ = 0, requestedChannel_ = 0;
    // A pick or plot can name a network. Mode changes on the sheet carry no network.
    Modal question_;
    enum class Asked : uint8_t { Row, Plot, Spectrum, Fpv };
    Asked askedOf_ = Asked::Row;
    ScanObservation asked_{}, plotted_{};
    bool handoff_ = false;
    // The survey supplies all its rows. The instrument shares the FPV availability and
    // names its last tuned frequency in the trace row.
    ModeMenu modes_;
    ModeRow modeRows_[ModeCount] = {{"BACK TO RECON"}, {"PLOTS ONE SIGNAL AS YOU MOVE"}, {"", false}, fpvModeRow(false)};
    bool spectrumAsks_ = false;
    std::optional<Mode> chosenMode_;
    char traceLine_[32] = "";
    const char* activity_ = nullptr;
    uint32_t candidateEpoch_ = 0;
    uint64_t candidateSinceMs_ = 0, candidateLastMs_ = 0;
    std::array<ScanObservation, PageSize> shown_{};
    // The order the list is shown in, strongest first, and where each of its networks
    // stands in the list last drawn. The whole of it is put in order when the list opens
    // and each time a page is turned. Between those a network heard for the first time
    // takes its place by level, one that has left the list gives its row up, and nothing
    // else moves: a level that changes leaves its row where a finger expects it.
    std::array<Bssid, signal::MaxTargets> order_{};
    std::array<uint8_t, signal::MaxTargets> slot_{};
    unsigned ordered_ = 0;
    bool sortDue_ = true;

    void arrange(const signal::TargetList& list);
    void drawTargets(Canvas& canvas, const ScanObservation* current, const signal::TargetList& list,
                     const char* notice, bool instrument);
    const ScanObservation* targetAt(int x, int y) const;
    bool touchTargetRail(int x);
    void drawRawModes(Canvas& canvas);
    void rawModeRows(ModeRow* rows) const;
    void updatePosture(const signal::DirectionPlot& plot);
    void choosePlot(View chosen);
    void ask(const ScanObservation& network, bool fromPlot);
    bool canHandOff() const;
};

} // namespace warhog::ui
