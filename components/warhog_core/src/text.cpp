#include "warhog/text.hpp"
#include <cstdint>

namespace warhog {
bool validUtf8Text(std::string_view text, size_t maximum) {
    if (text.size() > maximum)
        return false;
    // Keep credentials byte-exact while excluding control characters and
    // malformed UTF-8, which cannot be shared reliably with a phone QR reader.
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<unsigned char>(text[i++]);
        if (c < 0x20 || c == 0x7f)
            return false;
        if (c < 0x80)
            continue;
        unsigned remaining = 0;
        uint32_t code = 0, minimum = 0;
        if (c >= 0xc2 && c <= 0xdf) {
            remaining = 1;
            code = c & 0x1f;
            minimum = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            remaining = 2;
            code = c & 0x0f;
            minimum = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            remaining = 3;
            code = c & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (remaining > text.size() - i)
            return false;
        while (remaining--) {
            const auto next = static_cast<unsigned char>(text[i++]);
            if ((next & 0xc0) != 0x80)
                return false;
            code = (code << 6) | (next & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff))
            return false;
    }
    return true;
}

bool printableAscii(std::string_view text) {
    for (const unsigned char c : text)
        if (c < 0x20 || c > 0x7e)
            return false;
    return true;
}
} // namespace warhog
