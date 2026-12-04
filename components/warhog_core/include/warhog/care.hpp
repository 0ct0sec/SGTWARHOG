#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace warhog {

enum class CareAction : uint8_t { Feed, Play, Nap, Snack, Scritch };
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
    static constexpr uint8_t ComfortSpirit = 3;
    static constexpr uint8_t TinCapacity = 3;
    uint8_t chow = 2, spirit = 3, energy = 4;
    uint16_t bond = 0;
    uint8_t phase = 0; // Elapsed active minutes within the shared 48-minute decay cycle.
    uint8_t truffles = 0;

    void advance(unsigned minutes);
    HuntMode huntMode() const;
    bool can(CareAction action) const;
    bool apply(CareAction action);
    std::optional<CareAction> recommendedAction(uint8_t atOrBelow = Full - 1) const;
    const char* bondTitle() const;
    const BondMilestone* nextBondMilestone() const;

    // V2 appends the truffle count to V1's version, chow, spirit, energy, phase and little-endian bond.
    using Bytes = std::array<uint8_t, 8>;
    Bytes encode() const;
    static bool decode(const uint8_t* data, std::size_t size, CareState& out);
};

} // namespace warhog
