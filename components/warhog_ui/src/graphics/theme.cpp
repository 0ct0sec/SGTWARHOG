#include "graphics/theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace warhog::ui {
namespace {
// Double-size glyphs with a one-pixel letter gap fit the wide touch controls.
int largeAdvance(char ch) { return ch == ' ' ? 5 : 11; }
} // namespace

void theme::drawHeading(Canvas& c, const char* title, int y) {
    const auto& p = c.palette();
    c.fillRect(Margin, y, 3, 14, p.accent);
    c.fillRect(Margin + 3, y, 3, 2, p.accent);
    drawLabel(c, Margin + 10, y, title, p.text);
}

void theme::drawActivityMark(Canvas& c, int x, int y, ActivityMark mark, uint16_t ink) {
    switch (mark) {
        case ActivityMark::Running:
            for (int dy = -3; dy <= 3; ++dy)
                c.fillRect(x, y + 3 + dy, 7 - 2 * std::abs(dy), 1, ink);
            break;
        case ActivityMark::Paused:
            c.fillRect(x, y, 2, 7, ink);
            c.fillRect(x + 5, y, 2, 7, ink);
            break;
        case ActivityMark::Idle:
            c.drawRect(x, y, 7, 7, ink);
            break;
    }
}

int16_t batteryMinutesLeft(const warhog_battery_status_t& battery, bool usbHost) {
    if (!battery.millivolts || usbHost || battery.trend == WARHOG_BATTERY_TREND_RISING ||
        battery.trend == WARHOG_BATTERY_TREND_NO_SAMPLE) return -1;
    return battery.minutes_remaining;
}

void theme::drawBattery(Canvas& c, const warhog_battery_status_t& battery, bool usbHost,
                        int x, int y, bool stacked) {
    const auto& p = c.palette();
    const bool levelValid = battery.percent >= 0 && battery.percent <= 100;
    if (!stacked) {
        c.drawRect(x, y - 1, 17, 9, p.muted);
        c.fillRect(x + 17, y + 1, 2, 5, p.muted);
        if (levelValid) c.fillRect(x + 2, y + 1, (13 * battery.percent + 50) / 100, 5, p.muted);
        x += 22;
    }
    char level[8] = "--";
    if (levelValid) std::snprintf(level, sizeof(level), "~%d%%", int(battery.percent));
    c.text(x, y, level, p.muted);

    char voltage[8] = "-- V";
    if (battery.millivolts) {
        const unsigned centivolts = (unsigned(battery.millivolts) + 5) / 10;
        std::snprintf(voltage, sizeof(voltage), "%u.%02uV", centivolts / 100, centivolts % 100);
    }
    c.text(x + 33, y, voltage, p.text);

    const char* detail = usbHost ? "USB HOST" : "";
    char remaining[16];
    if (battery.trend == WARHOG_BATTERY_TREND_NO_SAMPLE) {
        if (battery.millivolts) detail = usbHost ? "USB V HELD" : "V HELD";
        else detail = usbHost ? "USB / NO V" : "NO SAMPLE";
    } else if (battery.millivolts) {
        const int minutes = batteryMinutesLeft(battery, usbHost);
        if (minutes >= 0) {
            if (minutes < 100) std::snprintf(remaining, sizeof(remaining), "~%dm LEFT", minutes);
            else if (minutes < 600) std::snprintf(remaining, sizeof(remaining), "~%dh%02d LEFT", minutes / 60, minutes % 60);
            else std::snprintf(remaining, sizeof(remaining), "~%dh LEFT", minutes / 60);
            detail = remaining;
        } else {
            switch (battery.trend) {
                case WARHOG_BATTERY_TREND_RISING: detail = usbHost ? "USB V UP" : "V RISING"; break;
                case WARHOG_BATTERY_TREND_FALLING: detail = usbHost ? "USB V DOWN" : "V FALLING"; break;
                case WARHOG_BATTERY_TREND_STEADY: detail = usbHost ? "USB V FLAT" : "V STEADY"; break;
                default: if (!usbHost) detail = "SAMPLING"; break;
            }
        }
    }
    c.text(stacked ? x : x + 69, stacked ? y + 9 : y, detail, p.secondary);
}

