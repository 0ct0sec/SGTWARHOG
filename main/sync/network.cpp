#include "sync/network.hpp"
#include "sync/wigle_client.hpp"
#include "warhog/config.hpp"
#include "warhog/journal_store.hpp"
#include "warhog/navigation.hpp"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "nvs_flash.h"
#include <atomic>
#include <cstring>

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
    if (!validUtcEpoch(t->tv_sec))
        return;
    ntpReceived.store(uint64_t(esp_timer_get_time() / 1000));
    ntpEpoch.store(t->tv_sec);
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
    observer.report("CONNECTING TO SAVED WI-FI");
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
        observer.report(uploadEnabled ? "GETTING UTC FOR SECURE SYNC" : "GETTING UTC FROM NTP");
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
        return wigle::synchronizeBatches(c, store, observer);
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
