#include "warhog/observation.hpp"

namespace warhog {

bool ScanObservation::valid() const {
    return bssid != std::array<uint8_t, 6>{} && !(bssid[0] & 1) && ssid.back() == '\0' &&
           channelFrequency(channel) != 0 && rssi >= -127 && rssi <= 0 &&
           static_cast<unsigned>(auth) <= static_cast<unsigned>(Auth::Unknown);
}

bool Record::exportable() const {
    return radio.valid() && position.usable(capturedMs) && validUtcEpoch(utc) &&
           timeSource != TimeSource::None && frequencyMhz == channelFrequency(radio.channel);
}

uint16_t channelFrequency(uint16_t channel) {
    if (channel >= 1 && channel <= 13) return static_cast<uint16_t>(2407 + channel * 5);
    if (channel == 14) return 2484;
    // 20 MHz primary channels. Scan scheduling must also obey country policy.
    if ((channel >= 36 && channel <= 64 && channel % 4 == 0) ||
        (channel >= 100 && channel <= 144 && channel % 4 == 0) ||
        (channel >= 149 && channel <= 177 && (channel - 149) % 4 == 0))
        return static_cast<uint16_t>(5000 + channel * 5);
    return 0;
}
const char* authText(Auth auth) {
    // Scan records retain authentication modes, not pairwise/group ciphers.
    // Do not manufacture CCMP/TKIP capabilities in exported observations.
    switch (auth) {
        case Auth::Open: return "[ESS]";
        case Auth::Wep: return "[WEP][ESS]";
        case Auth::Wpa: return "[WPA-PSK][ESS]";
        case Auth::Wpa2: return "[WPA2-PSK][ESS]";
        case Auth::WpaWpa2: return "[WPA-PSK][WPA2-PSK][ESS]";
        case Auth::Enterprise: return "[WPA2-EAP][ESS]";
        case Auth::Wpa3: return "[WPA3-SAE][ESS]";
        case Auth::Wpa2Wpa3: return "[WPA2-PSK][WPA3-SAE][ESS]";
        default: return "[UNKNOWN][ESS]";
    }
}

} // namespace warhog