int theme::labelWidth(const char* label) {
    int width = 0;
    for (; *label; ++label) width += largeAdvance(*label);
    return width;
}
void theme::drawLabel(Canvas& c, int x, int y, const char* label, uint16_t ink) {
    for (; *label; ++label) {
        if (*label != ' ') {
            const char glyph[] = {*label, 0};
            c.text(x, y, glyph, ink, 2);
        }
        x += largeAdvance(*label);
    }
}
char theme::nextPanelGlyph(std::string_view text, size_t& at) {
    const auto lead = static_cast<unsigned char>(text[at++]);
    if (lead < 128) return lead >= 32 && lead < 127 ? static_cast<char>(lead) : '?';
    const size_t tail = lead >= 0xC2 && lead <= 0xDF ? 1 :
                        lead >= 0xE0 && lead <= 0xEF ? 2 :
                        lead >= 0xF0 && lead <= 0xF4 ? 3 : 0;
    if (!tail || tail > text.size() - at) return '?';
    const auto second = static_cast<unsigned char>(text[at]);
    if ((lead == 0xE0 && second < 0xA0) || (lead == 0xED && second >= 0xA0) ||
        (lead == 0xF0 && second < 0x90) || (lead == 0xF4 && second >= 0x90)) return '?';
    for (size_t i = 0; i < tail; ++i)
        if ((static_cast<unsigned char>(text[at + i]) & 0xC0) != 0x80) return '?';
    at += tail;
    return '?';
}
void theme::fitPanelText(char* line, size_t maxChars, std::string_view value) {
    size_t count = 0, at = 0;
    while (count < maxChars && at < value.size())
        line[count++] = nextPanelGlyph(value, at);
    if (at < value.size() && count >= 2) line[count-2] = line[count-1] = '.';
    line[count] = '\0';
}
void theme::drawText(Canvas& c, int x, int y, std::string_view value, int maxChars, uint16_t ink) {
    char line[Width / 6 + 1];
    const size_t limit = std::min<size_t>(maxChars > 0 ? maxChars : 0, sizeof(line) - 1);
    fitPanelText(line, limit, value);
    c.text(x, y, line, ink);
}

