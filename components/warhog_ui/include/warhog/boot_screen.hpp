#pragma once
#include "warhog/canvas.hpp"
#include <array>
#include <cstdint>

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
    void updateLog(uint32_t nowMs, bool animate);
    void drawLog(Canvas& canvas) const;

    // Eight fitted lines. The panel shows the latest four; older ones leave the top.
    static constexpr uint8_t LogKeep = 8;

    BootMode mode_;
    bool visible_ = false;
    uint8_t logHead_ = 0, logSize_ = 0;
    uint32_t firstVisibleMs_ = 0, terminalSinceMs_ = 0;
    uint32_t lastLogMs_ = 0, scrollRemainingMs_ = 0;
    BootResult renderedResult_ = BootResult::Working, visibleResult_ = BootResult::Working;
    // The caller may reuse its status text as soon as rendering finishes.
    using StatusLine = std::array<char, (Width - 32) / 6 + 1>;
    StatusLine renderedLine_{}, visibleLine_{};
    std::array<StatusLine, LogKeep> log_{};
};
} // namespace warhog::ui
