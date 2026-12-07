#include "warhog/device/config_store.hpp"
#include "warhog/text.hpp"
#include "warhog/device/json_fields.hpp"
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

namespace warhog {
namespace {
constexpr size_t MaxConfigBytes = 8192;
enum class ReadResult { Ok, Missing, TooLarge, Failed };

bool fail(std::string &error, const char *message) {
    error = message;
    return false;
}

bool unambiguous(const cJSON *node) {
    if (cJSON_IsString(node) &&
        (!node->valuestring || !validUtf8Text(node->valuestring, MaxConfigBytes)))
        return false;
    for (auto *item = node->child; item; item = item->next) {
        if (cJSON_IsObject(node) && (!item->string || !validUtf8Text(item->string, MaxConfigBytes) ||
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
    if (!cJSON_IsString(v) || !v->valuestring || !validUtf8Text(v->valuestring, maximum))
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
    cJSON *root = json::parseObject(text, MaxConfigBytes);
    if (!root)
        return fail(error, "INVALID WARHOG.JSON");
    struct Document {
        cJSON *root;
        ~Document() {
            cJSON_Delete(root);
        }
    } document{root};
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
        if (errno == ENOENT) {
            // FatFs also reports ENOENT when the name belongs to a directory.
            struct stat info{};
            if (stat(path.c_str(), &info) != 0 && errno == ENOENT)
                return ReadResult::Missing;
        }
        fail(error, "CONFIG READ FAILED");
        return ReadResult::Failed;
    }
    // Heap allocation keeps boot and radio-owner stacks bounded.
    data.resize(MaxConfigBytes + 1);
    const size_t n = fread(data.data(), 1, data.size(), file);
    bool ok = !ferror(file);
    if (fclose(file) != 0)
        ok = false;
    if (!ok || n > MaxConfigBytes) {
        fail(error, "CONFIG TOO LARGE / READ ERROR");
        return ok ? ReadResult::TooLarge : ReadResult::Failed;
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

bool loadConfig(Config &config, const char *path, std::string &error) {
    error.clear();
    if (!path || !*path)
        return fail(error, "CONFIG PATH INVALID");
    std::string data;
    const auto status = readFile(path, data, error);
    if (status == ReadResult::Failed || status == ReadResult::TooLarge)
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
    // FAT rename needs an empty destination. With no primary, leave any
    // backup in place until the verified replacement reaches its final name.
    std::string repair;
    bool repairingPrimary = false;
    if (existed && backupExists) {
        Config previous;
        std::string parseError;
        const auto status = readFile(primary, checked, parseError);
        if (status == ReadResult::Failed || status == ReadResult::Missing)
            return fail(error, "CONFIG PRIMARY READ FAILED");
        repairingPrimary = status == ReadResult::TooLarge || !parseConfig(checked, previous, parseError);
        if (repairingPrimary) {
            // Hold the damaged primary separately to preserve the backup even
            // if both promotion and rollback fail. An older repair may remain.
            repair = primary + ".repair.tmp";
            struct stat info{};
            for (unsigned suffix = 1; stat(repair.c_str(), &info) == 0; ++suffix)
                repair = primary + ".repair." + std::to_string(suffix) + ".tmp";
            if (errno != ENOENT)
                return fail(error, "CONFIG REPAIR PATH UNAVAILABLE");
        }
    }
    const char *rollback = repairingPrimary ? repair.c_str() : backup.c_str();
    if (existed) {
        if (backupExists && !repairingPrimary && remove(backup.c_str()) != 0 && errno != ENOENT)
            return fail(error, "CONFIG BACKUP REMOVE FAILED");
        if (rename(primary.c_str(), rollback) != 0)
            return fail(error, "CONFIG BACKUP CREATE FAILED");
    }
    if (rename(stage.c_str(), primary.c_str()) != 0) {
        if (existed && rename(rollback, primary.c_str()) != 0)
            return fail(error, "CONFIG RECOVERY NEEDED / REBOOT");
        return fail(error, "CONFIG COMMIT FAILED");
    }
    // The primary is committed. Failed cleanup leaves a harmless older backup;
    // reporting save failure here would incorrectly keep the old RAM settings.
    remove(backup.c_str());
    if (repairingPrimary)
        remove(repair.c_str());
    return true;
}
} // namespace warhog