void theme::drawControlSurface(Canvas& c, int x, int y, int w, int h, bool enabled, bool primary) {
    const auto& p = c.palette();
    if (w < 7 || h < 7) return;
    if (!enabled) {
        c.fillRect(x, y, w, h, p.background);
        for (int dx = 3; dx < w - 3; dx += 8) {
            const int dash = std::min(4, w - 3 - dx);
            c.fillRect(x + dx, y, dash, 1, p.edge);
            c.fillRect(x + dx, y + h - 1, dash, 1, p.edge);
        }
        return;
    }
    // Opposite clipped corners distinguish a control from a rectangular readout.
    const auto face = primary ? p.accent : p.panel;
    c.fillRect(x, y + 3, w, h - 6, face);
    for (int dy = 0; dy < 3; ++dy) {
        const int cut = 3 - dy;
        c.fillRect(x + cut, y + dy, w - cut, 1, face);
        c.fillRect(x, y + h - 1 - dy, w - cut, 1, face);
    }
    if (primary) return;
    const int right = x + w - 1, bottom = y + h - 1;
    c.fillRect(x + 3, y, w - 3, 1, p.edge);
    c.fillRect(x, bottom, w - 3, 1, p.edge);
    c.fillRect(x, y + 3, 1, h - 3, p.edge);
    c.fillRect(right, y, 1, h - 3, p.edge);
    c.drawLine(x, y + 3, x + 3, y, p.edge);
    c.drawLine(right - 3, bottom, right, bottom - 3, p.edge);
}
void theme::drawButton(Canvas& c, int x, int y, int w, int h, const char* label,
                       bool enabled, bool primary, bool compact) {
    const auto& colors = c.palette();
    drawControlSurface(c, x, y, w, h, enabled, primary);
    const uint16_t ink = !enabled ? colors.muted : primary ? colors.onAccent : colors.text;
    const int width = labelWidth(label);
    // A large label keeps five pixels clear of each side. A wider one uses the small font.
    if (!compact && h >= 24 && width <= w-10) {
        drawLabel(c, x + (w - width)/2, y + (h - 14)/2, label, ink);
        return;
    }
    c.text(x + (w - int(std::strlen(label))*6)/2, y + (h - 8)/2, label, ink);
}
void theme::drawRail(Canvas& c, int y, const RailItem* items, int count) {
    const auto& p = c.palette();
    const int h = Height - y;
    const auto tabbed = [&](int i) { return i >= 0 && i < count && (items[i].active || !items[i].enabled); };
    for (int i = 0; i < count; ++i) {
        const RailItem& item = items[i];
        const int x = item.x, w = (i + 1 < count ? items[i + 1].x : Width) - x;
        c.fillRect(x, y, w, h, p.panel);
        c.fillRect(x, y, w, 1, p.edge);
        // A divider separates two plain cells. A tab on either side stands alone.
        if (x && !tabbed(i) && !tabbed(i - 1)) c.fillRect(x, y + 10, 1, h - 20, p.edge);
        const int width = labelWidth(item.label);
        const bool large = width <= w - 8;
        const int drawn = large ? width : int(std::strlen(item.label))*6;
        // The tab is inset three pixels, less where its label needs three clear pixels each side.
        const int inset = std::clamp((w - drawn)/2 - 3, 1, 3);
        if (item.active && item.activeHint) {
            drawStackedButton(c, x + inset, y + 4, w - 2*inset, h - 8, item.label, item.activeHint,
                              item.enabled, true, false);
            continue;
        }
        if (tabbed(i))
            drawControlSurface(c, x + inset, y + 4, w - 2*inset, h - 8, item.enabled, true);
        const uint16_t ink = !item.enabled ? p.muted : item.active ? p.onAccent : p.secondary;
        if (large) drawLabel(c, x + (w - width)/2, y + (h - 14)/2 + 1, item.label, ink);
        else c.text(x + (w - drawn)/2, y + (h - 8)/2 + 1, item.label, ink);
    }
}
void theme::drawStackedButton(Canvas& c, int x, int y, int w, int h, const char* large,
                              const char* small, bool enabled, bool primary, bool captionFirst) {
    const auto& colors = c.palette();
    drawControlSurface(c, x, y, w, h, enabled, primary);
    const uint16_t strong = !enabled ? colors.muted : primary ? colors.onAccent : colors.text;
    const uint16_t quiet = !enabled ? colors.muted : primary ? colors.onAccent : colors.secondary;
    // Fourteen rows of large glyphs, a four-row gap and eight rows of small text.
    const int top = y + (h - 26)/2;
    drawLabel(c, x + (w - labelWidth(large))/2, captionFirst ? top + 12 : top, large, strong);
    c.text(x + (w - int(std::strlen(small))*6)/2, captionFirst ? top : top + 18, small, quiet);
}
void theme::drawChevron(Canvas& c, int x, int y, uint16_t ink) {
    c.drawLine(x, y, x + 4, y + 4, ink);
    c.drawLine(x + 4, y + 4, x, y + 8, ink);
}
void theme::drawMessage(Canvas& c, int y, std::string_view message) {
    const auto& colors = c.palette();
    c.fillRect(8, y, 304, MessageHeight, colors.panel);
    c.fillRect(8, y, 2, MessageHeight, colors.accent);
    drawText(c, 15, y + 2, message, 49, colors.text);
}
void theme::drawBadge(Canvas& c, int right, int y, const char* label) {
    const auto& colors = c.palette();
    // Three clear columns either side of the glyphs. The last glyph carries its own gap.
    const int width = int(std::strlen(label))*6 + 5;
    c.fillRect(right - width, y, width, 11, colors.accent);
    c.text(right - width + 3, y + 2, label, colors.onAccent);
}
void theme::drawMeter(Canvas& c, int x, int y, int w, unsigned percent, bool known) {
    const auto& colors = c.palette();
    c.drawRect(x, y, w, 6, colors.edge);
    if (known) c.fillRect(x + 1, y + 1, (w - 2)*int(std::min(percent, 100u))/100, 4, colors.accent);
}
} // namespace warhog::ui
