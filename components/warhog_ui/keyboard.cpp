#include "warhog/keyboard.hpp"
#include "ui_theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
// These rows and dimensions match HamletPancettaPIG's shared 320x240 keyboard.
constexpr const char* Letters[] = {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM_"};
constexpr const char* Symbols[] = {"!@#$%^&*()", "-_+={}[]|\\", ":;\"'<>,.?", "/~`"};
constexpr int Pad = 6, Gap = 3, KeyY = 40, RowHeight = 37, KeyWidth = 28;
constexpr int CommandY = 200, CommandUnits[] = {2, 2, 4, 2, 2};
constexpr int CommandUnitWidth = 24, RevealX = 266, RevealWidth = 50;
using namespace theme;

bool inside(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}
char keyCharacter(char ch, unsigned page, int row) {
    return page == 0 && row > 0 && ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch + ('a' - 'A')) : ch;
}
// Return one complete valid UTF-8 code point, or one byte for invalid input.
// Preserving unsupported imported bytes lets a user repair a field with BKSP.
size_t glyphBytes(const std::string& text, size_t at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    const size_t n = lead >= 0xC2 && lead <= 0xDF ? 2 :
                     lead >= 0xE0 && lead <= 0xEF ? 3 :
                     lead >= 0xF0 && lead <= 0xF4 ? 4 : 1;
    if (at + n > text.size()) return 1;
    for (size_t i = 1; i < n; ++i)
        if ((static_cast<unsigned char>(text[at + i]) & 0xC0) != 0x80) return 1;
    if (n >= 3) {
        const auto second = static_cast<unsigned char>(text[at + 1]);
        if ((lead == 0xE0 && second < 0xA0) || (lead == 0xED && second >= 0xA0) ||
            (lead == 0xF0 && second < 0x90) || (lead == 0xF4 && second >= 0x90)) return 1;
    }
    return n;
}
std::string glyphPreview(const std::string& text, bool masked) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size();) {
        const size_t n = glyphBytes(text, i);
        const auto ch = static_cast<unsigned char>(text[i]);
        out += masked ? '*' : n == 1 && ch >= 32 && ch < 127 ? static_cast<char>(ch) : '?';
        i += n;
    }
    return out;
}
void centered(Canvas& c, int x, int y, int w, int h, const char* label, uint16_t color, int scale) {
    c.text(x + (w - static_cast<int>(std::strlen(label)) * 6 * scale) / 2,
           y + (h - 8 * scale) / 2, label, color, scale);
}
void keyFrame(Canvas& c, int x, int y, int w, int h) {
    c.fillRect(x, y, w, h, c.palette().panel);
    c.drawRect(x, y, w, h, c.palette().edge);
}
} // namespace

