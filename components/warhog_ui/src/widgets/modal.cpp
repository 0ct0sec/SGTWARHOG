#include "warhog/modal.hpp"
#include "warhog/canvas.hpp"
#include "graphics/theme.hpp"
#include <cstring>

namespace warhog::ui {
namespace questions {
// Opening the instrument restarts the unit into the Spectrum image, which runs no
// survey, GPS reader or journal. WARDRIVE in its mode menu restarts it back.
const Question OpenSpectrum{
    "OPEN SPECTRUM?", "WARDRIVE STOPS",
    {"NOTHING IS LOGGED WHILE SPECTRUM IS OPEN.", "PICK WARDRIVE IN THE MENU TO SURVEY AGAIN."},
    "KEEP SCANNING", "OPEN SPECTRUM"};
const Question OpenFpv{
    "OPEN FPV VIDEO?", "WARDRIVE STOPS",
    {"NOTHING IS LOGGED WHILE FPV VIDEO IS OPEN.", "TAP BACK TO RETURN TO WARDRIVE."},
    "KEEP SCANNING", "OPEN VIDEO"};
// A picked network is plotted by the same image.
const Question OpenVision{
    "OPEN VISION?", "WARDRIVE STOPS",
    {"NOTHING IS LOGGED WHILE THE PLOT IS OPEN.", "PICK WARDRIVE IN THE MENU TO SURVEY AGAIN."},
    "KEEP SCANNING", "OPEN VISION"};
// Closing a changed settings draft. Nothing reaches the card until SAVE CHANGES.
const Question DiscardChanges{
    "DISCARD CHANGES?", "EDITS WILL BE LOST",
    {"YOUR LAST SAVED SETTINGS STAY IN USE.", nullptr},
    "KEEP EDITING", "DISCARD"};
// Removing a Wi-Fi profile from the draft. The sheet names the network.
const Question ForgetNetwork{
    "FORGET NETWORK?", nullptr,
    {"FORGET REMOVES THIS LOGIN FROM YOUR DRAFT.", "SAVE CHANGES TO APPLY."},
    "KEEP NETWORK", "FORGET"};
const Question* const All[] = {&OpenSpectrum, &OpenVision, &OpenFpv, &DiscardChanges, &ForgetNetwork};
const unsigned Count = sizeof(All) / sizeof(All[0]);
} // namespace questions

namespace {
// The two answers stand where every confirmation footer stands.
constexpr int ButtonY = 196, ButtonHeight = 40, ButtonWidth = 148, KeepX = 8, ProceedX = 164;
constexpr int CardX = 8, CardWidth = 304, CardBottom = ButtonY - 8, CardPad = 9;
constexpr int TextX = 18;
constexpr int SmallRow = 8, LargeRow = 14;
// The heading stands 22 rows above the card, under a rule and nine clear rows.
constexpr int HeadingAbove = 22, RuleAbove = 10;

struct Rows {
    int top, heading, card, subject, effect, detail[2];
};
// The card is as tall as the lines it holds and ends above the answers, so a short
// question leaves more of the page in view.
Rows arrange(const Question& q, bool subject) {
    Rows rows{};
    int height = 0;
    bool any = false, afterLarge = false, afterDetail = false;
    const auto place = [&](int& y, int rowHeight, bool detail) {
        // The subject stands a little apart from the lines that explain.
        if (any) height += afterLarge ? 8 : !detail ? 6 : afterDetail ? 5 : 9;
        y = height;
        height += rowHeight;
        any = true;
        afterLarge = rowHeight == LargeRow;
        afterDetail = detail;
    };
    if (subject) place(rows.subject, SmallRow, false);
    if (q.effect) place(rows.effect, LargeRow, false);
    for (int i = 0; i < 2; ++i)
        if (q.detail[i]) place(rows.detail[i], SmallRow, true);
    rows.card = CardBottom - height - 2 * CardPad;
    const int first = rows.card + CardPad;
    rows.subject += first;
    rows.effect += first;
    for (int& y : rows.detail) y += first;
    rows.heading = rows.card - HeadingAbove;
    rows.top = rows.heading - RuleAbove;
    return rows;
}
bool inside(int x, int y, int left) {
    return x >= left && x < left + ButtonWidth && y >= ButtonY && y < ButtonY + ButtonHeight;
}
} // namespace

void Modal::ask(const Question& question, std::string_view subject) {
    question_ = question;
    theme::fitPanelText(subject_, sizeof(subject_) - 1, subject);
    open_ = true;
}

int Modal::top() const {
    return open_ ? arrange(question_, subject_[0] != '\0').top : Height;
}

void Modal::render(Canvas& c, bool canProceed, const char* waiting) const {
    if (!open_) return;
    const auto& colors = c.palette();
    const auto rows = arrange(question_, subject_[0] != '\0');
    // The page that raised the question stays in view and reads as out of reach.
    c.shade(0, 0, Width, rows.top, colors.background);
    c.fillRect(0, rows.top, Width, Height - rows.top, colors.background);
    c.fillRect(0, rows.top, Width, 1, colors.edge);
    theme::drawHeading(c, question_.title, rows.heading);
    if (!canProceed && waiting && *waiting) {
        // An open square and the word, as the page chrome shows work in progress. A
        // heading that leaves no room for it goes without.
        const int x = Width - theme::Margin - int(std::strlen(waiting)) * 6;
        if (x - 10 >= TextX + theme::labelWidth(question_.title) + 12) {
            c.drawRect(x - 10, rows.heading + 5, 5, 5, colors.secondary);
            c.text(x, rows.heading + 4, waiting, colors.secondary);
        }
    }
    c.fillRect(CardX, rows.card, CardWidth, CardBottom - rows.card, colors.panel);
    if (subject_[0]) c.text(TextX, rows.subject, subject_, colors.text);
    if (question_.effect) theme::drawLabel(c, TextX, rows.effect, question_.effect, colors.text);
    for (int i = 0; i < 2; ++i)
        if (question_.detail[i]) c.text(TextX, rows.detail[i], question_.detail[i], colors.secondary);
    theme::drawButton(c, KeepX, ButtonY, ButtonWidth, ButtonHeight, question_.keep, true, true);
    theme::drawButton(c, ProceedX, ButtonY, ButtonWidth, ButtonHeight, question_.proceed, canProceed, false);
}

Modal::Answer Modal::touch(int x, int y, bool canProceed) {
    if (!open_) return Answer::None;
    if (inside(x, y, KeepX)) {
        open_ = false;
        return Answer::Keep;
    }
    if (canProceed && inside(x, y, ProceedX)) {
        open_ = false;
        return Answer::Proceed;
    }
    return Answer::None;
}
} // namespace warhog::ui
