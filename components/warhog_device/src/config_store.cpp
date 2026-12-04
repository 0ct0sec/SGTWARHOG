#include "warhog/config.hpp"
#include "warhog/device/json_fields.hpp"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace warhog {
namespace {
constexpr size_t MaxConfigBytes = 8192;
enum class ReadResult { Ok, Missing, Failed };

bool fail(std::string &error, const char *message) {
    error = message;
    return false;
}

bool textValid(const std::string &text, size_t maximum) {
    if (text.size() > maximum)
        return false;
    // Keep credentials byte-exact while excluding control characters and
    // malformed UTF-8, which cannot be shared reliably with a phone QR reader.
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i++]);
        if (c < 0x20 || c == 0x7f)
            return false;
        if (c < 0x80)
            continue;
        unsigned remaining = 0;
        uint32_t code = 0, minimum = 0;
        if (c >= 0xc2 && c <= 0xdf) {
            remaining = 1;
            code = c & 0x1f;
            minimum = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            remaining = 2;
            code = c & 0x0f;
            minimum = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            remaining = 3;
            code = c & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (remaining > text.size() - i)
            return false;
        while (remaining--) {
            const auto next = static_cast<unsigned char>(text[i++]);
            if ((next & 0xc0) != 0x80)
                return false;
            code = (code << 6) | (next & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
            return false;
    }
    return true;
}

bool passwordValid(const std::string &password) {
    if (!password.empty() && (password.size() < 8 || password.size() > 63))
        return false;
    for (const unsigned char c : password)
        if (c < 0x20 || c > 0x7e)
            return false;
    return true;
}

bool boundedJson(const std::string &text) {
    bool inString = false;
    unsigned depth = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (!c)
            return false;
        if (inString) {
            if (c == '\\' && i + 1 < text.size()) {
                // cJSON uses C strings and would silently truncate this escape.
                // An escaped backslash followed by literal u0000 is legitimate.
                if (text.compare(i, 6, "\\u0000") == 0)
                    return false;
                ++i;
            } else if (c == '"') {
                inString = false;
            } else if (static_cast<unsigned char>(c) < 0x20) {
                return false;
            }
        } else if (c == '"') {
            inString = true;
        } else if (c == '{' || c == '[') {
            if (++depth > 8)
                return false;
        } else if (c == '}' || c == ']') {
            if (!depth)
                return false;
            --depth;
        }
    }
    return !inString && depth == 0;
}

bool unambiguous(const cJSON *node) {
    if (cJSON_IsString(node) &&
        (!node->valuestring || !textValid(node->valuestring, MaxConfigBytes)))
        return false;
    for (auto *item = node->child; item; item = item->next) {
        if (cJSON_IsObject(node) && (!item->string || !textValid(item->string, MaxConfigBytes) ||
                                     json::uniqueField(node, item->string) != item))
            return false;
        if (!unambiguous(item))
            return false;
    }
    return true;
}

bool jsonString(const cJSON *root, const char *key, std::string &value, size_t maximum) {
    const auto *v = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!v)
        return true;
    if (!cJSON_IsString(v) || !v->valuestring || !textValid(v->valuestring, maximum))
        return false;
    value = v->valuestring;
    return true;
}

bool jsonBool(const cJSON *root, const char *key, bool &value) {
    const auto *v = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!v)
        return true;
    if (!cJSON_IsBool(v))
        return false;
    value = cJSON_IsTrue(v);
    return true;
}

