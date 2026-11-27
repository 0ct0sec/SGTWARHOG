#include "warhog/battery_page.hpp"
#include "ui_theme.hpp"
#include <cstdio>

namespace warhog::ui {
namespace {
constexpr int ButtonsY = 194, ButtonHeight = 41;

void duration(char* out, size_t size, uint32_t seconds) {
    const unsigned minutes = (seconds + 30) / 60;
    std::snprintf(out, size, "%uh %02um", minutes / 60, minutes % 60);
}
const char* logLabel(BatteryLogState state) {
    switch (state) {
    case BatteryLogState::Starting: return "CHECKING CARD";
    case BatteryLogState::NoCard: return "NO SD CARD";
    case BatteryLogState::Error: return "SD UNAVAILABLE";
    case BatteryLogState::Host: return "PAUSED / USB HOST";
    case BatteryLogState::Recording: return "RECORDING TO SD";
    case BatteryLogState::Waiting: return "WAITING FOR SAMPLE";
    }
    return "";
}
}

bool BatteryPage::hitHeader(Header header, int x, int y) {
    if (header == Header::Wardrive) return x >= 82 && x < 234 && y >= 0 && y < 17;
    const int left = header == Header::Sweep ? 174 : 108;
    const int right = header == Header::Sweep ? 247 : 179;
    return x >= left && x < right && y >= 15 && y < 36;
}

uint32_t BatteryPage::touch(int x, int y, const BatteryDetails& info) {
    if (!open_ || y < ButtonsY || y >= ButtonsY + ButtonHeight) return 0;
    if (x >= 8 && x < 156) {
        if (reviewId_) reviewId_ = 0;
        else open_ = false;
    } else if (x >= 164 && x < 312 && info.save != BatterySave::Pending) {
        if (reviewId_) {
            const uint32_t selected = reviewId_;
            reviewId_ = 0;
            if (selected == info.candidateId) return selected;
        } else reviewId_ = info.candidateId;
    }
    return 0;
}

void BatteryPage::render(Canvas& c, const BatteryDetails& info, bool spectrum) const {
    const auto& p = c.palette();
    c.clear();
    c.text(8, 5, spectrum ? "SPECTRUM / BATTERY" : "WARDRIVE / BATTERY", p.secondary);
    c.fillRect(8, 16, 304, 1, p.edge);
    theme::drawHeading(c, reviewId_ ? "USE THIS RUN?" : "BATTERY LOG");
    char label[48], elapsed[18];
    if (reviewId_) {
        duration(elapsed, sizeof(elapsed), info.candidateSeconds);
        std::snprintf(label, sizeof(label), "RUN %08u  /  %s", unsigned(reviewId_), elapsed);
        c.text(8, 61, label, p.accent);
        c.text(8, 87, "Use this run if the pack started full,", p.text);
        c.text(8, 102, "all power cables stayed unplugged, and", p.text);
        c.text(8, 117, "the unit shut down on battery.", p.text);
        c.text(8, 154, "This sets the runtime curve for this mode.", p.secondary);
    } else {
        c.text(8, 56, "VOLTAGE LOG", p.secondary);
        const char* log = logLabel(info.log);
        if (info.recordingId && info.log == BatteryLogState::Recording) {
            std::snprintf(label, sizeof(label), "%s / %08u", log, unsigned(info.recordingId));
            log = label;
        }
        c.text(8, 70, log, p.text);
        c.text(8, 94, "RUNTIME PROFILE", p.secondary);
        if (info.profileSeconds) {
            duration(elapsed, sizeof(elapsed), info.profileSeconds);
            std::snprintf(label, sizeof(label), "%s RUN / %s", elapsed,
                          info.usingProfile ? "PACK ETA IN USE" : "PACK CURVE SAVED");
            c.text(8, 108, label, p.text);
        } else c.text(8, 108, "GENERIC ESTIMATE", p.text);
        c.text(8, 132, "LAST QUALIFYING RUN", p.secondary);
        if (info.candidateId) {
            duration(elapsed, sizeof(elapsed), info.candidateSeconds);
            std::snprintf(label, sizeof(label), "%08u  /  %s", unsigned(info.candidateId), elapsed);
            c.text(8, 146, label, p.text);
        } else c.text(8, 146, "NONE TO REVIEW", p.text);
        const char* message = info.save == BatterySave::Pending ? "SAVING PROFILE" :
                              info.save == BatterySave::Saved ? "PACK PROFILE SAVED" :
                              info.save == BatterySave::Failed ? "COULD NOT APPLY / CHECK SD AND RUN" :
                              "CSV FILES  /battery/";
        c.text(8, 172, message, p.secondary);
    }
    theme::drawButton(c, 8, ButtonsY, 148, ButtonHeight, reviewId_ ? "CANCEL" : "BACK", true, false);
    const bool canUse = info.candidateId && (!reviewId_ || reviewId_ == info.candidateId) &&
                        info.save != BatterySave::Pending;
    theme::drawButton(c, 164, ButtonsY, 148, ButtonHeight, reviewId_ ? "USE RUN" : "REVIEW RUN", canUse, canUse);
}
} // namespace warhog::ui
