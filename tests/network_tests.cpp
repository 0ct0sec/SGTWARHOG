#include "network.hpp"
#include "network_fake.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

extern "C" void sntp_sync_time(struct timeval *);
using namespace warhog;
namespace fake = network_fake;
namespace fs = std::filesystem;

namespace {
TrustedClock trusted;
int64_t wallTime = 0;
unsigned received = 0;
uint64_t now() { return uint64_t(fake::state.monotonicUs / 1000); }
bool clockReady() { return trusted.utc(now()) != 0; }
void receiveTime(int64_t epoch, uint64_t receivedMs) {
    assert(!fake::state.sntpRunning);
    ++received;
    if (trusted.sync(epoch, receivedMs, TimeSource::Ntp)) wallTime = trusted.utc(now());
}
const NetworkClock clockOwner{clockReady, receiveTime};
void ntp(int64_t epoch) {
    timeval tv{};
    tv.tv_sec = epoch;
    sntp_sync_time(&tv);
}
void gps() {
    assert(trusted.sync(1791892800, now(), TimeSource::Gnss));
    wallTime = trusted.utc(now());
}
void initialize(const Config &config) {
    fake::reset(); trusted = {}; wallTime = 0; received = 0;
    assert(radioInit(config));
}
void startup() {
    Config config;
    const std::vector<std::string> order{
        "netif_init", "event_loop", "netif_sta", "event_group", "wifi_handler", "ip_handler",
        "wifi_init", "wifi_storage", "wifi_mode", "wifi_country", "wifi_start", "wifi_band", "wifi_power_save"};
    initialize(config);
    assert(fake::state.calls == order);
    for (size_t i = 0; i < order.size(); ++i) {
        fake::reset();
        fake::state.failAt = order[i];
        assert(!radioInit(config));
        assert(fake::state.calls == std::vector<std::string>(order.begin(), order.begin() + i + 1));
    }
}
void configFiles(const std::string &root) {
    Config config;
    config.ssid = "existing"; config.brightness = 42;
    std::string error;
    const auto path = root + "/warhog.json";
    assert(loadConfig(config, path.c_str(), error));
    assert(config.ssid == "existing" && config.brightness == 42);
    const auto write = [&](const std::string &text) {
        std::ofstream out(path, std::ios::binary);
        out.write(text.data(), text.size());
        assert(out.good());
    };
    std::vector<std::string> invalid{
        "", "[]", "{} trailing", R"({"wifi_ssid":"a","wifi_ssid":"b"})",
        R"({"unknown":1,"unknown":2})", R"({"wifi_ssid":"a\u0000b"})",
        R"({"brightness":5.5})", R"({"brightness":101})", R"({"brightness":4})",
        R"({"gps_baud":9601})", R"({"gps_baud":9600.5})", R"({"gps_transport":"usb"})",
        R"({"country":"pl"})", R"({"country":"POL"})", R"({"auto_sync":1})",
        R"({"donate":"true"})", R"({"reduced_motion":null})", std::string(2049, ' '),
        std::string("{\"wifi_ssid\":\"") + std::string(33, 'a') + "\"}",
        std::string("{\"wifi_password\":\"") + std::string(64, 'a') + "\"}"};
    invalid.emplace_back("{}\0{}", 5);
    for (const auto &text : invalid) {
        write(text);
        assert(!loadConfig(config, path.c_str(), error));
        assert(!error.empty());
        assert(config.ssid == "existing" && config.brightness == 42 && config.country == "PL");
    }
    write(R"({"wifi_ssid":"home","wifi_password":"password","wigle_api_name":"name","wigle_api_token":"token","country":"US","gps_transport":"ddc","gps_baud":115200,"brightness":100,"auto_sync":true,"donate":true,"reduced_motion":true})");
    assert(loadConfig(config, path.c_str(), error));
    assert(config.ssid == "home" && config.password == "password" && config.credentials());
    assert(config.apiName == "name" && config.apiToken == "token" && config.country == "US");
    assert(config.ddc && config.gpsBaud == 115200 && config.brightness == 100);
    assert(config.autoSync && config.donate && config.reducedMotion);
    write("{}");
    assert(loadConfig(config, path.c_str(), error));
    assert(config.ssid.empty() && !config.credentials() && config.country == "PL");
    assert(!config.ddc && config.gpsBaud == 9600 && config.brightness == 75);
}
void syncFailures(const std::string &root) {
    Config config; config.ssid = "home";
    Store store(root);
    for (const char *failure : {"wifi_config", "wifi_connect"}) {
        initialize(config); fake::state.failAt = failure;
        const auto result = synchronize(config, store, clockOwner);
        assert(result.message == "WIFI CONNECT FAILED");
        assert(fake::state.disconnects == 1 && !networkConnected());
        assert(!fake::state.sntpStarts);
        if (std::string(failure) == "wifi_config") assert(!fake::called("wifi_connect"));
    }
    for (const auto bits : {0u, 2u}) {
        initialize(config); fake::state.connectBits = bits;
        assert(synchronize(config, store, clockOwner).message == "HOME WIFI UNAVAILABLE");
        assert(fake::state.disconnects == 1 && !networkConnected() && !fake::state.sntpStarts);
    }
}
void timeOwnership(const std::string &root) {
    Config config; config.ssid = "home";
    Store store(root);
    initialize(config); gps();
    assert(synchronize(config, store, clockOwner).message == "TIME READY - SD UNAVAILABLE");
    assert(fake::state.disconnects == 1 && !fake::state.sntpStarts && received == 0);
    // A GNSS fix acquired while connecting is visible before deciding to start SNTP.
    initialize(config); fake::state.onConnect = gps;
    assert(synchronize(config, store, clockOwner).message == "TIME READY - SD UNAVAILABLE");
    assert(!fake::state.sntpStarts && received == 0 && wallTime == 1791892800);
    // An accepted NTP candidate is applied only after the client has stopped.
    initialize(config); fake::state.onDelay = [] { ntp(1791892800); };
    assert(synchronize(config, store, clockOwner).message == "TIME READY - SD UNAVAILABLE");
    assert(fake::state.sntpStarts == 1 && fake::state.sntpStops == 1 && fake::state.delays == 1);
    assert(received == 1 && trusted.source(now()) == TimeSource::Ntp && wallTime == 1791892800);
    assert(fake::state.disconnects == 1 && !networkConnected());
    // GNSS arriving during the wait interrupts it. A queued NTP candidate must
    // still pass through TrustedClock and cannot replace that fresh GNSS time.
    initialize(config); fake::state.onDelay = [] { gps(); ntp(1791899999); };
    assert(synchronize(config, store, clockOwner).message == "TIME READY - SD UNAVAILABLE");
    assert(fake::state.delays == 1 && fake::state.sntpStops == 1 && received == 1);
    assert(trusted.source(now()) == TimeSource::Gnss && wallTime == 1791892800);
    initialize(config); fake::state.onDelay = gps;
    assert(synchronize(config, store, clockOwner).message == "TIME READY - SD UNAVAILABLE");
    assert(fake::state.delays == 1 && fake::state.sntpStops == 1 && received == 0);
    for (const int64_t invalid : {int64_t(0), int64_t(1704067199), int64_t(4102444800)}) {
        initialize(config); fake::state.onDelay = [invalid] { ntp(invalid); };
        assert(synchronize(config, store, clockOwner).message == "UTC NEEDED FOR SECURE UPLOAD");
        assert(fake::state.delays == 100 && fake::state.sntpStops == 1 && received == 0);
        assert(!clockReady() && wallTime == 0 && fake::state.disconnects == 1);
    }
}
void uploadFailure(const std::string &root) {
    Config config; config.ssid = "home";
    initialize(config); gps();
    SurveyEngine engine;
    Store store(root + "/capture");
    assert(store.open(engine));
    assert(synchronize(config, store, clockOwner).message == "TIME READY - ADD WIGLE KEY");
    assert(fake::state.disconnects == 1);
    config.apiName = "name"; config.apiToken = "token";
    ScanObservation scan;
    scan.bssid = {2, 1, 2, 3, 4, 5}; scan.channel = 6; scan.rssi = -40;
    Position position;
    position.valid = true; position.source = PositionSource::Gnss; position.accuracyM = 5;
    position.receivedMs = now(); position.latitude = 52; position.longitude = 21;
    assert(engine.observe(scan, position, trusted, now(), Store::append, &store) == ObserveResult::Stored);
    assert(store.exportBatches(engine.sequence()));
    const auto batches = store.batches();
    assert(batches.size() == 1);
    assert(synchronize(config, store, clockOwner).message == "UPLOAD UNKNOWN - CHECK ACCOUNT");
    assert(fake::state.disconnects == 2 && !networkConnected());
    assert(store.receipt(batches[0]).state == 'U');
    Receipt pending; pending.state = 'P'; pending.transaction = "transaction1";
    assert(store.saveReceipt(batches[0], pending));
    assert(synchronize(config, store, clockOwner).message == "RECEIPT CHECK FAILED");
    assert(fake::state.disconnects == 3 && !networkConnected());
    assert(store.receipt(batches[0]).state == 'P');
}
} // namespace
int main() {
    char temp[] = "/tmp/sgtwarhog-network-XXXXXX";
    assert(mkdtemp(temp));
    startup(); configFiles(temp); syncFailures(temp); timeOwnership(temp); uploadFailure(temp);
    fs::remove_all(temp);
    std::cout << "network lifecycle/configuration contracts passed\n";
}
