#include "warhog/boot_screen.hpp"
#include "warhog/urboar_logo.hpp"
#include "ui_theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr uint32_t TypeIntervalMs = 38;
constexpr uint32_t FinisherHoldMs = 680;
constexpr uint32_t ChewFrameMs = 128;
constexpr uint32_t RevolutionMs = 10 * UrboarLogoFrameCount * ChewFrameMs;
constexpr int Left = 16;
constexpr int Right = Width - Left;

void drawWordmark(Canvas& canvas) {
    constexpr char name[] = "urboarOS";
    constexpr int length = sizeof(name) - 1;
    constexpr int columns = length * 6 - 1; // No trailing character spacing.
    // Map the native glyph grid to the previous banner's visible footprint.
    constexpr auto xEdge = [](int column) { return 18 + (column * 207 + columns / 2) / columns; };
    constexpr auto yEdge = [](int row) { return 52 + (row * 34 + 3) / 7; };
    for (int i = 0; i < length; ++i) {
        const auto color = i < 6 ? canvas.palette().text : canvas.palette().accent;
        for (int col = 0; col < 5; ++col) {
            const auto bits = fontColumn(name[i], col);
            const int column = i * 6 + col;
            const int x = xEdge(column);
            for (int row = 0; row < 7; ++row) {
                if (bits & (1u << row)) {
                    const int y = yEdge(row);
                    canvas.fillRect(x, y, xEdge(column + 1) - x, yEdge(row + 1) - y, color);
                }
            }
        }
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
    drawUrboarLogo(canvas, 272, 64, motionMs / ChewFrameMs, angle, ink.text);
    drawWordmark(canvas);

    const char* command = mode_ == BootMode::Wardrive ? "urboarOS wardrive" : "urboarOS spectrum";
    const auto length = std::strlen(command);
    const auto typed = reducedMotion ? length : std::min<size_t>(length, elapsed / TypeIntervalMs);
    char prefix[sizeof("urboarOS spectrum")]{};
    std::memcpy(prefix, command, typed);
    canvas.text(Left, 110, "$", ink.accent, 2);
    canvas.text(Left + 24, 110, prefix, ink.text, 2);
    if (typed < length)
        canvas.fillRect(Left + 24 + int(typed)*12, 111, 10, 12, ink.accent);

    // Reserve space for "100%" even when the current result tag is shorter.
    constexpr int lineWidth = Right - Left - 48 - 8;
    const char* line = status.line ? status.line : "";
    if (theme::labelWidth(line) <= lineWidth)
        theme::drawLabel(canvas, Left, 157, line, ink.text);
    else
        theme::drawText(canvas, Left, 160, line, lineWidth / 6, ink.text);
    const unsigned progress = std::min(status.progress, 100u);
    if (const char* label = terminalLabel(status.result)) {
        theme::drawBadge(canvas, Right, 159, label);
    } else {
        char percent[sizeof("100%")];
        const int length = std::snprintf(percent, sizeof(percent), "%u%%", progress);
        canvas.text(Right - length * 12, 157, percent, ink.secondary, 2);
    }

    // Only hardware and storage milestones fill the bar. Typing has its own clock.
    constexpr int cell = 12;
    constexpr int cells = (Right - Left) / cell - 2;
    const int filled = progress * cells / 100;
    canvas.text(Left, 180, "[", ink.secondary, 2);
    for (int i = 0; i < cells; ++i) {
        const int x = Left + (i + 1) * cell;
        if (i < filled)
            canvas.fillRect(x, 183, cell - 2, 8, ink.accent);
        else
            canvas.fillRect(x + 4, 186, 2, 2, ink.muted);
    }
    canvas.text(Right - cell, 180, "]", ink.secondary, 2);
    renderedResult_ = typed == length ? status.result : BootResult::Working;
}

bool BootScreen::presented(uint32_t nowMs) {
    if (!visible_) {
        visible_ = true;
        firstVisibleMs_ = nowMs;
    }
    if (visibleResult_ != renderedResult_) {
        visibleResult_ = renderedResult_;
        terminalSinceMs_ = nowMs;
    }
    return visibleResult_ != BootResult::Working && nowMs - terminalSinceMs_ >= FinisherHoldMs;
}
} // namespace warhog::ui
