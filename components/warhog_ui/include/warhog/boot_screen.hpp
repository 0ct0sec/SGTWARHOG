#pragma once
#include "warhog/ui.hpp"
#include <array>

namespace warhog::ui {
enum class BootMode { Wardrive, Spectrum };
enum class BootResult { Working, Ready, Limited, Failed };

struct BootStatus {
    const char* line = "";
    unsigned progress = 0;
    BootResult result = BootResult::Working;
};

class BootScreen {
public:
    explicit BootScreen(BootMode mode) : mode_(mode) {}
    void render(Canvas& canvas, BootStatus status, uint32_t nowMs, bool reducedMotion);
    // Acknowledge a successful, lit LCD frame. True hands the screen to the app.
    bool presented(uint32_t nowMs);
private:
    BootMode mode_;
    bool visible_ = false;
    uint32_t firstVisibleMs_ = 0, terminalSinceMs_ = 0;
    BootResult renderedResult_ = BootResult::Working, visibleResult_ = BootResult::Working;
    // The caller may reuse its status text as soon as rendering finishes.
    using StatusLine = std::array<char, (Width - 32) / 6 + 1>;
    StatusLine renderedLine_{}, visibleLine_{};
};
} // namespace warhog::ui
