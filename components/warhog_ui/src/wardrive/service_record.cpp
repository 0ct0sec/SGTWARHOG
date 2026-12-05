#include "warhog/ui.hpp"
#include "warhog/progression.hpp"
#include "layout.hpp"
#include "pages.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
using namespace wardrive;
using namespace theme;

namespace {
const char* const Cosmetics[] = {"CLASSIC", "ROSE", "ICE", "GOLD", "FEDORA", "HYPE", "STAR CROWN", "ASCENDED"};
constexpr Rect FooterLeft{8, 196, 148, 40}, FooterRight{164, 196, 148, 40};
constexpr Rect RecordPager{212, 196, 100, 40};
struct Award {
    Achievement flag;
    const char* name;
    const char* requirement[3];
};
// A requirement is lettered in capitals, as every line of explanation on the panel is.
// A unit keeps its own case.
constexpr Award Awards[] = {
    {FirstSniff, "FIRST CONTACT", {"LOG YOUR FIRST NETWORK."}},
    {TenNetworks, "TEN ON FILE", {"LOG 10 DIFFERENT", "NETWORKS."}},
    {Centurion, "CENTURION", {"LOG 100 DIFFERENT", "NETWORKS."}},
    {ThousandSnouts, "1K FIELD NOTES", {"LOG 1,000 DIFFERENT", "NETWORKS."}},
    {FiveThousand, "5K PAPER TRAIL", {"LOG 5,000 DIFFERENT", "NETWORKS."}},
    {HighFive, "5 GHZ SCOUT", {"LOG A NEW NETWORK", "ON 5 GHz."}},
    {BothBands, "DUAL BAND", {"LOG ONE NEW NETWORK ON", "2.4 GHz AND ANOTHER", "ON 5 GHz."}},
    {Cartographer, "MAP DETAIL", {"MAP 100 DIFFERENT", "NETWORKS WITH A USABLE", "FIX AND VALID UTC."}},
    {FusedTrail, "FUSED FIX", {"LOG A NETWORK WITH A", "USABLE FUSED FIX AND", "VALID UTC."}},
    {HiddenSnout, "HIDDEN SSID", {"LOG A NEW NETWORK", "WITH A HIDDEN SSID."}},
    {Wpa3Spotter, "WPA3 SPOTTER", {"LOG A NEW WPA3 OR", "WPA2/WPA3 NETWORK."}},
    {LevelHundred, "LEVEL 100", {"REACH LEVEL 100", "IN ONE TOUR."}},
    {BornAgain, "RE-ENLISTED", {"REACH LEVEL 100, THEN", "CONFIRM REINCARNATE."}},
};
constexpr unsigned AwardCount = sizeof(Awards) / sizeof(Awards[0]);
constexpr unsigned AwardsPerPage = 8;
static_assert(AwardCount > AwardsPerPage && AwardCount <= 2 * AwardsPerPage);
unsigned firstAwardOnPage(unsigned selected) {
    return selected < AwardsPerPage ? 0 : AwardsPerPage;
}
unsigned earnedCount(const Model& m) {
    unsigned earned = 0;
    for (const auto& award : Awards) if (m.achievements & award.flag) ++earned;
    return earned;
}
Rect awardRow(unsigned slot) {
    return {8 + int(slot % 2) * 156, 50 + int(slot / 2) * 36, 148, 33};
}
enum class AwardMark : uint8_t { None, Locked, Earned };
struct AwardStatus {
    const char* label;
    uint16_t ink;
    AwardMark mark;
};
AwardStatus awardStatus(const Model& m, const Award& award, const Palette& colors) {
    if (!m.journalCountsValid) return {"UNAVAILABLE",colors.secondary,AwardMark::None};
    if (m.achievements & award.flag) return {"EARNED",colors.accent,AwardMark::Earned};
    return {"LOCKED",colors.secondary,AwardMark::Locked};
}
constexpr int AwardMarkAdvance = 9;
// A filled square is earned and a hollow one is locked in either scheme.
void drawAwardStatus(Canvas& c, int x, int y, const AwardStatus& status) {
    if (status.mark == AwardMark::Earned) c.fillRect(x,y+1,5,5,status.ink);
    if (status.mark == AwardMark::Locked) c.drawRect(x,y+1,5,5,status.ink);
    c.text(status.mark == AwardMark::None ? x : x+AwardMarkAdvance,y,status.label,status.ink);
}
void achievements(Canvas& c, const Model& m, unsigned firstAward) {
    const auto& colors = c.palette();
    theme::drawHeading(c,"SERVICE RECORD");
    char total[20] = "UNAVAILABLE";
    if (m.journalCountsValid) std::snprintf(total,sizeof(total),"%u/%u EARNED",earnedCount(m),AwardCount);
    textRight(c,312,30,total,colors.secondary);
    for (unsigned slot=0; slot<std::min(AwardsPerPage,AwardCount-firstAward); ++slot) {
        const auto& award = Awards[firstAward+slot];
        const auto row = awardRow(slot);
        const int x = row.x, y = row.y;
        const auto status = awardStatus(m,award,colors);
        drawControlSurface(c, x, y, row.w, row.h, true, false);
        drawLabel(c, x+4, y+4, award.name, colors.text);
        drawAwardStatus(c, x+4, y+22, status);
        drawChevron(c, x+row.w-12, y+20, colors.accent);
    }
    button(c,FooterLeft,"TO WARHOG");
    c.text(166,212,firstAward ? "2 OF 2" : "1 OF 2",colors.secondary);
    button(c,RecordPager,firstAward ? "PREVIOUS" : "NEXT");
}
void awardDetail(Canvas& c, const Model& m, const Award& award) {
    const auto& colors = c.palette();
    theme::drawHeading(c,award.name);
    const auto status = awardStatus(m,award,colors);
    const int statusWidth = int(std::strlen(status.label))*6 + (status.mark == AwardMark::None ? 0 : AwardMarkAdvance);
    drawAwardStatus(c,312-statusWidth,30,status);
    c.fillRect(8,54,304,23,colors.panel);
    c.text(17,62,"HOW TO EARN",colors.secondary);
    int y = 95;
    for (const char* line : award.requirement) {
        if (!line) break;
        c.text(18,y,line,colors.text,2);
        y += 24;
    }
    // The margin rule is as tall as the requirement, four rows clear at each end.
    c.fillRect(8,91,2,y-97,colors.edge);
    button(c,FooterLeft,"AWARD LIST");
    button(c,FooterRight,"TO WARHOG");
}
void rebirth(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    theme::drawHeading(c,"RE-ENLIST?");
    c.fillRect(8,52,304,55,colors.panel);
    char tour[24] = "NEXT TOUR";
    if (m.journalCountsValid)
        std::snprintf(tour, sizeof(tour), "NEXT TOUR / %u%s", unsigned(m.reincarnations) + 2,
                      m.reincarnations == UINT16_MAX ? "+" : "");
    c.text(17,60,tour,colors.secondary);
    drawLabel(c,17,79,"RETURN TO LEVEL 1",colors.text);
    c.text(8,119,"CARRIED INTO THE NEXT TOUR",colors.secondary);
    // Each kept item carries the filled square of an earned award.
    int y = 134;
    for (const char* kept : {"NETWORKS AND ACHIEVEMENTS", "UNLOCKED LOOKS", "BOND, TRICKS AND TRUFFLES"}) {
        c.fillRect(8,y+1,5,5,colors.accent);
        c.text(8+AwardMarkAdvance,y,kept,colors.text);
        y += 14;
    }
    button(c,FooterLeft,"CANCEL",true,true);
    button(c,FooterRight,"REINCARNATE",actionAvailable(Action::Reincarnate,m));
}
} // namespace

