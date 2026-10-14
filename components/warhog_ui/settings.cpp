#include "warhog/settings.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr uint16_t Soft = 0xC109, Dim = 0x7805, Panel = 0x2001;
constexpr int FooterY = 196, FooterHeight = 40;
bool hit(int x, int y, int left, int top, int width, int height = 32) {
    return x >= left && x < left + width && y >= top && y < top + height;
}
void text(Canvas& c, int x, int y, const std::string& value, size_t limit = 48, uint16_t color = Pink) {
    std::string line = value.substr(0, limit);
    for (char& ch : line) if (static_cast<unsigned char>(ch) < 32 || static_cast<unsigned char>(ch) > 126) ch = '?';
    if (value.size() > limit && limit > 2) line.replace(limit - 2, 2, "..");
    c.text(x, y, line.c_str(), color);
}
void button(Canvas& c, int x, int y, int w, const char* label, bool enabled = true,
            bool primary = false, int h = FooterHeight) {
    c.fillRect(x, y, w, h, primary && enabled ? Pink : Panel);
    if (!primary || !enabled) c.drawRect(x, y, w, h, enabled ? Soft : Dim);
    c.text(x + (w - int(strlen(label)) * 6) / 2, y + (h - 8) / 2, label,
           !enabled ? Dim : primary ? Black : Pink);
}
void card(Canvas& c, int x, int y, const char* label, const char* value) {
    c.fillRect(x, y, 148, 48, Panel);
    c.text(x + 10, y + 8, label, Soft);
    c.text(x + 10, y + 27, value);
    c.text(x + 130, y + 27, ">");
}
void field(Canvas& c, int y, const char* label, const std::string& value) {
    c.fillRect(8, y, 304, 32, Panel);
    c.text(16, y + 5, label, Soft);
    text(c, 16, y + 18, value, 46);
    c.text(298, y + 18, ">");
}
bool same(const WifiProfile& a, const WifiProfile& b) {
    return a.ssid == b.ssid && a.password == b.password && a.hidden == b.hidden;
}
bool same(const Config& a, const Config& b) {
    return a.activeWifi == b.activeWifi && a.apiName == b.apiName && a.apiToken == b.apiToken &&
           a.country == b.country && a.gpsBaud == b.gpsBaud && a.brightness == b.brightness &&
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
        if (hit(x,y,8,52,148,48)) { screen_ = Screen::WifiList; notice_.clear(); }
        else if (hit(x,y,164,52,148,48)) { screen_ = Screen::Wigle; notice_.clear(); }
        else if (hit(x,y,8,108,148,48)) { draft_.autoSync = !draft_.autoSync; notice_.clear(); }
        else if (hit(x,y,164,108,148,48)) { draft_.reducedMotion = !draft_.reducedMotion; notice_.clear(); }
        else if (hit(x,y,8,FooterY,148,FooterHeight)) {
            if (dirty()) { screen_ = Screen::Discard; notice_.clear(); }
            else { close(); return Result::Close; }
        } else if (hit(x,y,164,FooterY,148,FooterHeight)) return Result::Save;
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
                    qrSsid_ = p.ssid; screen_ = Screen::Qr; notice_.clear();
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
    if (keyboard_.active()) { keyboard_.render(c); return; }
    c.clear();
    if (screen_ == Screen::Qr) {
        text(c,8,4,"JOIN: " + qrSsid_,50);
        qr_.draw(c,56,16,208);
        c.text(38,228,"SHARES PASSWORD / TAP TO CLOSE");
        return;
    }
    const char* title = "LOCAL SETTINGS";
    if (screen_ == Screen::WifiList) title = "WIFI PROFILES";
    if (screen_ == Screen::WifiEdit) title = index_ < draft_.wifiNetworks.size() ? "EDIT NETWORK" : "ADD NETWORK";
    if (screen_ == Screen::Wigle) title = "WIGLE ACCOUNT";
    if (screen_ == Screen::Delete) title = "FORGET NETWORK?";
    if (screen_ == Screen::Discard) title = "DISCARD CHANGES?";
    c.text(8,6,"SGT.WARHOG / COMMS",Soft);
    const bool changed = dirty() || ((screen_ == Screen::WifiEdit || screen_ == Screen::Delete) && profileChanged());
    const char* state = saving_ ? "SAVING" : changed ? "UNSAVED" : "CURRENT";
    c.text(312 - int(strlen(state))*6,6,state,changed || saving_ ? Pink : Soft);
    c.text(8,24,title,Pink,2);
    switch (screen_) {
    case Screen::Home: {
        char label[24]; snprintf(label,sizeof(label),"%u PROFILES",unsigned(draft_.wifiNetworks.size()));
        card(c,8,52,"WIFI",label);
        card(c,164,52,"WIGLE",draft_.credentials() ? "API READY" : "ADD API LOGIN");
        card(c,8,108,"AUTO SYNC",draft_.autoSync ? "ON" : "OFF");
        card(c,164,108,"MOTION",draft_.reducedMotion ? "REDUCED" : "FULL");
        c.text(8,166,dirty() ? "CHANGES APPLY AFTER A SUCCESSFUL SAVE." : "CURRENT SETTINGS / SAVE TO WRITE TO SD.",Soft);
        button(c,8,FooterY,148,dirty() ? "CANCEL" : "CLOSE",!saving_);
        button(c,164,FooterY,148,saving_ ? "SAVING..." : dirty() ? "SAVE CHANGES" : "SAVE SETTINGS",!saving_,true);
        break;
    }
    case Screen::WifiList:
        if (draft_.wifiNetworks.empty()) {
            c.fillRect(8,52,304,122,Panel);
            c.text(22,75,"NO NETWORKS YET",Pink,2);
            c.text(22,106,"ADD WIFI FOR TIME SYNC AND UPLOADS.",Soft);
            c.text(22,124,"SURVEYING CONTINUES WITHOUT WIFI.",Soft);
        }
        for (size_t i=0;i<draft_.wifiNetworks.size();++i) {
            const int y = 52 + int(i)*26;
            c.fillRect(8,y,236,24,Panel);
            c.fillRect(8,y,3,24,i == draft_.activeWifi ? Pink : Dim);
            c.text(17,y+8,i == draft_.activeWifi ? "*" : " ");
            text(c,30,y+8,draft_.wifiNetworks[i].ssid,34);
            const bool saved = std::any_of(original_.wifiNetworks.begin(), original_.wifiNetworks.end(),
                                          [&](const WifiProfile& p) { return same(p,draft_.wifiNetworks[i]); });
            button(c,250,y,62,"QR",saved,false,24);
        }
        if (notice_.empty() && !draft_.wifiNetworks.empty()) c.text(8,184,"* UPLOAD NETWORK / QR SHARES SAVED LOGIN",Soft);
        button(c,8,FooterY,148,"BACK");
        button(c,164,FooterY,148,"ADD WIFI",draft_.wifiNetworks.size()<Config::MaxWifiNetworks,true);
        break;
    case Screen::WifiEdit:
        field(c,52,"WIFI NAME / SSID",profile_.ssid.empty() ? "TAP TO ENTER" : profile_.ssid);
        field(c,90,"PASSWORD",profile_.password.empty() ? "OPEN NETWORK / TAP TO SET" : "******** / TAP TO EDIT");
        button(c,8,128,148,profile_.hidden ? "HIDDEN: YES" : "HIDDEN: NO",true,false,28);
        button(c,164,128,148,selectProfile_ ? "SYNC SELECTED" : "USE FOR SYNC",true,selectProfile_,28);
        if (index_ < draft_.wifiNetworks.size()) {
            c.text(8,168,"FORGET THIS NETWORK",Soft); c.text(300,168,">");
        } else c.text(8,168,"KEEP ADDS THIS NETWORK TO YOUR DRAFT.",Soft);
        button(c,8,FooterY,148,"CANCEL EDIT");
        button(c,164,FooterY,148,"KEEP EDITS",true,true);
        break;
    case Screen::Wigle:
        field(c,52,"API NAME",draft_.apiName.empty() ? "TAP TO ENTER" : draft_.apiName);
        field(c,90,"API TOKEN",draft_.apiToken.empty() ? "TAP TO ENTER" : "******** / TAP TO EDIT");
        button(c,8,128,304,draft_.donate ? "COMMERCIAL DONATION: ON" : "COMMERCIAL DONATION: OFF",true,false,28);
        c.text(8,166,"USE API CREDENTIALS, NOT WEBSITE LOGIN.",Soft);
        button(c,8,FooterY,304,"BACK / KEEP EDITS");
        break;
    case Screen::Delete:
        c.fillRect(8,52,304,122,Panel);
        text(c,20,65,draft_.wifiNetworks[index_].ssid,46);
        c.text(20,91,"REMOVES THIS WIFI LOGIN FROM THE DRAFT.",Soft);
        c.text(20,111,"SURVEY RECORDS STAY ON SD.",Soft);
        c.text(20,143,"SAVE SETTINGS TO APPLY THE REMOVAL.");
        button(c,8,FooterY,148,"KEEP NETWORK"); button(c,164,FooterY,148,"FORGET",true,true);
        break;
    case Screen::Discard:
        c.fillRect(8,52,304,122,Panel);
        c.text(20,68,"YOU HAVE UNSAVED SETTINGS.");
        c.text(20,96,"DISCARD KEEPS THE CURRENT CONFIG.",Soft);
        c.text(20,116,"SURVEY RECORDS ARE NOT AFFECTED.",Soft);
        c.text(20,145,"KEEP EDITING TO SAVE YOUR CHANGES.");
        button(c,8,FooterY,148,"KEEP EDITING"); button(c,164,FooterY,148,"DISCARD",true,true);
        break;
    case Screen::Qr: break;
    }
    if (!notice_.empty()) { c.fillRect(0,181,320,12,Black); text(c,8,184,notice_,50); }
}
} // namespace warhog::ui
