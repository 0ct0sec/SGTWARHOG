#include "../components/warhog_device/src/vision_handoff.cpp"
#include "../components/warhog_device/src/boot_image.cpp"
#include <cassert>
#include <vector>
using namespace warhog;
using namespace warhog::iqhandoff;

namespace {
esp_partition_t recon{ESP_PARTITION_SUBTYPE_APP_FACTORY, "factory", {"sgtwarhog", {1}, {}}};
esp_partition_t spectrum{ESP_PARTITION_SUBTYPE_APP_OTA_0, "analyser", {"warhog_analyser", {2}, {}}};
esp_partition_t fpv{ESP_PARTITION_SUBTYPE_APP_OTA_1, "fpv", {"warhog_fpv", {3}, {}}};
const esp_partition_t *current = &recon, *next = &recon;
std::vector<uint8_t> blob;
bool compatibleImages = true, failBoot = false, failCommit = false, failNvsInit = false;
int fpvReturn = -1;
int reset = ESP_RST_SW;
}

const esp_partition_t* esp_partition_find_first(int, int subtype, const char* label) {
    const auto* p = subtype == recon.subtype ? &recon : subtype == spectrum.subtype ? &spectrum : &fpv;
    return std::strcmp(label, p->label) == 0 ? p : nullptr;
}
const esp_partition_t* esp_ota_get_running_partition() { return current; }
esp_err_t esp_ota_get_partition_description(const esp_partition_t* p, esp_app_desc_t* d) {
    *d = p->desc;
    return ESP_OK;
}
esp_err_t esp_partition_read(const esp_partition_t*, size_t offset, void* out, size_t size) {
    assert(offset == 288 && size == sizeof(capability));
    std::memcpy(out, &capability, size);
    if (!compatibleImages) static_cast<uint8_t*>(out)[0] ^= 1;
    return ESP_OK;
}
esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p) {
    if (failBoot) return ESP_FAIL;
    next = p;
    return ESP_OK;
}
int esp_reset_reason() { return reset; }
uint32_t esp_random() { static uint32_t nonce = 0; return ++nonce; }
esp_err_t nvs_flash_init() { return failNvsInit ? ESP_FAIL : ESP_OK; }
esp_err_t nvs_open(const char*, int, nvs_handle_t* h) { *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t) {}
esp_err_t nvs_set_blob(nvs_handle_t, const char*, const void* src, size_t count) {
    const auto* p = static_cast<const uint8_t*>(src);
    blob.assign(p, p + count);
    return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle_t, const char*, void* out, size_t* size) {
    if (blob.empty()) return ESP_ERR_NVS_NOT_FOUND;
    if (blob.size() > *size) return ESP_FAIL;
    std::memcpy(out, blob.data(), blob.size()); *size = blob.size();
    return ESP_OK;
}
esp_err_t nvs_set_u8(nvs_handle_t, const char* key, uint8_t value) {
    assert(!std::strcmp(key, "fpv_return"));
    fpvReturn = value;
    return ESP_OK;
}
esp_err_t nvs_get_u8(nvs_handle_t, const char* key, uint8_t* value) {
    assert(!std::strcmp(key, "fpv_return"));
    if (fpvReturn < 0) return ESP_ERR_NVS_NOT_FOUND;
    *value = static_cast<uint8_t>(fpvReturn);
    return ESP_OK;
}
esp_err_t nvs_erase_key(nvs_handle_t, const char* key) {
    if (failCommit) return ESP_FAIL;
    if (!std::strcmp(key, "fpv_return")) fpvReturn = -1;
    else blob.clear();
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle_t) { return failCommit ? ESP_FAIL : ESP_OK; }

