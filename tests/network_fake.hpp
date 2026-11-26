#pragma once

// Minimal SDK surface for executing the real network owner on the host.
// This checks API ordering and lifecycle decisions, not RF, SNTP, or TLS.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <sys/time.h>
#include <vector>

using esp_err_t = int;
constexpr esp_err_t ESP_OK = 0, ESP_FAIL = -1;
constexpr esp_err_t ESP_ERR_NVS_NO_FREE_PAGES = 0x110d, ESP_ERR_NVS_NEW_VERSION_FOUND = 0x1110;
using EventBits_t = uint32_t;
using EventGroupHandle_t = EventBits_t *;
using esp_event_base_t = const char *;
using esp_event_handler_t = void (*)(void *, esp_event_base_t, int32_t, void *);
inline constexpr char WIFI_EVENT[] = "wifi", IP_EVENT[] = "ip";
constexpr int ESP_EVENT_ANY_ID = -1, IP_EVENT_STA_GOT_IP = 1, WIFI_EVENT_STA_DISCONNECTED = 2;
constexpr int WIFI_STORAGE_RAM = 1, WIFI_MODE_STA = 2, WIFI_BAND_MODE_AUTO = 3;
constexpr int WIFI_PS_NONE = 0, WIFI_IF_STA = 0, WIFI_ALL_CHANNEL_SCAN = 1;
constexpr int SNTP_OPMODE_POLL = 0, HTTP_METHOD_POST = 1, pdFALSE = 0;
constexpr unsigned pdMS_TO_TICKS(unsigned ms) { return ms; }
struct wifi_init_config_t {};
#define WIFI_INIT_CONFIG_DEFAULT() wifi_init_config_t{}
struct wifi_config_t {
    struct {
        uint8_t ssid[32]{}, password[64]{};
        int scan_method = 0;
        struct { bool capable = false; } pmf_cfg;
    } sta;
};
using esp_http_client_handle_t = void *;
struct esp_http_client_config_t {
    const char *url = nullptr;
    esp_err_t (*crt_bundle_attach)(void *) = nullptr;
    int timeout_ms = 0, buffer_size = 0, buffer_size_tx = 0;
    bool disable_auto_redirect = false;
};

namespace network_fake {
struct HttpReply {
    int status = 200;
    std::string body;
    bool complete = true;
};
struct HttpSession {
    HttpReply reply;
    size_t offset = 0;
    bool post = false;
};
struct State {
    std::vector<std::string> calls;
    std::string failAt;
    esp_err_t nvsResult = ESP_OK;
    int wifiStorage = -1;
    std::vector<std::string> warnings;
    EventBits_t bits = 0, connectBits = 1;
    esp_event_handler_t handler = nullptr;
    bool initialized = false, started = false, sntpRunning = false;
    unsigned disconnects = 0, delays = 0, sntpStarts = 0, sntpStops = 0;
    wifi_config_t wifiConfig{};
    int64_t monotonicUs = 1000000;
    std::function<void()> onConnect, onDelay, onSntpStop;
    std::function<void()> onPostOpen;
    std::vector<HttpReply> httpReplies;
    std::vector<std::string> httpUrls;
    std::vector<std::string> postBodies;
    size_t httpNext = 0;
    unsigned httpCleanups = 0;
};
inline State state;
inline esp_err_t call(const char *name) {
    state.calls.emplace_back(name);
    return state.failAt == name ? ESP_FAIL : ESP_OK;
}
inline void reset() { state = {}; }
inline bool called(const char *name) {
    return std::find(state.calls.begin(), state.calls.end(), name) != state.calls.end();
}
} // namespace network_fake

