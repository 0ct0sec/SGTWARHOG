#pragma once
#include "warhog/config.hpp"
#include "warhog/keyboard.hpp"
#include "warhog/modal.hpp"
#include "warhog/wifi_qr.hpp"

namespace warhog::ui {
// UI-owned transaction. Only the storage owner may publish a successful save.
class SettingsEditor {
public:
    enum class Result { None, Close, Save };
    enum class Entry { Home, AddWifi };
    void start(const Config& config, Entry entry = Entry::Home);
    bool active() const { return active_; }
    bool dirty() const;
    const Config& draft() const { return draft_; }
    Result touch(int x, int y);
    void render(Canvas& canvas) const;
    void saving() { saving_ = true; saveError_.clear(); notice_ = "SAVING TO SD..."; }
    void saveFinished(bool success, const char* message);
private:
    enum class Screen { Home, Display, WifiList, WifiEdit, Wigle, Qr };
    // What a yes to the open question does: close a changed draft, or take the
    // profile being edited out of it.
    enum class Asked { Discard, Forget };
    enum class Field { Ssid, Password, ApiName, ApiToken };
    void edit(Field field);
    void addWifi();
    void close();
    bool profileChanged() const;
    bool profileSaved(const WifiProfile& profile) const;
    Config original_, draft_;
    WifiProfile profile_;
    SoftKeyboard keyboard_;
    WifiQr qr_;
    Screen screen_ = Screen::Home;
    Modal question_;
    Asked asked_ = Asked::Discard;
    Field field_ = Field::Ssid;
    size_t index_ = 0;
    bool active_ = false, saving_ = false, selectProfile_ = false;
    std::string notice_, saveError_, qrSsid_;
};
} // namespace warhog::ui
