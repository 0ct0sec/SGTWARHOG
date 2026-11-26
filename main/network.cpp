#include "network.hpp"
#include "wigle_contract.hpp"
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "mbedtls/base64.h"
#include "nvs_flash.h"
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
void report(const NetworkObserver &observer, const char *message) {
    if (observer.progress)
        observer.progress(message, observer.context);
}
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
        if (h && (esp_http_client_set_header(h, "Authorization", authorization.c_str()) != ESP_OK ||
                  esp_http_client_set_header(h, "Accept", "application/json") != ESP_OK)) {
            esp_http_client_cleanup(h);
            h = nullptr;
        }
    }
    ~Http() {
        if (h)
            esp_http_client_cleanup(h);
    }
};
bool upload(const Config &c, Store &store, const Batch &b, std::string &message,
            const NetworkObserver &observer) {
    const auto authorization = auth(c);
    if (authorization.empty()) {
        message = "CREDENTIAL FORMAT ERROR";
        return false;
    }
    std::string start;
    // Official schema: donate is optional, and 'on' is the opt-in value.
    if (c.donate)
        start = "------SGTWARHOGboundary1\r\nContent-Disposition: form-data; "
                "name=\"donate\"\r\n\r\non\r\n";
    start +=
        "------SGTWARHOGboundary1\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" +
        b.name + "\"\r\nContent-Type: text/csv\r\n\r\n";
    const std::string end = "\r\n------SGTWARHOGboundary1--\r\n";
    if (b.bytes > size_t(INT_MAX) - start.size() - end.size()) {
        message = "CSV TOO LARGE FOR UPLOAD";
        return false;
    }
    Http http("https://api.wigle.net/api/v2/file/upload", authorization);
    if (!http.h || esp_http_client_set_method(http.h, HTTP_METHOD_POST) != ESP_OK ||
        esp_http_client_set_header(http.h, "Content-Type",
                                   "multipart/form-data; boundary=----SGTWARHOGboundary1") != ESP_OK) {
        message = "UPLOAD SETUP FAILED / RETRY";
        return false;
    }
    FILE *f = fopen(store.path(b).c_str(), "rb");
    if (!f) {
        message = "CSV READ FAILED";
        return false;
    }
    // Opening the connection can send headers. Reserve the CSV immediately
    // before that call so local setup failures keep it eligible for the next sync.
    if (!store.beginUpload(b)) {
        fclose(f);
        message = store.error();
        return false;
    }
    bool ok = esp_http_client_open(http.h, int(start.size() + b.bytes + end.size())) == ESP_OK;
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
        report(observer, "WAITING FOR UPLOAD RECEIPT");
        ok = esp_http_client_fetch_headers(http.h) >= 0;
        if (ok) {
            status = esp_http_client_get_status_code(http.h);
            body = response(http.h);
        }
    }
    const auto decision = wigle::uploadReceipt(status, ok && !body.empty(), body);
    Receipt receipt;
    if (decision.result == wigle::Result::Accepted) {
        receipt.state = 'P';
        receipt.transaction = decision.transaction;
        message = "ACCEPTED / PROCESSING";
    } else if (decision.result == wigle::Result::Rejected) {
        receipt.state = 'E';
        message = status == 401 || status == 403 ? "WIGLE CREDENTIALS REJECTED"
                  : status == 429                ? "WIGLE RATE LIMITED"
                                                 : "WIGLE REJECTED FILE";
    } else {
        receipt.state = 'U';
        message = "UPLOAD UNKNOWN / CHECK ACCOUNT";
    }
    if (!store.saveReceipt(b, receipt)) {
        message = "RECEIPT SAVE FAILED";
        return false;
    }
    return receipt.state == 'P';
}
bool reconcile(const Config &c, Store &store, std::vector<UploadBatch> &queue, std::string &message,
               const NetworkObserver &observer) {
    if (std::none_of(queue.begin(), queue.end(),
                     [](const UploadBatch &item) { return item.receipt.state == 'P'; }))
        return true;
    message = "ACCEPTED / PROCESSING";
    const auto authorization = auth(c);
    constexpr int pageSize = 10; // Full server rows must fit the 16 KiB body bound.
    for (int start = 0; start < 200; start += pageSize) {
        char progress[40];
        snprintf(progress, sizeof(progress), "CHECKING RECEIPTS / PAGE %d", start / pageSize + 1);
        report(observer, progress);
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
        for (auto &item : queue) {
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

bool radioInit(const Config &c) {
    // The PHY uses default NVS for calibration even with Wi-Fi settings in RAM.
    const esp_err_t nvsResult = nvs_flash_init();
    if (nvsResult != ESP_OK)
        ESP_LOGW("warhog", "RF calibration cache unavailable: %s", esp_err_to_name(nvsResult));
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
SyncResult synchronize(const Config &c, Store &store, const NetworkClock &clock,
                       const NetworkObserver &observer) {
    SyncResult out;
    out.message = "ADD WI-FI IN COMMS";
    const auto *wifi = c.wifi();
    if (!wifi)
        return out;
    if (!validateConfig(c, out.message))
        return out;
    if (!events) {
        out.message = "RADIO UNAVAILABLE";
        return out;
    }
    wifi_config_t cfg{};
    memcpy(cfg.sta.ssid, wifi->ssid.data(), wifi->ssid.size());
    memcpy(cfg.sta.password, wifi->password.data(), wifi->password.size());
    cfg.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    cfg.sta.pmf_cfg.capable = true;
    xEventGroupClearBits(events, Connected | Disconnected);
    struct Disconnect {
        ~Disconnect() {
            esp_wifi_disconnect();
            xEventGroupClearBits(events, Connected);
        }
    } disconnect;
    report(observer, "CONNECTING TO SAVED WI-FI");
    if (esp_wifi_set_config(WIFI_IF_STA, &cfg) != ESP_OK || esp_wifi_connect() != ESP_OK) {
        out.message = "WI-FI CONNECT FAILED";
        return out;
    }
    auto bits = xEventGroupWaitBits(events, Connected | Disconnected, pdFALSE, pdFALSE,
                                    pdMS_TO_TICKS(20000));
    if (!(bits & Connected)) {
        out.message = "SYNC NETWORK UNAVAILABLE";
        return out;
    }
    // Check after connection: GPS may have arrived during the Wi-Fi wait.
    // The SNTP hook below captures candidates without stepping system time.
    // Only the shared clock owner can admit one, retaining concurrent GPS.
    const bool uploadEnabled = store.ready() && c.credentials();
    if (!clock.ready()) {
        report(observer, uploadEnabled ? "GETTING UTC FOR SECURE SYNC" : "GETTING UTC FROM NTP");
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
        out.message = uploadEnabled ? "UTC NEEDED FOR SECURE UPLOAD" : "NO UTC / TIME SYNC TIMED OUT";
    else if (!store.ready())
        out.message = "TIME READY / SD UNAVAILABLE";
    else if (!c.credentials())
        out.message = "TIME READY / ADD WIGLE KEY";
    else {
        out.message = "NO NEW GEOREFERENCED FILES";
        report(observer, "READING UPLOAD RECEIPTS");
        std::vector<UploadBatch> queue;
        if (!store.uploadQueue(queue)) {
            out.message = "SD BATCH READ FAILED";
            return out;
        }
        if (!store.preserveUploadHistory(queue)) {
            out.message = store.error();
            return out;
        }
        if (!reconcile(c, store, queue, out.message, observer))
            return out;
        unsigned accepted = 0;
        bool needsReview = false;
        for (const auto &item : queue) {
            if (item.receipt.state == 'N') {
                if (accepted >= 4)
                    continue;
                char progress[40];
                snprintf(progress, sizeof(progress), "UPLOADING CSV / FILE %u", accepted + 1);
                report(observer, progress);
                if (!upload(c, store, item.batch, out.message, observer))
                    return out;
                ++accepted;
            } else if (item.receipt.state == 'S' || item.receipt.state == 'U' ||
                       item.receipt.state == 'E')
                needsReview = true;
        }
        if (needsReview)
            out.message = accepted ? "ACCEPTED / REVIEW RECEIPTS" : "RECEIPTS NEED ACCOUNT REVIEW";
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
