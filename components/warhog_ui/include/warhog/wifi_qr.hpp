#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace warhog::ui {
class Canvas;

enum class WifiQrSecurity : uint8_t { Open, Wpa, Wep };
enum class WifiQrStatus : uint8_t {
    Ready, Empty, InvalidSsid, InvalidPassword, InvalidUtf8, RawPsk, InvalidSecurity,
    TooLarge
};

constexpr size_t WifiQrPayloadCapacity = 256;

// Produces the interoperable WIFI: text, without logging or retaining credentials.
// The caller owns (and should erase) the output. Failure erases the entire output.
WifiQrStatus buildWifiQrPayload(std::string_view ssid, std::string_view password,
                               WifiQrSecurity security, bool hidden,
                               char* output, size_t capacity);

class WifiQr {
public:
    WifiQr() = default;
    ~WifiQr() { clear(); }
    WifiQr(const WifiQr&) = delete;
    WifiQr& operator=(const WifiQr&) = delete;
    bool encode(std::string_view ssid, std::string_view password,
                WifiQrSecurity security = WifiQrSecurity::Wpa, bool hidden = false);
    void clear();
    bool ready() const { return status_ == WifiQrStatus::Ready; }
    WifiQrStatus status() const { return status_; }
    const char* error() const;
    int modules() const;
    // Includes a four-module white quiet zone. Refuses cropping or sub-3px modules.
    // A 208px square fits every accepted credential on the native 320x240 screen.
    bool draw(Canvas& canvas, int x, int y, int extent) const;

private:
    static constexpr int MaxVersion = 11;
    static constexpr size_t BufferSize = ((MaxVersion * 4 + 17) * (MaxVersion * 4 + 17) + 7) / 8 + 1;
    uint8_t qr_[BufferSize]{};
    WifiQrStatus status_ = WifiQrStatus::Empty;
};
} // namespace warhog::ui
