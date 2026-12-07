#include "warhog/device/config_store.hpp"
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <unistd.h>

using namespace warhog;
namespace fs = std::filesystem;
namespace {
bool failSync = false;
std::string fatDirectory;
unsigned renameCalls = 0;
std::set<unsigned> failRenames;
void clearFaults() { failSync = false; renameCalls = 0; failRenames.clear(); }
void write(const std::string &path, const std::string &text) {
    std::ofstream out(path, std::ios::binary);
    out.write(text.data(), text.size());
    out.close();
    assert(out.good());
}
std::string read(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    assert(in.good());
    return std::string(std::istreambuf_iterator<char>(in), {});
}
std::string scenario(const std::string &root, const std::string &name) {
    fs::create_directory(root + '/' + name);
    return root + '/' + name + "/warhog.json";
}
Config existing() {
    Config config;
    config.wifiNetworks = {{"existing", "password", false}};
    config.brightness = 42;
    return config;
}
void unchanged(const Config &config) {
    assert(config.wifiNetworks.size() == 1 && config.wifi()->ssid == "existing");
    assert(config.wifi()->password == "password" && !config.wifi()->hidden);
    assert(config.brightness == 42 && config.country == "PL");
}
void parsing(const std::string &root) {
    Config config = existing();
    std::string error = "stale error";
    const auto path = scenario(root, "parsing");
    assert(loadConfig(config, path.c_str(), error) && error.empty());
    unchanged(config);
    std::vector<std::string> invalid{
        "", "[]", "{} trailing", R"({"wifi_ssid":"a","wifi_ssid":"b"})",
        R"({"unknown":1,"unknown":2})", R"({"wifi_ssid":"a\u0000b"})",
        R"({"wifi_ssid":"a\n"})", R"({"wifi_ssid":"a\u007f"})",
        R"({"brightness":5.5})", R"({"brightness":101})", R"({"brightness":4})",
        R"({"brightness":075})", R"({"brightness":75.})", R"({"brightness":7.e1})",
        R"({"screen_timeout_seconds":-00})", R"({"unknown":[-.5]})",
        "{\v\"brightness\":75}", "{\"brightness\":75}\f",
        R"({"daylight":1})", R"({"daylight":"false"})",
        R"({"screen_timeout_seconds":-1})", R"({"screen_timeout_seconds":3601})",
        R"({"screen_timeout_seconds":0.5})", R"({"screen_timeout_seconds":"60"})",
        R"({"gps_baud":9601})", R"({"gps_baud":9600.5})", R"({"gps_transport":"usb"})",
        R"({"country":"pl"})", R"({"country":"POL"})", R"({"auto_sync":1})",
        R"({"donate":"true"})", R"({"reduced_motion":null})", std::string(8193, ' '),
        R"({"wifi_networks":{}})", R"({"wifi_networks":[{}]})",
        R"({"wifi_networks":["home"]})", R"({"wifi_networks":[{"ssid":"home","ssid":"away"}]})",
        R"({"wifi_networks":[{"ssid":"home","hidden":1}]})",
        R"({"wifi_networks":[{"ssid":"home","password":"short"}]})",
        R"({"wifi_networks":[{"ssid":"home"},{"ssid":"home"}]})",
        R"({"wifi_networks":[],"wifi_ssid":"home"})",
        R"({"wifi_networks":[],"wifi_password":""})",
        R"({"wifi_networks":[{"ssid":"a"},{"ssid":"b"},{"ssid":"c"},{"ssid":"d"},{"ssid":"e"},{"ssid":"f"}]})",
        R"({"active_wifi":-1})", R"({"active_wifi":1})", R"({"active_wifi":0.5})",
        R"({"wifi_networks":[{"ssid":"home"}],"active_wifi":1})",
        R"({"wifi_password":"password"})", R"({"wigle_api_name":"name:extra"})",
        R"({"wigle_api_token":"a\t"})", R"({"unknown":{"nested":1,"nested":2}})",
        R"({"unknown":"\u0000"})", R"({"unknown":"\u0001"})",
        R"({"wifi_ssid":"caf\u00eg"})", R"({"country\u00eg":"US"})",
        R"({"wifi_ssid":"\ud800"})", R"({"wifi_ssid":"\udc00"})",
        std::string("{\"wifi_ssid\":\"") + std::string(33, 'a') + "\"}",
        std::string("{\"wifi_ssid\":\"") + char(0xc0) + char(0xaf) + "\"}",
        std::string("{\"wifi_ssid\":\"") + char(0xe2) + char(0x82) + "\"}",
        std::string("{\"wifi_password\":\"") + std::string(64, 'a') + "\"}",
        R"({"wifi_ssid":"home","wifi_password":"caf\u00e912345"})"};
    invalid.emplace_back("{}\0{}", 5);
    invalid.push_back("{\"unknown\":" + std::string(20, '[') + "0" + std::string(20, ']') + "}");
    for (const auto &text : invalid) {
        write(path, text);
        assert(!loadConfig(config, path.c_str(), error));
        assert(!error.empty());
        unchanged(config);
    }
    write(path, R"({"wifi_ssid":"home","wifi_password":"password","wigle_api_name":"name","wigle_api_token":"token","country":"US","gps_transport":"ddc","gps_baud":115200,"brightness":100,"auto_sync":true,"donate":true,"reduced_motion":true})");
    assert(loadConfig(config, path.c_str(), error) && error.empty());
    assert(config.wifi()->ssid == "home" && config.wifi()->password == "password");
    assert(config.apiName == "name" && config.apiToken == "token" && config.credentials());
    assert(config.country == "US" && config.ddc && config.gpsBaud == 115200);
    assert(config.brightness == 100 && config.autoSync && config.donate && config.reducedMotion);
    write(path, R"({"wifi_networks":[{"ssid":"open"},{"ssid":"home\\u0000","password":" pass:;\\\"word ","hidden":true}],"active_wifi":1})");
    assert(loadConfig(config, path.c_str(), error));
    assert(config.wifiNetworks.size() == 2 && config.activeWifi == 1);
    assert(config.wifi()->ssid == "home\\u0000" && config.wifi()->password == " pass:;\\\"word ");
    assert(config.wifi()->hidden && config.wifiNetworks[0].password.empty());
    write(path, R"({"wifi_ssid":"caf\u00e9 \uD83D\uDC17 \\u00eg"})");
    assert(loadConfig(config, path.c_str(), error));
    assert(config.wifi()->ssid == "caf\xc3\xa9 \xf0\x9f\x90\x97 \\u00eg");
    write(path, R"({"wifi_ssid":"","wifi_password":""})");
    assert(loadConfig(config, path.c_str(), error));
    assert(!config.wifi() && !config.credentials() && config.country == "PL");
    assert(config.ddc && config.gpsBaud == 9600 && config.brightness == 75);
    assert(config.screenTimeoutSeconds == 60 && !config.daylight);
    write(path, R"({"screen_timeout_seconds":3600})");
    assert(loadConfig(config, path.c_str(), error) && config.screenTimeoutSeconds == 3600);
    write(path, "\r\n{\t\"screen_timeout_seconds\" : 1.20E+02, \"brightness\": 500e-1,"
                "\"note\":\"075 and 7.e1\" }\n");
    assert(loadConfig(config, path.c_str(), error));
    assert(config.screenTimeoutSeconds == 120 && config.brightness == 50);
    write(path, R"({"wigle_api_name":"partial"})");
    assert(loadConfig(config, path.c_str(), error) && !config.credentials());
    write(path, "{}");
    assert(loadConfig(config, path.c_str(), error) && config.apiName.empty() && config.ddc);
}

