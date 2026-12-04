#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace warhog {

enum class CareAction : uint8_t { Feed, Play, Nap };
enum class HuntMode : uint8_t { Unavailable, Play, Practice };

enum class BondTrick : uint8_t { Salute, Spin, Moonwalk };

struct BondMilestone {
    uint16_t bond;
    const char* title;
    BondTrick trick;
    const char* trickName;
};

inline constexpr BondMilestone BondMilestones[] = {
    {3, "MESS MATE", BondTrick::Salute, "SALUTE"},
    {10, "BUNK MATE", BondTrick::Spin, "SPIN"},
    {25, "OLD GUARD", BondTrick::Moonwalk, "MOONWALK"},
};

struct CareState {
    static constexpr uint8_t Full = 5;
    uint8_t chow = 2, spirit = 3, energy = 4;
    uint16_t bond = 0;
    uint8_t phase = 0; // Elapsed active minutes within the shared 48-minute decay cycle.

    void advance(unsigned minutes);
    HuntMode huntMode() const;
    bool can(CareAction action) const;
    bool apply(CareAction action);
    std::optional<CareAction> recommendedAction(uint8_t atOrBelow = Full - 1) const;
    const char* bondTitle() const;
    const BondMilestone* nextBondMilestone() const;

    // V1 NVS blob: version, chow, spirit, energy, phase, little-endian bond.
    using Bytes = std::array<uint8_t, 7>;
    Bytes encode() const;
    static bool decode(const uint8_t* data, std::size_t size, CareState& out);
};

} // namespace warhog
