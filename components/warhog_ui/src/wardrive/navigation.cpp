#include "warhog/ui.hpp"
#include "layout.hpp"
#include "pages.hpp"

namespace warhog::ui {
using namespace wardrive;

void Ui::setPage(Page page) {
    page_ = page;
    recordView_ = RecordView::Closed;
    careView_ = CareView::Closed;
    clearCareFeedback();
    question_.close();
    modes_.close();
}

bool Ui::showsSarge() const {
    return (page_ == Page::Survey || page_ == Page::Avatar) &&
           recordView_ == RecordView::Closed && !question_.active() && !modes_.active();
}

void Ui::render(Canvas& c, const Model& m, uint64_t frameMs) {
    sarge_.windowVisible(showsSarge());
    topRail(c,m);
    if (recordView_ != RecordView::Closed) {
        renderRecord(c, m);
        return;
    }
    if (careView_ != CareView::Closed) {
        renderCare(c, m, frameMs);
        return;
    }
    chrome(c,m,page_,modes_);
    // He only lives while one of his windows is on screen. Coming back counts as a visit.
    if (page_ == Page::Survey || page_ == Page::Avatar) {
        const Rect scene = page_ == Page::Survey ? sceneIn(ReconWindow, 0) : sceneIn(HogWindow, Nameplate);
        sarge_.scheme(&c.palette() == &Daylight);
        sarge_.update(m, frameMs, scene.w, scene.h);
    }
    switch (page_) {
        case Page::Survey: survey(c,m,sarge_); break;
        case Page::Avatar: avatar(c,m,sarge_); break;
        case Page::Journal: journal(c,m); break;
        case Page::Settings: comms(c,m); break;
    }
    // The page goes on updating under a sheet: the survey runs until the answer.
    ModeRow rows[ModeCount];
    surveyModes(m, Mode::Wardrive, rows);
    modes_.render(c, Mode::Wardrive, rows);
    question_.render(c, actionAvailable(asked_,m), activityLabel(m));
}
Action Ui::touch(int x, int y, const Model& m) {
    if (x<0 || y<0 || x>=Width || y>=Height) return Action::None;
    if (careView_ != CareView::Closed) return touchCare(x, y, m);
    if (recordView_ != RecordView::Closed) return touchRecord(x, y, m);
    if (question_.active()) {
        // Availability is read again at the answer. The sheet may have stood a while.
        if (question_.touch(x,y,actionAvailable(asked_,m)) == Modal::Answer::Proceed) return asked_;
        return Action::None;
    }
    ModeRow rows[ModeCount];
    surveyModes(m, Mode::Wardrive, rows);
    const auto pick = modes_.touch(x, y, Mode::Wardrive, rows);
    switch (pick) {
        case ModeMenu::Pick::None: break;
        case ModeMenu::Pick::Vision:
            // The list's way back says RECON, from whichever tab it was opened.
            setPage(Page::Survey);
            return Action::OpenVision;
        case ModeMenu::Pick::Spectrum:
        case ModeMenu::Pick::Fpv:
            // A paused or stopped survey has nothing to lose to the instrument.
            asked_ = pick == ModeMenu::Pick::Fpv ? Action::OpenFpv : Action::OpenSpectrum;
            if (!spectrumAsks(m)) return asked_;
            question_.ask(asked_ == Action::OpenFpv ? questions::OpenFpv : questions::OpenSpectrum);
            return Action::None;
        default: return Action::None;
    }
    if (y>=NavY) { setPage(static_cast<Page>(x / TabWidth)); return Action::None; }
    switch (page_) {
        case Page::Survey:
            if (Pause.contains(x,y) && actionAvailable(Action::PauseResume,m)) return Action::PauseResume;
            if (ReconWindow.contains(x,y)) sarge_.poke(x - sceneIn(ReconWindow, 0).x);
            break;
        case Page::Avatar:
            if (CareEntry.contains(x,y)) careView_ = CareView::Home;
            else if (HogWindow.contains(x,y)) sarge_.poke(x - sceneIn(HogWindow, Nameplate).x);
            else if (ActionLeft.contains(x,y)) {
                selectedAward_ = 0;
                recordView_ = RecordView::List;
            }
            else if (ActionCenter.contains(x,y) && actionAvailable(Action::NextCosmetic,m)) return Action::NextCosmetic;
            else if (ActionRight.contains(x,y) && actionAvailable(Action::Reincarnate,m)) recordView_ = RecordView::Rebirth;
            break;
        case Page::Journal:
        case Page::Settings:
            return journalCommsTouch(page_, x, y, m);
    }
    return Action::None;
}
} // namespace warhog::ui
