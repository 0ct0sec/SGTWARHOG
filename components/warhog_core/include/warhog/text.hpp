#pragma once

#include <cstddef>
#include <string_view>

namespace warhog {
// Configuration and Wi-Fi QR text preserve UTF-8 bytes and exclude ASCII controls.
bool validUtf8Text(std::string_view text, size_t maximum);
bool printableAscii(std::string_view text);
} // namespace warhog