int main() {
    for (const auto caller : {BootApp::Recon, BootApp::Analyser}) {
        current = installedImage(caller);
        assert(selectFpvBoot(caller) && next == &fpv);
        assert(fpvReturn == (caller == BootApp::Analyser ? 1 : 0));
        current = next;
        failBoot = true;
        assert(!prepareFpvReturn() && fpvReturn >= 0);
        failBoot = false;
        assert(prepareFpvReturn() && next == installedImage(caller) && fpvReturn == -1);
    }
    current = next = &recon;
    assert(!selectFpvBoot(BootApp::Analyser) && next == &recon);
    fpv.desc.project_name[0] = 'x';
    assert(!selectFpvBoot(BootApp::Recon) && next == &recon);
    fpv.desc.project_name[0] = 'w';
    failBoot = true;
    assert(!selectFpvBoot(BootApp::Recon) && fpvReturn == -1 && next == &recon);
    failBoot = false;
    failCommit = true;
    assert(!selectFpvBoot(BootApp::Recon) && next == &recon);
    failCommit = false;
    failNvsInit = true;
    assert(prepareFpvReturn() && next == &recon);
    failNvsInit = false;
    ScanObservation ap, out;
    ap.bssid = {2, 1, 2, 3, 4, 5};
    ap.channel = 100; ap.rssi = -56; ap.auth = Auth::Wpa2;
    std::strcpy(ap.ssid.data(), "field test");
    auto launch = [&] {
        current = &recon;
        assert(selectBoot(BootApp::Analyser, ap));
        assert(next == &spectrum && cookie);
        current = next;
    };
    launch();
    const auto stale = blob;
    assert(take(BootApp::Analyser, out) && out.bssid == ap.bssid && out.ssid == ap.ssid &&
           out.auth == ap.auth && out.channel == ap.channel && out.rssi == ap.rssi);
    assert(!take(BootApp::Analyser, out));
    assert(selectBoot(BootApp::Recon, out));
    current = next;
    assert(take(BootApp::Recon, out) && !take(BootApp::Recon, out));
    blob = stale;
    assert(!take(BootApp::Recon, out) && blob.empty());
    launch(); blob = stale;
    assert(!take(BootApp::Analyser, out));
    launch(); blob.pop_back();
    assert(!take(BootApp::Analyser, out));
    launch(); blob.back() ^= 1;
    assert(!take(BootApp::Analyser, out));
    launch(); spectrum.desc.app_elf_sha256[3]++;
    assert(!take(BootApp::Analyser, out));
    launch(); recon.desc.app_elf_sha256[4]++;
    assert(!take(BootApp::Analyser, out));
    launch(); current = &recon;
    assert(!take(BootApp::Recon, out));
    launch(); reset = ESP_RST_BROWNOUT;
    assert(!take(BootApp::Analyser, out)); reset = ESP_RST_SW;
    launch(); failNvsInit = true; assert(!take(BootApp::Analyser, out)); failNvsInit = false;
    assert(!take(BootApp::Analyser, out) && blob.empty());
    launch(); failCommit = true; assert(!take(BootApp::Analyser, out)); failCommit = false;
    assert(!take(BootApp::Analyser, out));
    current = next = &recon;
    compatibleImages = false;
    assert(!available(BootApp::Analyser) && !selectBoot(BootApp::Analyser, ap) && next == current);
    compatibleImages = true;
    failBoot = true; assert(!selectBoot(BootApp::Analyser, ap) && next == current && !cookie);
    failBoot = false;
    failCommit = true; assert(!selectBoot(BootApp::Analyser, ap) && next == current && !cookie);
    failCommit = false;
    ap.channel = 14;
    assert(!selectBoot(BootApp::Analyser, ap));
    ap.channel = 2; ap.bssid[0] = 1;
    assert(!selectBoot(BootApp::Analyser, ap));

    // The gyro offset crosses one software restart and no other kind of boot.
    const float measured[3] = {10.2f, 6.2f, -0.7f};
    float got[3] = {1, 2, 3};
    carried.gyroSeal = 0x1234; // Whatever power-on left in this memory.
    assert(!takeGyroBias(got) && got[0] == 1 && !carried.gyroSeal);
    keepGyroBias(measured);
    assert(takeGyroBias(got) && got[0] == 10.2f && got[1] == 6.2f && got[2] == -0.7f);
    assert(!takeGyroBias(got)); // Once.
    keepGyroBias(measured);
    reset = ESP_RST_WDT;
    assert(!takeGyroBias(got));
    reset = ESP_RST_SW;
    assert(!takeGyroBias(got)); // The fault consumed it.
    keepGyroBias(measured);
    carried.gyroBias[1] = 6.3f;
    assert(!takeGyroBias(got));
    // It leaves the target handoff alone, and that handoff leaves it alone.
    ap.channel = 100; ap.bssid[0] = 2;
    keepGyroBias(measured);
    launch();
    assert(take(BootApp::Analyser, out) && takeGyroBias(got) && got[2] == -0.7f);

    // A request for the target list crosses one software restart and no other kind of boot.
    carried.listSeal = 0x1234; // Whatever power-on left in this memory.
    assert(!takeListRequest() && !carried.listSeal);
    keepListRequest();
    assert(takeListRequest());
    assert(!takeListRequest()); // Once.
    keepListRequest();
    reset = ESP_RST_WDT;
    assert(!takeListRequest());
    reset = ESP_RST_SW;
    assert(!takeListRequest()); // The fault consumed it.
    // It rides beside a target ticket and the gyro offset, and none of them disturbs another.
    keepListRequest();
    keepGyroBias(measured);
    launch();
    assert(take(BootApp::Analyser, out) && takeGyroBias(got) && takeListRequest() && !takeListRequest());
    // A ticket that fails to write leaves a request made after it standing.
    failCommit = true;
    current = &recon;
    assert(!selectBoot(BootApp::Analyser, ap));
    failCommit = false;
    keepListRequest();
    assert(!take(BootApp::Recon, out) && takeListRequest());
}
