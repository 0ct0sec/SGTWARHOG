#include "sync/network.hpp"
#include "warhog/config.hpp"
#include "warhog/journal_store.hpp"
#include "warhog/survey_engine.hpp"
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
struct ProgressLog {
    const Config &config;
    std::vector<std::string> messages;
    static void record(const char *message, void *context) {
        auto &log = *static_cast<ProgressLog *>(context);
        const std::string value = message;
        assert(!value.empty() && value.size() < 32); // Fits the live status model.
        for (const auto &secret : {log.config.apiName, log.config.apiToken,
                                  log.config.wifi()->ssid, log.config.wifi()->password})
            if (!secret.empty()) assert(value.find(secret) == std::string::npos);
        log.messages.push_back(value);
    }
    NetworkObserver observer() { return {record, this}; }
};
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
        "nvs_init", "netif_init", "event_loop", "netif_sta", "event_group", "wifi_handler", "ip_handler",
        "wifi_init", "wifi_storage", "wifi_mode", "wifi_country", "wifi_start", "wifi_band", "wifi_power_save"};
    initialize(config);
    assert(fake::state.calls == order);
    assert(fake::state.wifiStorage == WIFI_STORAGE_RAM && fake::state.warnings.empty());
    for (const esp_err_t error : {ESP_ERR_NVS_NO_FREE_PAGES, ESP_ERR_NVS_NEW_VERSION_FOUND, ESP_FAIL}) {
        fake::reset();
        fake::state.nvsResult = error;
        assert(radioInit(config));
        assert(fake::state.calls == order); // No erase or reinitialization of factory NVS.
        assert(fake::state.started && fake::state.wifiStorage == WIFI_STORAGE_RAM);
        assert(fake::state.warnings.size() == 1);
        assert(fake::state.warnings.front().find(esp_err_to_name(error)) != std::string::npos);
    }
    for (size_t i = 1; i < order.size(); ++i) {
        fake::reset();
        fake::state.failAt = order[i];
        assert(!radioInit(config));
        assert(fake::state.calls == std::vector<std::string>(order.begin(), order.begin() + i + 1));
    }
}
void syncFailures(const std::string &root) {
    Config config; config.wifiNetworks.push_back({"home", "", false});
    Store store(root);
    for (const char *failure : {"wifi_config", "wifi_connect"}) {
        initialize(config); fake::state.failAt = failure;
        const auto result = synchronize(config, store, clockOwner);
        assert(result.message == "WI-FI CONNECT FAILED");
        assert(fake::state.disconnects == 1 && !networkConnected());
        assert(!fake::state.sntpStarts);
        if (std::string(failure) == "wifi_config") assert(!fake::called("wifi_connect"));
    }
    for (const auto bits : {0u, 2u}) {
        initialize(config); fake::state.connectBits = bits;
        assert(synchronize(config, store, clockOwner).message == "SYNC NETWORK UNAVAILABLE");
        assert(fake::state.disconnects == 1 && !networkConnected() && !fake::state.sntpStarts);
    }
}
void selectedNetwork(const std::string &root) {
    Config config;
    Store store(root);
    initialize(config);
    assert(synchronize(config, store, clockOwner).message == "ADD WI-FI IN COMMS");
    assert(!fake::called("wifi_config") && !fake::called("wifi_connect"));
    config.wifiNetworks = {{"other", "password", false}, {std::string(32, 'x'), "secret123", true}};
    config.activeWifi = 1;
    initialize(config); gps();
    assert(synchronize(config, store, clockOwner).message == "TIME READY / SD UNAVAILABLE");
    assert(std::memcmp(fake::state.wifiConfig.sta.ssid, config.wifi()->ssid.data(), 32) == 0);
    assert(std::string(reinterpret_cast<char *>(fake::state.wifiConfig.sta.password)) == "secret123");
    assert(fake::state.disconnects == 1);
    config.wifiNetworks[1].ssid.push_back('x');
    initialize(config);
    assert(synchronize(config, store, clockOwner).message == "SSID NEEDS 1-32 UTF-8 BYTES");
    assert(!fake::called("wifi_config"));
}
void timeOwnership(const std::string &root) {
    Config config; config.wifiNetworks.push_back({"home", "", false});
    Store store(root);
    initialize(config); gps();
    assert(synchronize(config, store, clockOwner).message == "TIME READY / SD UNAVAILABLE");
    assert(fake::state.disconnects == 1 && !fake::state.sntpStarts && received == 0);
    // A GNSS fix acquired while connecting is visible before deciding to start SNTP.
    initialize(config); fake::state.onConnect = gps;
    assert(synchronize(config, store, clockOwner).message == "TIME READY / SD UNAVAILABLE");
    assert(!fake::state.sntpStarts && received == 0 && wallTime == 1791892800);
    // An accepted NTP candidate is applied only after the client has stopped.
    initialize(config); fake::state.onDelay = [] { ntp(1791892800); };
    assert(synchronize(config, store, clockOwner).message == "TIME READY / SD UNAVAILABLE");
    assert(fake::state.sntpStarts == 1 && fake::state.sntpStops == 1 && fake::state.delays == 1);
    assert(received == 1 && trusted.source(now()) == TimeSource::Ntp && wallTime == 1791892800);
    assert(fake::state.disconnects == 1 && !networkConnected());
    // GNSS arriving during the wait interrupts it. A queued NTP candidate must
    // still pass through TrustedClock and cannot replace that fresh GNSS time.
    initialize(config); fake::state.onDelay = [] { gps(); ntp(1791899999); };
    assert(synchronize(config, store, clockOwner).message == "TIME READY / SD UNAVAILABLE");
    assert(fake::state.delays == 1 && fake::state.sntpStops == 1 && received == 1);
    assert(trusted.source(now()) == TimeSource::Gnss && wallTime == 1791892800);
    initialize(config); fake::state.onDelay = gps;
    assert(synchronize(config, store, clockOwner).message == "TIME READY / SD UNAVAILABLE");
    assert(fake::state.delays == 1 && fake::state.sntpStops == 1 && received == 0);
    for (const int64_t invalid : {int64_t(0), int64_t(1704067199), int64_t(4102444800)}) {
        initialize(config); fake::state.onDelay = [invalid] { ntp(invalid); };
        ProgressLog progress{config, {}};
        assert(synchronize(config, store, clockOwner, progress.observer()).message == "NO UTC / TIME SYNC TIMED OUT");
        assert(progress.messages.back() == "GETTING UTC FROM NTP");
        assert(fake::state.delays == 100 && fake::state.sntpStops == 1 && received == 0);
        assert(!clockReady() && wallTime == 0 && fake::state.disconnects == 1);
    }
}
void uploadFailure(const std::string &root) {
    Config config; config.wifiNetworks.push_back({"home", "", false});
    initialize(config); gps();
    SurveyEngine engine;
    Store store(root + "/capture");
    assert(store.open(engine));
    assert(synchronize(config, store, clockOwner).message == "TIME READY / ADD WIGLE KEY");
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
    // The local client could not be allocated. The file must stay ready.
    assert(synchronize(config, store, clockOwner).message == "UPLOAD SETUP FAILED / RETRY");
    assert(fake::state.disconnects == 2 && !networkConnected());
    assert(store.receipt(batches[0]).state == 'N');
    for (const char *failure : {"Authorization", "Accept", "http_method", "Content-Type"}) {
        fake::state.httpReplies.push_back({});
        fake::state.failAt = failure;
        assert(synchronize(config, store, clockOwner).message == "UPLOAD SETUP FAILED / RETRY");
        assert(store.receipt(batches[0]).state == 'N');
        assert(!fs::exists(store.path(batches[0]) + ".sent"));
        assert(!fake::called("http_open") && !networkConnected());
    }
    assert(fake::state.httpCleanups == 4);
    // Once open was attempted, request bytes may have left the board.
    fake::state.httpReplies.push_back({});
    fake::state.failAt = "http_open";
    assert(synchronize(config, store, clockOwner).message == "UPLOAD UNKNOWN / CHECK ACCOUNT");
    assert(fake::called("http_open") && !networkConnected());
    assert(store.receipt(batches[0]).state == 'U');
    Receipt pending; pending.state = 'P'; pending.transaction = "transaction1";
    assert(store.saveReceipt(batches[0], pending));
    assert(synchronize(config, store, clockOwner).message == "RECEIPT CHECK FAILED");
    assert(fake::state.disconnects == 8 && !networkConnected());
    assert(store.receipt(batches[0]).state == 'P');
}
Config privateConfig() {
    Config config;
    config.wifiNetworks.push_back({"private-home-ssid", "private-password", false});
    config.apiName = "private-api-name";
    config.apiToken = "private-api-token";
    return config;
}
void addBatch(SurveyEngine &engine, Store &store, unsigned identity,
              PositionSource source = PositionSource::Gnss, const char *ssid = "surveyed-network") {
    ScanObservation scan;
    scan.bssid = {2, 1, 2, 3, uint8_t(identity >> 8), uint8_t(identity)};
    snprintf(scan.ssid.data(), scan.ssid.size(), "%s", ssid);
    scan.channel = 6; scan.rssi = -40;
    Position position;
    position.valid = true; position.source = source; position.accuracyM = 5;
    position.receivedMs = now(); position.latitude = 52; position.longitude = 21;
    assert(engine.observe(scan, position, trusted, now(), Store::append, &store) == ObserveResult::Stored);
    assert(store.exportBatches(engine.sequence()));
}
void progressLifecycle(const std::string &root) {
    const auto config = privateConfig();
    SurveyEngine engine;
    Store store(root + "/progress");
    assert(store.open(engine));
    ProgressLog progress{config, {}};
    initialize(config);
    fake::state.onDelay = [] { ntp(1791892800); };
    assert(synchronize(config, store, clockOwner, progress.observer()).message == "NO NEW GEOREFERENCED FILES");
    assert((progress.messages == std::vector<std::string>{
        "CONNECTING TO SAVED WI-FI", "GETTING UTC FOR SECURE SYNC", "READING UPLOAD RECEIPTS"}));
    assert(!networkConnected() && fake::state.disconnects == 1 && !fake::state.sntpRunning);
    progress.messages.clear();
    initialize(config);
    assert(synchronize(config, store, clockOwner, progress.observer()).message == "UTC NEEDED FOR SECURE UPLOAD");
    assert(progress.messages.back() == "GETTING UTC FOR SECURE SYNC" && fake::state.httpUrls.empty());
    progress.messages.clear();
    initialize(config); gps();
    fake::state.failAt = "wifi_config";
    assert(synchronize(config, store, clockOwner, progress.observer()).message == "WI-FI CONNECT FAILED");
    assert((progress.messages == std::vector<std::string>{"CONNECTING TO SAVED WI-FI"}));
    assert(fake::state.disconnects == 1 && !networkConnected());
}
void mixedReceiptsAndUploadBound(const std::string &root) {
    const auto config = privateConfig();
    initialize(config); gps();
    SurveyEngine engine;
    Store store(root + "/mixed-receipts");
    assert(store.open(engine));
    for (unsigned i = 1; i <= 9; ++i) addBatch(engine, store, i);
    const auto batches = store.batches();
    assert(batches.size() == 9);
    Receipt receipt;
    receipt.state = 'U'; assert(store.saveReceipt(batches[0], receipt));
    receipt.state = 'E'; assert(store.saveReceipt(batches[1], receipt));
    receipt.state = 'P'; receipt.transaction = "existing-transaction";
    assert(store.saveReceipt(batches[2], receipt));
    fake::state.httpReplies.push_back({200,
        R"({"success":true,"results":[{"transid":"existing-transaction","status":"D"}]})", true});
    for (unsigned i = 1; i <= 4; ++i)
        fake::state.httpReplies.push_back({200,
            "{\"success\":true,\"results\":{\"transids\":[{\"transId\":\"new-" + std::to_string(i) + "\"}]}}", true});
    unsigned uploadsStarted = 0;
    fake::state.onPostOpen = [&] {
        assert(networkConnected());
        // The durable in-flight receipt precedes all request bytes.
        const auto &batch = batches[3 + uploadsStarted];
        assert(store.receipt(batch).state == 'S');
        assert(fs::is_regular_file(store.path(batch) + ".sent"));
        ++uploadsStarted;
    };
    ProgressLog progress{config, {}};
    assert(synchronize(config, store, clockOwner, progress.observer()).message == "ACCEPTED / REVIEW RECEIPTS");
    assert(uploadsStarted == 4 && fake::state.httpUrls.size() == 5 && fake::state.httpCleanups == 5);
    assert(fake::state.httpUrls.front().find("pagestart=0&pageend=10") != std::string::npos);
    assert(store.receipt(batches[0]).state == 'U' && store.receipt(batches[1]).state == 'E');
    assert(store.receipt(batches[2]).state == 'D');
    for (size_t i = 3; i < 7; ++i) assert(store.receipt(batches[i]).state == 'P');
    assert(store.receipt(batches[7]).state == 'N' && store.receipt(batches[8]).state == 'N');
    std::vector<std::string> expected{
        "CONNECTING TO SAVED WI-FI", "READING UPLOAD RECEIPTS", "CHECKING RECEIPTS / PAGE 1"};
    for (unsigned i = 1; i <= 4; ++i) {
        expected.push_back("UPLOADING CSV / FILE " + std::to_string(i));
        expected.push_back("WAITING FOR UPLOAD RECEIPT");
    }
    assert(progress.messages == expected);
    assert(!networkConnected() && fake::state.disconnects == 1 && store.ready());
}
void incompleteReceiptIsNeverRetried(const std::string &root) {
    const auto config = privateConfig();
    initialize(config); gps();
    SurveyEngine engine;
    Store store(root + "/incomplete-receipt");
    assert(store.open(engine));
    addBatch(engine, store, 1);
    const auto batch = store.batches().front();
    fake::state.httpReplies.push_back({200,
        R"({"success":true,"results":{"transids":[{"transId":"unsafe-partial"}]}})", false});
    ProgressLog progress{config, {}};
    assert(synchronize(config, store, clockOwner, progress.observer()).message == "UPLOAD UNKNOWN / CHECK ACCOUNT");
    assert(store.receipt(batch).state == 'U' && store.ready());
    assert(fake::state.httpUrls.size() == 1 && fake::state.httpCleanups == 1);
    addBatch(engine, store, 1, PositionSource::Fused);
    assert(synchronize(config, store, clockOwner, progress.observer()).message == "RECEIPTS NEED ACCOUNT REVIEW");
    assert(fake::state.httpUrls.size() == 1 && store.receipt(batch).state == 'U');
    assert(!networkConnected() && fake::state.disconnects == 2);
}
fake::HttpReply accepted(const char *transaction) {
    return {200, std::string(R"({"success":true,"results":{"transids":[{"transId":")") +
                     transaction + R"("}]}})", true};
}
std::string csvContents(const Store &store, const Batch &batch) {
    std::ifstream file(store.path(batch), std::ios::binary);
    assert(file);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
void identicalExportsAcrossRestarts(const std::string &root) {
    const auto config = privateConfig();
    const auto target = root + "/identical-exports";
    initialize(config); gps();
    std::string original, second, colliding;
    {
        Store store(target);
        SurveyEngine engine;
        assert(store.open(engine));
        // First fusion is a distinct journal event, but WiGLE omits the fix source.
        addBatch(engine, store, 1, PositionSource::Gnss, "13jhwu5");
        addBatch(engine, store, 1, PositionSource::Fused, "13jhwu5");
        // This different BSSID and SSID deliberately produce the same CSV length and CRC32.
        addBatch(engine, store, 2, PositionSource::Gnss, "0pj7swi");
        const auto batches = store.batches();
        assert(batches.size() == 3 && batches[0].name() != batches[1].name());
        original = csvContents(store, batches[0]);
        assert(original == csvContents(store, batches[1]));
        assert(batches[0].bytes == batches[2].bytes && batches[0].checksum == batches[2].checksum);
        second = csvContents(store, batches[2]);
        assert(original != second);
        colliding = store.path(batches[2]);
    }
    {
        // A size/CRC collision must not let the wrong CSV seal a journal range.
        // The swap happens with the power off; the next power-up proves every byte.
        assert(durableFile(colliding, original));
        Store store(target);
        SurveyEngine engine;
        assert(store.open(engine));
        assert(!store.exportBatches(engine.sequence()) && store.ready());
        assert(store.error() == "CSV JOURNAL MISMATCH");
        assert(durableFile(colliding, second));
        assert(store.exportBatches(engine.sequence()));
        const auto batches = store.batches();
        assert(batches.size() == 3 && store.path(batches[2]) == colliding);
        fake::state.httpReplies = {accepted("first"), accepted("second"), accepted("unexpected")};
        synchronize(config, store, clockOwner);
        const auto &posts = fake::state.postBodies;
        assert(posts.size() == 2);
        assert(posts[0].find(original) != std::string::npos);
        assert(posts[1].find(csvContents(store, batches[2])) != std::string::npos);

        fake::state.httpReplies.resize(fake::state.httpNext);
        fake::state.httpReplies.push_back({200, R"({"success":true,"results":[{"transid":"first","status":"D"},{"transid":"second","status":"D"}]})", true});
        synchronize(config, store, clockOwner);
        assert(posts.size() == 2 && store.receipt(batches[2]).state == 'D');
        assert(fs::remove(store.path(batches[2]) + ".receipt"));
    }
    initialize(config); gps();
    Store reopened(target);
    SurveyEngine recovered;
    assert(reopened.open(recovered));
    addBatch(recovered, reopened, 3);
    fake::state.httpReplies = {accepted("third"), accepted("unexpected")};
    synchronize(config, reopened, clockOwner);
    const auto &posts = fake::state.postBodies;
    assert(posts.size() == 1);
    assert(posts.front().find(csvContents(reopened, reopened.batches().back())) != std::string::npos);
}
void earlierDuplicateOfLegacyUpload(const std::string &root) {
    const auto config = privateConfig();
    initialize(config); gps();
    Store store(root + "/legacy-duplicate");
    SurveyEngine engine;
    assert(store.open(engine));
    addBatch(engine, store, 1);
    addBatch(engine, store, 1, PositionSource::Fused);
    addBatch(engine, store, 2);
    const auto batches = store.batches();
    assert(batches.size() == 3);
    // Build a card from the original R1 format, with only the later alias acknowledged.
    const auto &legacy = batches[1];
    char line[128];
    const int n = snprintf(line, sizeof(line), "R1 D %llu %08x legacy-transaction",
                           (unsigned long long)legacy.bytes, unsigned(legacy.checksum));
    snprintf(line + n, sizeof(line) - n, " %08x\n",
             unsigned(crc32(reinterpret_cast<const uint8_t *>(line), size_t(n))));
    assert(durableFile(store.path(legacy) + ".receipt", line));
    assert(store.receipt(legacy).state == 'D');
    fake::state.httpReplies = {accepted("unique"), accepted("unexpected")};
    synchronize(config, store, clockOwner);
    const auto &posts = fake::state.postBodies;
    assert(posts.size() == 1);
    assert(posts.front().find(csvContents(store, batches[2])) != std::string::npos);
    assert(store.receipt(legacy).transaction == "legacy-transaction");
    assert(fs::remove(store.path(legacy) + ".receipt"));
    fake::state.httpReplies.resize(fake::state.httpNext);
    fake::state.httpReplies.push_back({200,
        R"({"success":true,"results":[{"transid":"unique","status":"D"}]})", true});
    fake::state.httpReplies.push_back(accepted("unexpected"));
    synchronize(config, store, clockOwner);
    assert(posts.size() == 1 && store.receipt(batches[2]).state == 'D');
}
} // namespace
int main() {
    char temp[] = "/tmp/sgtwarhog-network-XXXXXX";
    assert(mkdtemp(temp));
    startup(); syncFailures(temp); selectedNetwork(temp); timeOwnership(temp); uploadFailure(temp);
    progressLifecycle(temp); mixedReceiptsAndUploadBound(temp); incompleteReceiptIsNeverRetried(temp);
    identicalExportsAcrossRestarts(temp); earlierDuplicateOfLegacyUpload(temp);
    fs::remove_all(temp);
    std::cout << "network lifecycle/configuration contracts passed\n";
}
