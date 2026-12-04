# Saved Wi-Fi QR implementation

Imported on 2026-10-13 from [Project Nayuki's QR Code generator](https://github.com/nayuki/QR-Code-generator),
commit `3c6d0b3cefb4e049dc337e82237c9644399716a8`. The C encoder is unmodified:

| Local file | Upstream file | SHA-256 of downloaded bytes |
| --- | --- | --- |
| `donor/qr/qrcodegen.c` | `c/qrcodegen.c` | `6a2b9cc65176f2345dde260c74b6d352627e8a0a6385d086ae0e9c5d0913c70c` |
| `donor/qr/qrcodegen.h` | `c/qrcodegen.h` | `e82df4bff37d18b5863b9e7486fe6bda1b6cda8c3b9ecebfec473907265cb589` |

The upstream MIT notice is retained in both sources and `donor/qr/LICENSE`.
The host C++ build compiles the compatible C implementation as C++; ESP-IDF compiles it as C.
`src/settings/wifi_qr.cpp` and `include/warhog/wifi_qr.hpp` are the local payload, validation,
memory-lifetime, and Canvas integration.

## Phone interoperability

The payload uses `WIFI:T:WPA;S:...;P:...;;`, `T:WEP`, or `T:nopass`;
hidden networks add `H:true;`. The delimiters `\`, `;`, `,`, `"`, and `:` are
backslash escaped. SSIDs retain their exact UTF-8 bytes, spaces, and punctuation.
Unicode SSIDs add the QR UTF-8 ECI assignment 26 instead of relying on a reader's
character-set guess. Passwords for WPA sharing are printable ASCII, 8–63 bytes.

The generic `WPA` token also matches the Wi-Fi Alliance's password-based type in
[WPA3 Specification v3.4, sections 7.1–7.3](https://device.report/m/e25f59d0ecfe79a756e2baf504b39205b01de76ee96b32154a6700cbd6998047.pdf#page=30)
(the Alliance-authored document is mirrored there). Its example allows capable
clients to negotiate SAE or PSK. This does not qualify any particular phone's
WPA3-only join behavior. The Alliance URI uses percent escaping, while this
implementation deliberately follows the deployed ZXing backslash-escape convention
below; it does not claim those two parsing conventions are interchangeable.

[ZXing's Wi-Fi content specification](https://github.com/zxing/zxing/wiki/Barcode-Contents#wi-fi-network-config-android-ios-11)
identifies this format for Android and iOS 11+. Its historic advice to put extra
quotes around hexadecimal-looking strings conflicts with literal SSID preservation
in its [current parser](https://github.com/zxing/zxing/blob/master/core/src/main/java/com/google/zxing/client/result/WifiResultParser.java).
Like [QiFi's current implementation](https://github.com/evgeni/qifi/blob/gh-pages/index.html),
we escape actual quotes but do not add quote wrappers. A hexadecimal-looking SSID
and an all-digit passphrase are covered by pixel decoding and semantic round trips.

[Apple's current iPhone guide](https://support.apple.com/guide/iphone/iph96e6aa9bb/ios)
documents sharing a saved network as a QR code. Apple does not publish a complete
Camera Wi-Fi payload parser contract there. A 64-hex raw WPA key is deliberately
rejected with a passphrase-specific message; the QR path does not silently treat
it as a 64-character password. Binary/non-UTF-8 SSIDs, control characters,
unsupported authentication types, and invalid passwords also return explicit errors.

The symbol is black on white, with an untouched four-module white quiet zone,
integer pixel scaling, and a minimum of three pixels per module. Version 11 is the
maximum, with medium or stronger error correction. The full 208-pixel QR area on
the 320×240 screen accommodates the worst-case escaped 32-byte SSID and 63-byte
passphrase at 61 modules × 3 pixels plus its quiet zone. QR data and work buffers
are erased after their useful lifetime. Callers must clear the QR object when
closing or replacing the sharing screen.

## Verification

`wifi_qr_tests` checks validation, escaping, UTF-8, buffer limits, rejected states,
quiet-zone pixels, and safe rendering bounds. Its optional directory argument
writes ten synthetic 320×240 RGB565 Canvas fixtures as PPM images plus a manifest.
`tools/verify_wifi_qr.py` decodes those actual image pixels using the independent
`zxing-cpp` reader and verifies their raw bytes, Unicode text, and decoded Wi-Fi
fields. The decoder does not call the encoder or inspect the QR module array.

Run after the host build, for example:

```sh
build-host/tests/wifi_qr_tests output/wifi-qr-fixtures
python tools/verify_wifi_qr.py output/wifi-qr-fixtures
```

The decoder requires Pillow and zxing-cpp; validation used zxing-cpp 2.3.0.
All ten native-resolution fixtures decoded successfully, including maximum escaped
credentials and a Polish/Japanese/emoji SSID. This is software interoperability
evidence. A physical iPhone Camera scan and successful network join on the actual
TFT remain device acceptance checks; no phone or optical acceptance is inferred
from the host decoder result.
