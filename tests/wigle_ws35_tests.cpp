#include "warhog/csv_export.hpp"
#include <cassert>
#include <iostream>

// The 3.5-inch board names itself, and still knows files the 2.8-inch board wrote.
int main() {
    using warhog::wigleHeader;
    const auto has = [](const std::string& text, const char* part) { return text.find(part) != std::string::npos; };
    assert(has(wigleHeader(), ",model=ESP32-C5-Touch-LCD-3.5,"));
    assert(has(wigleHeader(), ",device=warhog,display=320x480,"));
    assert(has(wigleHeader(1), ",model=ESP32-C5-Touch-LCD-2.8,") && has(wigleHeader(1), ",device=warhog,display=240x320,"));
    assert(has(wigleHeader(2), ",model=ESP32-C5-Touch-LCD-2.8,") && has(wigleHeader(2), ",device=SGT-WARHOG,"));
    assert(warhog::kWigleHeaders == 3 && wigleHeader(3) == wigleHeader());
    std::cout << "3.5-inch WiGLE header passed\n";
}