void gpsTransport(const std::string &root) {
    const auto path = scenario(root, "gps-transport");
    Config config;
    std::string error;
    assert(config.ddc);
    assert(loadConfig(config, path.c_str(), error) && config.ddc);
    // Explicit UART wiring must survive parsing and subsequent settings saves.
    write(path, R"({"gps_transport":"uart","gps_baud":38400})");
    assert(loadConfig(config, path.c_str(), error) && !config.ddc && config.gpsBaud == 38400);
    assert(saveConfig(config, path.c_str(), error));
    Config restored;
    assert(loadConfig(restored, path.c_str(), error) && !restored.ddc && restored.gpsBaud == 38400);
    // An omitted field uses the same default as a device without a config file.
    write(path, "{}");
    assert(loadConfig(config, path.c_str(), error) && config.ddc && config.gpsBaud == 9600);
}

void roundTrip(const std::string &root) {
    const auto path = scenario(root, "roundtrip");
    Config config;
    config.wifiNetworks = {{"cafe\xc3\xa9;,:\\\"", " pass:;\\\"word ", true},
                           {"open", "", false}, {std::string(32, 's'), std::string(63, 'p'), false},
                           {"fourth", "eight888", false}, {"fifth", "", true}};
    config.activeWifi = 2;
    config.apiName = "api_name";
    config.apiToken = "a:;\\\"&=%?# token";
    config.country = "US"; config.gpsBaud = 57600; config.brightness = 5;
    config.screenTimeoutSeconds = 0;
    config.daylight = true;
    config.ddc = true; config.autoSync = true; config.donate = true; config.reducedMotion = true;
    std::string error;
    assert(saveConfig(config, path.c_str(), error) && error.empty());
    assert(!fs::exists(path + ".tmp") && !fs::exists(path + ".bak"));
    Config restored;
    assert(loadConfig(restored, path.c_str(), error));
    assert(restored.wifiNetworks.size() == 5 && restored.activeWifi == 2);
    for (size_t i = 0; i < config.wifiNetworks.size(); ++i) {
        assert(restored.wifiNetworks[i].ssid == config.wifiNetworks[i].ssid);
        assert(restored.wifiNetworks[i].password == config.wifiNetworks[i].password);
        assert(restored.wifiNetworks[i].hidden == config.wifiNetworks[i].hidden);
    }
    assert(restored.apiName == config.apiName && restored.apiToken == config.apiToken);
    assert(restored.country == "US" && restored.gpsBaud == 57600 && restored.brightness == 5);
    assert(restored.screenTimeoutSeconds == 0 && restored.daylight);
    assert(restored.ddc && restored.autoSync && restored.donate && restored.reducedMotion);
    const auto original = read(path);
    auto invalid = config;
    invalid.screenTimeoutSeconds = 3601;
    assert(!saveConfig(invalid, path.c_str(), error) && read(path) == original);
    invalid = config;
    invalid.wifiNetworks.push_back({"sixth", "", false});
    assert(!saveConfig(invalid, path.c_str(), error) && read(path) == original);
    invalid = config; invalid.activeWifi = 5;
    assert(!saveConfig(invalid, path.c_str(), error) && read(path) == original);
    invalid = config; invalid.wifiNetworks[0].password = "short";
    assert(!saveConfig(invalid, path.c_str(), error) && read(path) == original);
    invalid = config; invalid.wifiNetworks[0].ssid.assign("a\0b", 3);
    assert(!saveConfig(invalid, path.c_str(), error) && read(path) == original);
    invalid = config; invalid.wifiNetworks[0].ssid = "open";
    assert(!saveConfig(invalid, path.c_str(), error) && read(path) == original);
    config.wifiNetworks.clear(); config.activeWifi = 0;
    assert(saveConfig(config, path.c_str(), error));
    assert(loadConfig(restored, path.c_str(), error) && !restored.wifi());
}

