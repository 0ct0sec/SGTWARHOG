#include "warhog/settings.hpp"
#include "ui_theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
using namespace theme;
constexpr int FooterY = 196, FooterHeight = 40;
constexpr int HomeCardHeight = 40, HomeSwitchY = 104, DisplayRowY = 146, DisplayRowHeight = 33;
constexpr int PaletteY = 66, BrightnessY = 131, DisplayControlHeight = 40;
bool hit(int x, int y, int left, int top, int width, int height = 32) {
    return x >= left && x < left + width && y >= top && y < top + height;
}
void text(Canvas& c, int x, int y, const std::string& value, size_t limit = 48) {
    std::string line = value.substr(0, limit);
    for (char& ch : line) if (static_cast<unsigned char>(ch) < 32 || static_cast<unsigned char>(ch) > 126) ch = '?';
    if (value.size() > limit && limit > 2) line.replace(limit - 2, 2, "..");
    c.text(x, y, line.c_str());
}
void button(Canvas& c, int x, int y, int w, const char* label, bool enabled = true,
            bool primary = false, int h = FooterHeight) {
    theme::drawButton(c, x, y, w, h, label, enabled, primary);
}
void chevron(Canvas& c, int x, int y) {
    c.drawLine(x, y, x + 4, y + 4, c.palette().accent);
    c.drawLine(x + 4, y + 4, x, y + 8, c.palette().accent);
}
void switchMark(Canvas& c, int x, int y, bool on) {
    const auto& colors = c.palette();
    c.drawRect(x, y, 21, 11, on ? colors.accent : colors.secondary);
    c.fillRect(x + (on ? 12 : 2), y + 2, 7, 7, on ? colors.accent : colors.secondary);
}
void switchRow(Canvas& c, int x, int w, const char* label, bool on) {
    c.fillRect(x,128,w,28,c.palette().panel);
    c.text(x+8,138,label);
    c.text(x+w-54,138,on ? "ON" : "OFF",c.palette().secondary);
    switchMark(c,x+w-29,136,on);
}
void card(Canvas& c, int x, int y, const char* label, const char* value) {
    const auto& colors = c.palette();
    c.fillRect(x, y, 148, HomeCardHeight, colors.panel);
    c.text(x + 10, y + 5, label, colors.secondary);
    c.text(x + 10, y + 20, value, colors.accent, 2);
}
void field(Canvas& c, int y, const char* label, const std::string& value) {
    c.fillRect(8, y, 304, 32, c.palette().panel);
    c.text(16, y + 5, label, c.palette().secondary);
    text(c, 16, y + 18, value, 46);
    chevron(c, 298, y + 12);
}
bool same(const WifiProfile& a, const WifiProfile& b) {
    return a.ssid == b.ssid && a.password == b.password && a.hidden == b.hidden;
}
bool same(const Config& a, const Config& b) {
    return a.activeWifi == b.activeWifi && a.apiName == b.apiName && a.apiToken == b.apiToken &&
           a.country == b.country && a.gpsBaud == b.gpsBaud && a.brightness == b.brightness &&
           a.screenTimeoutSeconds == b.screenTimeoutSeconds && a.daylight == b.daylight &&
           a.ddc == b.ddc && a.autoSync == b.autoSync && a.donate == b.donate &&
           a.reducedMotion == b.reducedMotion && a.wifiNetworks.size() == b.wifiNetworks.size() &&
           std::equal(a.wifiNetworks.begin(), a.wifiNetworks.end(), b.wifiNetworks.begin(),
                      [](const WifiProfile& left, const WifiProfile& right) { return same(left, right); });
}
bool profileValid(const WifiProfile& p, std::string& error) {
    if (p.ssid.empty() || p.ssid.size() > 32) { error = "SSID REQUIRED / MAX 32 BYTES"; return false; }
    if (!p.password.empty() && (p.password.size() < 8 || p.password.size() > 63)) {
        error = "PASSWORD: EMPTY OR 8-63 BYTES"; return false;
    }
    for (unsigned char ch : p.password) if (ch < 32 || ch > 126) {
        error = "PASSWORD NEEDS PRINTABLE ASCII"; return false;
    }
    char payload[WifiQrPayloadCapacity];
    const auto result = buildWifiQrPayload(p.ssid, p.password, p.password.empty() ? WifiQrSecurity::Open : WifiQrSecurity::Wpa,
                                          p.hidden, payload, sizeof(payload));
    volatile char* wipe = payload;
    for (size_t i = 0; i < sizeof(payload); ++i) wipe[i] = 0;
    if (result != WifiQrStatus::Ready) { error = "SSID NEEDS VALID UTF-8 TEXT"; return false; }
    return true;
}
} // namespace

