#include "warhog/ui.hpp"
#include "layout.hpp"
#include "graphics/theme.hpp"
#include <cstdio>
#include <cstring>
#include <iterator>

namespace warhog::ui {
using namespace wardrive;
using namespace theme;

namespace {
constexpr Rect CareBack{8, 204, 96, 32};
constexpr Rect TricksEntry{112, 204, 102, 32}, TinEntry{220, 204, 92, 32};
constexpr Rect GiveSnack{8, ActionY, 304, 32};
constexpr Rect TrickKeys[] = {ActionLeft, ActionCenter, ActionRight};
static_assert(std::size(TrickKeys) == std::size(BondMilestones));
constexpr Rect Patches[] = {{8, 164, 96, 36}, {112, 164, 96, 36}, {216, 164, 96, 36}};
constexpr Rect CareWindow{8, 50, 160, 94};
void careCount(Canvas& c, int y, unsigned value, unsigned capacity, bool known) {
    char count[12];
    if (known) std::snprintf(count, sizeof(count), "%u/%u", value, capacity);
    else std::snprintf(count, sizeof(count), "--/%u", capacity);
    textRight(c, 306, y, count, known ? c.palette().text : c.palette().muted);
}
void careMeter(Canvas& c, int y, const char* name, unsigned level, bool known) {
    const auto& p = c.palette();
    c.text(182, y, name, p.text);
    careCount(c, y, level, CareState::Full, known);
    if (!known) return;
    for (unsigned i = 0; i < CareState::Full; ++i) {
        const int x = 182 + int(i) * 25;
        if (i < level) c.fillRect(x, y + 13, 23, 6, p.accent);
        else c.drawRect(x, y + 13, 23, 6, p.edge);
    }
}
const char* careCue(const CareState& care, std::optional<CareAction> action) {
    if (!action) return "ALL SET / SARGE IS AT EASE";
    if (action == CareAction::Feed) return "CHOW IS LOWEST / OFFER A RATION";
    if (action == CareAction::Play) return "SPIRIT IS LOWEST / PLAY A ROUND";
    if (action == CareAction::Scritch) return "SPIRIT IS LOWEST / SCRATCH HIS EAR";
    if (!care.can(CareAction::Play) && care.spirit < CareState::Full)
        return "NAP BEFORE PLAY / PLAY NEEDS 2 ENERGY";
    return "ENERGY IS LOWEST / LET HIM NAP";
}
void careHeading(Canvas& c, const Model& m, const char* heading) {
    const auto& p = c.palette();
    drawHeading(c, heading);
    // Keep the hunt clue, reaction or retry instruction readable while the clock is unsaved.
    if (m.careReady && m.careCheckpointFailed) drawBadge(c, 244, 27, "CLOCK UNSAVED");
    char bond[24] = "BOND --";
    if (m.careReady) std::snprintf(bond, sizeof(bond), "BOND %u", unsigned(m.care.bond));
    textRight(c, 312, 22, bond, p.secondary);
    textRight(c, 312, 35, m.careReady ? m.care.bondTitle() : "UNAVAILABLE", p.text);
}
void careReadouts(Canvas& c, const Model& m, const char* heading) {
    const auto& p = c.palette();
    careHeading(c, m, heading);
    c.fillRect(174, 50, 138, 94, p.panel);
    careMeter(c, 56, "CHOW", m.care.chow, m.careReady);
    careMeter(c, 86, "SPIRIT", m.care.spirit, m.careReady);
    careMeter(c, 116, "ENERGY", m.care.energy, m.careReady);
    button(c, CareBack, "BACK");
}
HuntMode availableHunt(const Model& m) {
    return m.careReady ? m.care.huntMode() : HuntMode::Unavailable;
}
void careUnavailable(Canvas& c, const Model& m) {
    drawMessage(c, NoticeY, m.careRecoveryPending ? "RESTART TO RECOVER CARE RECORD" : "CARE RECORD UNAVAILABLE");
}
void careDestination(Canvas& c, Rect r, const char* name, const char* detail, bool enabled) {
    const auto& p = c.palette();
    drawControlSurface(c, r.x, r.y, r.w, r.h, enabled, false);
    drawLabel(c, r.x + 6, r.y + 3, name, enabled ? p.text : p.muted);
    c.text(r.x + 6, r.y + 21, detail, enabled ? p.secondary : p.muted);
    if (enabled) drawChevron(c, r.x + r.w - 12, r.y + 6, p.accent);
}
void carePage(Canvas& c, const Model& m, const Sarge& sarge, const char* feedback, bool actionFailed) {
    const auto& p = c.palette();
    const auto recommended = m.careReady && !actionFailed && !*feedback ? m.care.recommendedAction() : std::nullopt;
    careReadouts(c, m, "FIELD CARE");
    sargeWindow(c, CareWindow, m.careReady ? Nameplate : 0, sarge);
    if (m.careReady) {
        const auto scene = sceneIn(CareWindow, Nameplate);
        const int y = scene.y + scene.h;
        const bool scratch = recommended == CareAction::Scritch;
        c.fillRect(scene.x, y, scene.w, Nameplate, scratch ? p.accent : p.panel);
        c.text(scene.x + 4, y + 2, "TAP TO SCRATCH HIS EAR", scratch ? p.onAccent : p.accent);
    }
    if (!m.careReady) careUnavailable(c, m);
    else if (actionFailed) drawMessage(c, NoticeY, "CARE SAVE FAILED / TRY AGAIN");
    else if (*feedback) drawMessage(c, NoticeY, feedback);
    else c.text(8, CaptionY, careCue(m.care, recommended), p.secondary);

    const bool feed = actionAvailable(Action::Feed, m);
    const HuntMode hunt = availableHunt(m);
    const bool nap = actionAvailable(Action::Nap, m);
    const char* playDetail = hunt == HuntMode::Practice ? "FREE HUNT" :
                             hunt == HuntMode::Play ? "COSTS 1 ENERGY" : "NEEDS 2 ENERGY";
    companionButton(c, ActionLeft, "FEED", !m.careReady ? "--" : feed ? "FILL CHOW" : "BELLY FULL",
                    feed, recommended == CareAction::Feed);
    companionButton(c, ActionCenter, hunt == HuntMode::Practice ? "PRACTICE" : "PLAY",
                    m.careReady ? playDetail : "--", hunt != HuntMode::Unavailable, recommended == CareAction::Play);
    companionButton(c, ActionRight, "NAP", !m.careReady ? "--" : nap ? "FILL ENERGY" : "RESTED",
                    nap, recommended == CareAction::Nap);
    char next[20] = "ALL LEARNED";
    if (const auto* milestone = m.care.nextBondMilestone()) {
        std::snprintf(next, sizeof(next), "NEXT AT %u BOND", unsigned(milestone->bond));
    }
    careDestination(c, TricksEntry, "TRICKS", m.careReady ? next : "UNAVAILABLE", m.careReady);
    char stock[20] = "UNAVAILABLE";
    if (m.careReady) std::snprintf(stock, sizeof(stock), "%u/%u STORED", unsigned(m.care.truffles), unsigned(CareState::TinCapacity));
    careDestination(c, TinEntry, "TIN", stock, m.careReady);
}
void trickPage(Canvas& c, const Model& m, const Sarge& sarge, const char* feedback) {
    const auto& p = c.palette();
    careHeading(c, m, "BOND TRICKS");
    sargeWindow(c, HogWindow, 0, sarge);
    if (!m.careReady) careUnavailable(c, m);
    else if (*feedback) drawMessage(c, NoticeY, feedback);
    else c.text(8, CaptionY, m.care.bond >= BondMilestones[0].bond ?
                "PICK A TRICK FOR SARGE" : "NO TRICKS LEARNED YET", p.secondary);
    for (unsigned i = 0; i < std::size(TrickKeys); ++i) {
        const auto& milestone = BondMilestones[i];
        const bool learned = m.careReady && m.care.bond >= milestone.bond;
        char requirement[20];
        std::snprintf(requirement, sizeof(requirement), "AT %u BOND", unsigned(milestone.bond));
        companionButton(c, TrickKeys[i], milestone.trickName, learned ? "LEARNED" : requirement, learned);
    }
    button(c, CareBack, "BACK");
    if (m.careReady && !m.care.nextBondMilestone()) {
        c.text(114, 216, "ALL THREE TRICKS LEARNED", p.text);
    } else {
        c.text(114, 210, "FILL A NEED AT 2/5 OR LOWER", p.secondary);
        c.text(114, 222, "TO EARN ONE BOND.", p.text);
    }
}
const char* trickCaption(BondTrick trick) {
    switch (trick) {
        case BondTrick::Salute: return "SARGE STANDS TALL AND SALUTES.";
        case BondTrick::Spin: return "HE CHASES HIS TAIL. THE TAIL WINS.";
        case BondTrick::Moonwalk: return "SARGE SLIDES BACKWARD ON HIS HOOVES.";
    }
    return "";
}
void drawTruffle(Canvas& c, int x, int y, uint16_t ink, uint16_t background) {
    c.fillRect(x-5,y-6,9,8,ink);
    c.fillRect(x-7,y-4,13,4,ink);
    c.fillRect(x-3,y-4,2,2,background);
}
const char* tinCue(const CareState& care, bool canSnack) {
    if (care.truffles)
        return canSnack ? "GIVE SARGE A TRUFFLE FROM THE TIN" : "SARGE IS FULL / SAVE HIS SNACK FOR LATER";
    switch (care.huntMode()) {
        case HuntMode::Unavailable: return "LET SARGE NAP BEFORE HUNTING FOR TRUFFLES";
        case HuntMode::Practice: return "PLAY CAN STOCK THE TIN WHEN SPIRIT DROPS";
        case HuntMode::Play: return "PLAY TO FIND TRUFFLES FOR THE TIN";
    }
    return "";
}
void tinPage(Canvas& c, const Model& m, const Sarge& sarge, const char* feedback, bool actionFailed) {
    const auto& p = c.palette();
    careHeading(c, m, "TRUFFLE TIN");
    sargeWindow(c, CareWindow, 0, sarge);
    c.fillRect(174, 50, 138, 43, p.panel);
    c.text(182, 56, "STORED", p.secondary);
    careCount(c, 56, m.care.truffles, CareState::TinCapacity, m.careReady);
    for (unsigned i = 0; m.careReady && i < CareState::TinCapacity; ++i) {
        const int x = 182 + int(i) * 43;
        c.drawRect(x, 69, 37, 22, p.edge);
        if (i < m.care.truffles) drawTruffle(c, x + 19, 82, p.accent, p.panel);
    }
    c.fillRect(174, 96, 138, 48, p.panel);
    careMeter(c, 99, "CHOW", m.care.chow, m.careReady);
    careMeter(c, 120, "ENERGY", m.care.energy, m.careReady);

    const bool canSnack = actionAvailable(Action::Snack, m);
    if (!m.careReady) careUnavailable(c, m);
    else if (actionFailed) drawMessage(c, NoticeY, "SNACK DID NOT SAVE / TAP GIVE SNACK TO RETRY");
    else if (*feedback) drawMessage(c, NoticeY, feedback);
    else c.text(8, CaptionY, tinCue(m.care, canSnack), p.secondary);

    const char* detail = !m.careReady ? "UNAVAILABLE" : !m.care.truffles ? "TIN EMPTY" :
                         canSnack ? "USE 1 TRUFFLE" : "CHOW AND ENERGY FULL";
    companionButton(c, GiveSnack, "GIVE SNACK", detail, canSnack, true);
    button(c, CareBack, "BACK");
    c.text(114, 210, "EACH SNACK RESTORES UP TO", p.secondary);
    c.text(114, 222, "+2 CHOW AND +1 ENERGY.", p.text);
}
// Intact patches have a mound, misses have an open hole, and the find uncovers a truffle.
void trufflePatch(Canvas& c, unsigned index, bool missed, bool found, bool enabled) {
    constexpr const char* names[] = {"LEFT", "CENTER", "RIGHT"};
    const Rect r = Patches[index];
    const auto& p = c.palette();
    drawControlSurface(c, r.x, r.y, r.w, r.h, enabled, found);
    const auto ink = found ? p.onAccent : enabled ? p.accent : p.muted;
    const int x = r.x + r.w/2, y = r.y + 13;
    if (found) {
        drawTruffle(c, x, y, ink, p.accent);
    } else if (missed) {
        c.drawLine(x-13,y-5,x-6,y+1,ink);
        c.drawLine(x-6,y+1,x+6,y+1,ink);
        c.drawLine(x+6,y+1,x+13,y-5,ink);
    } else {
        c.fillRect(x-14,y,28,2,ink);
        c.fillRect(x-9,y-3,18,3,ink);
        c.fillRect(x-5,y-6,10,3,ink);
    }
    const char* label = found ? "RETRY SAVE" : missed ? "EMPTY" : names[index];
    c.text(x - int(std::strlen(label))*3, r.y + 22, label, found ? p.onAccent : enabled ? p.text : p.muted);
}
} // namespace

void Ui::renderHunt(Canvas& c, const Model& m) const {
    const bool practice = hunt_.mode == HuntMode::Practice;
    careReadouts(c, m, practice ? "PRACTICE HUNT" : "TRUFFLE HUNT");
    sargeWindow(c, CareWindow, 0, sarge_);
    const auto& p = c.palette();
    if (hunt_.found && careActionFailed_) drawMessage(c, NoticeY, "FIND DID NOT SAVE / TAP THE TRUFFLE TO RETRY");
    else if (hunt_.found) drawMessage(c, NoticeY, "TRUFFLE FOUND");
    else if (hunt_.tried) c.text(8, CaptionY,
        hunt_.last < hunt_.hidden ? "EMPTY / SARGE SNIFFS TO THE RIGHT" : "EMPTY / SARGE SNIFFS TO THE LEFT", p.secondary);
    else c.text(8, CaptionY, "FIND THE TRUFFLE / PICK A PATCH", p.secondary);
    for (unsigned i = 0; i < std::size(Patches); ++i) {
        const bool missed = (hunt_.tried & (1u << i)) != 0;
        const bool winner = hunt_.found && i == hunt_.hidden;
        trufflePatch(c, i, missed, winner, winner || (!hunt_.found && !missed));
    }
    c.text(114, 210, practice ? "PRACTICE USES NO ENERGY." : "A FIND FILLS SPIRIT FOR 1 ENERGY.", p.secondary);
    const char* storage = m.care.truffles < CareState::TinCapacity ?
        "THE TRUFFLE GOES IN THE TIN." : "TIN FULL. THE TRUFFLE STAYS HERE.";
    c.text(114, 222, practice ? "THE FIND STAYS IN THE FIELD." : storage, p.text);
}

void Ui::clearCareFeedback() {
    careFeedback_[0] = '\0';
    careActionFailed_ = false;
}

void Ui::careFinished(CareAction action, const CareState& before, const CareState& after) {
    if (careView_ == CareView::Closed) return;
    careActionFailed_ = false;
    const char* result;
    switch (action) {
        case CareAction::Feed: result = "RATION EATEN"; break;
        case CareAction::Play:
            result = after.truffles > before.truffles ? "TRUFFLE STORED" : "FOUND / TIN FULL";
            break;
        case CareAction::Nap: result = "NAP TAKEN"; break;
        case CareAction::Snack: result = "TRUFFLE EATEN"; break;
        case CareAction::Scritch:
            result = after.spirit > before.spirit ? "SARGE LEANS IN / SPIRIT 3/5" : "SARGE LEANS INTO YOUR HAND.";
            break;
        default: return;
    }
    careView_ = action == CareAction::Snack ? CareView::Tin : CareView::Home;
    const auto* next = before.nextBondMilestone();
    if (next && after.bond >= next->bond)
        std::snprintf(careFeedback_, sizeof(careFeedback_), "%s / %s / %s LEARNED", result, next->title, next->trickName);
    else
        std::snprintf(careFeedback_, sizeof(careFeedback_), "%s%s", result, after.bond > before.bond ? " / +1 BOND" : "");
    careFeedbackSince_.reset();
    sarge_.care(action);
}

void Ui::renderCare(Canvas& c, const Model& m, uint64_t frameMs) {
    const uint32_t now = static_cast<uint32_t>(frameMs);
    if (*careFeedback_) {
        if (!careFeedbackSince_) careFeedbackSince_ = now;
        else if (now - *careFeedbackSince_ >= 4500) careFeedback_[0] = '\0';
    }
    if (careView_ == CareView::Hunt && hunt_.mode != availableHunt(m)) careView_ = CareView::Home;
    const Rect scene = sceneIn(careView_ == CareView::Tricks ? HogWindow : CareWindow,
                               careView_ == CareView::Home && m.careReady ? Nameplate : 0);
    sarge_.scheme(&c.palette() == &Daylight);
    sarge_.update(m, frameMs, scene.w, scene.h);
    if (careView_ == CareView::Tricks) trickPage(c, m, sarge_, careFeedback_);
    else if (careView_ == CareView::Tin) tinPage(c, m, sarge_, careFeedback_, careActionFailed_);
    else if (careView_ == CareView::Hunt) renderHunt(c, m);
    else carePage(c, m, sarge_, careFeedback_, careActionFailed_);
}

Action Ui::touchCare(int x, int y, const Model& m) {
    if (CareBack.contains(x,y)) {
        clearCareFeedback();
        if (careView_ != CareView::Home) careView_ = CareView::Home;
        else setPage(Page::Avatar);
        return Action::None;
    }
    if (careView_ == CareView::Tricks) {
        if (HogWindow.contains(x,y)) sarge_.poke(x - sceneIn(HogWindow, 0).x);
        for (unsigned i = 0; i < std::size(TrickKeys); ++i) {
            const auto& milestone = BondMilestones[i];
            if (!TrickKeys[i].contains(x,y) || !m.careReady || m.care.bond < milestone.bond) continue;
            sarge_.trick(milestone.trick);
            std::snprintf(careFeedback_, sizeof(careFeedback_), "%s", trickCaption(milestone.trick));
            careFeedbackSince_.reset();
            break;
        }
        return Action::None;
    }
    if (CareWindow.contains(x,y)) {
        if (careView_ == CareView::Home && m.careReady) {
            if (actionAvailable(Action::Scritch, m)) return Action::Scritch;
            careFinished(CareAction::Scritch, m.care, m.care);
        } else {
            sarge_.poke(x - sceneIn(CareWindow, 0).x);
        }
        return Action::None;
    }
    if (careView_ == CareView::Tin) {
        if (GiveSnack.contains(x,y) && actionAvailable(Action::Snack, m)) return Action::Snack;
        return Action::None;
    }
    if (careView_ == CareView::Hunt) {
        if (hunt_.mode != availableHunt(m)) {
            careView_ = CareView::Home;
            return Action::None;
        }
        for (unsigned i = 0; i < std::size(Patches); ++i) {
            if (!Patches[i].contains(x,y)) continue;
            if (i == hunt_.hidden) {
                if (hunt_.mode == HuntMode::Play) {
                    hunt_.found = true;
                    return Action::Play;
                }
                careView_ = CareView::Home;
                std::snprintf(careFeedback_, sizeof(careFeedback_), "PRACTICE TRUFFLE FOUND");
                careFeedbackSince_.reset();
                sarge_.care(CareAction::Play);
                return Action::None;
            }
            if (!hunt_.found && !(hunt_.tried & (1u << i))) {
                hunt_.tried |= uint8_t(1u << i);
                hunt_.last = uint8_t(i);
                sarge_.sniffToward(i < hunt_.hidden);
            }
            break;
        }
        return Action::None;
    }
    if (m.careReady && (TricksEntry.contains(x,y) || TinEntry.contains(x,y))) {
        careView_ = TinEntry.contains(x,y) ? CareView::Tin : CareView::Tricks;
        clearCareFeedback();
        return Action::None;
    }
    if (ActionCenter.contains(x,y)) {
        const auto mode = availableHunt(m);
        if (mode == HuntMode::Unavailable) return Action::None;
        hunt_ = {mode, sarge_.hideTruffle()};
        careView_ = CareView::Hunt;
        clearCareFeedback();
        return Action::None;
    }
    const Action action = ActionLeft.contains(x,y) ? Action::Feed : ActionRight.contains(x,y) ? Action::Nap : Action::None;
    if (action == Action::None || !actionAvailable(action, m)) return Action::None;
    clearCareFeedback();
    return action;
}
} // namespace warhog::ui