inline esp_err_t nvs_flash_init() {
    network_fake::call("nvs_init");
    return network_fake::state.nvsResult;
}
inline esp_err_t nvs_flash_erase() { return network_fake::call("nvs_erase"); }
inline const char *esp_err_to_name(esp_err_t err) {
    if (err == ESP_ERR_NVS_NO_FREE_PAGES) return "ESP_ERR_NVS_NO_FREE_PAGES";
    if (err == ESP_ERR_NVS_NEW_VERSION_FOUND) return "ESP_ERR_NVS_NEW_VERSION_FOUND";
    return err == ESP_OK ? "ESP_OK" : "ESP_FAIL";
}
template<typename... Args>
inline void ESP_LOGW(const char *, const char *format, Args... args) {
    char buffer[192];
    std::snprintf(buffer, sizeof(buffer), format, args...);
    network_fake::state.warnings.emplace_back(buffer);
}
inline esp_err_t esp_netif_init() { return network_fake::call("netif_init"); }
inline esp_err_t esp_event_loop_create_default() { return network_fake::call("event_loop"); }
inline void *esp_netif_create_default_wifi_sta() {
    return network_fake::call("netif_sta") == ESP_OK ? &network_fake::state : nullptr;
}
inline EventGroupHandle_t xEventGroupCreate() {
    return network_fake::call("event_group") == ESP_OK ? &network_fake::state.bits : nullptr;
}
inline esp_err_t esp_event_handler_register(esp_event_base_t base, int, esp_event_handler_t handler, void *) {
    network_fake::state.handler = handler;
    return network_fake::call(base == WIFI_EVENT ? "wifi_handler" : "ip_handler");
}
inline esp_err_t esp_wifi_init(const wifi_init_config_t *) {
    const auto result = network_fake::call("wifi_init");
    network_fake::state.initialized = result == ESP_OK;
    return result;
}
inline esp_err_t esp_wifi_set_storage(int mode) {
    network_fake::state.wifiStorage = mode;
    return network_fake::call("wifi_storage");
}
inline esp_err_t esp_wifi_set_mode(int) { return network_fake::call("wifi_mode"); }
inline esp_err_t esp_wifi_set_country_code(const char *, bool) { return network_fake::call("wifi_country"); }
inline esp_err_t esp_wifi_start() {
    const auto result = network_fake::call("wifi_start");
    network_fake::state.started = result == ESP_OK && network_fake::state.initialized;
    return network_fake::state.started ? ESP_OK : ESP_FAIL;
}
inline esp_err_t esp_wifi_set_band_mode(int) {
    const auto result = network_fake::call("wifi_band");
    return network_fake::state.started ? result : ESP_FAIL;
}
inline esp_err_t esp_wifi_set_ps(int) { return network_fake::call("wifi_power_save"); }
inline esp_err_t esp_wifi_set_config(int, const wifi_config_t *config) {
    network_fake::state.wifiConfig = *config;
    return network_fake::call("wifi_config");
}
inline esp_err_t esp_wifi_connect() {
    const auto result = network_fake::call("wifi_connect");
    if (result == ESP_OK) {
        if (network_fake::state.onConnect) network_fake::state.onConnect();
        if (network_fake::state.handler && network_fake::state.connectBits)
            network_fake::state.handler(nullptr, network_fake::state.connectBits == 1 ? IP_EVENT : WIFI_EVENT,
                network_fake::state.connectBits == 1 ? IP_EVENT_STA_GOT_IP : WIFI_EVENT_STA_DISCONNECTED, nullptr);
    }
    return result;
}
inline esp_err_t esp_wifi_disconnect() {
    ++network_fake::state.disconnects;
    if (network_fake::state.handler)
        network_fake::state.handler(nullptr, WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, nullptr);
    return network_fake::call("wifi_disconnect");
}
inline EventBits_t xEventGroupClearBits(EventGroupHandle_t events, EventBits_t bits) { return *events &= ~bits; }
inline EventBits_t xEventGroupSetBits(EventGroupHandle_t events, EventBits_t bits) { return *events |= bits; }
inline EventBits_t xEventGroupGetBits(EventGroupHandle_t events) { return *events; }
inline EventBits_t xEventGroupWaitBits(EventGroupHandle_t events, EventBits_t, int, int, unsigned) { return *events; }
inline int64_t esp_timer_get_time() { return network_fake::state.monotonicUs; }
inline void esp_sntp_setoperatingmode(int) {}
inline void esp_sntp_setservername(int, const char *) {}
inline void esp_sntp_init() {
    ++network_fake::state.sntpStarts;
    network_fake::state.sntpRunning = true;
}
inline void esp_sntp_stop() {
    ++network_fake::state.sntpStops;
    network_fake::state.sntpRunning = false;
    if (network_fake::state.onSntpStop) network_fake::state.onSntpStop();
}
inline void vTaskDelay(unsigned ms) {
    ++network_fake::state.delays;
    network_fake::state.monotonicUs += int64_t(ms) * 1000;
    if (network_fake::state.onDelay) network_fake::state.onDelay();
}
inline esp_err_t esp_crt_bundle_attach(void *) { return ESP_OK; }
inline esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config) {
    network_fake::call("http_init");
    auto &state = network_fake::state;
    state.httpUrls.emplace_back(config->url);
    if (state.httpNext == state.httpReplies.size()) return nullptr;
    return new network_fake::HttpSession{state.httpReplies[state.httpNext++]};
}
inline esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client) {
    delete static_cast<network_fake::HttpSession *>(client);
    ++network_fake::state.httpCleanups;
    return ESP_OK;
}
inline esp_err_t esp_http_client_set_header(esp_http_client_handle_t, const char *key, const char *) {
    return network_fake::call(key);
}
inline esp_err_t esp_http_client_set_method(esp_http_client_handle_t client, int method) {
    if (network_fake::call("http_method") != ESP_OK) return ESP_FAIL;
    static_cast<network_fake::HttpSession *>(client)->post = method == HTTP_METHOD_POST;
    return ESP_OK;
}
inline esp_err_t esp_http_client_open(esp_http_client_handle_t client, int) {
    if (!client) return ESP_FAIL;
    const bool post = static_cast<network_fake::HttpSession *>(client)->post;
    if (post && network_fake::state.onPostOpen) network_fake::state.onPostOpen();
    if (network_fake::call("http_open") != ESP_OK) return ESP_FAIL;
    if (post)
        network_fake::state.postBodies.emplace_back();
    return ESP_OK;
}
inline int esp_http_client_write(esp_http_client_handle_t client, const char *data, int count) {
    if (!client) return -1;
    if (static_cast<network_fake::HttpSession *>(client)->post)
        network_fake::state.postBodies.back().append(data, size_t(count));
    return count;
}
inline int esp_http_client_read(esp_http_client_handle_t client, char *out, int capacity) {
    if (!client) return -1;
    auto &session = *static_cast<network_fake::HttpSession *>(client);
    const size_t count = std::min(size_t(capacity), session.reply.body.size() - session.offset);
    std::memcpy(out, session.reply.body.data() + session.offset, count);
    session.offset += count;
    return int(count);
}
inline int64_t esp_http_client_fetch_headers(esp_http_client_handle_t client) {
    return client ? int64_t(static_cast<network_fake::HttpSession *>(client)->reply.body.size()) : -1;
}
inline int esp_http_client_get_status_code(esp_http_client_handle_t client) {
    return client ? static_cast<network_fake::HttpSession *>(client)->reply.status : 0;
}
inline bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client) {
    if (!client) return false;
    const auto &session = *static_cast<network_fake::HttpSession *>(client);
    return session.reply.complete && session.offset == session.reply.body.size();
}
inline int mbedtls_base64_encode(unsigned char *out, size_t size, size_t *used, const unsigned char *, size_t) {
    if (size < 4) return -1;
    std::memcpy(out, "test", 4); // Encoding correctness belongs to mbedTLS, not this lifecycle fake.
    *used = 4;
    return 0;
}
