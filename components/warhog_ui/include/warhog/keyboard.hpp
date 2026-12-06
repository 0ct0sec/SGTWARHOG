#pragma once
#include "warhog/canvas.hpp"
#include <cstddef>
#include <string>

namespace warhog::ui {
// Pancetta's 320x240 keyboard, hosted by the same release-only touch owner as Ui.
// Limits count bytes (SSID/password/API limits do too), not displayed glyphs.
class SoftKeyboard {
public:
    enum class Result { None, Accepted, Cancelled };
    void start(const char* title, const std::string& initial, size_t limit,
               bool secret = false, char disabledKey = '\0');
    bool active() const { return active_; }
    Result touch(int x, int y);
    void render(Canvas& canvas) const;
    // Read after Accepted, before stop/start. Edits never mutate the input string.
    const std::string& value() const { return draft_; }
    void stop();
private:
    bool canAppend(char ch) const { return draft_.size() < limit_ && ch != disabledKey_; }
    void append(char ch);
    void backspace();
    bool active_ = false, secret_ = false, revealed_ = false;
    char disabledKey_ = '\0';
    unsigned page_ = 0;
    size_t limit_ = 0;
    std::string title_, draft_;
};
} // namespace warhog::ui