void failures(const std::string &root) {
    Config old = existing(), replacement = old;
    replacement.wifiNetworks[0].ssid = "replacement";
    replacement.brightness = 88;
    std::string error;
    const auto path = scenario(root, "failures");
    assert(saveConfig(old, path.c_str(), error));
    const auto original = read(path);
    failSync = true;
    assert(!saveConfig(replacement, path.c_str(), error));
    assert(error == "CONFIG STAGING WRITE FAILED" && read(path) == original);
    clearFaults();
    Config loaded;
    assert(loadConfig(loaded, path.c_str(), error)); unchanged(loaded);
    // Failure to move the original leaves it intact.
    failRenames = {1};
    assert(!saveConfig(replacement, path.c_str(), error));
    assert(error == "CONFIG BACKUP CREATE FAILED" && read(path) == original);
    clearFaults();
    // Promotion fails after backup rotation: rollback restores the old file.
    failRenames = {2};
    assert(!saveConfig(replacement, path.c_str(), error));
    assert(error == "CONFIG COMMIT FAILED" && read(path) == original);
    clearFaults();
    // If both promotion and rollback fail, boot restores the last commit.
    failRenames = {2, 3};
    assert(!saveConfig(replacement, path.c_str(), error));
    assert(error == "CONFIG RECOVERY NEEDED / REBOOT");
    assert(!fs::exists(path) && read(path + ".bak") == original && fs::exists(path + ".tmp"));
    clearFaults();
    loaded = {};
    assert(loadConfig(loaded, path.c_str(), error)); unchanged(loaded);
    assert(read(path) == original);
    assert(saveConfig(replacement, path.c_str(), error));
    assert(loadConfig(loaded, path.c_str(), error) && loaded.wifi()->ssid == "replacement");
    // Stage/backup/primary path obstructions never remove original content.
    const auto obstruction = scenario(root, "obstruction");
    assert(saveConfig(old, obstruction.c_str(), error));
    for (const std::string suffix : {".tmp", ".bak"}) {
        fs::create_directory(obstruction + suffix);
        assert(!saveConfig(replacement, obstruction.c_str(), error));
        assert(read(obstruction) == original);
        fs::remove(obstruction + suffix);
    }
    assert(!saveConfig(old, (root + "/absent/file.json").c_str(), error));
    assert(!saveConfig(old, nullptr, error));
    assert(!loadConfig(loaded, "", error));
    unchanged(old);
}

