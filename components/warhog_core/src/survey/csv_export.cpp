#include "warhog/csv_export.hpp"

#include <cstdio>
#if __has_include("sdkconfig.h")
#include "sdkconfig.h"
#endif

namespace warhog {

namespace {

std::string csvText(const char* text, size_t length) {
    std::string result = "\"";
    for (size_t i = 0; i < length && text[i]; ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c == '"') result += '"';
        // Preserve CSV structure and prevent control-byte terminal injection.
        result += (c < 32 || c == 127) ? ' ' : static_cast<char>(c);
    }
    result += '"';
    return result;
}
std::string timestamp(int64_t epoch) {
    // Civil date conversion is platform-independent, including 32-bit time_t.
    int64_t z = epoch / 86400 + 719468;
    const int64_t era = z / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = static_cast<int>(yoe + era * 400);
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    const auto seconds = static_cast<unsigned>(epoch % 86400);
    char out[32];
    std::snprintf(out, sizeof(out), "%04d-%02u-%02u %02u:%02u:%02u", y, m, d,
                  seconds / 3600, (seconds / 60) % 60, seconds % 60);
    return out;
}
std::string mac(const ScanObservation& s) {
    char out[18];
    std::snprintf(out, sizeof(out), "%02X:%02X:%02X:%02X:%02X:%02X", s.bssid[0],
                  s.bssid[1], s.bssid[2], s.bssid[3], s.bssid[4], s.bssid[5]);
    return out;
}

} // namespace

std::string wigleHeader(size_t age) {
    // Files on cards were written with these bytes, so an entry is never edited.
    // A change to the header goes in as a new first entry, with kWigleHeaders raised.
    static const char* const written[kWigleHeaders] = {
#if CONFIG_WARHOG_BOARD_WS_C5_35
        "WigleWifi-1.6,appRelease=SGT-WARHOG-0.1,model=ESP32-C5-Touch-LCD-3.5,release=0.1,device=warhog,display=320x480,board=ESP32-C5,brand=Waveshare,star=Sol,body=3,subBody=0\r\n"
        "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude,AltitudeMeters,AccuracyMeters,RCOIs,MfgrId,Type\r\n",
#endif
        "WigleWifi-1.6,appRelease=SGT-WARHOG-0.1,model=ESP32-C5-Touch-LCD-2.8,release=0.1,device=warhog,display=240x320,board=ESP32-C5,brand=Waveshare,star=Sol,body=3,subBody=0\r\n"
        "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude,AltitudeMeters,AccuracyMeters,RCOIs,MfgrId,Type\r\n",
        "WigleWifi-1.6,appRelease=SGT-WARHOG-0.1,model=ESP32-C5-Touch-LCD-2.8,release=0.1,device=SGT-WARHOG,display=240x320,board=ESP32-C5,brand=Waveshare,star=Sol,body=3,subBody=0\r\n"
        "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude,AltitudeMeters,AccuracyMeters,RCOIs,MfgrId,Type\r\n",
#if !CONFIG_WARHOG_BOARD_WS_C5_35
        "WigleWifi-1.6,appRelease=SGT-WARHOG-0.1,model=ESP32-C5-Touch-LCD-3.5,release=0.1,device=warhog,display=320x480,board=ESP32-C5,brand=Waveshare,star=Sol,body=3,subBody=0\r\n"
        "MAC,SSID,AuthMode,FirstSeen,Channel,Frequency,RSSI,CurrentLatitude,CurrentLongitude,AltitudeMeters,AccuracyMeters,RCOIs,MfgrId,Type\r\n",
#endif
    };
    return written[age < kWigleHeaders ? age : 0];
}
std::string wigleRow(const Record& record) {
    if (!record.exportable()) return {};
    char values[224], altitude[32] = "";
    if (record.position.altitudeValid) std::snprintf(altitude, sizeof(altitude), "%.1f", double(record.position.altitudeM));
    std::snprintf(values, sizeof(values), ",%u,%u,%d,%.7f,%.7f,%s,%.1f,,,WIFI\r\n",
        record.radio.channel, record.frequencyMhz, record.radio.rssi, record.position.latitude,
        record.position.longitude, altitude, double(record.position.accuracyM));
    return mac(record.radio) + ',' + csvText(record.radio.ssid.data(), 32) + ',' +
           authText(record.radio.auth) + ',' + timestamp(record.utc) + values;
}
std::string diagnosticCsvHeader() {
    return "MAC,SSID,Channel,Frequency,RSSI,UTC,Latitude,Longitude,PositionSource,AccuracyMeters,AccuracyEstimated,TimeSource,CapturedMonotonicMs,Exportable\r\n";
}
std::string diagnosticCsvRow(const Record& record) {
    char values[96], location[160] = ",,,,,";
    std::snprintf(values, sizeof(values), ",%u,%u,%d,", record.radio.channel, record.frequencyMhz, record.radio.rssi);
    std::string row = mac(record.radio) + ',' + csvText(record.radio.ssid.data(), 32) + values;
    if (record.utc) row += timestamp(record.utc);
    if (record.position.usable(record.capturedMs)) std::snprintf(location, sizeof(location), ",%.7f,%.7f,%s,%.1f,",
        record.position.latitude, record.position.longitude, positionSourceText(record.position.source), double(record.position.accuracyM));
    row += location;
    std::snprintf(values, sizeof(values), "%u,%u,%llu,%u\r\n", unsigned(record.position.accuracyEstimated),
        unsigned(record.timeSource), static_cast<unsigned long long>(record.capturedMs), unsigned(record.exportable()));
    return row + values;
}

} // namespace warhog