bool SettingsEditor::dirty() const { return active_ && !same(original_, draft_); }
bool SettingsEditor::profileChanged() const {
    if (index_ >= draft_.wifiNetworks.size()) return !profile_.ssid.empty() || !profile_.password.empty() || profile_.hidden;
    return !same(profile_, draft_.wifiNetworks[index_]) || (selectProfile_ && draft_.activeWifi != index_);
}
void SettingsEditor::start(const Config& config) {
    original_ = draft_ = config;
    profile_ = {};
    screen_ = Screen::Home;
    active_ = true;
    saving_ = selectProfile_ = false;
    notice_.clear(); qrSsid_.clear();
    keyboard_.stop(); qr_.clear();
}
void SettingsEditor::close() {
    keyboard_.stop(); qr_.clear();
    original_ = {}; draft_ = {}; profile_ = {};
    notice_.clear(); qrSsid_.clear(); active_ = saving_ = selectProfile_ = false;
}
void SettingsEditor::saveFinished(bool success, const char* message) {
    if (!active_) return;
    saving_ = false;
    notice_ = message ? message : "";
    if (success) { original_ = draft_; screen_ = Screen::Home; }
}
void SettingsEditor::edit(Field field) {
    field_ = field;
    notice_.clear();
    switch (field) {
    case Field::Ssid: keyboard_.start("WIFI NAME / SSID", profile_.ssid, 32); break;
    case Field::Password: keyboard_.start("WIFI PASSWORD", profile_.password, 63, true); break;
    case Field::ApiName: keyboard_.start("WIGLE API NAME", draft_.apiName, 128); break;
    case Field::ApiToken: keyboard_.start("WIGLE API TOKEN", draft_.apiToken, 128, true); break;
    }
}
SettingsEditor::Result SettingsEditor::touch(int x, int y) {
    if (!active_ || saving_ || x < 0 || x >= Width || y < 0 || y >= Height) return Result::None;
    if (keyboard_.active()) {
        const auto result = keyboard_.touch(x, y);
        if (result == SoftKeyboard::Result::Accepted) {
            switch (field_) {
            case Field::Ssid: profile_.ssid = keyboard_.value(); break;
            case Field::Password: profile_.password = keyboard_.value(); break;
            case Field::ApiName: draft_.apiName = keyboard_.value(); break;
            case Field::ApiToken: draft_.apiToken = keyboard_.value(); break;
            }
        }
        if (result != SoftKeyboard::Result::None) keyboard_.stop();
        return Result::None;
    }
    if (screen_ == Screen::Qr) { qr_.clear(); qrSsid_.clear(); screen_ = Screen::WifiList; return Result::None; }
    switch (screen_) {
    case Screen::Home:
        if (hit(x,y,8,52,148,HomeCardHeight)) { screen_ = Screen::WifiList; notice_.clear(); }
        else if (hit(x,y,164,52,148,HomeCardHeight)) { screen_ = Screen::Wigle; notice_.clear(); }
        else if (hit(x,y,8,HomeSwitchY,148,HomeCardHeight)) { draft_.autoSync = !draft_.autoSync; notice_.clear(); }
        else if (hit(x,y,164,HomeSwitchY,148,HomeCardHeight)) { draft_.reducedMotion = !draft_.reducedMotion; notice_.clear(); }
        else if (hit(x,y,8,DisplayRowY,304,DisplayRowHeight)) { screen_ = Screen::Display; notice_.clear(); }
        else if (hit(x,y,8,FooterY,148,FooterHeight)) {
            if (dirty()) { screen_ = Screen::Discard; notice_.clear(); }
            else { close(); return Result::Close; }
        } else if (hit(x,y,164,FooterY,148,FooterHeight)) return Result::Save;
        break;
    case Screen::Display:
        if (hit(x,y,8,PaletteY,148,DisplayControlHeight)) draft_.daylight = false;
        else if (hit(x,y,164,PaletteY,148,DisplayControlHeight)) draft_.daylight = true;
        else if (hit(x,y,8,BrightnessY,148,DisplayControlHeight))
            draft_.brightness = std::max(5, int(draft_.brightness) - 5);
        else if (hit(x,y,164,BrightnessY,148,DisplayControlHeight))
            draft_.brightness = std::min(100, int(draft_.brightness) + 5);
        else if (hit(x,y,8,FooterY,304,FooterHeight)) screen_ = Screen::Home;
        break;
    case Screen::WifiList:
        for (size_t i = 0; i < draft_.wifiNetworks.size(); ++i) {
            if (hit(x,y,8,52 + int(i)*26,236,24)) {
                index_ = i; profile_ = draft_.wifiNetworks[i]; selectProfile_ = i == draft_.activeWifi;
                screen_ = Screen::WifiEdit; notice_.clear(); break;
            }
            if (hit(x,y,250,52 + int(i)*26,62,24)) {
                const auto& p = draft_.wifiNetworks[i];
                const bool saved = std::any_of(original_.wifiNetworks.begin(), original_.wifiNetworks.end(),
                                               [&](const WifiProfile& v) { return same(p,v); });
                if (!saved) notice_ = "SAVE CHANGES BEFORE SHARING";
                else if (qr_.encode(p.ssid, p.password, p.password.empty() ? WifiQrSecurity::Open : WifiQrSecurity::Wpa, p.hidden)) {
                    index_ = i; qrSsid_ = p.ssid; screen_ = Screen::Qr; notice_.clear();
                } else notice_ = qr_.error();
                break;
            }
        }
        if (hit(x,y,8,FooterY,148,FooterHeight)) { screen_ = Screen::Home; notice_.clear(); }
        else if (hit(x,y,164,FooterY,148,FooterHeight) && draft_.wifiNetworks.size() < Config::MaxWifiNetworks) {
            index_ = draft_.wifiNetworks.size(); profile_ = {}; selectProfile_ = draft_.wifiNetworks.empty();
            screen_ = Screen::WifiEdit; notice_.clear();
        }
        break;
    case Screen::WifiEdit:
        if (hit(x,y,8,52,304)) edit(Field::Ssid);
        else if (hit(x,y,8,90,304)) edit(Field::Password);
        else if (hit(x,y,8,128,148,28)) { profile_.hidden = !profile_.hidden; notice_.clear(); }
        else if (hit(x,y,164,128,148,28)) {
            selectProfile_ = draft_.wifiNetworks.empty() || index_ == draft_.activeWifi || !selectProfile_;
            notice_.clear();
        }
        else if (hit(x,y,8,164,304,18) && index_ < draft_.wifiNetworks.size()) { screen_ = Screen::Delete; notice_.clear(); }
        else if (hit(x,y,164,FooterY,148,FooterHeight)) {
            if (profileValid(profile_, notice_)) {
                const auto duplicate = std::find_if(draft_.wifiNetworks.begin(), draft_.wifiNetworks.end(),
                    [&](const WifiProfile& p) { return p.ssid == profile_.ssid && &p != (index_ < draft_.wifiNetworks.size() ? &draft_.wifiNetworks[index_] : nullptr); });
                if (duplicate != draft_.wifiNetworks.end()) notice_ = "SSID ALREADY SAVED / EDIT ITS ROW";
                else {
                    if (index_ == draft_.wifiNetworks.size()) draft_.wifiNetworks.push_back(profile_);
                    else draft_.wifiNetworks[index_] = profile_;
                    if (selectProfile_) draft_.activeWifi = index_;
                    profile_ = {}; selectProfile_ = false; screen_ = Screen::WifiList;
                    notice_ = dirty() ? "DRAFT UPDATED / BACK THEN SAVE" : "PROFILE UNCHANGED";
                }
            }
        } else if (hit(x,y,8,FooterY,148,FooterHeight)) {
            profile_ = {}; selectProfile_ = false; screen_ = Screen::WifiList; notice_.clear();
        }
        break;
    case Screen::Wigle:
        if (hit(x,y,8,52,304)) edit(Field::ApiName);
        else if (hit(x,y,8,90,304)) edit(Field::ApiToken);
        else if (hit(x,y,8,128,304,28)) { draft_.donate = !draft_.donate; notice_.clear(); }
        else if (hit(x,y,8,FooterY,304,FooterHeight)) { screen_ = Screen::Home; notice_.clear(); }
        break;
    case Screen::Delete:
        if (hit(x,y,8,FooterY,148,FooterHeight)) screen_ = Screen::WifiEdit;
        else if (hit(x,y,164,FooterY,148,FooterHeight)) {
            draft_.wifiNetworks.erase(draft_.wifiNetworks.begin() + index_);
            if (draft_.activeWifi == index_) draft_.activeWifi = 0;
            else if (draft_.activeWifi > index_) --draft_.activeWifi;
            profile_ = {}; selectProfile_ = false; screen_ = Screen::WifiList;
            notice_ = "REMOVED FROM DRAFT / SAVE TO APPLY";
        }
        break;
    case Screen::Discard:
        if (hit(x,y,8,FooterY,148,FooterHeight)) screen_ = Screen::Home;
        else if (hit(x,y,164,FooterY,148,FooterHeight)) { close(); return Result::Close; }
        break;
    case Screen::Qr: break;
    }
    return Result::None;
}
void SettingsEditor::render(Canvas& c) const {
    if (!active_) return;
    c.setDaylight(draft_.daylight);
    const auto& colors = c.palette();
    if (keyboard_.active()) { keyboard_.render(c); return; }
    c.clear();
    if (screen_ == Screen::Qr) {
        text(c,8,4,"JOIN: " + qrSsid_,50);
        qr_.draw(c,56,16,208);
        const char* caption = draft_.wifiNetworks[index_].password.empty()
            ? "OPEN NETWORK / TAP TO CLOSE" : "SHARES PASSWORD / TAP TO CLOSE";
        c.text((Width - int(std::strlen(caption))*6)/2,228,caption);
        return;
    }
    const char* title = "LOCAL SETTINGS";
    if (screen_ == Screen::Display) title = "DISPLAY";
    if (screen_ == Screen::WifiList) title = "WIFI PROFILES";
    if (screen_ == Screen::WifiEdit) title = index_ < draft_.wifiNetworks.size() ? "EDIT NETWORK" : "ADD NETWORK";
    if (screen_ == Screen::Wigle) title = "WIGLE ACCOUNT";
    if (screen_ == Screen::Delete) title = "FORGET NETWORK?";
    if (screen_ == Screen::Discard) title = "DISCARD CHANGES?";
    c.fillRect(0,0,Width,17,colors.panel);
    c.text(8,5,"SGT.WARHOG / COMMS",colors.accent);
    const bool changed = dirty() || ((screen_ == Screen::WifiEdit || screen_ == Screen::Delete) && profileChanged());
    const char* state = changed ? "UNSAVED" : "CURRENT";
    const int stateWidth = int(std::strlen(state))*6;
    if (changed) c.fillRect(Width - stateWidth - 16,0,stateWidth + 16,17,colors.accent);
    c.text(312 - stateWidth,5,state,changed ? colors.onAccent : colors.secondary);
    c.text(8,26,title,colors.accent,2);
    c.fillRect(8,46,304,1,colors.edge);
    switch (screen_) {
    case Screen::Home: {
        char label[24]; snprintf(label,sizeof(label),"%zu / %zu",draft_.wifiNetworks.size(),Config::MaxWifiNetworks);
        card(c,8,52,"WIFI PROFILES",label);
        card(c,164,52,"WIGLE ACCOUNT",draft_.credentials() ? "READY" : "SET UP");
        card(c,8,HomeSwitchY,"AUTO SYNC",draft_.autoSync ? "ON" : "OFF");
        card(c,164,HomeSwitchY,"REDUCED MOTION",draft_.reducedMotion ? "ON" : "OFF");
        button(c,8,DisplayRowY,304,"DISPLAY",!saving_,false,DisplayRowHeight);
        if (!saving_) {
            chevron(c,140,74);
            chevron(c,296,74);
            switchMark(c,125,HomeSwitchY+22,draft_.autoSync);
            switchMark(c,281,HomeSwitchY+22,draft_.reducedMotion);
            chevron(c,296,DisplayRowY+12);
        }
        button(c,8,FooterY,148,changed ? "CANCEL" : "CLOSE",!saving_);
        button(c,164,FooterY,148,changed ? "SAVE CHANGES" : "SAVE TO SD",!saving_,true);
        break;
    }
    case Screen::Display: {
        c.text(8,53,"COLOR SCHEME");
        button(c,8,PaletteY,148,draft_.daylight ? "CLASSIC" : "> CLASSIC",true,!draft_.daylight,DisplayControlHeight);
        button(c,164,PaletteY,148,draft_.daylight ? "> DAYLIGHT" : "DAYLIGHT",true,draft_.daylight,DisplayControlHeight);
        char label[24];
        std::snprintf(label,sizeof(label),"BRIGHTNESS  %u%%",unsigned(draft_.brightness));
        c.text(8,116,label);
        button(c,8,BrightnessY,148,"DIMMER",draft_.brightness>5,false,DisplayControlHeight);
        button(c,164,BrightnessY,148,"BRIGHTER",draft_.brightness<100,false,DisplayControlHeight);
        button(c,8,FooterY,304,"BACK / KEEP EDITS");
        break;
    }
    case Screen::WifiList:
        if (draft_.wifiNetworks.empty()) {
            c.fillRect(8,52,304,122,colors.panel);
            c.text(20,81,"NO WIFI PROFILES",colors.accent,2);
            c.text(20,111,"ADD WIFI TO SYNC TIME AND UPLOAD FILES.",colors.secondary);
        }
        for (size_t i=0;i<draft_.wifiNetworks.size();++i) {
            const int y = 52 + int(i)*26;
            c.fillRect(8,y,236,24,colors.panel);
            const auto& profile = draft_.wifiNetworks[i];
            const bool selected = i == draft_.activeWifi;
            if (selected) c.fillRect(8,y,3,24,colors.accent);
            text(c,17,y+3,profile.ssid,34);
            const char* access = profile.password.empty() ? "OPEN" : "PASSWORD";
            char detail[48];
            std::snprintf(detail,sizeof(detail),"%s%s%s",selected ? "SYNC NETWORK / " : "",
                          profile.hidden ? "HIDDEN / " : "",access);
            c.text(17,y+14,detail,colors.secondary);
            chevron(c,231,y+7);
            const bool saved = std::any_of(original_.wifiNetworks.begin(), original_.wifiNetworks.end(),
                                          [&](const WifiProfile& p) { return same(p,profile); });
            button(c,250,y,62,"SHARE QR",saved,false,24);
        }
        button(c,8,FooterY,148,"BACK");
        button(c,164,FooterY,148,"ADD WIFI",draft_.wifiNetworks.size()<Config::MaxWifiNetworks,true);
        break;
    case Screen::WifiEdit:
        field(c,52,"WIFI NAME / SSID",profile_.ssid.empty() ? "TAP TO ENTER" : profile_.ssid);
        field(c,90,"PASSWORD",profile_.password.empty() ? "OPEN NETWORK" : "********");
        switchRow(c,8,148,"HIDDEN SSID",profile_.hidden);
        if (draft_.wifiNetworks.empty() || index_ == draft_.activeWifi) {
            c.fillRect(164,128,148,28,colors.panel);
            c.fillRect(164,128,3,28,colors.accent);
            c.text(174,138,"SYNC NETWORK");
        } else switchRow(c,164,148,"USE FOR SYNC",selectProfile_);
        if (index_ < draft_.wifiNetworks.size()) {
            c.text(8,168,"FORGET THIS NETWORK",colors.secondary); c.text(300,168,">");
        } else if (notice_.empty()) c.text(8,168,"KEEP EDITS ADDS THE NETWORK TO YOUR DRAFT.",colors.secondary);
        button(c,8,FooterY,148,"CANCEL EDIT");
        button(c,164,FooterY,148,"KEEP EDITS",true,true);
        break;
    case Screen::Wigle:
        field(c,52,"API NAME",draft_.apiName.empty() ? "TAP TO ENTER" : draft_.apiName);
        field(c,90,"API TOKEN",draft_.apiToken.empty() ? "TAP TO ENTER" : "********");
        switchRow(c,8,304,"COMMERCIAL DONATION",draft_.donate);
        c.text(8,166,"ENTER YOUR WIGLE API NAME AND TOKEN.",colors.secondary);
        button(c,8,FooterY,304,"BACK / KEEP EDITS");
        break;
    case Screen::Delete:
        c.fillRect(8,52,304,122,colors.panel);
        c.text(20,68,"WIFI PROFILE",colors.secondary);
        text(c,20,85,draft_.wifiNetworks[index_].ssid,46);
        c.fillRect(20,106,280,1,colors.edge);
        c.text(20,120,"FORGET REMOVES THIS LOGIN FROM YOUR DRAFT.");
        c.text(20,139,"SAVE CHANGES TO APPLY.",colors.secondary);
        button(c,8,FooterY,148,"KEEP NETWORK",true,true); button(c,164,FooterY,148,"FORGET");
        break;
    case Screen::Discard:
        c.fillRect(8,52,304,122,colors.panel);
        c.text(20,84,"EDITS WILL BE LOST",colors.accent,2);
        c.text(20,117,"YOUR LAST SAVED SETTINGS STAY IN USE.",colors.secondary);
        button(c,8,FooterY,148,"KEEP EDITING",true,true); button(c,164,FooterY,148,"DISCARD");
        break;
    case Screen::Qr: break;
    }
    if (!notice_.empty()) {
        const int y = 181, h = 13;
        c.fillRect(8,y,304,h,colors.panel);
        c.fillRect(8,y,2,h,colors.accent);
        text(c,15,y+(h-8)/2,notice_,49);
    }
}
} // namespace warhog::ui
