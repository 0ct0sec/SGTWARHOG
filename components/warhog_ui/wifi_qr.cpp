#include "warhog/wifi_qr.hpp"
#include "warhog/ui.hpp"
#include "donor/qr/qrcodegen.h"

#include <cstring>

namespace warhog::ui {
namespace {
void erase(void* memory, size_t size) {
    volatile uint8_t* bytes = static_cast<volatile uint8_t*>(memory);
    while (size--) *bytes++ = 0;
}

bool hex(std::string_view value) {
    if (value.empty()) return false;
    for (unsigned char c : value)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
            return false;
    return true;
}

bool printableAscii(std::string_view value) {
    for (unsigned char c : value) if (c < 0x20 || c > 0x7e) return false;
    return true;
}

// SSIDs are byte strings on the wire. QR sharing is restricted to valid UTF-8 text
// to avoid joining a differently decoded network on another phone.
bool printableUtf8(std::string_view text) {
    for (size_t i = 0; i < text.size();) {
        const uint8_t first = static_cast<uint8_t>(text[i++]);
        if (first < 0x80) {
            if (first < 0x20 || first == 0x7f) return false;
            continue;
        }
        int count;
        uint32_t value;
        uint32_t minimum;
        if (first >= 0xc2 && first <= 0xdf) { count = 1; value = first & 0x1f; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { count = 2; value = first & 0x0f; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { count = 3; value = first & 0x07; minimum = 0x10000; }
        else return false;
        if (text.size() - i < static_cast<size_t>(count)) return false;
        while (count--) {
            const uint8_t next = static_cast<uint8_t>(text[i++]);
            if ((next & 0xc0) != 0x80) return false;
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return false;
    }
    return true;
}
} // namespace

WifiQrStatus buildWifiQrPayload(std::string_view ssid, std::string_view password,
                               WifiQrSecurity security, bool hidden,
                               char* output, size_t capacity) {
    if (!output || !capacity) return WifiQrStatus::TooLarge;
    erase(output, capacity);
    if (ssid.empty() || ssid.size() > 32) return WifiQrStatus::InvalidSsid;
    if (!printableUtf8(ssid)) return WifiQrStatus::InvalidUtf8;
    const char* type;
    switch (security) {
    case WifiQrSecurity::Open:
        if (!password.empty()) return WifiQrStatus::InvalidPassword;
        type = "nopass";
        break;
    case WifiQrSecurity::Wpa:
        if (password.size() == 64 && hex(password)) return WifiQrStatus::RawPsk;
        if (password.size() < 8 || password.size() > 63 || !printableAscii(password))
            return WifiQrStatus::InvalidPassword;
        type = "WPA";
        break;
    case WifiQrSecurity::Wep:
        if (!(((password.size() == 5 || password.size() == 13) && printableAscii(password)) ||
              ((password.size() == 10 || password.size() == 26) && hex(password))))
            return WifiQrStatus::InvalidPassword;
        type = "WEP";
        break;
    default: return WifiQrStatus::InvalidSecurity;
    }
    size_t length = 0;
    bool fits = true;
    auto append = [&](char ch) {
        if (length + 1 < capacity) output[length++] = ch;
        else fits = false;
    };
    auto literal = [&](std::string_view text) { for (char ch : text) append(ch); };
    auto escaped = [&](std::string_view text) {
        for (char ch : text) {
            if (ch == '\\' || ch == ';' || ch == ',' || ch == '"' || ch == ':') append('\\');
            append(ch);
        }
    };
    literal("WIFI:T:"); literal(type); literal(";S:"); escaped(ssid); append(';');
    if (security != WifiQrSecurity::Open) { literal("P:"); escaped(password); append(';'); }
    if (hidden) literal("H:true;");
    append(';');
    if (!fits) { erase(output, capacity); return WifiQrStatus::TooLarge; }
    output[length] = '\0';
    return WifiQrStatus::Ready;
}

bool WifiQr::encode(std::string_view ssid, std::string_view password,
                    WifiQrSecurity security, bool hidden) {
    clear();
    char payload[WifiQrPayloadCapacity]{};
    status_ = buildWifiQrPayload(ssid, password, security, hidden, payload, sizeof(payload));
    if (!ready()) { erase(payload, sizeof(payload)); return false; }
    uint8_t temporary[BufferSize]{};
    uint8_t bytes[WifiQrPayloadCapacity]{};
    uint8_t eci[3]{};
    qrcodegen_Segment segments[2]{};
    size_t count = 0;
    bool unicode = false;
    for (unsigned char ch : ssid) if (ch >= 0x80) unicode = true;
    if (unicode) segments[count++] = qrcodegen_makeEci(26, eci); // UTF-8, explicitly.
    segments[count++] = qrcodegen_makeBytes(reinterpret_cast<const uint8_t*>(payload),
                                           std::strlen(payload), bytes);
    const bool result = qrcodegen_encodeSegmentsAdvanced(segments, count, qrcodegen_Ecc_MEDIUM,
        1, MaxVersion, qrcodegen_Mask_AUTO, true, temporary, qr_);
    erase(payload, sizeof(payload));
    erase(bytes, sizeof(bytes));
    erase(temporary, sizeof(temporary));
    if (!result) { clear(); status_ = WifiQrStatus::TooLarge; }
    return result;
}

void WifiQr::clear() {
    erase(qr_, sizeof(qr_));
    status_ = WifiQrStatus::Empty;
}

int WifiQr::modules() const { return ready() ? qrcodegen_getSize(qr_) : 0; }

const char* WifiQr::error() const {
    switch (status_) {
    case WifiQrStatus::Ready: return "";
    case WifiQrStatus::Empty: return "QR NOT READY";
    case WifiQrStatus::InvalidSsid: return "SSID MUST BE 1-32 BYTES";
    case WifiQrStatus::InvalidPassword: return "PASSWORD CANNOT BE SHARED";
    case WifiQrStatus::InvalidUtf8: return "SSID IS NOT UTF-8 TEXT";
    case WifiQrStatus::RawPsk: return "QR NEEDS A PASSPHRASE, NOT RAW PSK";
    case WifiQrStatus::InvalidSecurity: return "SECURITY TYPE NOT SUPPORTED";
    case WifiQrStatus::TooLarge: return "CREDENTIALS TOO LARGE FOR QR";
    }
    return "QR UNAVAILABLE";
}

bool WifiQr::draw(Canvas& canvas, int x, int y, int extent) const {
    if (!ready() || x < 0 || y < 0 || extent <= 0 || x > canvas.width() || y > canvas.height() ||
        extent > canvas.width() - x || extent > canvas.height() - y) return false;
    const int size = modules();
    const int scale = extent / (size + 8);
    if (scale < 3) return false;
    canvas.fillRect(x, y, extent, extent, 0xffff);
    const int originX = x + (extent - (size + 8) * scale) / 2 + 4 * scale;
    const int originY = y + (extent - (size + 8) * scale) / 2 + 4 * scale;
    for (int row = 0; row < size; ++row)
        for (int col = 0; col < size; ++col)
            if (qrcodegen_getModule(qr_, col, row))
                canvas.fillRect(originX + col * scale, originY + row * scale, scale, scale, Black);
    return true;
}
} // namespace warhog::ui
