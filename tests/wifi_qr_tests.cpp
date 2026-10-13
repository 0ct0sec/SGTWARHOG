#include "warhog/ui.hpp"
#include "warhog/wifi_qr.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

using namespace warhog::ui;

namespace {
struct Fixture {
    const char* name;
    std::string ssid;
    std::string password;
    WifiQrSecurity security;
    bool hidden = false;
};

std::string hex(std::string_view text) {
    static const char digits[] = "0123456789abcdef";
    std::string result;
    for (unsigned char ch : text) { result += digits[ch >> 4]; result += digits[ch & 15]; }
    return result;
}

void writePpm(const std::filesystem::path& file, const std::array<uint16_t, Width * Height>& pixels) {
    std::ofstream out(file, std::ios::binary);
    out << "P6\n" << Width << ' ' << Height << "\n255\n";
    for (uint16_t pixel : pixels) {
        const char rgb[] = {static_cast<char>((pixel >> 11) * 255 / 31),
                            static_cast<char>(((pixel >> 5) & 63) * 255 / 63),
                            static_cast<char>((pixel & 31) * 255 / 31)};
        out.write(rgb, 3);
    }
    assert(out.good());
}
} // namespace

int main(int argc, char** argv) {
    char payload[WifiQrPayloadCapacity]{};
    assert(buildWifiQrPayload("Guest", "", WifiQrSecurity::Open, false, payload, sizeof(payload)) == WifiQrStatus::Ready);
    assert(std::strcmp(payload, "WIFI:T:nopass;S:Guest;;") == 0);
    assert(buildWifiQrPayload("Name:;,\"\\", "pass:;,\"\\", WifiQrSecurity::Wpa, true, payload, sizeof(payload)) == WifiQrStatus::Ready);
    assert(std::strcmp(payload, "WIFI:T:WPA;S:Name\\:\\;\\,\\\"\\\\;P:pass\\:\\;\\,\\\"\\\\;H:true;;") == 0);
    assert(buildWifiQrPayload(" ABCD ", "  123456  ", WifiQrSecurity::Wpa, false, payload, sizeof(payload)) == WifiQrStatus::Ready);
    assert(std::strcmp(payload, "WIFI:T:WPA;S: ABCD ;P:  123456  ;;") == 0);

    const std::vector<Fixture> fixtures = {
        {"wpa", "Warhog Guest", "pancetta-party", WifiQrSecurity::Wpa},
        {"open", "Guest", "", WifiQrSecurity::Open},
        {"escaped_hidden", "Name:;,\"\\", "pass:;,\"\\", WifiQrSecurity::Wpa, true},
        {"unicode", u8"Zażółć 🐷 東京", "pancetta-party", WifiQrSecurity::Wpa},
        {"hidden", "Secret pig", "hidden-password", WifiQrSecurity::Wpa, true},
        {"maximum", std::string(32, 's'), std::string(63, 'p'), WifiQrSecurity::Wpa},
        {"worst_case", std::string(32, '\\'), std::string(63, ';'), WifiQrSecurity::Wpa, true},
        {"wep", "Old Pig", "1234567890", WifiQrSecurity::Wep},
        {"hex_ssid", "ABCD1234", "12345678", WifiQrSecurity::Wpa},
        {"spaces", " Guest pig ", "  bacon  ", WifiQrSecurity::Wpa},
    };
    std::ofstream manifest;
    std::filesystem::path output;
    if (argc > 1) {
        output = argv[1];
        std::filesystem::create_directories(output);
        manifest.open(output / "fixtures.tsv", std::ios::binary);
        manifest << "name\tsecurity\thidden\tssid_hex\tpassword_hex\tpayload_hex\tmodules\n";
    }
    WifiQr qr;
    std::array<uint16_t, Width * Height> pixels{};
    Canvas canvas(pixels.data());
    for (const auto& fixture : fixtures) {
        assert(qr.encode(fixture.ssid, fixture.password, fixture.security, fixture.hidden));
        assert(qr.ready() && qr.modules() >= 21 && qr.modules() <= 61);
        canvas.clear();
        canvas.text(74, 4, "SHARE WI-FI / QR");
        canvas.text(41, 228, "CONTAINS PASSWORD / TAP TO CLOSE");
        assert(qr.draw(canvas, 56, 16, 208));
        const int size = qr.modules();
        const int scale = 208 / (size + 8);
        assert(scale >= 3);
        const int pad = (208 - (size + 8) * scale) / 2;
        // Check the entire quiet zone, at the actual pixels consumed by the TFT.
        const int left = 56 + pad + 4 * scale;
        const int top = 16 + pad + 4 * scale;
        for (int y = 16; y < 224; ++y) for (int x = 56; x < 264; ++x)
            if (x < left || y < top || x >= left + size * scale || y >= top + size * scale)
                assert(canvas.readPixel(x, y) == 0xffff);
        const auto previous = pixels;
        assert(!qr.draw(canvas, 0, 0, (size + 8) * 2));
        assert(!qr.draw(canvas, 200, 0, 208));
        assert(!qr.draw(canvas, -1, 16, 208));
        assert(pixels == previous);
        assert(buildWifiQrPayload(fixture.ssid, fixture.password, fixture.security, fixture.hidden,
                                  payload, sizeof(payload)) == WifiQrStatus::Ready);
        if (manifest.is_open()) {
            writePpm(output / (std::string(fixture.name) + ".ppm"), pixels);
            manifest << fixture.name << '\t'
                     << (fixture.security == WifiQrSecurity::Open ? "nopass" : fixture.security == WifiQrSecurity::Wpa ? "WPA" : "WEP")
                     << '\t' << fixture.hidden << '\t' << hex(fixture.ssid) << '\t' << hex(fixture.password)
                     << '\t' << hex(payload) << '\t' << qr.modules() << '\n';
        }
    }
    assert(!qr.encode("Guest", std::string(64, 'a')));
    assert(qr.status() == WifiQrStatus::RawPsk && qr.modules() == 0);
    assert(!qr.draw(canvas, 56, 16, 208));
    assert(!qr.encode("Guest", "short"));
    assert(!qr.encode("Guest", std::string(65, 'p')));
    assert(!qr.encode("Guest", "password\n"));
    assert(!qr.encode("Guest", u8"pancettà-password"));
    assert(!qr.encode("Guest", "password", WifiQrSecurity::Open));
    assert(!qr.encode("Guest", "abcde!", WifiQrSecurity::Wep));
    assert(!qr.encode("Guest", "GGGGGGGGGG", WifiQrSecurity::Wep));
    assert(!qr.encode("", "password"));
    assert(!qr.encode(std::string(33, 's'), "password"));
    assert(!qr.encode(std::string_view("pig\0tail", 8), "password"));
    for (const std::string& invalid : {std::string("\xc0\xaf"), std::string("\xed\xa0\x80"),
                                     std::string("\xf4\x90\x80\x80"), std::string("\xe2\x82"),
                                     std::string("pig\n"), std::string("\x80")}) {
        assert(!qr.encode(invalid, "password"));
        assert(qr.status() == WifiQrStatus::InvalidUtf8);
    }
    assert(!qr.encode("Guest", "password", static_cast<WifiQrSecurity>(99)));
    assert(qr.status() == WifiQrStatus::InvalidSecurity);
    char small[12];
    std::memset(small, 'x', sizeof(small));
    assert(buildWifiQrPayload("Guest", "password", WifiQrSecurity::Wpa, false, small, sizeof(small)) == WifiQrStatus::TooLarge);
    for (char value : small) assert(value == 0);
    assert(buildWifiQrPayload("Guest", "password", WifiQrSecurity::Wpa, false, nullptr, 0) == WifiQrStatus::TooLarge);
    assert(qr.encode("Guest", "password"));
    qr.clear();
    assert(!qr.ready() && qr.modules() == 0);
    std::cout << "Wi-Fi QR: payload, bounds, UTF-8, lifetime and native render contracts passed" << std::endl;
}
