#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace warhog {
struct Receipt {
    char state = 'N';
    std::string transaction;
    size_t bytes = 0;
    uint32_t checksum = 0;

    // Both the WiGLE response and the durable R1 receipt must represent this ID.
    // The receipt format reserves "-" for a missing ID.
    static bool validTransaction(std::string_view id);
};
} // namespace warhog
