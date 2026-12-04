#include "warhog/config.hpp"
#include "warhog/text.hpp"

namespace warhog {
namespace {
bool fail(std::string &error, const char *message) {
    error = message;
    return false;
}
} // namespace

bool validateConfig(const Config &config, std::string &error) {
    error.clear();
    if (config.wifiNetworks.size() > Config::MaxWifiNetworks)
        return fail(error, "MAXIMUM 5 SAVED NETWORKS");
    if ((config.wifiNetworks.empty() && config.activeWifi != 0) ||
        (!config.wifiNetworks.empty() && !config.wifi()))
        return fail(error, "SELECT A SAVED WI-FI");
    for (size_t i = 0; i < config.wifiNetworks.size(); ++i) {
        const auto &wifi = config.wifiNetworks[i];
        if (wifi.ssid.empty() || !validUtf8Text(wifi.ssid, 32))
            return fail(error, "SSID NEEDS 1-32 UTF-8 BYTES");
        if (!wifi.password.empty() && (wifi.password.size() < 8 || wifi.password.size() > 63 ||
                                       !printableAscii(wifi.password)))
            return fail(error, "PASSWORD: EMPTY OR 8-63 ASCII");
        for (size_t j = 0; j < i; ++j)
            if (wifi.ssid == config.wifiNetworks[j].ssid)
                return fail(error, "WI-FI ALREADY SAVED");
    }
    if (!validUtf8Text(config.apiName, 128) || config.apiName.find(':') != std::string::npos)
        return fail(error, "INVALID WIGLE API NAME");
    if (!validUtf8Text(config.apiToken, 128))
        return fail(error, "INVALID WIGLE API TOKEN");
    if (config.country.size() != 2 || config.country[0] < 'A' || config.country[0] > 'Z' ||
        config.country[1] < 'A' || config.country[1] > 'Z')
        return fail(error, "COUNTRY NEEDS TWO CAPITALS");
    if (config.gpsBaud != 9600 && config.gpsBaud != 19200 && config.gpsBaud != 38400 &&
        config.gpsBaud != 57600 && config.gpsBaud != 115200)
        return fail(error, "GPS BAUD INVALID");
    if (config.brightness < 5 || config.brightness > 100)
        return fail(error, "BRIGHTNESS NEEDS 5-100");
    if (config.screenTimeoutSeconds > Config::MaxScreenTimeoutSeconds)
        return fail(error, "SCREEN TIMEOUT NEEDS 0-3600 SECONDS");
    return true;
}
} // namespace warhog