void wardrive::avatar(Canvas& c, const Model& m, const Sarge& sarge) {
    const auto& colors = c.palette();
    char line[48];
    sargeWindow(c, HogWindow, Nameplate, sarge);
    // The nameplate carries his rank, level and progress to the next one.
    const Rect plate{HogWindow.x + 1, HogWindow.y + HogWindow.h - 1 - Nameplate, HogWindow.w - 2, Nameplate};
    c.fillRect(plate.x, plate.y, plate.w, plate.h, colors.panel);
    const int textY = plate.y + 2, right = plate.x + plate.w - 5;
    if (m.journalCountsValid) boundedText(c, plate.x + 5, textY, m.title, sizeof(m.title), 23, colors.text);
    else c.text(plate.x + 5, textY, "RANK UNAVAILABLE", colors.secondary);
    const unsigned percent = std::min<unsigned>(m.levelPercent, 100);
    std::snprintf(line, sizeof(line), "%u%%", percent);
    textRight(c, right, textY, m.journalCountsValid ? line : "--", colors.text);
    drawMeter(c, right - 100, plate.y + 3, 70, percent, m.journalCountsValid);
    std::snprintf(line, sizeof(line), "LV %u", unsigned(m.level));
    textRight(c, right - 106, textY, m.journalCountsValid ? line : "LV --", m.journalCountsValid ? colors.accent : colors.muted);
    const char* doing = m.reducedMotion ? "AT EASE / REDUCED MOTION"
        : sarge.asleep() ? "RESTING / TAP WARHOG TO WAKE"
        : sarge.traveling() ? "ON THE MOVE / KEEPING YOUR PACE"
        : "ON WATCH / TAP WARHOG TO POKE HIM";
    caption(c, m, loading(m) ? loadCaption(m) : !m.storageReady ? storageFault(m) :
                  m.busy() ? state("WORKING / PLEASE WAIT") : state(doing));
    std::snprintf(line, sizeof(line), "%u/%u EARNED", earnedCount(m), AwardCount);
    companionButton(c, ActionLeft, "RECORD", m.journalCountsValid ? line : "UNAVAILABLE", true);
    companionButton(c, ActionCenter, "RESTYLE", m.journalCountsValid ? Cosmetics[std::min<unsigned>(m.selectedCosmetic,7)] : "--",
                    actionAvailable(Action::NextCosmetic,m));
    const char* rebirthDetail = !m.storageReady ? "SD REQUIRED" : m.level < 100 ? "AT LEVEL 100" : "NEXT TOUR";
    companionButton(c, ActionRight, "REBIRTH", rebirthDetail, actionAvailable(Action::Reincarnate,m));
}

