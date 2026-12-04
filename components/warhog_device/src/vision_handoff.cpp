#include "warhog/device/vision_handoff.hpp"
#include "warhog/journal.hpp"
#include "esp_app_format.h"
#include "esp_attr.h"
#include "esp_random.h"
#include "esp_system.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <array>
#include <cstring>

namespace warhog::iqhandoff {
namespace {
// The linker places the IDF custom descriptor immediately after esp_app_desc.
// Its address field lets images refuse a handoff if their RTC layouts differ.
// The loader preserves RTC noinit across esp_restart().
// The gyro offset and the list request share the cookie's record, so the capability
// check below covers all three. Version 0002 added the list request.
struct Carried {
    uint32_t cookie, gyroSeal;
    float gyroBias[3];
    uint32_t listSeal;
};
constexpr uint32_t ListAsked = 0x5453494C;
RTC_NOINIT_ATTR volatile Carried carried;
volatile uint32_t& cookie = carried.cookie;
struct Capability {
    char version[8];
    volatile uint32_t* cookieAddress;
};
const Capability capability __attribute__((used, retain, section(".rodata_custom_desc"))) = {
    {'W', 'H', 'I', 'Q', '0', '0', '0', '2'}, &carried.cookie
};
constexpr size_t DescriptorOffset = sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t)
                                  + sizeof(esp_app_desc_t);
constexpr char Key[] = "iq_once";

// A fixed wire layout independent of the compiler's ScanObservation padding.
struct Ticket {
    uint32_t nonce;
    uint8_t destination, channel, auth, strength;
    std::array<uint8_t, 32> from, to;
    std::array<uint8_t, 6> bssid;
    std::array<char, 34> ssid; // Includes NUL and one reserved byte.
};
static_assert(sizeof(Ticket) == 112);

BootApp opposite(BootApp app) { return app == BootApp::Recon ? BootApp::Analyser : BootApp::Recon; }

const esp_partition_t* compatible(BootApp app) {
    const auto* partition = installedImage(app);
    Capability other{};
    if (!partition || esp_partition_read(partition, DescriptorOffset, &other, sizeof(other)) != ESP_OK ||
        std::memcmp(&other, &capability, sizeof(other)) != 0) return nullptr;
    return partition;
}

bool imageHash(const esp_partition_t* image, std::array<uint8_t, 32>& out) {
    esp_app_desc_t description{};
    if (!image || esp_ota_get_partition_description(image, &description) != ESP_OK) return false;
    std::memcpy(out.data(), description.app_elf_sha256, out.size());
    return true;
}

uint32_t seal(const Ticket& t) {
    const auto crc = crc32(reinterpret_cast<const uint8_t*>(&t), sizeof(t));
    return crc ? crc : 1;
}

bool clear(nvs_handle_t handle) {
    return nvs_erase_key(handle, Key) == ESP_OK && nvs_commit(handle) == ESP_OK;
}
} // namespace

bool available(BootApp destination) {
    return compatible(destination) != nullptr;
}

bool selectBoot(BootApp destination, const ScanObservation& target) {
    cookie = 0;
    const auto* next = compatible(destination);
    const auto* from = installedImage(opposite(destination));
    Ticket ticket{};
    if (!target.valid() || target.channel == 14 || !next || from != esp_ota_get_running_partition() ||
        !imageHash(from, ticket.from) || !imageHash(next, ticket.to)) return false;
    ticket.nonce = esp_random();
    ticket.destination = static_cast<uint8_t>(destination);
    ticket.bssid = target.bssid;
    std::memcpy(ticket.ssid.data(), target.ssid.data(), target.ssid.size());
    ticket.channel = static_cast<uint8_t>(target.channel);
    ticket.auth = static_cast<uint8_t>(target.auth);
    ticket.strength = static_cast<uint8_t>(-target.rssi);
    nvs_handle_t handle;
    if (nvs_open("warhog_mode", NVS_READWRITE, &handle) != ESP_OK) return false;
    bool ok = nvs_set_blob(handle, Key, &ticket, sizeof(ticket)) == ESP_OK &&
              nvs_commit(handle) == ESP_OK && esp_ota_set_boot_partition(next) == ESP_OK;
    if (ok) cookie = seal(ticket);
    else clear(handle);
    nvs_close(handle);
    return ok;
}

namespace {
uint32_t sealGyro(const float bias[3]) {
    const auto crc = crc32(reinterpret_cast<const uint8_t*>(bias), 3 * sizeof(float));
    return crc ? crc : 1;
}
} // namespace

void keepGyroBias(const float degreesPerSecond[3]) {
    for (unsigned i = 0; i < 3; ++i) carried.gyroBias[i] = degreesPerSecond[i];
    carried.gyroSeal = sealGyro(degreesPerSecond);
}

bool takeGyroBias(float degreesPerSecond[3]) {
    const uint32_t seal = carried.gyroSeal;
    carried.gyroSeal = 0; // One restart only. A later one carries what that session measured.
    float bias[3];
    for (unsigned i = 0; i < 3; ++i) bias[i] = carried.gyroBias[i];
    // Power-on leaves this memory undefined, and after a fault the board may have cooled.
    if (!seal || esp_reset_reason() != ESP_RST_SW || sealGyro(bias) != seal) return false;
    for (unsigned i = 0; i < 3; ++i) degreesPerSecond[i] = bias[i];
    return true;
}

void keepListRequest() { carried.listSeal = ListAsked; }

bool takeListRequest() {
    const uint32_t seal = carried.listSeal;
    carried.listSeal = 0; // One restart only. Power-on leaves this memory undefined.
    return seal == ListAsked && esp_reset_reason() == ESP_RST_SW;
}

bool take(BootApp running, ScanObservation& target) {
    const uint32_t expected = cookie;
    cookie = 0; // First, including on power loss, wrong image and NVS failures.
    nvs_handle_t handle;
    if (nvs_flash_init() != ESP_OK || nvs_open("warhog_mode", NVS_READWRITE, &handle) != ESP_OK)
        return false;
    Ticket ticket{};
    size_t size = sizeof(ticket);
    const esp_err_t read = nvs_get_blob(handle, Key, &ticket, &size);
    const bool erased = read != ESP_ERR_NVS_NOT_FOUND && clear(handle);
    nvs_close(handle);
    if (read != ESP_OK || !erased || size != sizeof(ticket) || !expected ||
        esp_reset_reason() != ESP_RST_SW || ticket.destination != static_cast<uint8_t>(running) ||
        seal(ticket) != expected) return false;
    std::array<uint8_t, 32> from{}, to{};
    const auto* here = installedImage(running);
    if (here != esp_ota_get_running_partition() || !imageHash(here, to) ||
        !imageHash(compatible(opposite(running)), from) || from != ticket.from || to != ticket.to)
        return false;
    ScanObservation ap;
    ap.bssid = ticket.bssid;
    std::memcpy(ap.ssid.data(), ticket.ssid.data(), ap.ssid.size());
    ap.channel = ticket.channel;
    ap.auth = static_cast<Auth>(ticket.auth);
    ap.rssi = -static_cast<int16_t>(ticket.strength);
    if (!ap.valid() || ap.channel == 14) return false;
    target = ap;
    return true;
}
} // namespace warhog::iqhandoff
