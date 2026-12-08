#include "readings.hpp"
#include <cassert>
#include <iostream>

using fpv::levelDbfs;
using fpv::syncShare;

int main() {
    // The share of captured lines the receiver placed by their own sync pulse. A locked
    // picture gives some 8,800 lines a second, and under 400 is too few to say.
    assert(syncShare(0, 0) == -1 && syncShare(fpv::MinLines - 1, 0) == -1 && syncShare(0, fpv::MinLines - 1) == -1);
    assert(syncShare(fpv::MinLines, 0) == 100 && syncShare(0, fpv::MinLines) == 0);
    assert(syncShare(200, 200) == 50 && syncShare(300, 100) == 75);
    // Rounded down: 100 is a second with no line placed by count.
    assert(syncShare(8776, 0) == 100 && syncShare(8775, 1) == 99 && syncShare(8690, 86) == 99);
    assert(syncShare(1, 8775) == 0 && syncShare(88, 8688) == 1);
    // Totals of a long session do not overflow the share.
    assert(syncShare(4000000000u, 4000000000u) == 50 && syncShare(4294967295u, 0) == 100);

    // A level check's largest |I| + |Q| as a carrier's level under the converter's full
    // scale. Each rail is 511, so a carrier at full scale reads 723 where I and Q are equal.
    assert(levelDbfs(723) == 0 && levelDbfs(1022) == 3 && levelDbfs(511) == -3);
    assert(levelDbfs(72) == -20 && levelDbfs(229) == -10 && levelDbfs(7) == -40 && levelDbfs(1) == -57);
    // Nothing at all has a floor, and a larger sample never reads lower.
    assert(levelDbfs(0) == -60);
    for (unsigned peak = 1; peak <= 1022; ++peak) {
        assert(levelDbfs(peak) >= levelDbfs(peak - 1) && levelDbfs(peak) - levelDbfs(peak - 1) <= 7);
        assert(levelDbfs(peak) >= -57 && levelDbfs(peak) <= 3);
    }
    std::cout << "fpv readings tests passed\n";
}
