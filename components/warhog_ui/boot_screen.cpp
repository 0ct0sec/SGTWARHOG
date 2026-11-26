#include "warhog/boot_screen.hpp"
#include <algorithm>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr uint32_t TypeIntervalMs = 38;
constexpr uint32_t FinisherHoldMs = 680;
constexpr int Left = 16;
constexpr int BarCells = 46;
constexpr int SuffixColumn = 33;

// The two pieces share a character grid so the OS suffix can use the theme ink.
const char* const Banner[][2] = {
    {R"(            _)",                     R"(  ___    ____)"},
    {R"(           | |)",                    R"( / _ \  / ___|)"},
    {R"( _  _  _ _ | |__  ___  __ _  _ _)",  R"(| | | | \___ \)"},
    {R"(| || || '_|| '_ \/ _ \/ _` || '_|)",  R"(| |_| |  ___) |)"},
    {R"( \_,_||_|  |_.__/\___/\__,_||_|)", R"( \___/  |____/)"},
};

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
    int y = 46;
    for (const auto& row : Banner) {
        canvas.text(Left, y, row[0], ink.text);
        canvas.text(Left + SuffixColumn * 6, y, row[1], ink.accent);
        y += 8;
    }

    const char* command = mode_ == BootMode::Wardrive ? "urboarOS wardrive" : "urboarOS spectrum";
    const auto length = std::strlen(command);
    const auto elapsed = visible_ ? nowMs - firstVisibleMs_ : 0u;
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
