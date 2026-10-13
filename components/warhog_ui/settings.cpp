#include "warhog/settings.hpp"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace warhog::ui {
namespace {
constexpr uint16_t Soft = 0xC109, Dim = 0x7805;
bool hit(int x, int y, int left, int top, int width, int height = 32) {
    return x >= left && x < left + width && y >= top && y < top + height;
}
void text(Canvas& c, int x, int y, const std::string& value, size_t limit = 48, uint16_t color = Pink) {
    std::string line = value.substr(0, limit);
    for (char& ch : line) if (static_cast<unsigned char>(ch) < 32 || static_cast<unsigned char>(ch) > 126) ch = '?';
    if (value.size() > limit && limit > 2) line.replace(limit - 2, 2, "..");
    c.text(x, y, line.c_str(), color);
}
void frame(Canvas& c, int x, int y, int w, int h, bool enabled = true) {
    c.drawRect(x, y, w, h, Dim);
    const uint16_t edge = enabled ? Pink : Dim;
    constexpr int corner = 5;
    for (const int dx : {0, w - corner}) {
        c.fillRect(x + dx, y, corner, 1, edge);
        c.fillRect(x + dx, y + h - 1, corner, 1, edge);
    }
    for (const int dy : {0, h - corner}) {
        c.fillRect(x, y + dy, 1, corner, edge);
        c.fillRect(x + w - 1, y + dy, 1, corner, edge);
    }
}
void button(Canvas& c, int x, int y, int w, const char* label, bool enabled = true, int h = 32) {
    frame(c, x, y, w, h, enabled);
    c.text(x + (w - int(strlen(label)) * 6) / 2, y + (h - 8) / 2, label, enabled ? Pink : Soft);
}
bool same(const WifiProfile& a, const WifiProfile& b) {
    return a.ssid == b.ssid && a.password == b.password && a.hidden == b.hidden;
}
bool profileValid(const WifiProfile& p, std::string& error) {
    if (p.ssid.empty() || p.ssid.size() > 32) { error = "SSID REQUIRED / MAX 32 BYTES"; return false; }
    if (!p.password.empty() && (p.password.size() < 8 || p.password.size() > 63)) {
        error = "PASSWORD: EMPTY OR 8-63 BYTES"; return false;
    }
    for (unsigned char ch : p.password) if (ch < 32 || ch > 126) {
        error = "PASSWORD NEEDS PRINTABLE ASCII"; return false;
    }
    // Use the same text/escape contract that a phone will receive on sharing.
    char payload[WifiQrPayloadCapacity];
    const auto result = buildWifiQrPayload(p.ssid, p.password, p.password.empty() ? WifiQrSecurity::Open : WifiQrSecurity::Wpa,
                                          p.hidden, payload, sizeof(payload));
    volatile char* wipe = payload;
    for (size_t i=0; i<sizeof(payload); ++i) wipe[i] = 0;
    if (result != WifiQrStatus::Ready) { error = "SSID NEEDS VALID UTF-8 TEXT"; return false; }
    return true;
}
} // namespace
void SettingsEditor::start(const Config& config) {
    original_ = draft_ = config;
    profile_ = {};
    screen_ = Screen::Home;
    active_ = true;
    saving_ = false;
    notice_.clear();
    keyboard_.stop();
    qr_.clear();
}
void SettingsEditor::close() {
    keyboard_.stop(); qr_.clear();
    original_ = {}; draft_ = {}; profile_ = {};
    notice_.clear(); qrSsid_.clear(); active_ = false;
}
void SettingsEditor::saveFinished(bool success, const char* message) {
    saving_ = false;
    notice_ = message;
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
    notice_.clear();
    switch (screen_) {
    case Screen::Home:
        if (hit(x,y,8,36,304)) screen_ = Screen::WifiList;
        else if (hit(x,y,8,76,304)) screen_ = Screen::Wigle;
        else if (hit(x,y,8,116,304)) draft_.autoSync = !draft_.autoSync;
        else if (hit(x,y,8,200,148)) { close(); return Result::Close; }
        else if (hit(x,y,164,200,148)) return Result::Save;
        break;
    case Screen::WifiList:
        for (size_t i = 0; i < draft_.wifiNetworks.size(); ++i) {
            if (hit(x,y,8,36 + int(i)*29,236,26)) {
                index_ = i; profile_ = draft_.wifiNetworks[i]; screen_ = Screen::WifiEdit; break;
            }
            if (hit(x,y,250,36 + int(i)*29,62,26)) {
                const auto& p = draft_.wifiNetworks[i];
                const bool saved = std::any_of(original_.wifiNetworks.begin(), original_.wifiNetworks.end(),
                                               [&](const WifiProfile& v) { return same(p,v); });
                if (!saved) notice_ = "SAVE CHANGES BEFORE SHARING";
                else if (qr_.encode(p.ssid, p.password, p.password.empty() ? WifiQrSecurity::Open : WifiQrSecurity::Wpa, p.hidden)) {
                    qrSsid_ = p.ssid; screen_ = Screen::Qr;
                }
                else notice_ = qr_.error();
                break;
            }
        }
        if (hit(x,y,8,200,148)) screen_ = Screen::Home;
        else if (hit(x,y,164,200,148) && draft_.wifiNetworks.size() < Config::MaxWifiNetworks) {
            index_ = draft_.wifiNetworks.size(); profile_ = {}; screen_ = Screen::WifiEdit;
        }
        break;
    case Screen::WifiEdit:
        if (hit(x,y,8,36,304)) edit(Field::Ssid);
        else if (hit(x,y,8,76,304)) edit(Field::Password);
        else if (hit(x,y,8,116,148)) profile_.hidden = !profile_.hidden;
        else if (hit(x,y,164,116,148) && index_ < draft_.wifiNetworks.size()) screen_ = Screen::Delete;
        else if (hit(x,y,8,156,304)) {
            if (profileValid(profile_, notice_)) {
                const auto duplicate = std::find_if(draft_.wifiNetworks.begin(), draft_.wifiNetworks.end(),
                    [&](const WifiProfile& p) { return p.ssid == profile_.ssid && &p != (index_ < draft_.wifiNetworks.size() ? &draft_.wifiNetworks[index_] : nullptr); });
                if (duplicate != draft_.wifiNetworks.end()) notice_ = "SSID ALREADY SAVED / EDIT ITS ROW";
                else {
                    if (index_ == draft_.wifiNetworks.size()) draft_.wifiNetworks.push_back(profile_);
                    else draft_.wifiNetworks[index_] = profile_;
                    draft_.activeWifi = index_;
                    screen_ = Screen::WifiList;
                    notice_ = "DRAFT UPDATED / BACK THEN SAVE";
                }
            }
        } else if (hit(x,y,8,200,304)) { profile_ = {}; screen_ = Screen::WifiList; }
        break;
    case Screen::Wigle:
        if (hit(x,y,8,36,304)) edit(Field::ApiName);
        else if (hit(x,y,8,76,304)) edit(Field::ApiToken);
        else if (hit(x,y,8,116,304)) draft_.donate = !draft_.donate;
        else if (hit(x,y,8,200,304)) screen_ = Screen::Home;
        break;
    case Screen::Delete:
        if (hit(x,y,8,200,148)) screen_ = Screen::WifiEdit;
        else if (hit(x,y,164,200,148)) {
            draft_.wifiNetworks.erase(draft_.wifiNetworks.begin() + index_);
            if (draft_.activeWifi == index_) draft_.activeWifi = 0;
            else if (draft_.activeWifi > index_) --draft_.activeWifi;
            profile_ = {}; screen_ = Screen::WifiList;
            notice_ = "REMOVED FROM DRAFT / SAVE TO APPLY";
        }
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
    const char* title = "COMMS / LOCAL CONFIG";
    if (screen_ == Screen::WifiList) title = "WIFI / * = SYNC PROFILE";
    if (screen_ == Screen::WifiEdit) title = "WIFI / PROFILE SETUP";
    if (screen_ == Screen::Wigle) title = "WIGLE / API CREDENTIALS";
    if (screen_ == Screen::Delete) title = "FORGET WIFI PROFILE?";
    c.fillRect(8,8,3,12,Pink);
    c.text(18,10,title);
    c.fillRect(8,26,304,1,Dim);
    c.fillRect(8,26,24,1,Pink);
    c.fillRect(8,195,304,1,Dim);
    switch (screen_) {
    case Screen::Home: {
        char label[48]; snprintf(label,sizeof(label),"WIFI / %u PROFILES",unsigned(draft_.wifiNetworks.size()));
        button(c,8,36,304,label); button(c,8,76,304,"WIGLE / API CREDENTIALS");
        button(c,8,116,304,draft_.autoSync ? "AUTO SYNC / ON" : "AUTO SYNC / OFF");
        c.text(8,160,"SAVE WRITES ALL CHANGES TO SD",Soft);
        c.text(8,174,"MY CHAIN OF COMMAND IS A FILE.",Soft);
        button(c,8,200,148,"CANCEL / DISCARD"); button(c,164,200,148,saving_ ? "SAVING..." : "SAVE CHANGES",!saving_);
        break;
    }
    case Screen::WifiList:
        if (draft_.wifiNetworks.empty()) { c.text(8,50,"NO WIFI PROFILES"); c.text(8,70,"ADD AN UPLOAD NETWORK BELOW",Soft); }
        for (size_t i=0;i<draft_.wifiNetworks.size();++i) {
            const int y = 36 + int(i)*29;
            frame(c,8,y,236,26);
            c.text(14,y+9,i==draft_.activeWifi ? "*" : " ");
            text(c,26,y+9,draft_.wifiNetworks[i].ssid,35);
            const bool saved = std::any_of(original_.wifiNetworks.begin(), original_.wifiNetworks.end(),
                                          [&](const WifiProfile& p) { return same(p,draft_.wifiNetworks[i]); });
            button(c,250,y,62,"SHARE QR",saved,26);
        }
        button(c,8,200,148,"BACK"); button(c,164,200,148,"ADD WIFI",draft_.wifiNetworks.size()<Config::MaxWifiNetworks);
        break;
    case Screen::WifiEdit:
        frame(c,8,36,304,32); text(c,16,48,"SSID: " + (profile_.ssid.empty() ? "TAP TO ENTER" : profile_.ssid),48);
        button(c,8,76,304,profile_.password.empty() ? "PASSWORD / OPEN NETWORK" : "PASSWORD / ********");
        button(c,8,116,148,profile_.hidden ? "HIDDEN / YES" : "HIDDEN / NO");
        button(c,164,116,148,"FORGET",index_<draft_.wifiNetworks.size());
        button(c,8,156,304,"USE FOR SYNC / KEEP EDITS");
        button(c,8,200,304,"BACK / DISCARD PROFILE EDITS");
        break;
    case Screen::Wigle:
        button(c,8,36,304,draft_.apiName.empty() ? "API NAME / TAP TO ENTER" : "API NAME / SET");
        button(c,8,76,304,draft_.apiToken.empty() ? "API TOKEN / TAP TO ENTER" : "API TOKEN / ********");
        button(c,8,116,304,draft_.donate ? "COMMERCIAL DONATION / ON" : "COMMERCIAL DONATION / OFF");
        c.text(8,156,"USE YOUR WIGLE API NAME + TOKEN",Soft);
        c.text(8,170,"NOT YOUR WEBSITE PASSWORD",Soft);
        button(c,8,200,304,"BACK / KEEP EDITS");
        break;
    case Screen::Delete:
        text(c,8,52,profile_.ssid,48); c.text(8,80,"REMOVES THE SAVED LOGIN PROFILE.",Soft);
        c.text(8,100,"SURVEY RECORDS STAY ON SD.",Soft);
        c.text(8,128,"SAVE CHANGES TO APPLY REMOVAL.");
        button(c,8,200,148,"CANCEL"); button(c,164,200,148,"FORGET");
        break;
    case Screen::Qr: break;
    }
    if (!notice_.empty()) { c.fillRect(0,189,320,10,Black); text(c,8,190,notice_,50); }
}
} // namespace warhog::ui
