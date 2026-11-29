#pragma once
#include <cstdint>
#include <string_view>

namespace warhog::ui {
class Canvas;

// Something the operator is asked before it happens. Every line is fixed wording.
struct Question {
    // The heading, ending in a question mark.
    const char* title;
    // What going ahead costs, lettered large. May be null.
    const char* effect;
    // Up to two small lines: the consequence, then the way back. Either may be null.
    const char* detail[2];
    // The answer that changes nothing. It carries the fill and sits on the left.
    const char* keep;
    // The answer that goes ahead. It is outlined and sits on the right.
    const char* proceed;
};

// Every question the product asks, in one place, so the wording is read together and
// the tests fit each one to the sheet.
namespace questions {
extern const Question OpenSpectrum, OpenVision, DiscardChanges, ForgetNetwork;
extern const Question* const All[];
extern const unsigned Count;
}

// A question sheet over the lower part of whatever page raised it. The page above the
// sheet is shaded and takes no taps. Only the two answers do, in the footer every
// confirmation uses, so a second tap where the first one landed answers nothing.
class Modal {
public:
    enum class Answer : uint8_t { None, Keep, Proceed };
    // The subject names what the question is about, such as a network. It is display
    // data and may be untrusted: it is copied, fitted to one row and never interpreted.
    // One longer than the row ends in two dots.
    void ask(const Question& question, std::string_view subject = {});
    void close() { open_ = false; }
    bool active() const { return open_; }
    // Draws over a finished frame. While going ahead is not possible the right answer
    // shows as unavailable and takes no tap; the left one always answers. The page's own
    // word for what is going on is under the shade then, so `waiting` puts it beside
    // the heading, where a page shows its activity.
    void render(Canvas& canvas, bool canProceed = true, const char* waiting = nullptr) const;
    // An answer closes the sheet. A tap anywhere else is taken and answers nothing.
    Answer touch(int x, int y, bool canProceed = true);
    // The first row the sheet covers, below the shaded page.
    int top() const;

private:
    Question question_{};
    // More than the 48 cells of a row, so that a longer subject is seen to be cut.
    char subject_[80]{};
    bool open_ = false;
};
} // namespace warhog::ui
