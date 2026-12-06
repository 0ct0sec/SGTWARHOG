#include "warhog/settings.hpp"
#include "warhog/text.hpp"
#include "graphics/theme.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string_view>

namespace warhog::ui {
namespace {
using namespace theme;
constexpr int ContentY = 52, NoticeY = 181, FooterY = 196, FooterHeight = 40;
// Rows of the home and edit screens end at y=177, clear of the notice strip.
constexpr int HomeCardHeight = 40, HomeSwitchY = 98, DisplayRowY = 144, DisplayRowHeight = 33;
constexpr int PaletteY = 60, BrightnessY = 109, SleepY = 158, DisplayControlHeight = 33;
constexpr int FieldHeight = 32, SecondFieldY = 87, SwitchY = 122, SwitchHeight = 28;
constexpr int ForgetY = 153, ForgetHeight = 24;
// Five profile rows end at y=175, so a notice never touches the last one.
constexpr int ProfileHeight = 23, ProfilePitch = 25;
constexpr int ProfileLeft = 8, ProfileEditWidth = 236, ProfileShareX = 250, ProfileShareWidth = 62;
int profileY(size_t index) { return ContentY + int(index) * ProfilePitch; }
struct SleepOption {
    int x, width;
    uint16_t seconds;
    const char* label;
};
constexpr SleepOption SleepOptions[] = {
    {8,72,30,"30 SEC"}, {84,72,60,"1 MIN"}, {164,60,300,"5 MIN"}, {228,84,0,"ALWAYS ON"}
};
int stepBrightness(int current, int saved, int step) {
    // Imported percentages can fall between multiples of five. Undo the shortened
    // step at either endpoint so the saved brightness stays reachable in this draft.
    const int offset = saved % 5;
    if (offset && current == 5 && step > 0) return 5 + offset;
    if (offset && current == 100 && step < 0) return 95 + offset;
    return std::clamp(current + step, 5, 100);
}
bool hit(int x, int y, int left, int top, int width, int height = FieldHeight) {
    return x >= left && x < left + width && y >= top && y < top + height;
}
void text(Canvas& c, int x, int y, std::string_view value, int limit = 48) {
    drawText(c, x, y, value, limit, c.palette().text);
}
void button(Canvas& c, int x, int y, int w, const char* label, bool enabled = true,
            bool primary = false, int h = FooterHeight) {
    theme::drawButton(c, x, y, w, h, label, enabled, primary);
}
void chevron(Canvas& c, int x, int y) {
    drawChevron(c, x, y, c.palette().accent);
}
void switchRow(Canvas& c, int x, int y, int w, int h, const char* label, bool on, bool enabled = true) {
    const auto& colors = c.palette();
    const int markX = x + w - 46, markY = y + (h - 14) / 2;
    drawControlSurface(c,x,y,w,h,enabled,false);
    c.text(x + 8, y + (h - 8) / 2, label, enabled ? colors.text : colors.muted);
    const uint16_t ink = !enabled ? colors.muted : on ? colors.onAccent : colors.secondary;
    if (enabled && on) c.fillRect(markX, markY, 38, 14, colors.accent);
    else c.drawRect(markX, markY, 38, 14, colors.edge);
    c.fillRect(markX + (on ? 28 : 3), markY + 3, 7, 8, ink);
    c.text(markX + (on ? 5 : 15), markY + 3, on ? "ON" : "OFF", ink);
}
void card(Canvas& c, int x, int y, const char* label, const char* value, bool wifi, bool enabled) {
    const auto& colors = c.palette();
    drawControlSurface(c,x,y,148,HomeCardHeight,enabled,false);
    const auto mark = enabled ? colors.accent : colors.muted;
    if (wifi) {
        for (int bar = 0; bar < 3; ++bar)
            c.fillRect(x + 8 + bar * 4, y + 11 - bar * 3, 3, 3 + bar * 3, mark);
    } else {
        c.drawRect(x + 8, y + 6, 6, 6, mark);
        c.fillRect(x + 14, y + 8, 7, 2, mark);
        c.fillRect(x + 19, y + 10, 2, 3, mark);
    }
    c.text(x + 26, y + 6, label, colors.secondary);
    c.text(x + 8, y + 20, value, enabled ? colors.text : colors.muted, 2);
    if (enabled) chevron(c, x + 135, y + 16);
}
void displayOption(Canvas& c, int x, int y, int w, const char* label, bool selected, int scale) {
    const auto& colors = c.palette();
    const int markX = x + (scale == 2 ? 10 : 4), markY = y + (DisplayControlHeight - 11) / 2;
    drawControlSurface(c,x,y,w,DisplayControlHeight,true,selected);
    const auto ink = selected ? colors.onAccent : colors.text;
    c.drawRect(markX, markY, 11, 11, selected ? ink : colors.edge);
    if (selected) c.fillRect(markX + 3, markY + 3, 5, 5, ink);
    c.text(markX + (scale == 2 ? 20 : 14), y + (DisplayControlHeight - 8 * scale) / 2, label, ink, scale);
}
// An empty field says what it holds or what a tap does, in muted ink.
void field(Canvas& c, int y, const char* label, const std::string& value, const char* empty) {
    const auto& colors = c.palette();
    drawControlSurface(c,8,y,304,FieldHeight,true,false);
    c.text(16, y + 5, label, colors.secondary);
    if (value.empty()) c.text(16, y + 18, empty, colors.muted);
    else drawText(c, 16, y + 18, value, 46, colors.text);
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
    if (!printableAscii(p.password)) {
        error = "PASSWORD NEEDS PRINTABLE ASCII"; return false;
    }
    if (!validUtf8Text(p.ssid, 32)) { error = "SSID NEEDS VALID UTF-8 TEXT"; return false; }
    return true;
}
} // namespace

bool SettingsEditor::dirty() const { return active_ && !same(original_, draft_); }
bool SettingsEditor::profileChanged() const {
    if (index_ >= draft_.wifiNetworks.size()) return !profile_.ssid.empty() || !profile_.password.empty() || profile_.hidden;
    return !same(profile_, draft_.wifiNetworks[index_]) || (selectProfile_ && draft_.activeWifi != index_);
}
bool SettingsEditor::profileSaved(const WifiProfile& profile) const {
    return std::any_of(original_.wifiNetworks.begin(), original_.wifiNetworks.end(),
                       [&](const WifiProfile& saved) { return same(saved, profile); });
}
void SettingsEditor::start(const Config& config, Entry entry) {
    original_ = draft_ = config;
    profile_ = {};
    screen_ = Screen::Home;
    active_ = true;
    saving_ = selectProfile_ = false;
    notice_.clear(); saveError_.clear(); qrSsid_.clear();
    keyboard_.stop(); qr_.clear(); question_.close();
    if (entry == Entry::AddWifi && draft_.wifiNetworks.size() < Config::MaxWifiNetworks)
        addWifi();
}
void SettingsEditor::addWifi() {
    index_ = draft_.wifiNetworks.size();
    profile_ = {};
    selectProfile_ = draft_.wifiNetworks.empty();
    screen_ = Screen::WifiEdit;
    notice_.clear();
}
void SettingsEditor::close() {
    keyboard_.stop(); qr_.clear(); question_.close();
    original_ = {}; draft_ = {}; profile_ = {};
    notice_.clear(); saveError_.clear(); qrSsid_.clear(); active_ = saving_ = selectProfile_ = false;
}
void SettingsEditor::saveFinished(bool success, const char* message) {
    if (!active_) return;
    saving_ = false;
    if (!success) {
        saveError_ = message && *message ? message : "SAVE FAILED";
        notice_.clear();
        return;
    }
    saveError_.clear();
    notice_ = message ? message : "";
    original_ = draft_;
    screen_ = Screen::Home;
}
void SettingsEditor::edit(Field field) {
    field_ = field;
    notice_.clear();
    switch (field) {
    case Field::Ssid: keyboard_.start("WI-FI NAME / SSID", profile_.ssid, 32); break;
    case Field::Password: keyboard_.start("WI-FI PASSWORD", profile_.password, 63, true); break;
    case Field::ApiName: keyboard_.start("WIGLE API NAME / NO COLON", draft_.apiName, 128, false, ':'); break;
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
    if (question_.active()) {
        if (question_.touch(x, y) != Modal::Answer::Proceed) return Result::None;
        if (asked_ == Asked::Discard) { close(); return Result::Close; }
        draft_.wifiNetworks.erase(draft_.wifiNetworks.begin() + index_);
        if (draft_.activeWifi == index_) draft_.activeWifi = 0;
        else if (draft_.activeWifi > index_) --draft_.activeWifi;
        profile_ = {}; selectProfile_ = false; screen_ = Screen::WifiList;
        notice_ = "REMOVED FROM DRAFT / SAVE TO APPLY";
        return Result::None;
    }
    if (screen_ == Screen::Qr) { qr_.clear(); qrSsid_.clear(); screen_ = Screen::WifiList; return Result::None; }
    switch (screen_) {
    case Screen::Home:
        if (hit(x,y,8,ContentY,148,HomeCardHeight)) { screen_ = Screen::WifiList; notice_.clear(); }
        else if (hit(x,y,164,ContentY,148,HomeCardHeight)) { screen_ = Screen::Wigle; notice_.clear(); }
        else if (hit(x,y,8,HomeSwitchY,148,HomeCardHeight)) { draft_.autoSync = !draft_.autoSync; notice_.clear(); }
        else if (hit(x,y,164,HomeSwitchY,148,HomeCardHeight)) { draft_.reducedMotion = !draft_.reducedMotion; notice_.clear(); }
        else if (hit(x,y,8,DisplayRowY,304,DisplayRowHeight)) { screen_ = Screen::Display; notice_.clear(); }
        else if (hit(x,y,8,FooterY,148,FooterHeight)) {
            if (dirty()) { asked_ = Asked::Discard; question_.ask(questions::DiscardChanges); notice_.clear(); }
            else { close(); return Result::Close; }
        } else if (hit(x,y,164,FooterY,148,FooterHeight)) return Result::Save;
        break;
    case Screen::Display:
        if (hit(x,y,8,PaletteY,148,DisplayControlHeight)) draft_.daylight = false;
        else if (hit(x,y,164,PaletteY,148,DisplayControlHeight)) draft_.daylight = true;
        else if (hit(x,y,8,BrightnessY,148,DisplayControlHeight))
            draft_.brightness = stepBrightness(draft_.brightness, original_.brightness, -5);
        else if (hit(x,y,164,BrightnessY,148,DisplayControlHeight))
            draft_.brightness = stepBrightness(draft_.brightness, original_.brightness, 5);
        else if (hit(x,y,8,FooterY,304,FooterHeight)) screen_ = Screen::Home;
        else {
            for (const auto& option : SleepOptions) {
                if (hit(x,y,option.x,SleepY,option.width,DisplayControlHeight)) {
                    draft_.screenTimeoutSeconds = option.seconds;
                    break;
                }
            }
        }
        break;
    case Screen::WifiList:
        for (size_t i = 0; i < draft_.wifiNetworks.size(); ++i) {
            if (hit(x,y,ProfileLeft,profileY(i),ProfileEditWidth,ProfileHeight)) {
                index_ = i; profile_ = draft_.wifiNetworks[i]; selectProfile_ = i == draft_.activeWifi;
                screen_ = Screen::WifiEdit; notice_.clear(); break;
            }
            if (hit(x,y,ProfileShareX,profileY(i),ProfileShareWidth,ProfileHeight)) {
                const auto& p = draft_.wifiNetworks[i];
                if (!profileSaved(p)) break;
                if (qr_.encode(p.ssid, p.password, p.password.empty() ? WifiQrSecurity::Open : WifiQrSecurity::Wpa, p.hidden)) {
                    index_ = i; qrSsid_ = p.ssid; screen_ = Screen::Qr; notice_.clear();
                } else notice_ = qr_.error();
                break;
            }
        }
        if (hit(x,y,8,FooterY,148,FooterHeight)) { screen_ = Screen::Home; notice_.clear(); }
        else if (hit(x,y,164,FooterY,148,FooterHeight) && draft_.wifiNetworks.size() < Config::MaxWifiNetworks) {
            addWifi();
        }
        break;
    case Screen::WifiEdit:
        if (hit(x,y,8,ContentY,304)) edit(Field::Ssid);
        else if (hit(x,y,8,SecondFieldY,304)) edit(Field::Password);
        else if (hit(x,y,8,SwitchY,148,SwitchHeight)) { profile_.hidden = !profile_.hidden; notice_.clear(); }
        else if (hit(x,y,164,SwitchY,148,SwitchHeight) &&
                 !draft_.wifiNetworks.empty() && index_ != draft_.activeWifi) {
            selectProfile_ = !selectProfile_;
            notice_.clear();
        }
        else if (hit(x,y,8,ForgetY,304,ForgetHeight) && index_ < draft_.wifiNetworks.size()) {
            asked_ = Asked::Forget;
            question_.ask(questions::ForgetNetwork, draft_.wifiNetworks[index_].ssid);
            notice_.clear();
        }
        else if (hit(x,y,164,FooterY,148,FooterHeight)) {
            if (profileValid(profile_, notice_)) {
                const auto duplicate = std::find_if(draft_.wifiNetworks.begin(), draft_.wifiNetworks.end(),
                    [&](const WifiProfile& p) { return p.ssid == profile_.ssid && &p != (index_ < draft_.wifiNetworks.size() ? &draft_.wifiNetworks[index_] : nullptr); });
                if (duplicate != draft_.wifiNetworks.end()) notice_ = "SSID ALREADY SAVED / EDIT ITS ROW";
                else {
                    if (index_ == draft_.wifiNetworks.size()) draft_.wifiNetworks.push_back(profile_);
                    else draft_.wifiNetworks[index_] = profile_;
                    if (selectProfile_) draft_.activeWifi = index_;
                    if (!profileSaved(profile_)) notice_ = "PROFILE UPDATED / BACK THEN SAVE TO SHARE";
                    else notice_ = dirty() ? "DRAFT UPDATED / BACK THEN SAVE" : "PROFILE UNCHANGED";
                    profile_ = {}; selectProfile_ = false; screen_ = Screen::WifiList;
                }
            }
        } else if (hit(x,y,8,FooterY,148,FooterHeight)) {
            profile_ = {}; selectProfile_ = false; screen_ = Screen::WifiList; notice_.clear();
        }
        break;
    case Screen::Wigle:
        if (hit(x,y,8,ContentY,304)) edit(Field::ApiName);
        else if (hit(x,y,8,SecondFieldY,304)) edit(Field::ApiToken);
        else if (hit(x,y,8,SwitchY,304,SwitchHeight)) { draft_.donate = !draft_.donate; notice_.clear(); }
        else if (hit(x,y,8,FooterY,304,FooterHeight)) { screen_ = Screen::Home; notice_.clear(); }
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
        c.fillRect(0,0,Width,15,colors.panel);
        c.text(8,4,"JOIN",colors.secondary);
        text(c,39,4,qrSsid_,45);
        qr_.draw(c,56,16,208);
        const char* caption = draft_.wifiNetworks[index_].password.empty()
            ? "OPEN NETWORK / TAP TO CLOSE" : "SHARES PASSWORD / TAP TO CLOSE";
        c.fillRect(0,225,Width,15,colors.panel);
        c.text((Width - int(std::strlen(caption))*6)/2,229,caption);
        return;
    }
    const char* title = "LOCAL SETTINGS";
    if (screen_ == Screen::Display) title = "DISPLAY";
    if (screen_ == Screen::WifiList) title = "WI-FI PROFILES";
    if (screen_ == Screen::WifiEdit) title = index_ < draft_.wifiNetworks.size() ? "EDIT NETWORK" : "ADD NETWORK";
    if (screen_ == Screen::Wigle) title = "WIGLE ACCOUNT";
    const bool profilePage = screen_ == Screen::WifiEdit;
    const char* path = screen_ == Screen::Home ? "SGT.WARHOG / COMMS" :
                       profilePage ? "LOCAL SETTINGS / WI-FI PROFILES" : "COMMS / LOCAL SETTINGS";
    c.text(8,5,path,colors.secondary);
    c.fillRect(8,16,304,1,colors.edge);
    const bool changed = dirty() || (screen_ == Screen::WifiEdit && profileChanged());
    if (changed) drawBadge(c,312,3,"UNSAVED");
    theme::drawHeading(c, title);
    const char* notice = notice_.c_str();
    switch (screen_) {
    case Screen::Home: {
        char label[24]; snprintf(label,sizeof(label),"%zu / %zu",draft_.wifiNetworks.size(),Config::MaxWifiNetworks);
        card(c,8,ContentY,"WI-FI PROFILES",label,true,!saving_);
        const char* account = "SET UP";
        if (draft_.credentials()) account = "READY";
        else if (!draft_.apiName.empty()) account = "ADD TOKEN";
        else if (!draft_.apiToken.empty()) account = "ADD NAME";
        card(c,164,ContentY,"WIGLE ACCOUNT",account,false,!saving_);
        switchRow(c,8,HomeSwitchY,148,HomeCardHeight,"AUTO SYNC",draft_.autoSync,!saving_);
        switchRow(c,164,HomeSwitchY,148,HomeCardHeight,"REDUCED MOTION",draft_.reducedMotion,!saving_);
        drawControlSurface(c,8,DisplayRowY,304,DisplayRowHeight,!saving_,false);
        c.text(16,DisplayRowY+12,"DISPLAY",saving_ ? colors.muted : colors.text);
        std::snprintf(label,sizeof(label),"%s / %u%%",draft_.daylight ? "DAYLIGHT" : "CLASSIC",
                      unsigned(draft_.brightness));
        c.text(288 - int(std::strlen(label))*6,DisplayRowY+12,label,colors.secondary);
        if (!saving_) chevron(c,299,DisplayRowY+12);
        const bool retry = !saveError_.empty();
        if (retry) notice = saveError_.c_str();
        const bool preferSave = changed || retry;
        button(c,8,FooterY,148,changed ? "CANCEL" : "CLOSE",!saving_,!preferSave);
        button(c,164,FooterY,148,retry ? "RETRY SAVE" : changed ? "SAVE CHANGES" : "SAVE TO SD",
               !saving_,preferSave);
        break;
    }
    case Screen::Display: {
        c.text(8,PaletteY-11,"COLOR SCHEME",colors.secondary);
        displayOption(c,8,PaletteY,148,"CLASSIC",!draft_.daylight,2);
        displayOption(c,164,PaletteY,148,"DAYLIGHT",draft_.daylight,2);
        char label[24];
        std::snprintf(label,sizeof(label),"%u%%",unsigned(draft_.brightness));
        c.text(8,BrightnessY-11,"BRIGHTNESS",colors.secondary);
        drawMeter(c,78,BrightnessY-10,200,draft_.brightness,true);
        c.text(312 - int(std::strlen(label))*6,BrightnessY-11,label);
        button(c,8,BrightnessY,148,"DIMMER",draft_.brightness>5,false,DisplayControlHeight);
        button(c,164,BrightnessY,148,"BRIGHTER",draft_.brightness<100,false,DisplayControlHeight);
        c.text(8,SleepY-11,"SLEEP AFTER INACTIVITY",colors.secondary);
        bool presetSelected = false;
        for (const auto& option : SleepOptions) {
            const bool selected = draft_.screenTimeoutSeconds == option.seconds;
            displayOption(c,option.x,SleepY,option.width,option.label,selected,1);
            presetSelected = presetSelected || selected;
        }
        if (!presetSelected) {
            std::snprintf(label,sizeof(label),"CUSTOM / %u SEC",unsigned(draft_.screenTimeoutSeconds));
            c.text(312 - int(std::strlen(label))*6,SleepY-11,label);
        }
        button(c,8,FooterY,304,"BACK / KEEP EDITS");
        break;
    }
    case Screen::WifiList: {
        const auto count = draft_.wifiNetworks.size();
        const bool roomForProfile = count < Config::MaxWifiNetworks;
        char slots[32];
        std::snprintf(slots,sizeof(slots),"%zu / %zu USED",count,Config::MaxWifiNetworks);
        c.text(312 - int(std::strlen(slots))*6,30,slots,colors.secondary);
        if (draft_.wifiNetworks.empty()) {
            c.fillRect(8,52,304,122,colors.panel);
            c.text(20,81,"NO WI-FI PROFILES",colors.text,2);
            c.text(20,111,"ADD WI-FI TO SYNC TIME AND UPLOAD FILES.",colors.secondary);
        }
        for (size_t i=0;i<draft_.wifiNetworks.size();++i) {
            const int y = profileY(i);
            drawControlSurface(c,ProfileLeft,y,ProfileShareX + ProfileShareWidth - ProfileLeft,ProfileHeight,true,false);
            const auto& profile = draft_.wifiNetworks[i];
            const bool selected = i == draft_.activeWifi;
            // The name starts level with the sync mark and the detail ends level with it:
            // two clear rows under the row's top edge and two above its bottom one.
            if (selected) c.fillRect(11,y+3,2,ProfileHeight-6,colors.accent);
            text(c,17,y+3,profile.ssid,34);
            const char* access = profile.password.empty() ? "OPEN" : "PASSWORD";
            char detail[48];
            std::snprintf(detail,sizeof(detail),"%s%s%s",selected ? "SYNC NETWORK / " : "",
                          profile.hidden ? "HIDDEN / " : "",access);
            c.text(17,y+13,detail,colors.secondary);
            chevron(c,231,y+7);
            const bool saved = profileSaved(profile);
            // Sharing belongs to this SSID. Split the row at the inert touch gutter.
            constexpr int dividerX = (ProfileLeft + ProfileEditWidth + ProfileShareX) / 2;
            c.fillRect(dividerX,y+4,1,ProfileHeight-8,colors.edge);
            if (!saved) drawControlSurface(c,ProfileShareX+2,y+3,ProfileShareWidth-4,ProfileHeight-6,false,false);
            constexpr char label[] = "SHARE QR";
            c.text(ProfileShareX + (ProfileShareWidth - int(sizeof(label)-1)*6)/2,
                   y+(ProfileHeight-8)/2,label,saved ? colors.text : colors.muted);
            if (!saved && notice_.empty()) notice = "SAVE CHANGES TO SHARE EDITED PROFILES.";
        }
        button(c,8,FooterY,148,"BACK",true,!roomForProfile);
        button(c,164,FooterY,148,"ADD WI-FI",roomForProfile,true);
        break;
    }
    case Screen::WifiEdit:
        field(c,ContentY,"WI-FI NAME / SSID",profile_.ssid,"TAP TO ENTER");
        field(c,SecondFieldY,"PASSWORD",profile_.password.empty() ? "" : "********","NONE / OPEN NETWORK");
        switchRow(c,8,SwitchY,148,SwitchHeight,"HIDDEN SSID",profile_.hidden);
        if (draft_.wifiNetworks.empty() || index_ == draft_.activeWifi) {
            c.fillRect(164,SwitchY,148,SwitchHeight,colors.panel);
            c.fillRect(164,SwitchY,3,SwitchHeight,colors.accent);
            // The sync network cannot be switched off here. Say what the mark means.
            c.text(174,SwitchY+4,"SYNC NETWORK");
            c.text(174,SwitchY+16,"TIME SYNC AND UPLOADS",colors.secondary);
        } else switchRow(c,164,SwitchY,148,SwitchHeight,"USE FOR SYNC",selectProfile_);
        if (index_ < draft_.wifiNetworks.size()) {
            drawControlSurface(c,8,ForgetY,304,ForgetHeight,true,false);
            c.text(16,ForgetY+8,"FORGET THIS NETWORK");
            chevron(c,298,ForgetY+7);
        } else if (notice_.empty()) c.text(8,ForgetY+8,"SAVE CHANGES IN LOCAL SETTINGS TO APPLY.",colors.secondary);
        button(c,8,FooterY,148,"CANCEL EDIT");
        button(c,164,FooterY,148,"KEEP EDITS",true,true);
        break;
    case Screen::Wigle:
        field(c,ContentY,"API NAME",draft_.apiName,"TAP TO ENTER");
        field(c,SecondFieldY,"API TOKEN",draft_.apiToken.empty() ? "" : "********","TAP TO ENTER");
        switchRow(c,8,SwitchY,304,SwitchHeight,"ALLOW COMMERCIAL USE OF UPLOADS",draft_.donate);
        if (!draft_.credentials()) c.text(8,ForgetY+8,"UPLOADS NEED BOTH AN API NAME AND TOKEN.",colors.secondary);
        button(c,8,FooterY,304,"BACK / KEEP EDITS");
        break;
    case Screen::Qr: break;
    }
    if (*notice) drawMessage(c,NoticeY,notice);
    // The draft is in view above the sheet that asks about it.
    question_.render(c);
}
} // namespace warhog::ui
