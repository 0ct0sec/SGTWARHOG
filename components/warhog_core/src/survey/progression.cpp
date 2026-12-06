#include "warhog/progression.hpp"
#include "warhog/observation.hpp"

#include <algorithm>
#include <limits>

namespace warhog {

namespace {

uint64_t addXp(uint64_t current, uint64_t award) {
    constexpr auto maximum = std::numeric_limits<uint64_t>::max();
    return maximum - current < award ? maximum : current + award;
}

} // namespace

uint64_t Progress::xpForLevel(uint8_t level) {
    const uint64_t n = std::clamp<unsigned>(level, 1, 100) - 1;
    return 25 * n * (n + 1); // L2 50 XP; L100 247500 XP, no time gates.
}
uint8_t Progress::level() const {
    // Find the highest level whose XP threshold has been reached.
    uint8_t low = 1, high = 100;
    while (low < high) {
        const uint8_t middle = (low + high + 1) / 2;
        if (xp >= xpForLevel(middle)) low = middle;
        else high = middle - 1;
    }
    return low;
}
uint8_t Progress::levelPercent() const {
    const auto current = level();
    if (current == 100) return 100;
    return static_cast<uint8_t>((xp - xpForLevel(current)) * 100 /
                               (xpForLevel(current + 1) - xpForLevel(current)));
}
const char* Progress::title() const {
    static const char* names[] = {"BOOT PIG", "PACKET PRIVATE", "RF SCOUT", "BSSID CLERK", "SIGNAL SGT",
        "FIELD SCRIBE", "SPECTRUM NCO", "WIRELESS WARRANT", "WARHOG ACTUAL", "BRASS LIABILITY"};
    return names[(level() - 1) / 10];
}

void Progress::startNextLife() {
    ++reincarnations;
    xp = 0;
    achievements |= BornAgain;
    const uint8_t cosmetic = static_cast<uint8_t>(std::min<uint32_t>(7, 3 + reincarnations));
    cosmetics |= 1u << cosmetic;
    selectedCosmetic = cosmetic;
}

void Progress::rewardDiscovery(const Record& record) {
    const auto& radio = record.radio;
    ++totalNetworks;
    uint64_t award = 10;
    if (record.frequencyMhz >= 5000) {
        ++networks5G;
        award += 5;
        achievements |= HighFive;
    }
    if (!radio.ssid[0]) {
        award += 2;
        achievements |= HiddenSnout;
    }
    if (radio.auth == Auth::Wpa3 || radio.auth == Auth::Wpa2Wpa3) {
        award += 3;
        achievements |= Wpa3Spotter;
    }
    xp = addXp(xp, award);
    lifetimeXp = addXp(lifetimeXp, award);
}

void Progress::updateUnlocks() {
    if (totalNetworks >= 1) achievements |= FirstSniff;
    if (totalNetworks >= 10) achievements |= TenNetworks;
    if (totalNetworks >= 100) achievements |= Centurion;
    if (totalNetworks >= 1000) achievements |= ThousandSnouts;
    if (totalNetworks >= 5000) achievements |= FiveThousand;
    if (networks5G > 0 && totalNetworks > networks5G) achievements |= BothBands;
    if (geoNetworks >= 100) achievements |= Cartographer;
    if (xp >= xpForLevel(10)) cosmetics |= 1u << 1;
    if (xp >= xpForLevel(25)) cosmetics |= 1u << 2;
    if (xp >= xpForLevel(50)) cosmetics |= 1u << 3;
    if (xp >= xpForLevel(100)) achievements |= LevelHundred;
}

const char* cosmeticName(uint8_t id) {
    static const char* names[] = {"CLASSIC", "ROSE", "ICE", "GOLD", "FEDORA", "HYPE", "STAR CROWN", "ASCENDED"};
    return id < 8 ? names[id] : "LOCKED";
}
const char* achievementName(uint64_t flag) {
    switch (flag) {
        case FirstSniff: return "FIRST SNIFF"; case TenNetworks: return "TEN LITTLE SIGNALS";
        case Centurion: return "CENTURION"; case ThousandSnouts: return "THOUSAND SNOUTS";
        case FiveThousand: return "SILICON PIG"; case HighFive: return "HIGH FIVE GHz";
        case BothBands: return "BOTH SIDES OF BACON"; case Cartographer: return "CARTOGRAPHER";
        case FusedTrail: return "FUSED TRAIL"; case HiddenSnout: return "HIDDEN SNOUT";
        case Wpa3Spotter: return "WPA3 SPOTTER"; case LevelHundred: return "B4C0NM4NC3R";
        case BornAgain: return "BORN AGAIN"; default: return "UNKNOWN";
    }
}

} // namespace warhog
