#pragma once
#include "warhog/canvas.hpp"
#include "warhog/modal.hpp"
#include "warhog/sarge.hpp"
#include "warhog/ui_model.hpp"
#include <optional>

namespace warhog::ui {
class Ui {
public:
    Page page() const { return page_; }
    void setPage(Page page);
    void render(Canvas& canvas, const Model& model, uint64_t nowMs);
    // Call once on touch release; touch controller handles contact/drag rejection.
    Action touch(int x, int y, const Model& model);
    // A question is up over the page. It takes every tap until it is answered, so the
    // caller leaves its own tap targets on the page alone meanwhile.
    bool asking() const { return question_.active(); }
    // The mode sheet is up over the page, and takes every tap as a question does.
    bool choosingMode() const { return modes_.active(); }
    // The operator can see the companion on this page, with no sheet covering him.
    bool showsSarge() const;
    // Both kinds of hunt pause the care clock until the round ends.
    bool careClockRuns() const { return showsSarge() && careView_ != CareView::Hunt; }
    // Show the reaction once any meter change has been saved.
    void careFinished(CareAction action, const CareState& before, const CareState& after);
    void careActionFailed() { careActionFailed_ = true; }
    // The companion shown on the survey and companion pages.
    Sarge& sarge() { return sarge_; }
    const Sarge& sarge() const { return sarge_; }
private:
    Page page_ = Page::Survey;
    enum class RecordView : uint8_t { Closed, List, Award, Rebirth };
    RecordView recordView_ = RecordView::Closed;
    enum class CareView : uint8_t { Closed, Home, Hunt, Tricks, Tin };
    CareView careView_ = CareView::Closed;
    struct {
        HuntMode mode = HuntMode::Unavailable;
        uint8_t hidden = 0, tried = 0, last = 0;
        bool found = false;
    } hunt_;
    void clearCareFeedback();
    void renderCare(Canvas& canvas, const Model& model, uint64_t frameMs);
    Action touchCare(int x, int y, const Model& model);
    void renderRecord(Canvas& canvas, const Model& model) const;
    Action touchRecord(int x, int y, const Model& model);
    void renderHunt(Canvas& canvas, const Model& model) const;
    char careFeedback_[52] = "";
    bool careActionFailed_ = false;
    std::optional<uint32_t> careFeedbackSince_;
    uint8_t selectedAward_ = 0;
    // The action a yes to the open question issues.
    Modal question_;
    Action asked_ = Action::None;
    ModeMenu modes_;
    Sarge sarge_;
};
} // namespace warhog::ui
