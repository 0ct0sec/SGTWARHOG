#include "warhog/care.hpp"
#include <algorithm>

namespace warhog {
namespace {

bool fillNeed(uint8_t& need, uint16_t& bond) {
    if (need >= CareState::Full) return false;
    if (need <= 2 && bond < UINT16_MAX) ++bond;
    need = CareState::Full;
    return true;
}

} // namespace

void CareState::advance(unsigned minutes) {
    // The intervals all divide 48. Count the boundaries crossed even when
    // the elapsed time spans several cycles or the need is already empty.
    const uint64_t end = uint64_t(phase) + minutes;
    const auto decay = [&](uint8_t& need, unsigned period) {
        const uint64_t lost = end / period - phase / period;
        need = lost >= need ? 0 : uint8_t(need - lost);
    };
    decay(chow, 8);
    decay(spirit, 12);
    decay(energy, 16);
    phase = uint8_t(end % 48);
}

HuntMode CareState::huntMode() const {
    if (energy < 2) return HuntMode::Unavailable;
    return spirit == Full ? HuntMode::Practice : HuntMode::Play;
}

bool CareState::can(CareAction action) const {
    CareState preview = *this;
    return preview.apply(action);
}

std::optional<CareAction> CareState::recommendedAction(uint8_t atOrBelow) const {
    const uint8_t lowest = std::min({chow, spirit, energy});
    if (lowest == Full || lowest > atOrBelow) return std::nullopt;
    // Break ties in favor of rest, then food. Play costs energy.
    if (energy == lowest) return CareAction::Nap;
    if (chow == lowest) return CareAction::Feed;
    return huntMode() == HuntMode::Unavailable ? CareAction::Scritch : CareAction::Play;
}

bool CareState::apply(CareAction action) {
    switch (action) {
        case CareAction::Feed:
            return fillNeed(chow, bond);
        case CareAction::Play:
            if (huntMode() != HuntMode::Play) return false;
            fillNeed(spirit, bond);
            --energy;
            if (truffles < TinCapacity) ++truffles;
            return true;
        case CareAction::Nap:
            return fillNeed(energy, bond);
        case CareAction::Scritch:
            if (spirit >= ComfortSpirit) return false;
            spirit = ComfortSpirit;
            return true;
        case CareAction::Snack:
            if (truffles == 0 || (chow == Full && energy == Full)) return false;
            --truffles;
            if (chow <= 2 && bond < UINT16_MAX) ++bond;
            chow = std::min<int>(Full, chow + 2);
            energy = std::min<int>(Full, energy + 1);
            return true;
    }
    return false;
}

const char* CareState::bondTitle() const {
    const char* title = "STRANGER";
    for (const auto& milestone : BondMilestones) {
        if (bond < milestone.bond) break;
        title = milestone.title;
    }
    return title;
}

const BondMilestone* CareState::nextBondMilestone() const {
    for (const auto& milestone : BondMilestones)
        if (bond < milestone.bond) return &milestone;
    return nullptr;
}

CareState::Bytes CareState::encode() const {
    return {2, chow, spirit, energy, phase, uint8_t(bond), uint8_t(bond >> 8), truffles};
}

bool CareState::decode(const uint8_t* data, std::size_t size, CareState& out) {
    if (!data || (size != 7 && size != Bytes{}.size())) return false;
    const bool legacy = size == 7;
    if (data[0] != (legacy ? 1 : 2) || data[1] > Full || data[2] > Full || data[3] > Full ||
        data[4] >= 48 || (!legacy && data[7] > TinCapacity)) return false;
    out.chow = data[1];
    out.spirit = data[2];
    out.energy = data[3];
    out.phase = data[4];
    out.bond = uint16_t(data[5]) | (uint16_t(data[6]) << 8);
    out.truffles = legacy ? 0 : data[7];
    return true;
}

} // namespace warhog
