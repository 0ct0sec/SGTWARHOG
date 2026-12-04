#include "warhog/care.hpp"

#include <algorithm>
#include <cassert>
#include <climits>
#include <cstring>

using warhog::CareAction;
using warhog::CareState;

namespace {

void actionsAndBond() {
    CareState pig;
    const auto fresh = pig.encode();
    assert(pig.can(CareAction::Feed) && pig.can(CareAction::Play) && pig.can(CareAction::Nap));
    assert(pig.encode() == fresh);
    assert(pig.apply(CareAction::Feed) && pig.chow == 5 && pig.bond == 1);
    assert(pig.apply(CareAction::Play) && pig.spirit == 5 && pig.energy == 3 && pig.bond == 1);
    assert(pig.apply(CareAction::Nap) && pig.energy == 5 && pig.bond == 1);

    const auto content = pig.encode();
    for (auto action : {CareAction::Feed, CareAction::Play, CareAction::Nap}) {
        assert(!pig.can(action) && !pig.apply(action));
    }
    assert(!pig.apply(static_cast<CareAction>(255)));
    assert(pig.encode() == content);

    pig.spirit = 1;
    pig.energy = 1;
    assert(!pig.can(CareAction::Play) && !pig.apply(CareAction::Play));
    assert(pig.spirit == 1 && pig.energy == 1 && pig.bond == 1);
    pig.energy = 2;
    assert(pig.apply(CareAction::Play) && pig.energy == 1 && pig.bond == 2);
    assert(pig.apply(CareAction::Nap) && pig.energy == 5 && pig.bond == 3);

    pig.spirit = 4;
    pig.energy = 3;
    assert(pig.apply(CareAction::Play) && pig.energy == 2 && pig.bond == 3);
    pig.chow = 0;
    pig.bond = UINT16_MAX;
    assert(pig.apply(CareAction::Feed) && pig.chow == 5 && pig.bond == UINT16_MAX);
}

void tinAndSnacks() {
    CareState pig;
    assert(pig.truffles == 0 && !pig.can(CareAction::Snack) && !pig.apply(CareAction::Snack));
    for (unsigned round = 1; round <= CareState::TinCapacity + 1; ++round) {
        pig.spirit = 3;
        pig.energy = 2;
        assert(pig.apply(CareAction::Play));
        assert(pig.truffles == std::min<unsigned>(round, CareState::TinCapacity));
        assert(pig.spirit == 5 && pig.energy == 1);
    }

    for (uint8_t chow = 0; chow <= CareState::Full; ++chow) {
        for (uint8_t energy = 0; energy <= CareState::Full; ++energy) {
            pig.chow = chow;
            pig.energy = energy;
            pig.spirit = 2;
            pig.truffles = 2;
            pig.bond = 24;
            const auto before = pig.encode();
            const bool available = chow < CareState::Full || energy < CareState::Full;
            assert(pig.can(CareAction::Snack) == available && pig.encode() == before);
            assert(pig.apply(CareAction::Snack) == available);
            if (available) {
                assert(pig.truffles == 1 && pig.spirit == 2 && pig.bond == 24 + (chow <= 2));
                assert(pig.chow == std::min<int>(CareState::Full, chow + 2));
                assert(pig.energy == std::min<int>(CareState::Full, energy + 1));
            } else {
                assert(pig.encode() == before);
            }
        }
    }
    pig.chow = 1;
    pig.bond = UINT16_MAX;
    assert(pig.apply(CareAction::Snack) && pig.bond == UINT16_MAX);
}

void scritchUntilComfortable() {
    for (uint8_t spirit = 0; spirit <= CareState::Full; ++spirit) {
        CareState pig;
        pig.spirit = spirit;
        pig.energy = 0;
        pig.bond = 24;
        pig.truffles = 2;
        pig.phase = 47;
        const auto before = pig.encode();
        CareState expected = pig;
        expected.spirit = std::max<uint8_t>(spirit, 3);
        assert(pig.can(CareAction::Scritch) == (spirit < 3));
        assert(pig.encode() == before);
        assert(pig.apply(CareAction::Scritch) == (spirit < 3));
        assert(pig.encode() == expected.encode());
        assert(!pig.apply(CareAction::Scritch) && pig.encode() == expected.encode());
    }
}

void actionableAdvice() {
    CareState pig;
    for (pig.chow = 0; pig.chow <= CareState::Full; ++pig.chow) {
        for (pig.spirit = 0; pig.spirit <= CareState::Full; ++pig.spirit) {
            for (pig.energy = 0; pig.energy <= CareState::Full; ++pig.energy) {
                const auto advice = pig.recommendedAction();
                if (advice) assert(pig.can(*advice));
                else assert(pig.chow == 5 && pig.spirit == 5 && pig.energy == 5);
                const bool needsScritch = pig.spirit < pig.chow && pig.spirit < pig.energy && pig.energy < 2;
                assert((advice == CareAction::Scritch) == needsScritch);
                const auto low = pig.recommendedAction(1);
                if (pig.chow <= 1 || pig.spirit <= 1 || pig.energy <= 1) assert(low == advice);
                else assert(!low);
            }
        }
    }

    pig.chow = pig.spirit = pig.energy = 1;
    assert(pig.recommendedAction() == CareAction::Nap);
    pig.energy = 2;
    assert(pig.recommendedAction() == CareAction::Feed);
    pig.spirit = 0;
    assert(pig.recommendedAction() == CareAction::Play);
    pig.energy = 1;
    assert(pig.recommendedAction() == CareAction::Scritch);
    pig.chow = 0;
    assert(pig.recommendedAction() == CareAction::Feed);
}

void shiftClock() {
    CareState pig;
    pig.chow = pig.spirit = pig.energy = 5;
    const auto start = pig.encode();
    pig.advance(0);
    assert(pig.encode() == start);
    pig.advance(7);
    assert(pig.chow == 5 && pig.spirit == 5 && pig.energy == 5);
    pig.advance(1);
    assert(pig.chow == 4 && pig.spirit == 5 && pig.energy == 5);
    pig.advance(4);
    assert(pig.chow == 4 && pig.spirit == 4 && pig.energy == 5);
    pig.advance(4);
    assert(pig.chow == 3 && pig.spirit == 4 && pig.energy == 4);
    pig.advance(31);
    assert(pig.phase == 47 && pig.chow == 0 && pig.spirit == 2 && pig.energy == 3);
    assert(pig.apply(CareAction::Feed));
    pig.advance(1);
    assert(pig.phase == 0 && pig.chow == 4 && pig.spirit == 1 && pig.energy == 2);
    assert(pig.bond == 1);

    pig.advance(47);
    pig.advance(UINT_MAX);
    assert(pig.phase == (uint64_t(UINT_MAX) + 47) % 48);
    assert(pig.chow == 0 && pig.spirit == 0 && pig.energy == 0 && pig.bond == 1);
}

void savedState() {
    constexpr std::array<uint8_t, 7> legacy{1, 0, 5, 2, 47, 0x34, 0x12};
    constexpr CareState::Bytes migrated{2, 0, 5, 2, 47, 0x34, 0x12, 0};
    constexpr CareState::Bytes saved{2, 0, 5, 2, 47, 0x34, 0x12, 3};
    CareState loaded;
    loaded.truffles = 2;
    assert(CareState::decode(legacy.data(), legacy.size(), loaded));
    assert(loaded.bond == 0x1234 && loaded.encode() == migrated);
    assert(CareState::decode(saved.data(), saved.size(), loaded));
    assert(loaded.truffles == 3 && loaded.encode() == saved);
    assert(!CareState::decode(nullptr, saved.size(), loaded));
    assert(!CareState::decode(saved.data(), saved.size() - 1, loaded));
    assert(!CareState::decode(saved.data(), saved.size() + 1, loaded));
    for (unsigned field = 0; field <= 4; ++field) {
        auto bad = saved;
        bad[field] = field == 0 ? 1 : field == 4 ? 48 : 6;
        assert(!CareState::decode(bad.data(), bad.size(), loaded));
    }
    auto overflow = saved;
    overflow[7] = CareState::TinCapacity + 1;
    assert(!CareState::decode(overflow.data(), overflow.size(), loaded));
    assert(loaded.encode() == saved);
    loaded.advance(1);
    assert(loaded.phase == 0 && loaded.spirit == 4 && loaded.energy == 1);
}

void bondTitles() {
    struct Example { uint16_t bond; const char* title; uint16_t nextBond; };
    constexpr Example examples[] = {
        {0, "STRANGER", 3}, {2, "STRANGER", 3}, {3, "MESS MATE", 10}, {9, "MESS MATE", 10},
        {10, "BUNK MATE", 25}, {24, "BUNK MATE", 25}, {25, "OLD GUARD", 0}, {UINT16_MAX, "OLD GUARD", 0}
    };
    CareState pig;
    for (const auto& example : examples) {
        pig.bond = example.bond;
        assert(std::strcmp(pig.bondTitle(), example.title) == 0);
        const auto* next = pig.nextBondMilestone();
        assert(next ? next->bond == example.nextBond : example.nextBond == 0);
    }
}

} // namespace

int main() {
    actionsAndBond();
    tinAndSnacks();
    scritchUntilComfortable();
    actionableAdvice();
    shiftClock();
    savedState();
    bondTitles();
}
