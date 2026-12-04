#include "warhog/care.hpp"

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

bool CareState::can(CareAction action) const {
    CareState preview = *this;
    return preview.apply(action);
}

bool CareState::apply(CareAction action) {
    switch (action) {
        case CareAction::Feed:
            return fillNeed(chow, bond);
        case CareAction::Play:
            if (energy < 2 || !fillNeed(spirit, bond)) return false;
            --energy;
            return true;
        case CareAction::Nap:
            return fillNeed(energy, bond);
    }
    return false;
}

const char* CareState::bondTitle() const {
    if (bond >= 25) return "OLD GUARD";
    if (bond >= 10) return "BUNK MATE";
    if (bond >= 3) return "MESS MATE";
    return "STRANGER";
}

CareState::Bytes CareState::encode() const {
    return {1, chow, spirit, energy, phase, uint8_t(bond), uint8_t(bond >> 8)};
}

bool CareState::decode(const uint8_t* data, std::size_t size, CareState& out) {
    if (!data || size != Bytes{}.size() || data[0] != 1 || data[1] > Full ||
        data[2] > Full || data[3] > Full || data[4] >= 48) return false;
    out.chow = data[1];
    out.spirit = data[2];
    out.energy = data[3];
    out.phase = data[4];
    out.bond = uint16_t(data[5]) | (uint16_t(data[6]) << 8);
    return true;
}

} // namespace warhog
