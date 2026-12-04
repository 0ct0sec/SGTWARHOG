#pragma once

#include <cstdint>

namespace warhog {

struct Record;

enum Achievement : uint64_t {
    FirstSniff = 1ull << 0, TenNetworks = 1ull << 1, Centurion = 1ull << 2,
    ThousandSnouts = 1ull << 3, FiveThousand = 1ull << 4,
    HighFive = 1ull << 5, BothBands = 1ull << 6, Cartographer = 1ull << 7,
    FusedTrail = 1ull << 8, HiddenSnout = 1ull << 9, Wpa3Spotter = 1ull << 10,
    LevelHundred = 1ull << 11, BornAgain = 1ull << 12
};

struct Progress {
    uint64_t xp = 0, lifetimeXp = 0, achievements = 0;
    uint32_t totalNetworks = 0, networks5G = 0, geoNetworks = 0;
    uint32_t reincarnations = 0, cosmetics = 1;
    uint8_t selectedCosmetic = 0;
    uint8_t level() const;
    uint8_t levelPercent() const;
    const char* title() const;
    static uint64_t xpForLevel(uint8_t level);

private:
    friend class SurveyEngine;
    void startNextLife();
    void rewardDiscovery(const Record& record);
    void updateUnlocks();
};

const char* achievementName(uint64_t singleBit);
const char* cosmeticName(uint8_t cosmetic);

} // namespace warhog
