#include "warhog/ui.hpp"
#include "warhog/core.hpp"
#include "ui_theme.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <iterator>

namespace warhog::ui {
namespace {
#include "donor/glcdfont.h"
using namespace theme;
// A page caption and a message strip share one text row above the actions.
constexpr int NavY = 204, ActionY = 164, CaptionY = 151, NoticeY = CaptionY - 2;
const char* const Tabs[] = {"RECON", "WARHOG", "AAR LOG", "COMMS"};
const char* const Cosmetics[] = {"CLASSIC", "ROSE", "ICE", "GOLD", "FEDORA", "HYPE", "STAR CROWN", "ASCENDED"};
struct Rect {
    int x, y, w, h;
    bool contains(int px, int py) const { return px >= x && px < x+w && py >= y && py < y+h; }
};
constexpr Rect Pause{232, ActionY, 80, 32};
constexpr Rect Left{8, ActionY, 148, 32}, Right{164, ActionY, 148, 32};
constexpr Rect ActionLeft{8, ActionY, 96, 32}, ActionCenter{112, ActionY, 96, 32}, ActionRight{216, ActionY, 96, 32};
constexpr Rect FooterLeft{8, 196, 148, 40}, FooterRight{164, 196, 148, 40};
constexpr Rect RecordPager{212, 196, 100, 40};
constexpr Rect CareEntry{108, 18, 80, 30}, CareBack{8, 204, 96, 32};
constexpr Rect TricksEntry{112, 204, 102, 32}, TinEntry{220, 204, 92, 32};
constexpr Rect GiveSnack{8, ActionY, 304, 32};
constexpr Rect TrickKeys[] = {ActionLeft, ActionCenter, ActionRight};
static_assert(std::size(TrickKeys) == std::size(BondMilestones));
constexpr Rect Patches[] = {{8, 164, 96, 36}, {112, 164, 96, 36}, {216, 164, 96, 36}};
// The sergeant's windows. The frame is one pixel and the companion page adds a nameplate.
constexpr Rect ReconWindow{168, 52, 144, 85}, HogWindow{8, 50, 304, 96};
constexpr Rect CareWindow{8, 50, 160, 94};
constexpr int Nameplate = 12;
constexpr Rect sceneIn(Rect frame, int plate) {
    return {frame.x + 1, frame.y + 1, frame.w - 2, frame.h - 2 - plate};
}
void sargeWindow(Canvas& c, Rect frame, int plate, const Sarge& sarge) {
    const Rect scene = sceneIn(frame, plate);
    // The frame is part of the restyle. The nameplate drawn over the companion page
    // stays in the page palette: it is a readout, not part of his world.
    const auto& palette = c.palette();
    c.drawRect(frame.x, frame.y, frame.w, frame.h,
               windowShade(palette, sarge.restyle(palette), WindowFrame));
    sarge.draw(c, scene.x, scene.y, scene.w, scene.h);
}
// The survey task is scanning, or will again by itself after a failed dwell.
bool surveyRunning(const Model& m) {
    return m.activity == Activity::Surveying || m.activity == Activity::Retrying;
}
bool working(const Model& m) {
    return m.commandPending || m.uploadBusy || m.activity == Activity::Exporting ||
           m.activity == Activity::Synchronizing || m.activity == Activity::Saving;
}
void textRight(Canvas& c, int right, int y, const char* s, uint16_t col) {
    c.text(right - static_cast<int>(std::strlen(s)) * 6, y, s, col);
}
// The owner terminates model text. The capacity bounds a damaged buffer.
std::string_view bounded(const char* s, size_t capacity) {
    size_t length = 0;
    while (length < capacity && s[length]) ++length;
    return {s, length};
}
void boundedText(Canvas& c, int x, int y, const char* s, size_t capacity,
                 int maxChars, uint16_t color) {
    drawText(c, x, y, bounded(s, capacity), maxChars, color);
}
// Double-size glyphs with a one-pixel letter gap fit the wide touch controls.
int largeAdvance(char ch) { return ch == ' ' ? 5 : 11; }
void button(Canvas& c, Rect r, const char* label, bool enabled = true, bool primary = false) {
    theme::drawButton(c, r.x, r.y, r.w, r.h, label, enabled, primary);
}
void companionButton(Canvas& c, Rect r, const char* label, const char* detail, bool enabled) {
    drawStackedButton(c, r.x, r.y, r.w, r.h, label, detail, enabled, false, false);
}
const char* fixLabel(const Model& m) {
    if (!m.gpsFresh) return "NO FIX";
    switch (m.fixSource) {
        case FixSource::Gnss: return "GNSS";
        case FixSource::Fused: return "FUSED";
        case FixSource::DeadReckoning: return "DR";
        default: return "NO FIX";
    }
}
const char* gpsLinkLabel(GpsLink link) {
    switch (link) {
        case GpsLink::Starting: return "STARTING";
        case GpsLink::Ready: return "WAITING FOR FIX";
        case GpsLink::Retrying: return "RETRYING LINK";
        case GpsLink::TaskFailed: return "REBOOT FOR GPS";
    }
    return "NO FIX";
}
void number(char* out, size_t size, uint64_t n) {
    std::snprintf(out, size, "%llu", static_cast<unsigned long long>(n));
}
void topRail(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, 17, colors.panel);
    c.fillRect(8, 4, 3, 9, colors.accent);
    c.text(16, 5, "SGT.WARHOG", colors.text);
    // The longest readout, such as "~2h15 LEFT", ends six columns short of the clock.
    theme::drawBattery(c, m.battery, m.usbHost, RailBatteryX, 5, false);
    char clock[32];
    const char* source = !m.timeValid ? "UTC" : m.timeFromGps ? "GPS UTC" : "NTP UTC";
    std::snprintf(clock, sizeof(clock), "%.5s %s", m.timeValid ? m.time : "--:--", source);
    textRight(c, 312, 5, clock, colors.muted);
}
void chrome(Canvas& c, const Model& m, Page page, const ModeMenu& modes) {
    const auto& colors = c.palette();
    theme::drawHeading(c, Tabs[static_cast<unsigned>(page)]);
    // The way to the other modes has the heading row's corner on every tab. What the row
    // reads out ends short of it.
    modes.drawKey(c);
    constexpr int right = ModeMenu::BesideKey;
    if (page == Page::Avatar) {
        button(c, CareEntry, "CARE");
        char tour[20] = "TOUR --";
        if (m.journalCountsValid)
            std::snprintf(tour, sizeof(tour), "TOUR %u%s", unsigned(m.reincarnations) + 1,
                          m.reincarnations == UINT16_MAX ? "+" : "");
        textRight(c, right, 30, tour, colors.secondary);
    } else {
        const char* activity = activityLabel(m);
        const int x = right - 6 * static_cast<int>(std::strlen(activity));
        // A live survey lights the indicator. Stopped and pending states keep an open outline.
        if (m.activity == Activity::Surveying && m.scanning && !working(m))
            c.fillRect(x - 10, 31, 5, 5, colors.accent);
        else c.drawRect(x - 10, 31, 5, 5, colors.secondary);
        c.text(x, 30, activity, colors.secondary);
    }
    RailItem tabs[4];
    for (int i=0; i<4; ++i) tabs[i] = {i * 80, Tabs[i], static_cast<int>(page) == i};
    drawRail(c, NavY, tabs, 4);
}
// What a page says about itself when no timed notice is showing.
struct Caption {
    const char* text;
    size_t capacity;
    bool fault;
};
Caption state(const char* literal) { return {literal, std::strlen(literal) + 1, false}; }
Caption fault(const char* literal) { return {literal, std::strlen(literal) + 1, true}; }
Caption storageFault(const Model& m) { return {m.storageStatus, sizeof(m.storageStatus), true}; }
// The survey task has not published SD or journal state yet.
bool loading(const Model& m) { return !m.ownerReady && m.activity != Activity::RadioError; }
Caption loadCaption(const Model& m) { return {m.loadStatus, sizeof(m.loadStatus), false}; }
// Sync progress replaces the caption. Timed notices and faults use the message strip.
void caption(Canvas& c, const Model& m, Caption fallback) {
    if (m.activity == Activity::Synchronizing || m.uploadBusy) {
        boundedText(c, 8, CaptionY, m.uploadStatus, sizeof(m.uploadStatus), 50, c.palette().secondary);
    } else if (m.noticeVisible) {
        drawMessage(c, NoticeY, bounded(m.status, sizeof(m.status)));
    } else if (fallback.fault) {
        drawMessage(c, NoticeY, bounded(fallback.text, fallback.capacity));
    } else {
        boundedText(c, 8, CaptionY, fallback.text, fallback.capacity, 50, c.palette().secondary);
    }
}
// A held, failing or stopped survey never falls back to a recording claim.
Caption surveyCaption(const Model& m) {
    if (m.activity == Activity::RadioError) return fault("RADIO UNAVAILABLE / SURVEY STOPPED");
    if (m.activity == Activity::Exporting) return state("EXPORTING CSV / SURVEY HELD");
    if (m.activity == Activity::Saving) return state("SAVING CHANGES / SURVEY HELD");
    if (m.activity == Activity::Starting && m.journalCountsValid) return state("STARTING RADIO");
    if (!m.ownerReady || m.activity == Activity::Starting) return loadCaption(m);
    if (!m.storageReady) return storageFault(m);
    if (!m.radioReady) return fault("RADIO UNAVAILABLE");
    if (m.activity == Activity::Retrying) return fault("SCAN FAILED / RETRYING");
    if (m.commandPending) return state("WORKING / PLEASE WAIT");
    if (m.activity == Activity::Paused) return state("SURVEY PAUSED BY YOU");
    if (m.ledgerFull) return state("CAPTURE CONTINUES / XP LEDGER FULL");
    return state("PASSIVE SURVEY / RECORDING TO SD");
}
void survey(Canvas& c, const Model& m, const Sarge& sarge) {
    const auto& colors = c.palette();
    char line[64];
    const bool countsReady = m.journalCountsValid;
    c.fillRect(8, 52, 156, 73, colors.panel);
    c.text(14, 56, "NETWORKS ON FILE", colors.secondary);
    const uint64_t total = uint64_t(m.networks24) + m.networks5;
    number(line, sizeof(line), total);
    c.text(14, 67, countsReady ? line : "--", countsReady ? colors.text : colors.muted,
           countsReady && std::strlen(line) > 7 ? 2 : 3);
    // Band share of saved networks. A solid and a hollow run match the legend below.
    constexpr int trackX = 14, trackY = 92, trackW = 144;
    if (countsReady && total) {
        const int rounded = static_cast<int>((trackW * uint64_t(m.networks24) + total / 2) / total);
        const int low = std::clamp(rounded, m.networks24 ? 1 : 0, m.networks5 ? trackW - 1 : trackW);
        if (low) c.fillRect(trackX, trackY, low, 3, colors.accent);
        if (low < trackW) c.drawRect(trackX + low, trackY, trackW - low, 3, colors.secondary);
    } else c.fillRect(trackX, trackY + 1, trackW, 1, colors.edge);
    c.fillRect(14, 100, 4, 4, colors.accent);
    c.text(21, 98, "2.4 GHz", colors.secondary);
    c.drawRect(88, 100, 4, 4, colors.secondary);
    c.text(95, 98, "5 GHz", colors.secondary);
    const bool compactBands = countsReady && std::max(m.networks24,m.networks5) >= 100000;
    number(line, sizeof(line), m.networks24);
    // An unknown count is as quiet as the unknown total above it.
    const uint16_t bandInk = countsReady ? colors.text : colors.muted;
    c.text(14, 108, countsReady ? line : "--", bandInk, compactBands ? 1 : 2);
    number(line, sizeof(line), m.networks5);
    c.text(88, 108, countsReady ? line : "--", bandInk, compactBands ? 1 : 2);
    sargeWindow(c, ReconWindow, 0, sarge);
    c.fillRect(8, 137, 304, 11, colors.panel);
    if (m.lastSeen) {
        c.text(8, 127, m.lastSaved ? "LAST RX / SAVED" : m.lastUnchanged ? "LAST RX / UNCHANGED" : "LAST RX / NOT SAVED", colors.secondary);
        boundedText(c, 14, 139, m.lastSsid, sizeof(m.lastSsid), 32, colors.text);
        std::snprintf(line, sizeof(line), "CH %u  %d dBm", unsigned(m.lastChannel), int(m.lastRssi));
        textRight(c, 306, 139, line, colors.secondary);
    } else {
        c.text(8, 127, "LAST RX", colors.secondary);
        c.text(14, 139, "NO NETWORK RECEIVED YET");
    }
    caption(c, m, surveyCaption(m));
    c.fillRect(8, ActionY, 216, 32, colors.panel);
    c.text(14, 169, "GPS FIX", colors.secondary);
    c.fillRect(133, ActionY+5, 1, 22, colors.edge);
    c.text(140, 169, "CHANNEL", colors.secondary);
    if (m.gpsLink == GpsLink::Ready && m.gpsFresh) {
        char accuracy[12];
        if (m.accuracyM < 1.0f) std::snprintf(accuracy, sizeof(accuracy), "<1m");
        else std::snprintf(accuracy, sizeof(accuracy), "%.0fm", double(m.accuracyM));
        std::snprintf(line, sizeof(line), "%s %u SAT %s%s", fixLabel(m), unsigned(m.satellites),
                      m.accuracyEstimated ? "~" : "", accuracy);
        boundedText(c, 14, 183, line, sizeof(line), 19, colors.text);
    } else c.text(14, 183, gpsLinkLabel(m.gpsLink));
    if (m.activity == Activity::Surveying && m.scanning && m.scanChannel && m.channelCount) {
        std::snprintf(line, sizeof(line), "CH%u %u/%u", unsigned(m.scanChannel), unsigned(m.channelIndex), unsigned(m.channelCount));
        c.text(140, 183, line);
    } else c.text(140, 183, "--");
    button(c, Pause, m.activity == Activity::Paused ? "RESUME" : "PAUSE",
           actionAvailable(Action::PauseResume,m), m.activity == Activity::Paused);
}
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
void avatar(Canvas& c, const Model& m, const Sarge& sarge) {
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
                  working(m) ? state("WORKING / PLEASE WAIT") : state(doing));
    std::snprintf(line, sizeof(line), "%u/%u EARNED", earnedCount(m), AwardCount);
    companionButton(c, ActionLeft, "RECORD", m.journalCountsValid ? line : "UNAVAILABLE", true);
    companionButton(c, ActionCenter, "RESTYLE", m.journalCountsValid ? Cosmetics[std::min<unsigned>(m.selectedCosmetic,7)] : "--",
                    actionAvailable(Action::NextCosmetic,m));
    const char* rebirthDetail = !m.storageReady ? "SD REQUIRED" : m.level < 100 ? "AT LEVEL 100" : "NEXT TOUR";
    companionButton(c, ActionRight, "REBIRTH", rebirthDetail, actionAvailable(Action::Reincarnate,m));
}
void careMeter(Canvas& c, int y, const char* name, unsigned level, bool known) {
    const auto& p = c.palette();
    c.text(182, y, name, p.text);
    char count[8] = "--/5";
    if (known) std::snprintf(count, sizeof(count), "%u/5", level);
    textRight(c, 306, y, count, known ? p.text : p.muted);
    for (unsigned i = 0; i < 5; ++i) {
        const int x = 182 + int(i) * 25;
        if (known && i < level) c.fillRect(x, y + 13, 23, 6, p.accent);
        else c.drawRect(x, y + 13, 23, 6, p.edge);
    }
}
const char* careCue(const CareState& care) {
    const auto action = care.recommendedAction();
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
void carePage(Canvas& c, const Model& m, const Sarge& sarge, const char* feedback, bool actionFailed) {
    const auto& p = c.palette();
    careReadouts(c, m, "FIELD CARE");
    sargeWindow(c, CareWindow, m.careReady ? Nameplate : 0, sarge);
    if (m.careReady) {
        const auto scene = sceneIn(CareWindow, Nameplate);
        const int y = scene.y + scene.h;
        c.fillRect(scene.x, y, scene.w, Nameplate, p.panel);
        c.text(scene.x + 4, y + 2, "TAP TO SCRATCH HIS EAR", p.accent);
    }
    if (!m.careReady) careUnavailable(c, m);
    else if (actionFailed) drawMessage(c, NoticeY, "CARE SAVE FAILED / TRY AGAIN");
    else if (*feedback) drawMessage(c, NoticeY, feedback);
    else c.text(8, CaptionY, careCue(m.care), p.secondary);

    const bool feed = actionAvailable(Action::Feed, m);
    const HuntMode hunt = availableHunt(m);
    const bool nap = actionAvailable(Action::Nap, m);
    const char* playDetail = hunt == HuntMode::Practice ? "FREE HUNT" :
                             hunt == HuntMode::Play ? "COSTS 1 ENERGY" : "NEEDS 2 ENERGY";
    companionButton(c, ActionLeft, "FEED", !m.careReady ? "--" : feed ? "FILL CHOW" : "BELLY FULL", feed);
    companionButton(c, ActionCenter, hunt == HuntMode::Practice ? "PRACTICE" : "PLAY",
                    m.careReady ? playDetail : "--", hunt != HuntMode::Unavailable);
    companionButton(c, ActionRight, "NAP", !m.careReady ? "--" : nap ? "FILL ENERGY" : "RESTED", nap);
    char next[20] = "ALL LEARNED";
    if (const auto* milestone = m.care.nextBondMilestone()) {
        std::snprintf(next, sizeof(next), "NEXT AT %u BOND", unsigned(milestone->bond));
    }
    companionButton(c, TricksEntry, "TRICKS", m.careReady ? next : "UNAVAILABLE", m.careReady);
    char stock[20] = "UNAVAILABLE";
    if (m.careReady) std::snprintf(stock, sizeof(stock), "%u/%u STORED", unsigned(m.care.truffles), unsigned(CareState::TinCapacity));
    companionButton(c, TinEntry, "TIN", stock, m.careReady);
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
    c.fillRect(174, 50, 138, 94, p.panel);
    c.text(182, 56, "STORED", p.secondary);
    char count[12] = "--";
    if (m.careReady) std::snprintf(count, sizeof(count), "%u/%u", unsigned(m.care.truffles), unsigned(CareState::TinCapacity));
    textRight(c, 306, 56, count, m.careReady ? p.text : p.muted);
    for (unsigned i = 0; i < CareState::TinCapacity; ++i) {
        const int x = 182 + int(i) * 43;
        c.drawRect(x, 69, 37, 22, p.edge);
        if (m.careReady && i < m.care.truffles) drawTruffle(c, x + 19, 82, p.accent, p.panel);
    }
    careMeter(c, 97, "CHOW", m.care.chow, m.careReady);
    careMeter(c, 120, "ENERGY", m.care.energy, m.careReady);

    const bool canSnack = actionAvailable(Action::Snack, m);
    if (!m.careReady) careUnavailable(c, m);
    else if (actionFailed) drawMessage(c, NoticeY, "SNACK DID NOT SAVE / TAP GIVE SNACK TO RETRY");
    else if (*feedback) drawMessage(c, NoticeY, feedback);
    else c.text(8, CaptionY, tinCue(m.care, canSnack), p.secondary);

    const char* detail = !m.careReady ? "UNAVAILABLE" : !m.care.truffles ? "TIN EMPTY" :
                         canSnack ? "USE 1 TRUFFLE" : "CHOW AND ENERGY FULL";
    companionButton(c, GiveSnack, "GIVE SNACK", detail, canSnack);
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
void journalTotal(Canvas& c, int y, const char* title, uint32_t value, bool valid) {
    const auto& colors = c.palette();
    c.text(15, y, title, colors.secondary);
    char digits[16];
    number(digits, sizeof(digits), value);
    const char* label = valid ? digits : "--";
    const int scale = std::strlen(label) > 7 ? 2 : 3;
    c.text(15, y + 12, label, valid ? colors.text : colors.secondary, scale);
}
// One cell of the two-by-two upload table: a caption above its count.
// Five digits fit at double size. A longer count uses the small font.
void receipt(Canvas& c, int x, int y, const char* title, uint32_t value, bool valid,
             bool flagged = false) {
    const auto& colors = c.palette();
    c.text(x, y, title, colors.secondary);
    char digits[16];
    number(digits, sizeof(digits), value);
    const char* label = valid ? digits : "--";
    const int scale = std::strlen(label) > 5 ? 1 : 2;
    const uint16_t ink = !valid ? colors.secondary : flagged ? colors.accent : colors.text;
    c.text(x, y + (scale == 1 ? 15 : 11), label, ink, scale);
}
struct SyncControl {
    Action action;
    const char* label;
};
SyncControl syncControl(const Model& m) {
    if (!m.wifiConfigured) return {Action::AddWifi, "ADD WI-FI"};
    return {Action::Sync, m.wigleConfigured && m.storageReady ? "SYNC WIGLE" : "SYNC TIME"};
}
void journal(Canvas& c, const Model& m) {
    const auto& colors = c.palette();
    c.fillRect(8, 52, 151, 94, colors.panel);
    journalTotal(c, 56, "OBSERVATIONS", m.observations, m.journalCountsValid);
    c.fillRect(15, 97, 137, 1, colors.edge);
    journalTotal(c, 103, "MAPPED NETWORKS", m.geotagged, m.journalCountsValid);
    c.fillRect(166, 52, 146, 13, colors.panel);
    c.text(172, 55, "UPLOAD FILES", colors.secondary);
    const bool review = m.storageReady && m.receiptCountsValid && m.reviewFiles;
    receipt(c, 172, 70, "READY", m.queuedFiles, m.receiptCountsValid);
    receipt(c, 245, 70, "PROCESSING", m.processingFiles, m.receiptCountsValid);
    receipt(c, 172, 103, "REVIEW", m.reviewFiles, m.receiptCountsValid, review);
    receipt(c, 245, 103, "PROCESSED", m.uploadedFiles, m.receiptCountsValid);
    c.fillRect(166, 99, 146, 1, colors.edge);
    c.fillRect(239, 70, 1, 25, colors.edge);
    c.fillRect(239, 103, 1, 25, colors.edge);
    if (review) drawBadge(c,312,135,"CHECK WIGLE HISTORY");
    caption(c,m,loading(m) ? loadCaption(m) : !m.storageReady ? storageFault(m) :
                Caption{m.uploadStatus,sizeof(m.uploadStatus),false});
    button(c,Left,"EXPORT CSV",actionAvailable(Action::Export,m));
    const auto sync = syncControl(m);
    button(c,Right,sync.label,actionAvailable(sync.action,m),true);
}
// Pixel masks for the three services, drawn at native size.
constexpr uint16_t WifiIcon[] = {
    0x000,0x0F0,0x3FC,0x606,0x801,0x0F0,0x198,0x204,0x000,0x060,0x060,0x000
};
constexpr uint16_t KeyIcon[] = {
    0x000,0x380,0x6C0,0x440,0x440,0x6C0,0x3E0,0x030,0x019,0x00F,0x006,0x000
};
constexpr uint16_t PinIcon[] = {
    0x1F8,0x30C,0x606,0x666,0x666,0x606,0x30C,0x198,0x0F0,0x060,0x060,0x000
};
void commsRow(Canvas& c, int y, const char* title, const char* value, const uint16_t (&icon)[12],
              bool ready, std::string_view detail = {}) {
    const auto& colors = c.palette();
    c.fillRect(8, y, 79, 29, colors.panel);
    for (int row=0; row<12; ++row) {
        for (int col=0; col<12; ++col) {
            if (icon[row] & (0x800u >> col)) c.drawPixel(14+col, y+9+row, ready ? colors.accent : colors.muted);
        }
    }
    c.text(32, y+11, title, colors.secondary);
    drawLabel(c, 98, y + (detail.empty() ? 7 : 2), value, colors.text);
    if (!detail.empty()) drawText(c, 98, y+18, detail, 32, colors.secondary);
    c.fillRect(96, y+28, 216, 1, colors.edge);
}
void settings(Canvas& c, const Model& m) {
    const auto syncSsid = m.wifiConfigured ? bounded(m.syncSsid, sizeof(m.syncSsid)) : std::string_view{};
    commsRow(c,52,"WI-FI",m.wifiConnected ? "CONNECTED" : m.wifiConfigured ? "SAVED / OFFLINE" : "NO PROFILE",
             WifiIcon,m.wifiConnected,syncSsid);
    commsRow(c,84,"WIGLE",m.wigleConfigured ? "KEY SAVED" : "NO API KEY",KeyIcon,m.wigleConfigured);
    char fix[24];
    const char* gps = gpsLinkLabel(m.gpsLink);
    if (m.gpsLink == GpsLink::Ready && m.gpsFresh) {
        std::snprintf(fix,sizeof(fix),"%s / %u SAT",fixLabel(m),unsigned(m.satellites));
        gps = fix;
    }
    commsRow(c,116,"GPS",gps,PinIcon,m.gpsLink == GpsLink::Ready && m.gpsFresh);
    caption(c,m,m.configError[0] ? Caption{m.configError,sizeof(m.configError),true}
                                 : Caption{m.uploadStatus,sizeof(m.uploadStatus),false});
    const auto sync = syncControl(m);
    button(c,Left,"EDIT SETTINGS",actionAvailable(Action::Configure,m),m.wifiConfigured);
    button(c,Right,sync.label,actionAvailable(sync.action,m),!m.wifiConfigured);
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
        c.fillRect(x, y, row.w, 18, colors.panel);
        drawLabel(c, x+4, y+2, award.name, colors.text);
        drawAwardStatus(c, x+4, y+22, status);
        drawChevron(c, x+136, y+20, colors.accent);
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
    for (const char* kept : {"NETWORKS AND ACHIEVEMENTS", "UNLOCKED LOOKS"}) {
        c.fillRect(8,y+1,5,5,colors.accent);
        c.text(8+AwardMarkAdvance,y,kept,colors.text);
        y += 14;
    }
    button(c,FooterLeft,"CANCEL",true,true);
    button(c,FooterRight,"REINCARNATE",actionAvailable(Action::Reincarnate,m));
}
} // namespace

void theme::drawHeading(Canvas& c, const char* title, int y) {
    const auto& p = c.palette();
    c.fillRect(Margin, y, 3, 14, p.accent);
    c.fillRect(Margin + 3, y, 3, 2, p.accent);
    drawLabel(c, Margin + 10, y, title, p.text);
}

int16_t batteryMinutesLeft(const warhog_battery_status_t& battery, bool usbHost) {
    if (!battery.millivolts || usbHost || battery.trend == WARHOG_BATTERY_TREND_RISING) return -1;
    return battery.minutes_remaining;
}

void theme::drawBattery(Canvas& c, const warhog_battery_status_t& battery, bool usbHost,
                        int x, int y, bool stacked) {
    const auto& p = c.palette();
    const bool levelValid = battery.percent >= 0 && battery.percent <= 100;
    if (!stacked) {
        c.drawRect(x, y - 1, 17, 9, p.muted);
        c.fillRect(x + 17, y + 1, 2, 5, p.muted);
        if (levelValid) c.fillRect(x + 2, y + 1, (13 * battery.percent + 50) / 100, 5, p.muted);
        x += 22;
    }
    char level[8] = "--";
    if (levelValid) std::snprintf(level, sizeof(level), "~%d%%", int(battery.percent));
    c.text(x, y, level, p.muted);

    char voltage[8] = "-- V";
    if (battery.millivolts) {
        const unsigned centivolts = (unsigned(battery.millivolts) + 5) / 10;
        std::snprintf(voltage, sizeof(voltage), "%u.%02uV", centivolts / 100, centivolts % 100);
    }
    c.text(x + 33, y, voltage, p.text);

    const char* detail = usbHost ? "USB HOST" : "";
    char remaining[16];
    if (battery.millivolts) {
        const int minutes = batteryMinutesLeft(battery, usbHost);
        if (minutes >= 0) {
            if (minutes < 100) std::snprintf(remaining, sizeof(remaining), "~%dm LEFT", minutes);
            else if (minutes < 600) std::snprintf(remaining, sizeof(remaining), "~%dh%02d LEFT", minutes / 60, minutes % 60);
            else std::snprintf(remaining, sizeof(remaining), "~%dh LEFT", minutes / 60);
            detail = remaining;
        } else {
            switch (battery.trend) {
                case WARHOG_BATTERY_TREND_RISING: detail = usbHost ? "USB V UP" : "V RISING"; break;
                case WARHOG_BATTERY_TREND_FALLING: detail = usbHost ? "USB V DOWN" : "V FALLING"; break;
                case WARHOG_BATTERY_TREND_STEADY: detail = usbHost ? "USB V FLAT" : "V STEADY"; break;
                default: if (!usbHost) detail = "SAMPLING"; break;
            }
        }
    }
    c.text(stacked ? x : x + 69, stacked ? y + 9 : y, detail, p.secondary);
}

int theme::labelWidth(const char* label) {
    int width = 0;
    for (; *label; ++label) width += largeAdvance(*label);
    return width;
}
void theme::drawLabel(Canvas& c, int x, int y, const char* label, uint16_t ink) {
    for (; *label; ++label) {
        if (*label != ' ') {
            const char glyph[] = {*label, 0};
            c.text(x, y, glyph, ink, 2);
        }
        x += largeAdvance(*label);
    }
}
char theme::nextPanelGlyph(std::string_view text, size_t& at) {
    const auto lead = static_cast<unsigned char>(text[at++]);
    if (lead < 128) return lead >= 32 && lead < 127 ? static_cast<char>(lead) : '?';
    const size_t tail = lead >= 0xC2 && lead <= 0xDF ? 1 :
                        lead >= 0xE0 && lead <= 0xEF ? 2 :
                        lead >= 0xF0 && lead <= 0xF4 ? 3 : 0;
    if (!tail || tail > text.size() - at) return '?';
    const auto second = static_cast<unsigned char>(text[at]);
    if ((lead == 0xE0 && second < 0xA0) || (lead == 0xED && second >= 0xA0) ||
        (lead == 0xF0 && second < 0x90) || (lead == 0xF4 && second >= 0x90)) return '?';
    for (size_t i = 0; i < tail; ++i)
        if ((static_cast<unsigned char>(text[at + i]) & 0xC0) != 0x80) return '?';
    at += tail;
    return '?';
}
void theme::fitPanelText(char* line, size_t maxChars, std::string_view value) {
    size_t count = 0, at = 0;
    while (count < maxChars && at < value.size())
        line[count++] = nextPanelGlyph(value, at);
    if (at < value.size() && count >= 2) line[count-2] = line[count-1] = '.';
    line[count] = '\0';
}
void theme::drawText(Canvas& c, int x, int y, std::string_view value, int maxChars, uint16_t ink) {
    char line[Width / 6 + 1];
    const size_t limit = std::min<size_t>(maxChars > 0 ? maxChars : 0, sizeof(line) - 1);
    fitPanelText(line, limit, value);
    c.text(x, y, line, ink);
}

void theme::drawControlSurface(Canvas& c, int x, int y, int w, int h, bool enabled, bool primary) {
    const auto& p = c.palette();
    if (w < 7 || h < 7) return;
    if (!enabled) {
        c.fillRect(x, y, w, h, p.background);
        for (int dx = 3; dx < w - 3; dx += 8) {
            const int dash = std::min(4, w - 3 - dx);
            c.fillRect(x + dx, y, dash, 1, p.edge);
            c.fillRect(x + dx, y + h - 1, dash, 1, p.edge);
        }
        return;
    }
    // Opposite clipped corners distinguish a control from a rectangular readout.
    const auto face = primary ? p.accent : p.panel;
    c.fillRect(x, y + 3, w, h - 6, face);
    for (int dy = 0; dy < 3; ++dy) {
        const int cut = 3 - dy;
        c.fillRect(x + cut, y + dy, w - cut, 1, face);
        c.fillRect(x, y + h - 1 - dy, w - cut, 1, face);
    }
    if (primary) return;
    const int right = x + w - 1, bottom = y + h - 1;
    c.fillRect(x + 3, y, w - 3, 1, p.edge);
    c.fillRect(x, bottom, w - 3, 1, p.edge);
    c.fillRect(x, y + 3, 1, h - 3, p.edge);
    c.fillRect(right, y, 1, h - 3, p.edge);
    c.drawLine(x, y + 3, x + 3, y, p.edge);
    c.drawLine(right - 3, bottom, right, bottom - 3, p.edge);
}
void theme::drawButton(Canvas& c, int x, int y, int w, int h, const char* label,
                       bool enabled, bool primary, bool compact) {
    const auto& colors = c.palette();
    drawControlSurface(c, x, y, w, h, enabled, primary);
    const uint16_t ink = !enabled ? colors.muted : primary ? colors.onAccent : colors.text;
    const int width = labelWidth(label);
    // A large label keeps five pixels clear of each side. A wider one uses the small font.
    if (!compact && h >= 24 && width <= w-10) {
        drawLabel(c, x + (w - width)/2, y + (h - 14)/2, label, ink);
        return;
    }
    c.text(x + (w - int(std::strlen(label))*6)/2, y + (h - 8)/2, label, ink);
}
void theme::drawRail(Canvas& c, int y, const RailItem* items, int count) {
    const auto& p = c.palette();
    const int h = Height - y;
    const auto tabbed = [&](int i) { return i >= 0 && i < count && (items[i].active || !items[i].enabled); };
    for (int i = 0; i < count; ++i) {
        const RailItem& item = items[i];
        const int x = item.x, w = (i + 1 < count ? items[i + 1].x : Width) - x;
        c.fillRect(x, y, w, h, p.panel);
        c.fillRect(x, y, w, 1, p.edge);
        // A divider separates two plain cells. A tab on either side stands alone.
        if (x && !tabbed(i) && !tabbed(i - 1)) c.fillRect(x, y + 10, 1, h - 20, p.edge);
        const int width = labelWidth(item.label);
        const bool large = width <= w - 8;
        const int drawn = large ? width : int(std::strlen(item.label))*6;
        // The tab is inset three pixels, less where its label needs three clear pixels each side.
        const int inset = std::clamp((w - drawn)/2 - 3, 1, 3);
        if (tabbed(i))
            drawControlSurface(c, x + inset, y + 4, w - 2*inset, h - 8, item.enabled, true);
        const uint16_t ink = !item.enabled ? p.muted : item.active ? p.onAccent : p.secondary;
        if (large) drawLabel(c, x + (w - width)/2, y + (h - 14)/2 + 1, item.label, ink);
        else c.text(x + (w - drawn)/2, y + (h - 8)/2 + 1, item.label, ink);
    }
}
void theme::drawStackedButton(Canvas& c, int x, int y, int w, int h, const char* large,
                              const char* small, bool enabled, bool primary, bool captionFirst) {
    const auto& colors = c.palette();
    drawControlSurface(c, x, y, w, h, enabled, primary);
    const uint16_t strong = !enabled ? colors.muted : primary ? colors.onAccent : colors.text;
    const uint16_t quiet = !enabled ? colors.muted : primary ? colors.onAccent : colors.secondary;
    // Fourteen rows of large glyphs, a four-row gap and eight rows of small text.
    const int top = y + (h - 26)/2;
    drawLabel(c, x + (w - labelWidth(large))/2, captionFirst ? top + 12 : top, large, strong);
    c.text(x + (w - int(std::strlen(small))*6)/2, captionFirst ? top : top + 18, small, quiet);
}
void theme::drawChevron(Canvas& c, int x, int y, uint16_t ink) {
    c.drawLine(x, y, x + 4, y + 4, ink);
    c.drawLine(x + 4, y + 4, x, y + 8, ink);
}
void theme::drawMessage(Canvas& c, int y, std::string_view message) {
    const auto& colors = c.palette();
    c.fillRect(8, y, 304, MessageHeight, colors.panel);
    c.fillRect(8, y, 2, MessageHeight, colors.accent);
    drawText(c, 15, y + 2, message, 49, colors.text);
}
void theme::drawBadge(Canvas& c, int right, int y, const char* label) {
    const auto& colors = c.palette();
    // Three clear columns either side of the glyphs. The last glyph carries its own gap.
    const int width = int(std::strlen(label))*6 + 5;
    c.fillRect(right - width, y, width, 11, colors.accent);
    c.text(right - width + 3, y + 2, label, colors.onAccent);
}
void theme::drawMeter(Canvas& c, int x, int y, int w, unsigned percent, bool known) {
    const auto& colors = c.palette();
    c.drawRect(x, y, w, 6, colors.edge);
    if (known) c.fillRect(x + 1, y + 1, (w - 2)*int(std::min(percent, 100u))/100, 4, colors.accent);
}

const char* activityLabel(const Model& m) {
    if (m.commandPending && m.activity != Activity::Exporting &&
        m.activity != Activity::Synchronizing && m.activity != Activity::Saving) return "WORKING";
    switch (m.activity) {
        case Activity::Starting: return "STARTING";
        case Activity::Surveying: return "SCANNING";
        case Activity::Paused: return "PAUSED";
        case Activity::Exporting: return "EXPORTING";
        case Activity::Synchronizing: return "SYNCING";
        case Activity::Saving: return "SAVING";
        case Activity::RadioError: return "RADIO ERROR";
        case Activity::Retrying: return "RETRYING";
    }
    return "STARTING";
}

void surveyModes(const Model& m, Mode here, ModeRow* rows) {
    const char* waiting = !m.ownerReady ? "LOADING THE JOURNAL / PLEASE WAIT" :
                          working(m) ? "BUSY / TRY AGAIN WHEN THE WORK ENDS" : nullptr;
    rows[unsigned(Mode::Wardrive)] = {here == Mode::Wardrive ? "LOGS NETWORKS AS YOU MOVE" : "BACK TO RECON", true};
    const bool list = actionAvailable(Action::OpenVision, m);
    rows[unsigned(Mode::Vision)] = {
        here == Mode::Vision ? "PLOTS ONE SIGNAL AS YOU TURN" :
        list ? "PICK A NETWORK TO PLOT AS YOU TURN" :
        waiting ? waiting :
        !m.radioReady ? "RADIO NOT READY" : "RESUME THE SURVEY TO LIST NETWORKS",
        here == Mode::Vision || list};
    const bool instrument = actionAvailable(Action::OpenSpectrum, m);
    rows[unsigned(Mode::Spectrum)] = {
        !m.spectrumInstalled ? "NOT INSTALLED ON THIS UNIT" :
        !instrument ? waiting :
        spectrumAsks(m) ? "SWEEP THE BAND / WARDRIVE STOPS" : "SWEEP THE BAND / NOTHING IS LOGGED THERE",
        instrument};
}
bool spectrumAsks(const Model& m) { return surveyRunning(m); }

std::optional<CareAction> asCareAction(Action action) {
    switch (action) {
        case Action::Feed: return CareAction::Feed;
        case Action::Play: return CareAction::Play;
        case Action::Nap: return CareAction::Nap;
        case Action::Snack: return CareAction::Snack;
        case Action::Scritch: return CareAction::Scritch;
        default: return std::nullopt;
    }
}
bool actionAvailable(Action action, const Model& m) {
    // Companion saves go to device storage independently of survey work and the SD card.
    if (const auto care = asCareAction(action)) return m.careReady && m.care.can(*care);
    if (working(m)) return false;
    if (action==Action::Configure) return true;
    if (action==Action::AddWifi) return !m.wifiConfigured;
    if (!m.ownerReady) return false;
    switch (action) {
        case Action::PauseResume: return m.radioReady;
        case Action::OpenSpectrum: return m.spectrumInstalled;
        case Action::OpenVision: return m.radioReady && m.activity != Activity::Paused;
        case Action::OpenRawVision: return m.rawVisionInstalled && m.radioReady && m.activity == Activity::Surveying;
        case Action::Sync: return m.radioReady && m.wifiConfigured;
        case Action::Export: return m.storageReady;
        case Action::Reincarnate: return m.storageReady && m.level>=100;
        case Action::NextCosmetic: {
            const uint32_t looks=m.unlockedCosmetics&0xFFu;
            return m.storageReady && (looks&(looks-1u))!=0;
        }
        default: return false;
    }
}

uint8_t fontColumn(unsigned char glyph, int column) {
    return column >= 0 && column < 5 ? font[glyph * 5 + column] : 0;
}

uint16_t Canvas::readPixel(int x, int y) const {
    if (!pixels_ || x < 0 || y < 0 || x >= width_ || y >= height_) return 0;
    return pixels_[y * width_ + x];
}
void Canvas::setClip(const Clip& clip) {
    clip_ = {std::max(clip.x0, 0), std::max(clip.y0, 0), std::min(clip.x1, width_), std::min(clip.y1, height_)};
}
void Canvas::intersectClip(int x, int y, int w, int h) {
    clip_ = {std::max(clip_.x0, x), std::max(clip_.y0, y), std::min(clip_.x1, x + w), std::min(clip_.y1, y + h)};
}
void Canvas::drawPixel(int x, int y, uint16_t color) {
    if (pixels_ && x >= clip_.x0 && y >= clip_.y0 && x < clip_.x1 && y < clip_.y1) pixels_[y * width_ + x] = color;
}
void Canvas::fillRect(int x, int y, int w, int h, uint16_t color) {
    if (!pixels_ || w <= 0 || h <= 0) return;
    const int x0 = std::max(x, clip_.x0), y0 = std::max(y, clip_.y0);
    const int x1 = std::min(x + w, clip_.x1), y1 = std::min(y + h, clip_.y1);
    for (int py = y0; py < y1; ++py) for (int px = x0; px < x1; ++px) pixels_[py * width_ + px] = color;
}
void Canvas::shade(int x, int y, int w, int h, uint16_t color) {
    if (!pixels_ || w <= 0 || h <= 0) return;
    const int x0 = std::max(x, clip_.x0), y0 = std::max(y, clip_.y0);
    const int x1 = std::min(x + w, clip_.x1), y1 = std::min(y + h, clip_.y1);
    for (int py = y0; py < y1; ++py)
        for (int px = x0 + ((x0 + py) & 1); px < x1; px += 2) pixels_[py * width_ + px] = color;
}
void Canvas::drawRect(int x, int y, int w, int h, uint16_t color) {
    fillRect(x, y, w, 1, color); fillRect(x, y + h - 1, w, 1, color);
    fillRect(x, y, 1, h, color); fillRect(x + w - 1, y, 1, h, color);
}
void Canvas::drawLine(int x0, int y0, int x1, int y1, uint16_t color) {
    const int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        drawPixel(x0, y0, color);
        if (x0 == x1 && y0 == y1) break;
        const int e = err * 2;
        if (e >= dy) { err += dy; x0 += sx; }
        if (e <= dx) { err += dx; y0 += sy; }
    }
}
void Canvas::text(int x, int y, const char* value, uint16_t color, int scale) {
    if (!value || scale < 1 || scale > 5) return;
    for (size_t i = 0; value[i] && i < 80; ++i) {
        const unsigned ch = static_cast<unsigned char>(value[i]);
        for (int col = 0; col < 5; ++col) {
            const uint8_t glyph = font[ch * 5 + col];
            for (int bit = 0; bit < 8; ++bit) if (glyph & (1u << bit)) fillRect(x + col * scale, y + bit * scale, scale, scale, color);
        }
        x += 6 * scale;
        if (x >= width_) break;
    }
}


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
    c.text(114, 210, practice ? "PRACTICE USES NO ENERGY." : "FINDING IT FILLS SPIRIT", p.secondary);
    c.text(114, 222, practice ? "THE FIND STAYS IN THE FIELD." : "AND USES 1 ENERGY.", p.text);
}

