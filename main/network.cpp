#include "network.hpp"
#include "wigle_contract.hpp"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "mbedtls/base64.h"
#include <atomic>
#include <algorithm>
#include <climits>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <limits>

namespace warhog {
namespace {
std::atomic<EventGroupHandle_t> events{nullptr};
constexpr EventBits_t Connected = 1, Disconnected = 2;
std::atomic<int64_t> ntpEpoch{0};
std::atomic<uint64_t> ntpReceived{0};
void wifiEvent(void *, esp_event_base_t base, int32_t event, void *) {
    if (base == IP_EVENT && event == IP_EVENT_STA_GOT_IP) {
        xEventGroupClearBits(events, Disconnected);
        xEventGroupSetBits(events, Connected);
    }
    if (base == WIFI_EVENT && event == WIFI_EVENT_STA_DISCONNECTED) {
        xEventGroupClearBits(events, Connected);
        xEventGroupSetBits(events, Disconnected);
    }
}
void timeSynced(const timeval *t) {
    if (t->tv_sec < 1704067200 || t->tv_sec >= 4102444800LL)
        return;
    ntpReceived.store(uint64_t(esp_timer_get_time() / 1000));
    ntpEpoch.store(t->tv_sec);
}
bool jsonString(cJSON *root, const char *key, std::string &value, size_t max) {
    auto *v = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!v)
        return true;
    if (!cJSON_IsString(v) || !v->valuestring || strlen(v->valuestring) > max)
        return false;
    value = v->valuestring;
    return true;
}
std::string auth(const Config &c) {
    auto plain = c.apiName + ":" + c.apiToken;
    unsigned char encoded[512];
    size_t n = 0;
    if (mbedtls_base64_encode(encoded, sizeof(encoded), &n, (const unsigned char *)plain.data(),
                              plain.size()) != 0)
        return {};
    return "Basic " + std::string((char *)encoded, n);
}
std::string response(esp_http_client_handle_t h) {
    std::string out;
    char buf[512];
    int n;
    while ((n = esp_http_client_read(h, buf, sizeof(buf))) > 0) {
        if (out.size() + size_t(n) > 16384)
            return {};
        out.append(buf, size_t(n));
    }
    if (n < 0 || !esp_http_client_is_complete_data_received(h))
        return {};
    return out;
}
bool writeAll(esp_http_client_handle_t h, const char *p, size_t n) {
    while (n) {
        int sent = esp_http_client_write(h, p, int(std::min(n, size_t(4096))));
        if (sent <= 0)
            return false;
        p += sent;
        n -= sent;
    }
    return true;
}
struct Http {
    esp_http_client_handle_t h = nullptr;
    Http(const char *url, const std::string &authorization) {
        esp_http_client_config_t cfg{};
        cfg.url = url;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.timeout_ms = 15000;
        cfg.disable_auto_redirect = true;
        cfg.buffer_size = 2048;
        cfg.buffer_size_tx = 1024;
        h = esp_http_client_init(&cfg);
        if (h) {
            esp_http_client_set_header(h, "Authorization", authorization.c_str());
            esp_http_client_set_header(h, "Accept", "application/json");
        }
    }
    ~Http() {
        if (h)
            esp_http_client_cleanup(h);
    }
};
bool upload(const Config &c, Store &store, const Batch &b, std::string &message) {
    const auto authorization = auth(c);
    if (authorization.empty()) {
        message = "CREDENTIAL FORMAT ERROR";
        return false;
    }
    FILE *f = fopen(store.path(b).c_str(), "rb");
    if (!f) {
        message = "CSV READ FAILED";
        return false;
    }
    // Persist unknown before first possible request byte. A reset at any point
    // after this line is never permission to automatically submit again.
    Receipt receipt;
    receipt.state = 'S';
    if (!store.saveReceipt(b, receipt)) {
        fclose(f);
        message = "RECEIPT WRITE FAILED";
        return false;
    }
    Http http("https://api.wigle.net/api/v2/file/upload", authorization);
    const char *boundary = "----SGTWARHOGboundary1";
    std::string start;
    // Official schema: donate is optional, and 'on' is the opt-in value.
    if (c.donate)
        start = "------SGTWARHOGboundary1\r\nContent-Disposition: form-data; "
                "name=\"donate\"\r\n\r\non\r\n";
    start +=
        "------SGTWARHOGboundary1\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" +
        b.name + "\"\r\nContent-Type: text/csv\r\n\r\n";
    const std::string end = "\r\n------SGTWARHOGboundary1--\r\n";
    bool ok = http.h && b.bytes < size_t(INT_MAX) - start.size() - end.size();
    if (ok) {
        esp_http_client_set_method(http.h, HTTP_METHOD_POST);
        std::string type = "multipart/form-data; boundary=";
        type += boundary;
        esp_http_client_set_header(http.h, "Content-Type", type.c_str());
        ok = esp_http_client_open(http.h, int(start.size() + b.bytes + end.size())) == ESP_OK;
    }
    if (ok)
        ok = writeAll(http.h, start.data(), start.size());
    char buf[2048];
    size_t n, total = 0;
    while (ok && (n = fread(buf, 1, sizeof(buf), f))) {
        ok = writeAll(http.h, buf, n);
        total += n;
    }
    if (ferror(f) || total != b.bytes)
        ok = false;
    fclose(f);
    if (ok)
        ok = writeAll(http.h, end.data(), end.size());
    int status = 0;
    std::string body;
    if (ok) {
        ok = esp_http_client_fetch_headers(http.h) >= 0;
        if (ok) {
            status = esp_http_client_get_status_code(http.h);
            body = response(http.h);
        }
    }
    const auto decision = wigle::uploadReceipt(status, ok && !body.empty(), body);
    if (decision.result == wigle::Result::Accepted) {
        receipt.state = 'P';
        receipt.transaction = decision.transaction;
        message = "ACCEPTED - PROCESSING";
    } else if (decision.result == wigle::Result::Rejected) {
        receipt.state = 'E';
        message = status == 401 || status == 403 ? "WIGLE CREDENTIALS REJECTED"
                  : status == 429                ? "WIGLE RATE LIMITED"
                                                 : "WIGLE REJECTED FILE";
    } else {
        receipt.state = 'U';
        message = "UPLOAD UNKNOWN - CHECK ACCOUNT";
    }
    if (!store.saveReceipt(b, receipt)) {
        message = "RECEIPT SAVE FAILED";
        return false;
    }
    return receipt.state == 'P';
}
bool reconcile(const Config &c, Store &store, std::string &message) {
    bool readable = false;
    auto batches = store.batches(&readable);
    if (!readable) {
        message = "SD BATCH READ FAILED";
        return false;
    }
    struct Pending {
        Batch batch;
        Receipt receipt;
    };
    std::vector<Pending> pending;
    for (const auto &b : batches) {
        auto receipt = store.receipt(b);
        if (receipt.state == 'P')
            pending.push_back({b, std::move(receipt)});
    }
    if (pending.empty())
        return true;
    message = "ACCEPTED - PROCESSING";
    const auto authorization = auth(c);
    constexpr int pageSize = 10; // Full server rows must fit the 16 KiB body bound.
    for (int start = 0; start < 200; start += pageSize) {
        // WiGLE 'pageend' is a count from offset, not an ending index.
        char url[160];
        snprintf(url, sizeof(url),
                 "https://api.wigle.net/api/v2/file/transactions?pagestart=%d&pageend=%d", start,
                 pageSize);
        Http http(url, authorization);
        if (!http.h || esp_http_client_open(http.h, 0) != ESP_OK ||
            esp_http_client_fetch_headers(http.h) < 0) {
            message = "RECEIPT CHECK FAILED";
            return false;
        }
        if (esp_http_client_get_status_code(http.h) != 200) {
            message = "RECEIPT CHECK FAILED";
            return false;
        }
        const auto body = response(http.h);
        cJSON *doc = wigle::parse(body);
        auto *rows = wigle::unique(doc, "results");
        if (!cJSON_IsTrue(wigle::unique(doc, "success")) || !cJSON_IsArray(rows)) {
            cJSON_Delete(doc);
            message = "RECEIPT RESPONSE INVALID";
            return false;
        }
        int count = cJSON_GetArraySize(rows);
        bool unresolved = false;
        for (auto &item : pending) {
            auto &r = item.receipt;
            if (r.state != 'P')
                continue;
            const char terminal = wigle::terminalState(doc, r.transaction);
            if (terminal) {
                r.state = terminal;
                if (!store.saveReceipt(item.batch, r)) {
                    message = "RECEIPT SAVE FAILED";
                    cJSON_Delete(doc);
                    return false;
                }
                message =
                    r.state == 'D' ? "WIGLE PROCESSING CONFIRMED" : "WIGLE PROCESSING REJECTED";
            }
            if (r.state == 'P')
                unresolved = true;
        }
        cJSON_Delete(doc);
        if (!unresolved || count < pageSize)
            break;
    }
    return true;
}
} // namespace