void SoftKeyboard::start(const char* title, const std::string& initial, size_t limit, bool secret) {
    // Copy first: a caller may reopen the value() from a previously accepted edit.
    std::string next = initial;
    size_t end = 0;
    while (end < next.size()) {
        const size_t n = glyphBytes(next, end);
        if (end > limit || n > limit - end) break;
        end += n;
    }
    next.resize(end);
    stop();
    draft_ = std::move(next);
    limit_ = limit;
    secret_ = secret;
    if (title && title[0]) {
        size_t n = 0;
        while (n < 47 && title[n]) ++n;
        title_.assign(title, n);
    } else title_ = "INPUT";
    active_ = true;
}
void SoftKeyboard::stop() {
    std::fill(draft_.begin(), draft_.end(), '\0');
    draft_.clear();
    title_.clear();
    active_ = secret_ = revealed_ = false;
    page_ = 0;
    limit_ = 0;
}
void SoftKeyboard::append(char ch) {
    if (draft_.size() < limit_) draft_ += ch;
}
void SoftKeyboard::backspace() {
    size_t previous = 0;
    for (size_t i = 0; i < draft_.size();) {
        previous = i;
        i += glyphBytes(draft_, i);
    }
    std::fill(draft_.begin() + static_cast<std::string::difference_type>(previous), draft_.end(), '\0');
    draft_.resize(previous);
}
SoftKeyboard::Result SoftKeyboard::touch(int x, int y) {
    if (!active_ || !inside(x, y, 0, 0, Width, Height)) return Result::None;
    if (secret_ && inside(x, y, RevealX, 0, RevealWidth, 20)) {
        revealed_ = !revealed_;
        return Result::None;
    }
    for (int row = 0; row < 4; ++row) {
        const char* keys = page_ == 2 ? Symbols[row] : Letters[row];
        const int n = static_cast<int>(std::strlen(keys));
        const int left = (Width - (n * KeyWidth + (n - 1) * Gap)) / 2;
        for (int i = 0; i < n; ++i) {
            if (inside(x, y, left + i * (KeyWidth + Gap), KeyY + row * (RowHeight + Gap), KeyWidth, RowHeight)) {
                append(keyCharacter(keys[i], page_, row));
                return Result::None;
            }
        }
    }
    int left = Pad;
    for (int i = 0; i < 5; ++i) {
        const int w = CommandUnits[i] * CommandUnitWidth;
        if (inside(x, y, left, CommandY, w, RowHeight)) {
            switch (i) {
                case 0: page_ = (page_ + 1) % 3; break;
                case 1: backspace(); break;
                case 2: append(' '); break;
                case 3: active_ = false; revealed_ = false; return Result::Accepted;
                case 4: stop(); return Result::Cancelled;
            }
            return Result::None;
        }
        left += w + Gap;
    }
    return Result::None;
}
void SoftKeyboard::render(Canvas& c) const {
    const auto& colors = c.palette();
    if (!active_) return;
    c.clear();
    char count[48];
    std::snprintf(count, sizeof(count), "%zu/%zu B", draft_.size(), limit_);
    const int right = secret_ ? RevealX - 6 : Width - Pad;
    const int countX = right - static_cast<int>(std::strlen(count)) * 6;
    const size_t titleCells = countX > Pad + 6 ? static_cast<size_t>((countX - Pad - 6) / 6) : 0;
    std::string heading = glyphPreview(title_, false);
    if (heading.size() > titleCells) heading.resize(titleCells);
    c.text(Pad, 6, heading.c_str());
    c.text(countX, 6, count, colors.secondary);
    if (secret_) {
        keyFrame(c, RevealX, 0, RevealWidth, 20);
        centered(c, RevealX, 0, RevealWidth, 20, revealed_ ? "HIDE" : "SHOW", colors.accent, 1);
    }
    // Keep the insertion tail and a steady caret visible. Non-ASCII imported
    // code points render as one '?' because the native panel font is ASCII.
    std::string preview = glyphPreview(draft_, secret_ && !revealed_);
    constexpr size_t Visible = 24;
    const bool scrolled = preview.size() > Visible;
    if (scrolled) preview.erase(0, preview.size() - (Visible - 1));
    const int textX = scrolled ? 20 : 8;
    keyFrame(c, 4, 20, Width - 8, 20);
    if (scrolled) {
        c.drawLine(8, 29, 15, 29, colors.accent);
        c.drawLine(8, 29, 11, 26, colors.accent);
        c.drawLine(8, 29, 11, 32, colors.accent);
    }
    c.text(textX, 22, preview.c_str(), colors.text, 2);
    const int caretX = textX + static_cast<int>(preview.size()) * 12;
    c.fillRect(caretX, 35, 8, 2, colors.accent);
    if (draft_.size() >= limit_) c.drawLine(caretX, 33, caretX + 7, 33, colors.accent);
    for (int row = 0; row < 4; ++row) {
        const char* keys = page_ == 2 ? Symbols[row] : Letters[row];
        const int n = static_cast<int>(std::strlen(keys));
        const int left = (Width - (n * KeyWidth + (n - 1) * Gap)) / 2;
        for (int i = 0; i < n; ++i) {
            const int x = left + i * (KeyWidth + Gap), y = KeyY + row * (RowHeight + Gap);
            keyFrame(c, x, y, KeyWidth, RowHeight);
            const char label[] = {keyCharacter(keys[i], page_, row), '\0'};
            centered(c, x, y, KeyWidth, RowHeight, label, colors.text, 2);
        }
    }
    const char* labels[] = {page_ == 0 ? "ABC" : page_ == 1 ? "!@#" : "abc", "BKSP", "SPACE", "OK", "CANCEL"};
    c.fillRect(Pad, CommandY - 2, Width - 2 * Pad, 1, colors.edge);
    int left = Pad;
    for (int i = 0; i < 5; ++i) {
        const int w = CommandUnits[i] * CommandUnitWidth;
        const bool highlight = i == 3 || (i == 0 && page_ != 0);
        keyFrame(c, left, CommandY, w, RowHeight);
        if (highlight) c.fillRect(left, CommandY, w, RowHeight, colors.accent);
        centered(c, left, CommandY, w, RowHeight, labels[i], highlight ? colors.onAccent : colors.accent, 1);
        left += w + Gap;
    }
}
} // namespace warhog::ui
