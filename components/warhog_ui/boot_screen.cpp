#include "warhog/boot_screen.hpp"
#include "warhog/urboar_logo.hpp"
#include "ui_theme.hpp"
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

void drawWordmark(Canvas& canvas) {
    constexpr char name[] = "urboarOS";
    constexpr int scale = 5, advance = 5 * scale + 3;
    for (int i = 0; name[i]; ++i) {
        const char glyph[] = {name[i], 0};
        canvas.text(Left + i * advance, 52, glyph, i < 6 ? canvas.palette().text : canvas.palette().accent, scale);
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

void BootScreen::render(Canvas& canvas, BootStatus status, uint32_t nowMs, bool reducedMotion) {
    const auto& ink = canvas.palette();
    canvas.clear();
    const auto elapsed = visible_ ? nowMs - firstVisibleMs_ : 0u;
    const auto motionMs = reducedMotion ? 0u : elapsed;
    const auto angle = uint16_t((motionMs % RevolutionMs) * 65536u / RevolutionMs);
    drawUrboarLogo(canvas, 274, 64, motionMs / ChewFrameMs, angle, ink.text);
    drawWordmark(canvas);

    const char* command = mode_ == BootMode::Wardrive ? "urboarOS wardrive" : "urboarOS spectrum";
    const auto length = std::strlen(command);
    // The shell is already there on frame one. Only type the mode argument,
    // and finish it immediately if the hardware reports a terminal result.
    const auto typed = reducedMotion || status.result != BootResult::Working ? length :
        std::min<size_t>(length, sizeof("urboarOS ") - 1 + elapsed / TypeIntervalMs);
    char prefix[sizeof("urboarOS spectrum")]{};
    std::memcpy(prefix, command, typed);
    canvas.text(Left, 110, "$", ink.accent, 2);
    canvas.text(Left + 24, 110, prefix, ink.text, 2);
    if (typed < length)
        canvas.fillRect(Left + 24 + int(typed)*12, 111, 10, 12, ink.accent);

    // Give the current operation its own full-width line on the LCD.
    constexpr int panelTop = 148;
    canvas.fillRect(0, panelTop, Width, Height - panelTop, ink.panel);
    canvas.fillRect(0, panelTop, Width, 1, ink.edge);
    constexpr int lineWidth = Right - Left;
    const char* line = status.line ? status.line : "";
    if (theme::labelWidth(line) <= lineWidth)
        theme::drawLabel(canvas, Left, 166, line, ink.text);
    else
        theme::drawText(canvas, Left, 169, line, lineWidth / 6, ink.text);

    // A gap at each quarter keeps the scale readable on both palettes.
    // Within a quarter even a one-percent journal update moves the fill.
    const unsigned progress = std::min(status.progress, 100u);
    constexpr int railWidth = 224;
    constexpr int railY = 202;
    theme::drawMeter(canvas, Left, railY, railWidth, progress, true);
    for (int quarter = 1; quarter < 4; ++quarter)
        canvas.fillRect(Left + quarter * railWidth / 4 - 1, railY, 2, 6, ink.panel);
    if (const char* label = terminalLabel(status.result)) {
        const int width = theme::labelWidth(label) + 8;
        canvas.fillRect(Right - width, railY - 7, width, 20, ink.accent);
        theme::drawLabel(canvas, Right - width + 4, railY - 4, label, ink.onAccent);
    } else {
        char percent[sizeof("100%")];
        const int digits = std::snprintf(percent, sizeof(percent), "%u%%", progress);
        canvas.text(Right - digits * 12, railY - 4, percent, ink.secondary, 2);
    }
    renderedResult_ = status.result;
    if (status.result != BootResult::Working)
        std::snprintf(renderedLine_.data(), renderedLine_.size(), "%s", line);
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