bool loadConfig(Config &c, const char *path, std::string &error) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (errno == ENOENT)
            return true;
        error = "CONFIG READ FAILED";
        return false;
    }
    char data[2049];
    size_t n = fread(data, 1, sizeof(data), f);
    bool io = ferror(f);
    fclose(f);
    if (io || n >= sizeof(data)) {
        error = "CONFIG TOO LARGE / READ ERROR";
        return false;
    }
    data[n] = 0;
    cJSON *root = wigle::parse(std::string(data, n));
    if (!root) {
        error = "INVALID WARHOG.JSON";
        return false;
    }
    for (auto *item = root->child; item; item = item->next) {
        if (!item->string || wigle::unique(root, item->string) != item) {
            cJSON_Delete(root);
            error = "DUPLICATE CONFIG FIELD";
            return false;
        }
    }
    Config parsed;
    bool ok = jsonString(root, "wifi_ssid", parsed.ssid, 32) &&
              jsonString(root, "wifi_password", parsed.password, 63) &&
              jsonString(root, "wigle_api_name", parsed.apiName, 128) &&
              jsonString(root, "wigle_api_token", parsed.apiToken, 128) &&
              jsonString(root, "country", parsed.country, 2);
    ok = ok && parsed.country.size() == 2 && isupper((unsigned char)parsed.country[0]) &&
         isupper((unsigned char)parsed.country[1]);
    std::string transport = "uart";
    ok = ok && jsonString(root, "gps_transport", transport, 4) &&
         (transport == "uart" || transport == "ddc");
    parsed.ddc = transport == "ddc";
    auto *v = cJSON_GetObjectItemCaseSensitive(root, "gps_baud");
    if (v) {
        unsigned baud = 0;
        const bool valid =
            wigle::unsignedInteger(v, 9600, 115200, baud) &&
            (baud == 9600 || baud == 19200 || baud == 38400 || baud == 57600 || baud == 115200);
        ok = ok && valid;
        if (valid)
            parsed.gpsBaud = baud;
    }
    v = cJSON_GetObjectItemCaseSensitive(root, "brightness");
    if (v) {
        unsigned brightness = 0;
        const bool valid = wigle::unsignedInteger(v, 5, 100, brightness);
        ok = ok && valid;
        if (valid)
            parsed.brightness = uint8_t(brightness);
    }
    for (const auto &key : {"auto_sync", "donate", "reduced_motion"}) {
        v = cJSON_GetObjectItemCaseSensitive(root, key);
        if (v && !cJSON_IsBool(v))
            ok = false;
        bool value = cJSON_IsTrue(v);
        if (!strcmp(key, "auto_sync"))
            parsed.autoSync = value;
        else if (!strcmp(key, "donate"))
            parsed.donate = value;
        else
            parsed.reducedMotion = value;
    }
    cJSON_Delete(root);
    if (!ok) {
        error = "CONFIG FIELD INVALID";
        return false;
    }
    c = std::move(parsed);
    return true;
}
bool radioInit(const Config &c) {
    // Wi-Fi NVS is disabled in sdkconfig; all credentials live in RAM after
    // reading the SD config. Unrelated factory NVS cannot block surveying.
    if (esp_netif_init() != ESP_OK || esp_event_loop_create_default() != ESP_OK)
        return false;
    if (!esp_netif_create_default_wifi_sta())
        return false;
    events = xEventGroupCreate();
    if (!events)
        return false;
    if (esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifiEvent, nullptr) != ESP_OK ||
        esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifiEvent, nullptr) != ESP_OK)
        return false;
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK)
        return false;
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
        esp_wifi_set_mode(WIFI_MODE_STA) != ESP_OK ||
        esp_wifi_set_country_code(c.country.c_str(), false) != ESP_OK)
        return false;
    if (esp_wifi_start() != ESP_OK)
        return false;
    // IDF 5.5.4 requires a started radio before selecting the C5 band mode.
    return esp_wifi_set_band_mode(WIFI_BAND_MODE_AUTO) == ESP_OK &&
           esp_wifi_set_ps(WIFI_PS_NONE) == ESP_OK;
}
bool networkConnected() {
    return events && (xEventGroupGetBits(events) & Connected);
}
SyncResult synchronize(const Config &c, Store &store, const NetworkClock &clock) {
    SyncResult out;
    out.message = "ADD WIFI TO WARHOG.JSON";
    if (c.ssid.empty())
        return out;
    if (!events) {
        out.message = "RADIO UNAVAILABLE";
        return out;
    }
    wifi_config_t cfg{};
    memcpy(cfg.sta.ssid, c.ssid.data(), c.ssid.size());
    memcpy(cfg.sta.password, c.password.data(), c.password.size());
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.pmf_cfg.capable = true;
    xEventGroupClearBits(events, Connected | Disconnected);
    struct Disconnect {
        ~Disconnect() {
            esp_wifi_disconnect();
        }
    } disconnect;
    if (esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK || esp_wifi_connect() != ESP_OK) {
        out.message = "WIFI CONNECT FAILED";
        return out;
    }
    auto bits = xEventGroupWaitBits(events, Connected | Disconnected, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(20000));
    if (!(bits & Connected)) {
        out.message = "HOME WIFI UNAVAILABLE";
        return out;
    }
    // Check after connection: GPS may have arrived during the Wi-Fi wait.
    // The SNTP hook below captures candidates without stepping system time.
    // Only the shared clock owner can admit one, retaining concurrent GPS.
    if (!clock.ready()) {
        ntpEpoch.store(0);
        ntpReceived.store(0);
        esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
        esp_sntp_setservername(0, "pool.ntp.org");
        esp_sntp_init();
        for (int i = 0; i < 100 && ntpEpoch.load() == 0 && !clock.ready(); ++i)
            vTaskDelay(pdMS_TO_TICKS(100));
        esp_sntp_stop();
        if (ntpEpoch.load() != 0)
            clock.receive(ntpEpoch.load(), ntpReceived.load());
    }
    if (!clock.ready())
        out.message = "UTC NEEDED FOR SECURE UPLOAD";
    else if (!store.ready())
        out.message = "TIME READY - SD UNAVAILABLE";
    else if (!c.credentials())
        out.message = "TIME READY - ADD WIGLE KEY";
    else {
        out.message = "NO NEW GEOREFERENCED FILES";
        if (!reconcile(c, store, out.message))
            return out;
        bool readable = false;
        const auto batches = store.batches(&readable);
        if (!readable) {
            out.message = "SD BATCH READ FAILED";
            return out;
        }
        unsigned accepted = 0;
        for (const auto &b : batches) {
            auto r = store.receipt(b);
            if (r.state == 'N') {
                if (!upload(c, store, b, out.message))
                    break;
                if (++accepted >= 4)
                    break;
            } else if (r.state == 'S' || r.state == 'U')
                out.message = "UNKNOWN RECEIPT - CHECK ACCOUNT";
            else if (r.state == 'E')
                out.message = "REJECTED RECEIPT - CHECK ACCOUNT";
        }
    }
    return out;
}
} // namespace warhog

// ESP-IDF explicitly supports replacing this weak hook. Its default sets the
// wall clock before notifying the application, which can overwrite a newer
// GNSS update or install an invalid epoch before TLS certificate validation.
extern "C" void sntp_sync_time(struct timeval *tv) {
    warhog::timeSynced(tv);
}
