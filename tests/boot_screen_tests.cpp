#include "warhog/boot_screen.hpp"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace warhog::ui;

namespace {
using Pixels = std::vector<uint16_t>;
constexpr uint16_t Guard = 0x5A5A;
constexpr BootStatus Working{"starting radio", 65, BootResult::Working};
constexpr BootStatus Ready{"survey ready", 100, BootResult::Ready};

Pixels render(BootScreen& screen, const BootStatus& status, uint32_t now, bool reducedMotion,
              bool daylight = false) {
    Pixels pixels(Width * Height + 2, Guard);
    Canvas canvas(pixels.data() + 1);
    canvas.setDaylight(daylight);
    screen.render(canvas, status, now, reducedMotion);
    assert(pixels.front() == Guard && pixels.back() == Guard);
    assert(std::find(pixels.begin() + 1, pixels.end() - 1, Guard) == pixels.end() - 1);
    return pixels;
}

bool present(BootScreen& screen, const BootStatus& status, uint32_t now, bool reducedMotion) {
    render(screen, status, now, reducedMotion);
    return screen.presented(now);
}

void expectCommand(const Pixels& pixels, const char* command, const Palette& palette) {
    const int width = int(std::strlen(command)) * 12;
    Pixels expected(width * 16, palette.background);
    Canvas reference(expected.data(), width, 16);
    reference.text(0, 0, command, palette.text, 2);
    for (int row = 0; row < 16; ++row) {
        const auto start = expected.begin() + row * width;
        assert(std::equal(start, start + width, pixels.begin() + 1 + 40 + (110 + row) * Width));
    }
}

void expectBannerSuffix(const Pixels& pixels, const Palette& palette) {
    constexpr int x = 214, y = 46, width = Width - x, height = 40;
    Pixels expected(width * height, palette.background);
    Canvas suffix(expected.data(), width, height);
    suffix.text(0, 78 - y, "OS", palette.accent);
    for (int row = 0; row < height; ++row) {
        const auto start = expected.begin() + row * width;
        assert(std::equal(start, start + width, pixels.begin() + 1 + x + (y + row) * Width));
    }
}

void workingAndTerminalStates() {
    for (bool reducedMotion : {false, true}) {
        for (auto result : {BootResult::Ready, BootResult::Limited, BootResult::Failed}) {
            BootScreen screen(BootMode::Wardrive);
            constexpr uint32_t start = UINT32_MAX - 5001;
            // Even an erroneously full activity bar cannot signal readiness.
            const BootStatus working{"starting radio", 100, BootResult::Working};
            assert(!present(screen, working, start, reducedMotion));
            assert(!present(screen, working, start + 5000, reducedMotion));

            const BootStatus terminal{"finished", result == BootResult::Failed ? 65u : 100u, result};
            render(screen, terminal, start + 5001, reducedMotion); // LCD transfer failed.
            const uint32_t firstVisible = start + 10001;
            assert(!present(screen, terminal, firstVisible, reducedMotion));
            assert(!present(screen, terminal, firstVisible + 1, reducedMotion));
            assert(present(screen, terminal, firstVisible + 5000, reducedMotion));
        }
    }

    BootScreen screen(BootMode::Spectrum);
    constexpr uint32_t start = UINT32_MAX - 40;
    assert(!present(screen, Working, start, true));
    assert(!present(screen, Ready, start + 39, true));
    assert(!present(screen, Ready, start + 41, true));
    assert(present(screen, Ready, start + 5000, true));
}

void changedTerminalGetsItsOwnHold() {
    BootScreen screen(BootMode::Spectrum);
    const BootStatus limited{"receiver offline", 100, BootResult::Limited};
    const BootStatus recovered{"receiver ready", 100, BootResult::Ready};
    assert(!present(screen, limited, 0, true));
    // Enough time for the previous line to have finished. The first frame of
    // the new result must still reach the display before its hold starts.
    assert(!present(screen, recovered, 5000, true));
    assert(!present(screen, recovered, 5001, true));
    assert(present(screen, recovered, 10000, true));
}

void displayModes() {
    for (bool daylight : {false, true}) {
        BootScreen wardrive(BootMode::Wardrive), spectrum(BootMode::Spectrum);
        const auto wardrivePrompt = render(wardrive, Working, 0, true, daylight);
        const auto spectrumPrompt = render(spectrum, Working, 0, true, daylight);
        const auto& palette = daylight ? Daylight : Classic;
        expectBannerSuffix(wardrivePrompt, palette);
        expectBannerSuffix(spectrumPrompt, palette);
        expectCommand(wardrivePrompt, "urboarOS wardrive", palette);
        expectCommand(spectrumPrompt, "urboarOS spectrum", palette);
        assert(wardrivePrompt != spectrumPrompt);
        assert(wardrivePrompt == render(wardrive, Working, 4321, true, daylight));
        assert(spectrumPrompt == render(spectrum, Working, 4321, true, daylight));
        assert(wardrivePrompt != render(wardrive, Working, 4321, true, !daylight));

        BootScreen animated(BootMode::Spectrum);
        const auto firstFrame = render(animated, Working, 0, false, daylight);
        assert(!animated.presented(0));
        assert(firstFrame != spectrumPrompt);
        const auto typed = render(animated, Working, 3000, false, daylight);
        assert(firstFrame != typed);
        expectCommand(typed, "urboarOS spectrum", palette);
        // A slow startup still reports the real stage after typing has stopped.
        const BootStatus moreProgress{Working.line, 90, BootResult::Working};
        assert(spectrumPrompt != render(spectrum, moreProgress, 4321, true, daylight));
        const BootStatus later{"checking channels", Working.progress, BootResult::Working};
        assert(spectrumPrompt != render(spectrum, later, 4321, true, daylight));
    }
}
} // namespace

int main() {
    workingAndTerminalStates();
    changedTerminalGetsItsOwnHold();
    displayModes();
}
