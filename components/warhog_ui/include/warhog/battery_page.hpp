#pragma once

#include "warhog/battery_details.hpp"
#include "warhog/canvas.hpp"
#include "warhog_battery.h"

namespace warhog::ui {
using warhog::BatteryDetails;
using warhog::BatteryLogState;
using warhog::BatterySave;

class BatteryPage {
public:
    enum class Header { Wardrive, Spectrum, Sweep };
    static bool hitHeader(Header header, int x, int y);
    bool active() const { return open_; }
    void open() { open_ = true; reviewId_ = 0; }
    // Returns the exact reviewed session ID on confirmation.
    uint32_t touch(int x, int y, const BatteryDetails& info);
    void render(Canvas& canvas, const BatteryDetails& info, bool spectrum,
                const warhog_battery_status_t& battery, bool usbHost) const;
private:
    bool canReview(const BatteryDetails& info) const;
    bool open_ = false;
    uint32_t reviewId_ = 0;
};
} // namespace warhog::ui
