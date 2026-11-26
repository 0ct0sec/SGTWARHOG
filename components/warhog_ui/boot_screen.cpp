#include "warhog/boot_screen.hpp"
#include "warhog/urboar_logo.hpp"
#include <algorithm>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr uint32_t TypeIntervalMs = 38;
constexpr uint32_t FinisherHoldMs = 680;
constexpr uint32_t ChewFrameMs = 128;
constexpr uint32_t RevolutionMs = 10 * UrboarLogoFrameCount * ChewFrameMs;
constexpr int Left = 16;
constexpr int BarCells = 46;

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

const char* mark(BootResult result) {
    switch (result) {
    case BootResult::Ready:   return "[ OK ]";
    case BootResult::Limited: return "[WARN]";
    case BootResult::Failed:  return "[FAIL]";
    case BootResult::Working: return "[ .. ]";
    }
    return "";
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

    // Only hardware and storage milestones fill the bar. Typing has its own clock.
    const auto filled = std::min(status.progress, 100u) * BarCells / 100;
    char bar[BarCells + 1]{};
    std::memset(bar, '#', filled);
    canvas.text(Left, 158, "[", ink.secondary);
    canvas.text(Left + 6, 158, bar, ink.accent);
    std::memset(bar, '.', BarCells - filled);
    bar[BarCells - filled] = '\0';
    canvas.text(Left + 6 + int(filled)*6, 158, bar, ink.muted);
    canvas.text(Left + 6*(BarCells + 1), 158, "]", ink.secondary);

    canvas.text(Left, 180, mark(status.result),
                status.result == BootResult::Working ? ink.muted : ink.accent);
    canvas.text(Left + 48, 180, status.line, ink.text);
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
