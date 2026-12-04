#include "warhog/boot_screen.hpp"
#include "warhog/urboar_logo.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr uint32_t TypeIntervalMs = 38;
constexpr uint32_t ReadyHoldMs = 320;
constexpr uint32_t FaultHoldMs = 1600;
constexpr uint32_t ChewFrameMs = 128;
constexpr uint32_t RevolutionMs = 10 * UrboarLogoFrameCount * ChewFrameMs;
constexpr int Left = 16;
constexpr int Right = Width - Left;
// Four rows of the panel font. Ten pixels of pitch leaves two clear pixels under an 8px cell.
constexpr int LogRows = 4;
constexpr int LogPitch = 10;
constexpr int LogY = 174;
constexpr uint32_t ScrollMs = 200;
constexpr int MeterY = 220;
constexpr int PanelY = 149;
constexpr int PanelH = 83;

void drawWordmark(Canvas& canvas) {
    constexpr char name[] = "urboarOS";
    constexpr int scale = 5, advance = 5 * scale + 3;
    for (int i = 0; name[i]; ++i) {
        const char glyph[] = {name[i], 0};
        canvas.text(91 + i * advance, 43, glyph, i < 6 ? canvas.palette().text : canvas.palette().accent, scale);
    }
}

const char* terminalLabel(BootResult result) {
    switch (result) {
    case BootResult::Ready:   return "OK";
    case BootResult::Limited: return "WARN";
    case BootResult::Failed:  return "FAIL";
    case BootResult::Working: break;
    }
    return nullptr;
}
} // namespace

void BootScreen::updateLog(uint32_t nowMs, bool animate) {
    scrollRemainingMs_ -= std::min(scrollRemainingMs_, nowMs - lastLogMs_);
    lastLogMs_ = nowMs;
    if (!animate) scrollRemainingMs_ = 0;

    if (renderedLine_[0] == '\0') return;
    if (logSize_) {
        const auto& latest = log_[(logHead_ + LogKeep - 1) % LogKeep];
        if (std::strcmp(latest.data(), renderedLine_.data()) == 0) return;
        if (animate)
            scrollRemainingMs_ = std::min(scrollRemainingMs_ + ScrollMs, LogRows * ScrollMs);
    }
    log_[logHead_] = renderedLine_;
    logHead_ = (logHead_ + 1) % LogKeep;
    if (logSize_ < LogKeep) ++logSize_;
}

void BootScreen::drawLog(Canvas& canvas) const {
    const auto& ink = canvas.palette();
    Clipped clip(canvas, 8, LogY, Width - 16, LogRows * LogPitch);
    const int offset = (scrollRemainingMs_ * LogPitch + ScrollMs - 1) / ScrollMs;
    for (uint8_t age = 0; age < logSize_; ++age) {
        const int top = LogY + (LogRows - 1 - int(age)) * LogPitch + offset;
        if (top + 8 <= LogY || top >= LogY + LogRows * LogPitch) continue;
        const char* text = log_[(logHead_ + LogKeep - 1 - age) % LogKeep].data();
        canvas.text(Left, top, text, age == 0 ? ink.text : ink.secondary);
    }
}

void BootScreen::render(Canvas& canvas, BootStatus status, uint32_t nowMs, bool reducedMotion) {
    const auto& ink = canvas.palette();
    canvas.clear();
    const auto elapsed = visible_ ? nowMs - firstVisibleMs_ : 0u;
    const auto motionMs = reducedMotion ? 0u : elapsed;
    const auto angle = uint16_t((motionMs % RevolutionMs) * 65536u / RevolutionMs);
    theme::drawControlSurface(canvas, 8, 22, 76, 76, true, true);
    drawUrboarLogo(canvas, 46, 60, motionMs / ChewFrameMs, angle, ink.onAccent);
    drawWordmark(canvas);

    static_assert(sizeof("wardrive init") == sizeof("spectrum init"));
    const char* command = mode_ == BootMode::Wardrive ? "wardrive init" : "spectrum init";
    const auto length = std::strlen(command);
    // The prompt is already on screen. Type the command, and finish it at once
    // when motion is reduced or the hardware reports a terminal result.
    const auto typedCount = reducedMotion || status.result != BootResult::Working ? length :
        std::min(length, size_t(elapsed / TypeIntervalMs));
    char typed[sizeof("wardrive init")]{};
    std::memcpy(typed, command, typedCount);
    canvas.fillRect(8, 109, Width - 16, 35, ink.panel);
    canvas.fillRect(8, 109, 3, 35, ink.accent);
    canvas.text(Left + 2, 119, "$", ink.accent, 2);
    canvas.text(Left + 24, 119, typed, ink.text, 2);
    if (typedCount < length)
        canvas.fillRect(Left + 24 + int(typedCount) * 12, 120, 10, 12, ink.accent);

    // Even a partial failure retains both its actual progress and its result.
    canvas.fillRect(8, PanelY, Width - 16, PanelH, ink.panel);
    const unsigned progress = std::min(status.progress, 100u);
    char percent[sizeof("100%")];
    const int digits = std::snprintf(percent, sizeof(percent), "%u%%", progress);
    canvas.text(Right - digits * 12, 155, percent, ink.text, 2);
    if (const char* label = terminalLabel(status.result)) {
        theme::drawBadge(canvas, Left + int(std::strlen(label)) * 6 + 5, 157, label);
    } else {
        canvas.text(Left, 159, "STARTUP", ink.secondary);
    }
    theme::fitPanelText(renderedLine_.data(), renderedLine_.size() - 1, status.line ? status.line : "");
    updateLog(nowMs, visible_ && !reducedMotion && status.result == BootResult::Working);
    drawLog(canvas);

    // One continuous fill, so a one-percent step stays visible on both palettes.
    theme::drawMeter(canvas, Left, MeterY, Right - Left, progress, true);
    renderedResult_ = status.result;
}

bool BootScreen::presented(uint32_t nowMs) {
    if (!visible_) {
        visible_ = true;
        firstVisibleMs_ = nowMs;
    }
    if (visibleResult_ != renderedResult_ ||
        (renderedResult_ != BootResult::Working && std::strcmp(visibleLine_.data(), renderedLine_.data()) != 0)) {
        visibleResult_ = renderedResult_;
        visibleLine_ = renderedLine_;
        terminalSinceMs_ = nowMs;
    }
    const auto hold = visibleResult_ == BootResult::Ready ? ReadyHoldMs : FaultHoldMs;
    return visibleResult_ != BootResult::Working && nowMs - terminalSinceMs_ >= hold;
}
} // namespace warhog::ui