bool parseConfig(const std::string &text, Config &config, std::string &error) {
    if (text.empty() || !boundedJson(text))
        return fail(error, "INVALID WARHOG.JSON");
    const char *end = nullptr;
    cJSON *root = cJSON_ParseWithLengthOpts(text.c_str(), text.size() + 1, &end, true);
    struct Document {
        cJSON *root;
        ~Document() {
            cJSON_Delete(root);
        }
    } document{root};
    if (!root || end != text.c_str() + text.size() || !cJSON_IsObject(root))
        return fail(error, "INVALID WARHOG.JSON");
    if (!unambiguous(root))
        return fail(error, "DUPLICATE / INVALID CONFIG FIELD");
    Config parsed;
    bool ok = jsonString(root, "wigle_api_name", parsed.apiName, 128) &&
              jsonString(root, "wigle_api_token", parsed.apiToken, 128) &&
              jsonString(root, "country", parsed.country, 2);
    const auto *networks = cJSON_GetObjectItemCaseSensitive(root, "wifi_networks");
    const auto *legacySsid = cJSON_GetObjectItemCaseSensitive(root, "wifi_ssid");
    const auto *legacyPassword = cJSON_GetObjectItemCaseSensitive(root, "wifi_password");
    if (networks) {
        if (!cJSON_IsArray(networks) ||
            cJSON_GetArraySize(networks) > int(Config::MaxWifiNetworks) || legacySsid ||
            legacyPassword)
            return fail(error, "WI-FI PROFILES INVALID");
        for (auto *item = networks->child; item; item = item->next) {
            WifiProfile profile;
            ok = ok && cJSON_IsObject(item) && jsonString(item, "ssid", profile.ssid, 32) &&
                 jsonString(item, "password", profile.password, 63) &&
                 jsonBool(item, "hidden", profile.hidden);
            parsed.wifiNetworks.push_back(std::move(profile));
        }
    } else {
        WifiProfile profile;
        ok = ok && jsonString(root, "wifi_ssid", profile.ssid, 32) &&
             jsonString(root, "wifi_password", profile.password, 63);
        if (!profile.ssid.empty())
            parsed.wifiNetworks.push_back(std::move(profile));
        else if (!profile.password.empty())
            ok = false;
    }
    const auto *v = cJSON_GetObjectItemCaseSensitive(root, "active_wifi");
    if (v) {
        unsigned selected = 0;
        ok = ok && json::unsignedInteger(v, 0, Config::MaxWifiNetworks - 1, selected);
        parsed.activeWifi = selected;
    }
    std::string transport = parsed.ddc ? "ddc" : "uart";
    ok = ok && jsonString(root, "gps_transport", transport, 4) &&
         (transport == "uart" || transport == "ddc");
    parsed.ddc = transport == "ddc";
    v = cJSON_GetObjectItemCaseSensitive(root, "gps_baud");
    if (v) {
        unsigned baud = 0;
        ok = ok && json::unsignedInteger(v, 9600, 115200, baud);
        parsed.gpsBaud = baud;
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "brightness");
    if (v) {
        unsigned brightness = 0;
        ok = ok && json::unsignedInteger(v, 5, 100, brightness);
        parsed.brightness = uint8_t(brightness);
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "screen_timeout_seconds");
    if (v) {
        unsigned seconds = 0;
        ok = ok && json::unsignedInteger(v, 0, Config::MaxScreenTimeoutSeconds, seconds);
        parsed.screenTimeoutSeconds = uint16_t(seconds);
    }
    ok = ok && jsonBool(root, "daylight", parsed.daylight) &&
         jsonBool(root, "auto_sync", parsed.autoSync) &&
         jsonBool(root, "donate", parsed.donate) &&
         jsonBool(root, "reduced_motion", parsed.reducedMotion);
    if (!ok)
        return fail(error, "CONFIG FIELD INVALID");
    if (!validateConfig(parsed, error))
        return false;
    config = std::move(parsed);
    return true;
}

ReadResult readFile(const std::string &path, std::string &data, std::string &error) {
    FILE *file = fopen(path.c_str(), "rb");
    if (!file) {
        if (errno == ENOENT)
            return ReadResult::Missing;
        fail(error, "CONFIG READ FAILED");
        return ReadResult::Failed;
    }
    // Heap allocation keeps boot and radio-owner stacks bounded.
    data.resize(MaxConfigBytes + 1);
    const size_t n = fread(data.data(), 1, data.size(), file);
    bool ok = !ferror(file) && n <= MaxConfigBytes;
    if (fclose(file) != 0)
        ok = false;
    if (!ok) {
        fail(error, "CONFIG TOO LARGE / READ ERROR");
        return ReadResult::Failed;
    }
    data.resize(n);
    return ReadResult::Ok;
}

std::string quoted(const std::string &text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '\\' || c == '"')
            out += '\\';
        out += c;
    }
    return out + '"';
}

std::string serialize(const Config &config) {
    std::string out = "{\n  \"wifi_networks\": [";
    for (size_t i = 0; i < config.wifiNetworks.size(); ++i) {
        const auto &wifi = config.wifiNetworks[i];
        out += i ? ",\n    " : "\n    ";
        out += "{\"ssid\":" + quoted(wifi.ssid) + ",\"password\":" + quoted(wifi.password) +
               ",\"hidden\":" + (wifi.hidden ? "true" : "false") + "}";
    }
    out += "\n  ],\n  \"active_wifi\": " + std::to_string(config.activeWifi) +
           ",\n  \"wigle_api_name\": " + quoted(config.apiName) +
           ",\n  \"wigle_api_token\": " + quoted(config.apiToken) +
           ",\n  \"country\": " + quoted(config.country) +
           ",\n  \"gps_transport\": " + quoted(config.ddc ? "ddc" : "uart") +
           ",\n  \"gps_baud\": " + std::to_string(config.gpsBaud) +
           ",\n  \"brightness\": " + std::to_string(config.brightness) +
           ",\n  \"daylight\": " + (config.daylight ? "true" : "false") +
           ",\n  \"screen_timeout_seconds\": " + std::to_string(config.screenTimeoutSeconds) +
           ",\n  \"auto_sync\": " + (config.autoSync ? "true" : "false") +
           ",\n  \"donate\": " + (config.donate ? "true" : "false") +
           ",\n  \"reduced_motion\": " + (config.reducedMotion ? "true" : "false") + "\n}\n";
    return out;
}

