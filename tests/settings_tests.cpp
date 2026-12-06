#include "warhog/settings.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>

using namespace warhog;
using namespace warhog::ui;
using Result = SettingsEditor::Result;
using Frame = std::array<uint16_t, Width * Height + 2>;

static void tap(SettingsEditor& editor, int x, int y) {
    assert(editor.touch(x, y) == Result::None);
}
static Frame frame(const SettingsEditor& editor) {
    Frame pixels{};
    pixels.front() = pixels.back() = 0xBEEF;
    Canvas canvas(pixels.data() + 1);
    editor.render(canvas);
    assert(pixels.front() == 0xBEEF && pixels.back() == 0xBEEF);
    return pixels;
}
// A page with the shared question sheet over it, as the editor should have drawn it.
static Frame asked(Frame page, const SettingsEditor& editor, const Question& question,
                   std::string_view subject = {}) {
    Canvas canvas(page.data() + 1);
    canvas.setDaylight(editor.draft().daylight);
    Modal sheet;
    sheet.ask(question, subject);
    sheet.render(canvas);
    return page;
}
static uint16_t pixel(const SettingsEditor& editor, int x, int y) {
    return frame(editor)[1 + y * Width + x];
}
static void expectText(const SettingsEditor& editor, int x, int y, const char* text,
                       uint16_t ink, uint16_t surface, int scale = 1) {
    const auto actual = frame(editor);
    Frame expected{};
    Canvas canvas(expected.data() + 1);
    const int width = int(std::strlen(text)) * 6 * scale;
    canvas.fillRect(x, y, width, 8 * scale, surface);
    canvas.text(x, y, text, ink, scale);
    for (int py = y; py < y + 8 * scale; ++py)
        for (int px = x; px < x + width; ++px)
            assert(actual[1 + py * Width + px] == expected[1 + py * Width + px]);
}
static void assertFooter(const SettingsEditor& editor, bool changed, bool retry = false) {
    const auto& p = editor.draft().daylight ? Daylight : Classic;
    const auto actual = frame(editor);
    Frame expected{};
    Canvas canvas(expected.data() + 1);
    canvas.setDaylight(editor.draft().daylight);
    canvas.clear();
    const bool preferSave = changed || retry;
    theme::drawButton(canvas, 8, 196, 148, 40, changed ? "CANCEL" : "CLOSE", true, !preferSave);
    theme::drawButton(canvas, 164, 196, 148, 40, retry ? "RETRY SAVE" : changed ? "SAVE CHANGES" : "SAVE TO SD",
                      true, preferSave);
    const int footer = 1 + 196 * Width;
    assert(std::equal(actual.begin() + footer, actual.end() - 1, expected.begin() + footer));
    assert(actual[1 + 4 * Width + 266] == (changed ? p.accent : p.background));
}
static bool isQr(const SettingsEditor& editor) {
    const auto pixels = frame(editor);
    return std::count(pixels.begin(), pixels.end(), uint16_t(0xFFFF)) > 1000;
}
static bool same(const Config& a, const Config& b) {
    if (a.activeWifi != b.activeWifi || a.wifiNetworks.size() != b.wifiNetworks.size() ||
        a.apiName != b.apiName || a.apiToken != b.apiToken || a.country != b.country ||
        a.gpsBaud != b.gpsBaud || a.brightness != b.brightness || a.daylight != b.daylight ||
        a.screenTimeoutSeconds != b.screenTimeoutSeconds || a.ddc != b.ddc ||
        a.autoSync != b.autoSync || a.donate != b.donate || a.reducedMotion != b.reducedMotion) return false;
    for (size_t i = 0; i < a.wifiNetworks.size(); ++i) {
        const auto& x = a.wifiNetworks[i]; const auto& y = b.wifiNetworks[i];
        if (x.ssid != y.ssid || x.password != y.password || x.hidden != y.hidden) return false;
    }
    return true;
}
static Config initial() {
    Config config;
    config.wifiNetworks = {{"home;2.4", "p4ss;word\\", false}, {"open cafe", "", false}};
    config.apiName = "api-user";
    config.apiToken = "api-secret";
    config.country = "DE";
    config.gpsBaud = 115200;
    config.brightness = 42;
    config.ddc = config.reducedMotion = true;
    return config;
}
static void wifi(SettingsEditor& editor) { tap(editor, 10, 60); }
static void profile(SettingsEditor& editor, size_t index) { tap(editor, 10, 60 + int(index) * 26); }
static void keepProfile(SettingsEditor& editor) { tap(editor, 180, 210); }
static void back(SettingsEditor& editor) { tap(editor, 10, 205); }
// Drive the real keyboard, including shifts and symbol pages. Each field starts
// at page zero; no test-only mutator bypasses the editor or keyboard owners.
static void type(SettingsEditor& editor, const std::string& text) {
    const char* const pages[3][4] = {
        {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm_"},
        {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM_"},
        {"!@#$%^&*()", "-_+={}[]|\\", ":;\"'<>,.?", "/~`"}
    };
    int page = 0;
    for (char ch : text) {
        if (ch == ' ') { tap(editor, 120, 210); continue; }
        bool found = false;
        for (int step = 0; step < 3 && !found; ++step) {
            for (int row = 0; row < 4 && !found; ++row) {
                const char* keys = pages[page][row];
                const char* key = std::strchr(keys, ch);
                if (!key) continue;
                const int n = int(std::strlen(keys));
                const int left = (320 - (n * 28 + (n - 1) * 3)) / 2;
                tap(editor, left + int(key - keys) * 31 + 14, 40 + row * 40 + 18);
                found = true;
            }
            if (!found) { tap(editor, 10, 210); page = (page + 1) % 3; }
        }
        assert(found);
    }
}
static void replaceField(SettingsEditor& editor, int fieldY, size_t oldLength, const std::string& text, bool accept = true) {
    tap(editor, 10, fieldY);
    for (size_t i = 0; i < oldLength; ++i) tap(editor, 70, 210);
    type(editor, text);
    tap(editor, accept ? 220 : 280, 210);
}
static void assertQr(const SettingsEditor& editor, const WifiProfile& profile) {
    assert(isQr(editor));
    const auto actual = frame(editor);
    Frame expected{};
    Canvas canvas(expected.data() + 1);
    canvas.setDaylight(editor.draft().daylight);
    canvas.clear();
    WifiQr qr;
    assert(qr.encode(profile.ssid, profile.password,
                     profile.password.empty() ? WifiQrSecurity::Open : WifiQrSecurity::Wpa, profile.hidden));
    assert(qr.draw(canvas, 56, 16, 208));
    for (int y = 16; y < 224; ++y)
        for (int x = 56; x < 264; ++x)
            assert(actual[1 + y * Width + x] == expected[1 + y * Width + x]);
    const char* disclosure = profile.password.empty() ? "OPEN NETWORK / TAP TO CLOSE" : "SHARES PASSWORD / TAP TO CLOSE";
    canvas.fillRect(0,225,Width,15,canvas.palette().panel);
    canvas.text((Width - int(std::strlen(disclosure)) * 6) / 2, 229, disclosure);
    const int footer = 1 + 224 * Width;
    assert(std::equal(actual.begin() + footer, actual.end() - 1, expected.begin() + footer));
}

int main() {
    SettingsEditor editor;
    const Config firstBoot;
    editor.start(firstBoot);
    wifi(editor);
    tap(editor, 180, 210);
    const auto addNetwork = frame(editor);
    editor.start(firstBoot, SettingsEditor::Entry::AddWifi);
    assert(frame(editor) == addNetwork && !editor.dirty());
    keepProfile(editor);
    expectText(editor, 15, 183, "SSID REQUIRED / MAX 32 BYTES", Classic.text, Classic.panel);
    tap(editor, 180, 140); // The first profile's sync role is a readout.
    expectText(editor, 15, 183, "SSID REQUIRED / MAX 32 BYTES", Classic.text, Classic.panel);
    // Empty fields describe themselves in muted ink. An entered value uses text ink.
    expectText(editor, 16, 70, "TAP TO ENTER", Classic.muted, Classic.panel);
    expectText(editor, 16, 105, "NONE / OPEN NETWORK", Classic.muted, Classic.panel);
    replaceField(editor, 60, 0, "home");
    expectText(editor, 16, 70, "home", Classic.text, Classic.panel);
    keepProfile(editor);
    assert(editor.dirty() && editor.draft().wifi() && editor.draft().wifi()->ssid == "home");
    assert(firstBoot.wifiNetworks.empty());
    back(editor);
    assertFooter(editor, true);
    assert(editor.touch(180, 210) == Result::Save);
    editor.saving();
    editor.saveFinished(true, "SETTINGS SAVED");
    assert(!editor.dirty() && editor.touch(10, 205) == Result::Close);

    const Config source = initial();
    tap(editor, 10, 40);
    assert(!editor.active());
    for (bool namePresent : {false,true}) {
        Config partial = source;
        if (namePresent) partial.apiToken.clear();
        else partial.apiName.clear();
        editor.start(partial);
        expectText(editor,172,72,namePresent ? "ADD TOKEN" : "ADD NAME",Classic.text,Classic.panel,2);
        tap(editor,180,60);
        expectText(editor,8,161,"UPLOADS NEED BOTH AN API NAME AND TOKEN.",Classic.secondary,Classic.background);
    }
    editor.start(source);
    const auto home = frame(editor);
    assertFooter(editor, false);
    // Outside the screen, in the side margins and in the gaps between rows.
    for (const auto& point : {std::array<int, 2>{-1, 40}, {320, 40}, {10, -1}, {10, 240}, {7, 60}, {312, 60},
                              {10, 95}, {10, 141}, {10, 178}, {160, 120}})
        tap(editor, point[0], point[1]);
    assert(frame(editor) == home && same(editor.draft(), source));
    assert(!editor.dirty());
    assert(editor.touch(180,210) == Result::Save); // explicit recovery write of unchanged defaults is allowed
    editor.saveFinished(false, "STORAGE UNAVAILABLE / RETRY");
    assertFooter(editor, false, true);
    wifi(editor); back(editor);
    expectText(editor, 15, 183, "STORAGE UNAVAILABLE / RETRY", Classic.text, Classic.panel);
    assertFooter(editor, false, true);
    assert(editor.touch(180,210) == Result::Save);
    editor.saving();
    expectText(editor, 15, 183, "SAVING TO SD...", Classic.text, Classic.panel);
    editor.saveFinished(true, "SAVED");
    expectText(editor, 15, 183, "SAVED", Classic.text, Classic.panel);
    assertFooter(editor, false);

    // Cancel only the SSID field, then keep the profile: the original survives.
    wifi(editor); profile(editor, 0);
    replaceField(editor, 60, source.wifiNetworks[0].ssid.size(), "cancelled", false);
    keepProfile(editor);
    assert(same(editor.draft(), source));
    // Accepted field changes remain local to a profile until KEEP.
    profile(editor, 0);
    replaceField(editor, 104, source.wifiNetworks[0].password.size(), "changedpass");
    tap(editor, 10, 140);
    assert(same(editor.draft(), source));
    back(editor);
    assert(same(editor.draft(), source));

    // Keeping or editing an inactive network must not silently select it for sync.
    profile(editor, 1); keepProfile(editor);
    assert(same(editor.draft(), source) && !editor.dirty());
    profile(editor, 1); tap(editor, 180, 140); back(editor);
    assert(same(editor.draft(), source)); // cancelling also discards pending selection
    profile(editor, 1); tap(editor, 180, 140); tap(editor, 180, 140); keepProfile(editor);
    assert(same(editor.draft(), source)); // selection can be undone before keeping
    profile(editor, 1); tap(editor, 180, 140); keepProfile(editor);
    assert(editor.draft().activeWifi == 1);
    assert(editor.dirty());
    tap(editor, 275, 86);
    assertQr(editor, source.wifiNetworks[1]);
    tap(editor, 0, 0);
    assert(!isQr(editor));
    back(editor);
    assert(editor.touch(165, 200) == Result::Save);
    const Config selection = editor.draft();
    editor.saving();
    const auto pending = frame(editor);
    for (int y = 0; y < Height; y += 8)
        for (int x = 0; x < Width; x += 8) tap(editor, x, y);
    assert(editor.active() && same(editor.draft(), selection) && frame(editor) == pending);
    editor.saveFinished(false, "SD WRITE FAILED");
    assert(editor.active() && editor.dirty() && same(editor.draft(), selection));
    assertFooter(editor, true, true);
    const auto failure = frame(editor);
    tap(editor, 160, 180);
    assert(frame(editor) == failure); // inert touches cannot erase a save failure
    assert(editor.touch(165, 200) == Result::Save); // retry remains available
    editor.saving(); editor.saveFinished(true, "SAVED");
    assert(same(editor.draft(), selection) && !editor.dirty());
    assert(editor.touch(10,210) == Result::Close); // clean editor needs no discard step
    assert(!editor.active());

    // Changed credentials and hidden state cannot share an unsaved QR.
    editor.start(source); wifi(editor); profile(editor, 0);
    replaceField(editor, 104, source.wifiNetworks[0].password.size(), "new;pass\\");
    tap(editor, 10, 140); keepProfile(editor);
    const auto changed = editor.draft().wifiNetworks[0];
    assert(changed.password == "new;pass\\" && changed.hidden);
    const auto disabledShare = frame(editor);
    tap(editor, 275, 60);
    assert(!isQr(editor) && frame(editor) == disabledShare);
    back(editor);
    assert(editor.touch(165, 200) == Result::Save);
    editor.saving(); editor.saveFinished(false, "SD FULL");
    wifi(editor); tap(editor, 275, 60);
    assert(!isQr(editor));
    back(editor);
    assert(editor.touch(165, 200) == Result::Save);
    editor.saving(); editor.saveFinished(true, "SAVED");
    wifi(editor); tap(editor, 275, 60);
    assertQr(editor, changed);
    tap(editor, 0, 0);
    assert(!isQr(editor));

    // WiGLE fields use the same draft transaction and preserve exact whitespace.
    editor.start(source); tap(editor, 180, 60);
    tap(editor, 10, 60);
    tap(editor, 10, 210); tap(editor, 10, 210); // symbols
    const auto nameKeys = frame(editor);
    assert(nameKeys[1 + 124 * Width + 25] == Classic.background); // unavailable colon key
    tap(editor, 35, 136);
    assert(frame(editor) == nameKeys);
    tap(editor, 220, 210);
    assert(editor.draft().apiName == source.apiName && !editor.dirty());
    replaceField(editor, 60, source.apiName.size(), " name with spaces ");
    replaceField(editor, 104, source.apiToken.size(), " token:with\\symbols ");
    assert(editor.draft().apiName == " name with spaces ");
    assert(editor.draft().apiToken == " token:with\\symbols ");
    std::string error;
    assert(validateConfig(editor.draft(), error));
    replaceField(editor, 104, editor.draft().apiToken.size(), "cancelled token", false);
    assert(editor.draft().apiToken == " token:with\\symbols ");
    tap(editor, 10, 140); back(editor); tap(editor, 10, 120);
    assert(editor.draft().donate && editor.draft().autoSync);
    const Config changedSettings = editor.draft();
    const auto changedHome = frame(editor);
    back(editor); // dirty editor asks before discarding
    assert(editor.active() && editor.dirty() && same(editor.draft(), changedSettings));
    // The question is the shared sheet over the draft it is about.
    const auto discard = frame(editor);
    assert(discard != changedHome && discard == asked(changedHome, editor, questions::DiscardChanges));
    // Only its two answers take a tap: not the gutter between them, and not the cards,
    // the switch or the display row of the page underneath.
    tap(editor, 160, 210); tap(editor, 10, 190);
    tap(editor, 10, 60); tap(editor, 180, 60); tap(editor, 10, 120); tap(editor, 120, 162);
    assert(frame(editor) == discard && same(editor.draft(), changedSettings));
    back(editor); // keep editing
    assert(editor.active() && same(editor.draft(), changedSettings) && frame(editor) == changedHome);
    back(editor);
    assert(editor.touch(180, 210) == Result::Close);
    assert(!editor.active() && editor.draft().wifiNetworks.empty() && editor.draft().apiToken.empty());
    editor.start(source);
    assert(same(editor.draft(), source)); // global cancel did not modify caller
    // Opening the editor again withdraws a question left standing.
    tap(editor, 180, 120); back(editor);
    const auto standing = frame(editor);
    editor.start(source);
    const auto reopened = frame(editor);
    assert(reopened != standing);
    // The page takes taps again: the switch turns and turns back.
    tap(editor, 180, 120);
    assert(editor.dirty());
    tap(editor, 180, 120);
    assert(!editor.dirty() && frame(editor) == reopened);

    // Motion is a persisted preference in the same transaction, not an immediate override.
    tap(editor, 180, 120);
    assert(editor.dirty() && !editor.draft().reducedMotion && source.reducedMotion);
    assertFooter(editor, true);
    tap(editor, 180, 120);
    assert(!editor.dirty());
    assertFooter(editor, false);
    tap(editor, 180, 120);
    assert(editor.touch(180, 210) == Result::Save);
    editor.saving(); editor.saveFinished(true, "SAVED");
    assert(!editor.dirty() && !editor.draft().reducedMotion);
    editor.start(source);

    // Preview either scheme, adjust an arbitrary stored PWM percentage, then discard.
    tap(editor, 120, 162);
    const auto classicScreen = frame(editor);
    tap(editor, 190, 82);
    assert(editor.draft().daylight && !source.daylight && editor.dirty());
    assert(frame(editor)[1 + 18 * Width] != classicScreen[1 + 18 * Width]);
    tap(editor, 40, 82);
    assert(!editor.dirty() && frame(editor) == classicScreen);
    tap(editor, 190, 125);
    assert(editor.draft().brightness == 47 && source.brightness == 42);
    tap(editor, 40, 125);
    assert(!editor.dirty());
    for (int i = 0; i < 20; ++i) tap(editor, 40, 125);
    assert(editor.draft().brightness == 5);
    // A clamped endpoint must still lead back to the imported five-point steps.
    tap(editor, 190, 125);
    assert(editor.draft().brightness == 7);
    for (int i = 0; i < 7; ++i) tap(editor, 190, 125);
    assert(editor.draft().brightness == 42 && !editor.dirty());
    for (int i = 0; i < 25; ++i) tap(editor, 190, 125);
    assert(editor.draft().brightness == 100);
    tap(editor, 40, 125);
    assert(editor.draft().brightness == 97);
    for (int i = 0; i < 11; ++i) tap(editor, 40, 125);
    assert(editor.draft().brightness == 42 && !editor.dirty());
    tap(editor, 190, 82);
    back(editor); back(editor);
    assert(editor.touch(180, 210) == Result::Close);
    editor.start(source);
    assert(!editor.dirty() && !editor.draft().daylight && editor.draft().brightness == 42);
    tap(editor, 120, 162); tap(editor, 190, 82); tap(editor, 40, 125); back(editor);
    assert(editor.touch(180, 210) == Result::Save);
    editor.saving(); editor.saveFinished(false, "SD FULL");
    assert(editor.dirty() && editor.draft().daylight);
    assert(editor.touch(180, 210) == Result::Save);
    editor.saving(); editor.saveFinished(true, "SAVED");
    assert(!editor.dirty() && editor.draft().daylight && editor.draft().brightness == 37);
    wifi(editor); tap(editor, 275, 60);
    assertQr(editor, source.wifiNetworks[0]);

    // Imported seconds stay exact until a preset is explicitly selected.
    Config customSleep = source;
    customSleep.screenTimeoutSeconds = 73;
    editor.start(customSleep);
    tap(editor, 120, 162);
    const auto customFrame = frame(editor);
    tap(editor, 83, 170); // between 30 SEC and 1 MIN
    assert(!editor.dirty() && frame(editor) == customFrame);
    back(editor);
    assert(editor.draft().screenTimeoutSeconds == 73);
    tap(editor, 120, 162);
    tap(editor, 30, 170);
    assert(editor.draft().screenTimeoutSeconds == 30 && editor.dirty());
    tap(editor, 100, 170);
    assert(editor.draft().screenTimeoutSeconds == 60);
    tap(editor, 190, 170);
    assert(editor.draft().screenTimeoutSeconds == 300);
    tap(editor, 270, 170);
    assert(editor.draft().screenTimeoutSeconds == 0);
    back(editor); back(editor);
    assert(editor.touch(180, 210) == Result::Close);
    editor.start(customSleep);
    assert(editor.draft().screenTimeoutSeconds == 73);
    tap(editor, 120, 162); tap(editor, 270, 170); back(editor);
    assert(editor.touch(180, 210) == Result::Save);
    editor.saving(); editor.saveFinished(false, "SD FULL");
    assert(editor.dirty() && editor.draft().screenTimeoutSeconds == 0);
    assert(editor.touch(180, 210) == Result::Save);
    editor.saving(); editor.saveFinished(true, "SAVED");
    assert(!editor.dirty() && editor.draft().screenTimeoutSeconds == 0);
    editor.start(source);

    // Empty/short credentials and duplicate names cannot enter the draft list.
    wifi(editor); tap(editor, 165, 200); keepProfile(editor);
    assert(editor.draft().wifiNetworks.size() == 2);
    replaceField(editor, 60, 0, source.wifiNetworks[0].ssid);
    keepProfile(editor);
    assert(editor.draft().wifiNetworks.size() == 2);
    replaceField(editor, 60, source.wifiNetworks[0].ssid.size(), "new wifi");
    replaceField(editor, 104, 0, "short"); keepProfile(editor);
    assert(editor.draft().wifiNetworks.size() == 2);
    replaceField(editor, 104, 5, ""); keepProfile(editor);
    assert(editor.draft().wifiNetworks.size() == 3 && editor.draft().activeWifi == 0);
    profile(editor, 2); tap(editor, 180, 140); keepProfile(editor);
    assert(editor.draft().activeWifi == 2);
    tap(editor, 275, 112);
    assert(!isQr(editor));

    // Add up to the stored capacity, and prove the disabled ADD cannot become
    // an invisible sixth profile or accidentally route to a list row.
    for (int i = 3; i < int(Config::MaxWifiNetworks); ++i) {
        tap(editor, 165, 200);
        replaceField(editor, 60, 0, "wifi" + std::to_string(i));
        keepProfile(editor);
        assert(editor.draft().wifiNetworks.size() == size_t(i + 1));
    }
    const Config full = editor.draft();
    const auto fullList = frame(editor);
    expectText(editor, 252, 30, "5 / 5 USED", Classic.secondary, Classic.background);
    assert(pixel(editor, 12, 200) == Classic.accent);
    tap(editor, 165, 200);
    assert(frame(editor) == fullList);
    // No transition: the next tap still opens row zero of the existing list.
    profile(editor, 0); back(editor);
    assert(same(editor.draft(), full));
    assert(!isQr(editor));

    // Forget has a separate confirmation, adjusts the active selection when a
    // preceding row vanishes, and remains an unsaved transaction.
    profile(editor, 0);
    const auto editing = frame(editor);
    tap(editor, 20, 170);
    // The same sheet, naming the network, over the profile it would remove.
    const auto forget = frame(editor);
    assert(forget != editing &&
           forget == asked(editing, editor, questions::ForgetNetwork, full.wifiNetworks[0].ssid));
    // The fields, the switches and the row that raised it are out of reach under it.
    tap(editor, 20, 60); tap(editor, 20, 100); tap(editor, 20, 130); tap(editor, 200, 130);
    tap(editor, 20, 170); tap(editor, 160, 210);
    assert(frame(editor) == forget && same(editor.draft(), full));
    back(editor);
    assert(frame(editor) == editing);
    back(editor);
    assert(same(editor.draft(), full));
    profile(editor, 0); tap(editor, 20, 170); tap(editor, 165, 200);
    assert(editor.draft().wifiNetworks.size() == Config::MaxWifiNetworks - 1);
    expectText(editor, 252, 30, "4 / 5 USED", Classic.secondary, Classic.background);
    assert(pixel(editor, 168, 200) == Classic.accent);
    assert(editor.draft().activeWifi == full.activeWifi - 1);
    while (!editor.draft().wifiNetworks.empty()) {
        const size_t selected = editor.draft().activeWifi;
        profile(editor, selected); tap(editor, 20, 170); tap(editor, 165, 200);
        assert(editor.draft().activeWifi == 0);
    }
    frame(editor);
    back(editor);
    back(editor);
    assert(editor.touch(180, 210) == Result::Close);
    editor.start(source);
    assert(same(editor.draft(), source));
    wifi(editor); tap(editor, 275, 60);
    assertQr(editor, source.wifiNetworks[0]);
    tap(editor, 0, 0);
    tap(editor, 275, 86);
    assertQr(editor, source.wifiNetworks[1]); // disclosure follows the tapped QR row
    // A profile row holds a name over a line of detail. Both stand between the ends of the
    // sync mark: two clear rows under the row's top edge and two above its bottom edge.
    for (const bool daylight : {false, true}) {
        const auto& p = daylight ? Daylight : Classic;
        Config rows;
        rows.daylight = daylight;
        rows.wifiNetworks = {{"TALL NAME", "password1", false}, {"gypsy quay", "", true}};
        SettingsEditor list;
        list.start(rows);
        wifi(list);
        expectText(list, 252, 30, "2 / 5 USED", p.secondary, p.background);
        const auto shown = frame(list);
        const auto at = [&](int x, int y) { return shown[1 + y * Width + x]; };
        for (int row = 0; row < 2; ++row) {
            const int y = 52 + row * 25;
            expectText(list, 17, y + 3, row ? "gypsy quay" : "TALL NAME", p.text, p.panel);
            expectText(list, 17, y + 13, row ? "HIDDEN / OPEN" : "SYNC NETWORK / PASSWORD", p.secondary, p.panel);
            assert(at(14, y) == p.edge && at(14, y + 22) == p.edge);
            for (int x = 14; x < 226; ++x)
                assert(at(x, y + 1) == p.panel && at(x, y + 2) == p.panel && at(x, y + 21) == p.panel);
            assert(at(11, y + 3) == (row ? p.panel : p.accent) && at(11, y + 19) == (row ? p.panel : p.accent));
            assert(at(11, y + 2) == p.panel && at(11, y + 20) == p.panel);
            // The profile and SHARE QR share a single outline, with a divider in the touch gutter.
            for (int x = 243; x <= 250; ++x)
                assert(at(x, y) == p.edge && at(x, y + 22) == p.edge && at(x, y + 2) == p.panel);
            assert(at(247, y + 11) == p.edge);
            tap(list, 244, y + 11);
            tap(list, 249, y + 11);
            assert(frame(list) == shown);
        }
    }
    std::cout << "Settings checks passed: transactional field/profile/global edits, profile capacity/selection/removal, durable QR identity, save retry and touch exclusion\n";
}
