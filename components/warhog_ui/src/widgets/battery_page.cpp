#include "warhog/battery_page.hpp"
#include "graphics/theme.hpp"
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr int ButtonsY = 194, ButtonHeight = 41;

void duration(char* out, size_t size, uint32_t seconds) {
    const unsigned minutes = seconds / 60 + (seconds % 60 >= 30);
    std::snprintf(out, size, "%uh %02um", minutes / 60, minutes % 60);
}
void detailRow(Canvas& c, int y, const char* title, const char* value, const char* detail = "") {
    const auto& p = c.palette();
    c.fillRect(8, y, 304, 34, p.panel);
    c.text(15, y + 3, title, p.secondary);
    c.text(305 - int(std::strlen(detail)) * 6, y + 3, detail, p.secondary);
    theme::drawLabel(c, 15, y + 15, value, p.text);
}
void runRow(Canvas& c, int y, const char* title, uint32_t id, uint32_t seconds) {
    char run[16], elapsed[18];
    std::snprintf(run, sizeof(run), "RUN %08u", unsigned(id));
    duration(elapsed, sizeof(elapsed), seconds);
    detailRow(c, y, title, elapsed, run);
}
const char* logLabel(BatteryLogState state) {
    switch (state) {
    case BatteryLogState::Starting: return "CHECKING CARD";
    case BatteryLogState::NoCard: return "SD NOT MOUNTED";
    case BatteryLogState::Error: return "SD UNAVAILABLE";
    case BatteryLogState::Host: return "PAUSED / USB HOST";
    case BatteryLogState::Recording: return "RECORDING TO SD";
    case BatteryLogState::Waiting: return "WAITING FOR SAMPLE";
    }
    return "";
}
}

bool BatteryPage::hitHeader(Header header, int x, int y) {
    if (header == Header::Wardrive)
        return x >= theme::RailBatteryX && x < theme::RailClockX && y >= 0 && y < 17;
    const int left = header == Header::Sweep ? 174 : 108;
    const int right = header == Header::Sweep ? 247 : 179;
    return x >= left && x < right && y >= 15 && y < 36;
}

bool BatteryPage::canReview(const BatteryDetails& info) const {
    return info.candidateId && (!reviewId_ || reviewId_ == info.candidateId) &&
           info.save != BatterySave::Pending;
}

uint32_t BatteryPage::touch(int x, int y, const BatteryDetails& info) {
    if (!open_ || y < ButtonsY || y >= ButtonsY + ButtonHeight) return 0;
    if (x >= 8 && x < 156) {
        if (reviewId_) reviewId_ = 0;
        else open_ = false;
    } else if (x >= 164 && x < 312 && canReview(info)) {
        if (reviewId_) {
            const uint32_t selected = reviewId_;
            reviewId_ = 0;
            return selected;
        } else reviewId_ = info.candidateId;
    }
    return 0;
}

void BatteryPage::render(Canvas& c, const BatteryDetails& info, bool spectrum,
                         const warhog_battery_status_t& battery, bool usbHost) const {
    const auto& p = c.palette();
    c.clear();
    c.fillRect(0, 0, Width, 17, p.panel);
    c.text(8, 5, spectrum ? "SPECTRUM / BATTERY" : "WARDRIVE / BATTERY", p.secondary);
    theme::drawBattery(c, battery, usbHost, 160, 5, false);
    const bool stale = reviewId_ && reviewId_ != info.candidateId;
    const bool replacing = reviewId_ && !stale && info.profileSeconds;
    const char* heading = stale ? "RUN UNAVAILABLE" : replacing ? "REPLACE PROFILE?" :
                          reviewId_ ? "USE THIS RUN?" : "BATTERY LOG";
    theme::drawHeading(c, heading);
    char run[16]{}, elapsed[18];
    if (stale) {
        std::snprintf(run, sizeof(run), "%08u", unsigned(reviewId_));
        detailRow(c, 52, "SELECTED RUN", run);
        c.text(15, 106, "THIS RUN IS NO LONGER AVAILABLE.", p.text);
        c.text(15, 124, "GO BACK TO CHECK THE CURRENT LOG.", p.text);
    } else if (reviewId_) {
        runRow(c, 52, "SELECTED RUNTIME", reviewId_, info.candidateSeconds);
        if (replacing) duration(elapsed, sizeof(elapsed), info.profileSeconds);
        detailRow(c, 90, "CURRENT PROFILE FOR THIS MODE", replacing ? elapsed : "GENERIC ESTIMATE");
        c.text(15, 137, "USE THIS RUN IF THE PACK STARTED FULL,", p.text);
        c.text(15, 152, "ALL POWER CABLES STAYED UNPLUGGED, AND", p.text);
        c.text(15, 167, "THE UNIT SHUT DOWN ON BATTERY.", p.text);
    } else {
        if (info.recordingId && (info.log == BatteryLogState::Recording || info.log == BatteryLogState::Waiting)) {
            std::snprintf(run, sizeof(run), "RUN %08u", unsigned(info.recordingId));
        }
        detailRow(c, 52, "VOLTAGE LOG", logLabel(info.log), run);
        if (info.profileSeconds) {
            duration(elapsed, sizeof(elapsed), info.profileSeconds);
            detailRow(c, 90, "RUNTIME PROFILE", elapsed,
                      info.usingProfile ? "PACK ETA IN USE" : "PACK CURVE SAVED");
        } else detailRow(c, 90, "RUNTIME PROFILE", "GENERIC ESTIMATE");
        if (info.candidateId) {
            runRow(c, 128, "RUN TO REVIEW", info.candidateId, info.candidateSeconds);
        } else {
            const bool unavailable = info.log == BatteryLogState::Starting ||
                                     info.log == BatteryLogState::NoCard || info.log == BatteryLogState::Error;
            detailRow(c, 128, "RUN TO REVIEW", unavailable ? "--" : "NONE TO REVIEW");
        }
        const char* message = nullptr;
        if (info.save == BatterySave::Pending) message = "SAVING PROFILE";
        else if (info.save == BatterySave::Failed) message = "COULD NOT APPLY / CHECK SD AND RUN";
        else if (info.log == BatteryLogState::NoCard) message = "POWER OFF, CHECK THE SD CARD, THEN RESTART.";
        else if (info.log == BatteryLogState::Error) message = "IF THIS PERSISTS, POWER OFF AND CHECK THE CARD.";
        else if (info.save == BatterySave::Saved) message = "PACK PROFILE SAVED";
        if (message) theme::drawMessage(c, 172, message);
        else c.text(8, 174, "CSV FILES  /battery/", p.secondary);
    }
    const bool canUse = canReview(info);
    const bool highlightBack = !canUse || replacing;
    const char* back = stale || !reviewId_ ? "BACK" : replacing ? "KEEP PROFILE" : "CANCEL";
    const char* apply = replacing ? "REPLACE" : reviewId_ ? "USE RUN" : "REVIEW RUN";
    theme::drawButton(c, 8, ButtonsY, 148, ButtonHeight, back, true, highlightBack);
    theme::drawButton(c, 164, ButtonsY, 148, ButtonHeight, apply, canUse, !highlightBack);
}
} // namespace warhog::ui