bool Ui::showsSarge() const {
    return (page_ == Page::Survey || page_ == Page::Avatar) && !rebirthConfirmation_ &&
           recordView_ == RecordView::Closed && !question_.active() && !modes_.active();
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
    careFeedbackMs_ = careFrameMs_;
    sarge_.care(action);
}
void Ui::render(Canvas& c, const Model& m, uint64_t frameMs) {
    const uint32_t now = static_cast<uint32_t>(frameMs);
    sarge_.windowVisible(showsSarge());
    topRail(c,m);
    if (rebirthConfirmation_) { rebirth(c,m); return; }
    if (recordView_ == RecordView::List) { achievements(c,m,firstAwardOnPage(selectedAward_)); return; }
    if (recordView_ == RecordView::Award) { awardDetail(c,m,Awards[selectedAward_]); return; }
    if (careView_ != CareView::Closed) {
        careFrameMs_ = now;
        if (now - careFeedbackMs_ >= 4500) careFeedback_[0] = '\0';
        if (careView_ == CareView::Hunt && hunt_.mode != availableHunt(m)) careView_ = CareView::Home;
        const Rect scene = sceneIn(careView_ == CareView::Tricks ? HogWindow : CareWindow,
                                   careView_ == CareView::Home && m.careReady ? Nameplate : 0);
        sarge_.scheme(&c.palette() == &Daylight);
        sarge_.update(m, frameMs, scene.w, scene.h);
        if (careView_ == CareView::Tricks) trickPage(c, m, sarge_, careFeedback_);
        else if (careView_ == CareView::Tin) tinPage(c, m, sarge_, careFeedback_, careActionFailed_);
        else if (careView_ == CareView::Hunt) renderHunt(c, m);
        else carePage(c, m, sarge_, careFeedback_, careActionFailed_);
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
        case Page::Settings: settings(c,m); break;
    }
    // The page goes on updating under a sheet: the survey runs until the answer.
    ModeRow rows[ModeCount];
    surveyModes(m, Mode::Wardrive, rows);
    modes_.render(c, Mode::Wardrive, rows);
    question_.render(c, actionAvailable(asked_,m), activityLabel(m));
}
Action Ui::touch(int x, int y, const Model& m) {
    if (x<0 || y<0 || x>=Width || y>=Height) return Action::None;
    if (careView_ != CareView::Closed) {
        if (CareBack.contains(x,y)) {
            careFeedback_[0] = '\0';
            careActionFailed_ = false;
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
                careFeedbackMs_ = careFrameMs_;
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
                    careFeedbackMs_ = careFrameMs_;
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
            careFeedback_[0] = '\0';
            careActionFailed_ = false;
            return Action::None;
        }
        if (ActionCenter.contains(x,y)) {
            const auto mode = availableHunt(m);
            if (mode == HuntMode::Unavailable) return Action::None;
            hunt_ = {mode, sarge_.hideTruffle()};
            careView_ = CareView::Hunt;
            careFeedback_[0] = '\0';
            careActionFailed_ = false;
            return Action::None;
        }
        const Action action = ActionLeft.contains(x,y) ? Action::Feed : ActionRight.contains(x,y) ? Action::Nap : Action::None;
        if (action == Action::None || !actionAvailable(action, m)) return Action::None;
        careFeedback_[0] = '\0';
        careActionFailed_ = false;
        return action;
    }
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
    if (rebirthConfirmation_) {
        if (FooterLeft.contains(x,y)) rebirthConfirmation_=false;
        else if (FooterRight.contains(x,y) && actionAvailable(Action::Reincarnate,m)) {
            rebirthConfirmation_=false; return Action::Reincarnate;
        }
        return Action::None;
    }
    if (question_.active()) {
        // Availability is read again at the answer. The sheet may have stood a while.
        if (question_.touch(x,y,actionAvailable(asked_,m)) == Modal::Answer::Proceed) return asked_;
        return Action::None;
    }
    ModeRow rows[ModeCount];
    surveyModes(m, Mode::Wardrive, rows);
    switch (modes_.touch(x, y, Mode::Wardrive, rows)) {
        case ModeMenu::Pick::None: break;
        case ModeMenu::Pick::Vision:
            // The list's way back says RECON, from whichever tab it was opened.
            setPage(Page::Survey);
            return Action::OpenVision;
        case ModeMenu::Pick::Spectrum:
            // A paused or stopped survey has nothing to lose to the instrument.
            if (!spectrumAsks(m)) return Action::OpenSpectrum;
            asked_ = Action::OpenSpectrum;
            question_.ask(questions::OpenSpectrum);
            return Action::None;
        default: return Action::None;
    }
    if (y>=NavY) { setPage(static_cast<Page>(x/80)); return Action::None; }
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
            else if (ActionRight.contains(x,y) && actionAvailable(Action::Reincarnate,m)) rebirthConfirmation_=true;
            break;
        case Page::Journal:
        case Page::Settings: {
            const auto left = page_ == Page::Journal ? Action::Export : Action::Configure;
            if (Left.contains(x,y) && actionAvailable(left,m)) return left;
            if (Right.contains(x,y)) {
                const auto sync = syncControl(m);
                if (actionAvailable(sync.action,m)) return sync.action;
            }
            break;
        }
    }
    return Action::None;
}
} // namespace warhog::ui