bool regularOrMissing(const std::string &path, bool &exists) {
    struct stat info{};
    if (stat(path.c_str(), &info) == 0) {
        exists = true;
        return S_ISREG(info.st_mode);
    }
    exists = false;
    return errno == ENOENT;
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
        if (wifi.ssid.empty() || !textValid(wifi.ssid, 32))
            return fail(error, "SSID NEEDS 1-32 UTF-8 BYTES");
        if (!passwordValid(wifi.password))
            return fail(error, "PASSWORD: EMPTY OR 8-63 ASCII");
        for (size_t j = 0; j < i; ++j)
            if (wifi.ssid == config.wifiNetworks[j].ssid)
                return fail(error, "WI-FI ALREADY SAVED");
    }
    if (!textValid(config.apiName, 128) || config.apiName.find(':') != std::string::npos)
        return fail(error, "INVALID WIGLE API NAME");
    if (!textValid(config.apiToken, 128))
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

bool loadConfig(Config &config, const char *path, std::string &error) {
    error.clear();
    if (!path || !*path)
        return fail(error, "CONFIG PATH INVALID");
    std::string data;
    const auto status = readFile(path, data, error);
    if (status == ReadResult::Failed)
        return false;
    Config parsed;
    if (status == ReadResult::Ok) {
        if (!parseConfig(data, parsed, error))
            return false;
    } else {
        // If power failed between FAT's two renames, the last committed file
        // is still in .bak. Staging alone is never evidence of a committed save.
        const auto backup = std::string(path) + ".bak";
        const auto backupStatus = readFile(backup, data, error);
        if (backupStatus == ReadResult::Missing)
            return true;
        if (backupStatus != ReadResult::Ok || !parseConfig(data, parsed, error))
            return fail(error, "CONFIG BACKUP RECOVERY FAILED");
        if (rename(backup.c_str(), path) != 0)
            return fail(error, "CONFIG BACKUP RESTORE FAILED");
    }
    config = std::move(parsed);
    return true;
}

bool saveConfig(const Config &config, const char *path, std::string &error) {
    if (!validateConfig(config, error))
        return false;
    if (!path || !*path)
        return fail(error, "CONFIG PATH INVALID");
    const std::string primary = path, stage = primary + ".tmp", backup = primary + ".bak";
    bool existed = false, backupExists = false, stageExists = false;
    if (!regularOrMissing(primary, existed) || !regularOrMissing(backup, backupExists) ||
        !regularOrMissing(stage, stageExists))
        return fail(error, "CONFIG PATH UNAVAILABLE");
    if (!existed && backupExists) {
        Config recovered;
        if (!loadConfig(recovered, path, error))
            return false;
        existed = true;
    }
    const auto data = serialize(config);
    FILE *file = fopen(stage.c_str(), "wb");
    if (!file)
        return fail(error, "CONFIG STAGING OPEN FAILED");
    bool ok = fwrite(data.data(), 1, data.size(), file) == data.size() && fflush(file) == 0 &&
              fsync(fileno(file)) == 0;
    if (fclose(file) != 0)
        ok = false;
    if (!ok)
        return fail(error, "CONFIG STAGING WRITE FAILED");
    std::string checked;
    if (readFile(stage, checked, error) != ReadResult::Ok || checked != data)
        return fail(error, "CONFIG STAGING VERIFY FAILED");
    // Newlib's FAT rename cannot replace its destination. Keep the original
    // until the complete new file is flushed and byte-verified, then rotate.
    if (remove(backup.c_str()) != 0 && errno != ENOENT)
        return fail(error, "CONFIG BACKUP REMOVE FAILED");
    if (existed && rename(primary.c_str(), backup.c_str()) != 0)
        return fail(error, "CONFIG BACKUP CREATE FAILED");
    if (rename(stage.c_str(), primary.c_str()) != 0) {
        if (existed && rename(backup.c_str(), primary.c_str()) != 0)
            return fail(error, "CONFIG RECOVERY NEEDED / REBOOT");
        return fail(error, "CONFIG COMMIT FAILED");
    }
    // The primary is committed. Failed cleanup leaves a harmless older backup;
    // reporting save failure here would incorrectly keep the old RAM settings.
    remove(backup.c_str());
    return true;
}
} // namespace warhog