void directoryAtConfigPath(const std::string &root) {
    const auto path = scenario(root, "directory-at-config");
    Config loaded = existing();
    std::string error;
    for (const std::string &obstruction : {path, path + ".bak"}) {
        fs::create_directory(obstruction);
        fatDirectory = obstruction;
        assert(!loadConfig(loaded, path.c_str(), error) && !error.empty());
        unchanged(loaded);
        assert(fs::is_directory(obstruction));
        fatDirectory.clear();
        fs::remove(obstruction);
    }
}

void recovery(const std::string &root) {
    Config old = existing(), replacement = old;
    replacement.wifiNetworks[0].ssid = "replacement";
    std::string error;
    const auto path = scenario(root, "recovery");
    assert(saveConfig(old, path.c_str(), error));
    const auto original = read(path);
    fs::rename(path, path + ".bak");
    write(path + ".tmp", "{\"wifi_networks\": [");
    Config loaded;
    failRenames = {1}; renameCalls = 0;
    assert(!loadConfig(loaded, path.c_str(), error) && !loaded.wifi());
    assert(read(path + ".bak") == original);
    clearFaults();
    assert(loadConfig(loaded, path.c_str(), error)); unchanged(loaded);
    assert(read(path) == original);
    // An existing committed primary wins over old backup and partial staging.
    write(path + ".bak", original);
    assert(saveConfig(replacement, path.c_str(), error));
    write(path + ".bak", original);
    write(path + ".tmp", "partial");
    assert(loadConfig(loaded, path.c_str(), error) && loaded.wifi()->ssid == "replacement");
    // Corrupt primary is surfaced rather than silently rolling back edits.
    write(path, "invalid");
    loaded = old;
    assert(!loadConfig(loaded, path.c_str(), error)); unchanged(loaded);
    assert(read(path) == "invalid" && read(path + ".bak") == original);
    fs::remove(path);
    write(path + ".bak", "invalid backup");
    assert(!loadConfig(loaded, path.c_str(), error)); unchanged(loaded);
    assert(!fs::exists(path) && read(path + ".bak") == "invalid backup");
    // An explicit repair save can replace an unreadable configuration. Keep the
    // original backup intact until the verified replacement reaches its final name.
    clearFaults();
    failRenames = {1};
    assert(!saveConfig(replacement, path.c_str(), error) && error == "CONFIG COMMIT FAILED");
    assert(!fs::exists(path) && read(path + ".bak") == "invalid backup");
    clearFaults();
    assert(saveConfig(replacement, path.c_str(), error));
    assert(loadConfig(loaded, path.c_str(), error) && loaded.wifi()->ssid == "replacement");
    assert(!fs::exists(path + ".bak") && !fs::exists(path + ".tmp"));
    // No committed file means the first interrupted save has no effect.
    fs::remove(path);
    write(path + ".tmp", original);
    loaded = {};
    assert(loadConfig(loaded, path.c_str(), error) && !loaded.wifi());
    // A failed save after interrupted rotation leaves the old commit recoverable.
    write(path + ".bak", original);
    clearFaults();
    failRenames = {1};
    assert(!saveConfig(replacement, path.c_str(), error));
    assert(!fs::exists(path) && read(path + ".bak") == original);
    clearFaults();
    assert(loadConfig(loaded, path.c_str(), error)); unchanged(loaded);
    fs::rename(path, path + ".bak");
    assert(saveConfig(replacement, path.c_str(), error));
    assert(loadConfig(loaded, path.c_str(), error) && loaded.wifi()->ssid == "replacement");
}

