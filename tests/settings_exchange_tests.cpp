#include "recon/settings_exchange.hpp"
#include <cassert>

using namespace warhog;
using namespace warhog::recon;

int main() {
    Config initial;
    initial.brightness = 25;
    initial.wifiNetworks = {{"home", "", false}};
    SettingsExchange exchange;
    assert(exchange.initialize(initial));
    const auto boot = exchange.readForDisplay();
    assert(boot.preferences.brightness == 25 && !boot.result);

    Config edit = initial;
    edit.brightness = 90;
    edit.daylight = true;
    edit.reducedMotion = true;
    edit.screenTimeoutSeconds = 120;
    edit.wifiNetworks.front().ssid = "away";

    // The survey command queue declined the first request.
    assert(exchange.stageDraft(edit));
    exchange.cancelDraft();
    assert(!exchange.draft() && !exchange.readForDisplay().result);
    assert(exchange.saved().wifi()->ssid == "home");

    assert(exchange.stageDraft(edit));
    edit.brightness = 95;
    assert(!exchange.stageDraft(edit));
    assert(exchange.draft()->brightness == 90);
    assert(exchange.readForDisplay().preferences.brightness == 25);

    exchange.finishSave({false, "SD WRITE FAILED"});
    assert(!exchange.draft() && !exchange.stageDraft(edit));
    const auto failure = exchange.readForDisplay();
    assert(failure.result && !failure.result->saved && failure.result->error == "SD WRITE FAILED");
    assert(failure.preferences.brightness == 25 && !failure.preferences.daylight);
    assert(exchange.saved().wifi()->ssid == "home");
    assert(!exchange.readForDisplay().result);

    assert(exchange.stageDraft(edit));
    const auto candidate = exchange.draft();
    assert(candidate && candidate->brightness == 95 && candidate->wifi()->ssid == "away");
    exchange.finishSave({true, {}});
    assert(!exchange.stageDraft(initial));
    const auto success = exchange.readForDisplay();
    assert(success.result && success.result->saved && success.result->error.empty());
    assert(success.preferences.brightness == 95 && success.preferences.daylight);
    assert(success.preferences.reducedMotion && success.preferences.timeoutSeconds == 120);
    assert(!exchange.readForDisplay().result && exchange.saved().wifi()->ssid == "away");
    assert(failure.result->error == "SD WRITE FAILED"); // The display owns its earlier reply.
}