void Ui::renderRecord(Canvas& c, const Model& m) const {
    if (recordView_ == RecordView::Rebirth) rebirth(c, m);
    else if (recordView_ == RecordView::List) achievements(c, m, firstAwardOnPage(selectedAward_));
    else awardDetail(c, m, Awards[selectedAward_]);
}

Action Ui::touchRecord(int x, int y, const Model& m) {
    if (recordView_ == RecordView::List) {
        const unsigned first = firstAwardOnPage(selectedAward_);
        if (FooterLeft.contains(x,y)) recordView_ = RecordView::Closed;
        else if (RecordPager.contains(x,y)) selectedAward_ = first ? 0 : AwardsPerPage;
        else {
            for (unsigned slot=0; slot<std::min(AwardsPerPage,AwardCount-first); ++slot) {
                if (awardRow(slot).contains(x,y)) {
                    selectedAward_ = static_cast<uint8_t>(first+slot);
                    recordView_ = RecordView::Award;
                    break;
                }
            }
        }
        return Action::None;
    }
    if (recordView_ == RecordView::Award) {
        if (FooterLeft.contains(x,y)) recordView_ = RecordView::List;
        else if (FooterRight.contains(x,y)) recordView_ = RecordView::Closed;
        return Action::None;
    }
    if (FooterLeft.contains(x, y)) recordView_ = RecordView::Closed;
    else if (FooterRight.contains(x, y) && actionAvailable(Action::Reincarnate, m)) {
        recordView_ = RecordView::Closed;
        return Action::Reincarnate;
    }
    return Action::None;
}
} // namespace warhog::ui