void repairWithBackup(const std::string &root) {
    const auto path = scenario(root, "repair-with-backup");
    const Config old = existing();
    Config replacement = old, loaded;
    replacement.brightness = 88;
    std::string error;
    assert(saveConfig(old, path.c_str(), error));
    const auto original = read(path);
    for (const std::string &damaged : {std::string("partial edit"), std::string(8193, 'x')}) {
        write(path, damaged);
        write(path + ".bak", original);
        clearFaults();
        failSync = true;
        assert(!saveConfig(replacement, path.c_str(), error));
        assert(read(path) == damaged && read(path + ".bak") == original);
        clearFaults();
        failRenames = {2}; // Staging promotion fails after the damaged primary was moved.
        assert(!saveConfig(replacement, path.c_str(), error));
        assert(read(path) == damaged && fs::exists(path + ".bak") && read(path + ".bak") == original);
        clearFaults();
        failRenames = {2, 3};
        assert(!saveConfig(replacement, path.c_str(), error) && !fs::exists(path));
        assert(read(path + ".bak") == original && read(path + ".repair.tmp") == damaged);
        clearFaults();
        assert(loadConfig(loaded, path.c_str(), error)); unchanged(loaded);
        assert(saveConfig(replacement, path.c_str(), error));
        assert(loadConfig(loaded, path.c_str(), error) && loaded.brightness == 88);
        assert(read(path + ".repair.tmp") == damaged);
        fs::remove(path + ".repair.tmp");
    }
    // An earlier repair can remain on the card while the next repair completes.
    write(path, "partial edit");
    write(path + ".bak", original);
    write(path + ".repair.tmp", "previous repair");
    fs::create_directory(path + ".repair.1.tmp");
    assert(saveConfig(replacement, path.c_str(), error) && error.empty());
    assert(read(path + ".repair.tmp") == "previous repair" && fs::is_directory(path + ".repair.1.tmp"));
    assert(!fs::exists(path + ".bak") && !fs::exists(path + ".repair.2.tmp"));
    // When the primary is healthy it remains the newest committed rollback.
    write(path + ".bak", original);
    clearFaults();
    failRenames = {2, 3};
    assert(!saveConfig(old, path.c_str(), error));
    clearFaults();
    assert(loadConfig(loaded, path.c_str(), error) && loaded.brightness == 88);
}
} // namespace

extern "C" FILE *__real_fopen(const char *, const char *);
extern "C" FILE *__wrap_fopen(const char *path, const char *mode) {
    if (fatDirectory == path) {
        // FatFs reports FR_NO_FILE (ENOENT) when asked to open a directory.
        errno = ENOENT;
        return nullptr;
    }
    return __real_fopen(path, mode);
}
extern "C" int __real_rename(const char *, const char *);
extern "C" int __wrap_rename(const char *from, const char *to) {
    if (failRenames.count(++renameCalls)) { errno = EIO; return -1; }
    return __real_rename(from, to);
}
extern "C" int __real_fsync(int);
extern "C" int __wrap_fsync(int descriptor) {
    if (failSync) { errno = EIO; return -1; }
    return __real_fsync(descriptor);
}
int main() {
    char temp[] = "/tmp/sgtwarhog-config-XXXXXX";
    assert(mkdtemp(temp));
    parsing(temp); gpsTransport(temp); roundTrip(temp); failures(temp); directoryAtConfigPath(temp);
    recovery(temp); repairWithBackup(temp);
    fs::remove_all(temp);
    std::cout << "configuration profiles, validation and persistence recovery passed\n";
}
