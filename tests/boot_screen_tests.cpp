#include "warhog/boot_screen.hpp"
#include "warhog/urboar_logo.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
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

void expectLargeText(const Pixels& pixels, int x, int y, const char* text,
                     uint16_t ink, const Palette& palette) {
    const int width = int(std::strlen(text)) * 12;
    Pixels expected(width * 16, palette.background);
    Canvas reference(expected.data(), width, 16);
    reference.text(0, 0, text, ink, 2);
    for (int row = 0; row < 16; ++row) {
        const auto start = expected.begin() + row * width;
        assert(std::equal(start, start + width, pixels.begin() + 1 + x + (y + row) * Width));
    }
}

void expectWordmark(const Pixels& pixels, const Palette& palette) {
    constexpr int glyphWidth = 47, glyphHeight = 7;
    Pixels glyphs(glyphWidth * glyphHeight, palette.background);
    Canvas reference(glyphs.data(), glyphWidth, glyphHeight);
    reference.text(0, 0, "urboar", palette.text);
    reference.text(36, 0, "OS", palette.accent);
    // Check each pixel in the header to the left of the independently rotating logo.
    constexpr int left = 18, top = 52, width = 207, height = 34;
    for (int y = 0; y < 108; ++y) {
        for (int x = 0; x < 232; ++x) {
            auto expected = palette.background;
            if (x >= left && x < left + width && y >= top && y < top + height) {
                const int col = ((x - left) * 2 + 1) * glyphWidth / (2 * width);
                const int row = ((y - top) * 2 + 1) * glyphHeight / (2 * height);
                expected = reference.readPixel(col, row);
            }
            assert(pixels[1 + y * Width + x] == expected);
        }
    }
}

void expectBootLogo(const Pixels& pixels, const Palette& palette, unsigned frame, uint16_t angle) {
    constexpr int left = 232, top = 16, width = Width - left, height = 92;
    Pixels expected(width * height, palette.background);
    Canvas reference(expected.data(), width, height);
    drawUrboarLogo(reference, 272 - left, 64 - top, frame, angle, palette.text);
    assert(std::count(expected.begin(), expected.end(), palette.text) > 0);
    for (int row = 0; row < height; ++row) {
        const auto start = expected.begin() + row * width;
        assert(std::equal(start, start + width, pixels.begin() + 1 + left + (top + row) * Width));
    }
}

void logoPosesAndPivot() {
    constexpr int side = 96, center = side / 2;
    constexpr uint16_t ink = 0x2345;
    Pixels backdrop(side * side);
    for (size_t i = 0; i < backdrop.size(); ++i) backdrop[i] = (i % 2) ? 0xF318 : 0x123;
    auto sprite = [&](unsigned frame, uint16_t angle) {
        auto pixels = backdrop;
        Canvas canvas(pixels.data(), side, side);
        drawUrboarLogo(canvas, center, center, frame, angle, ink);
        return pixels;
    };
    std::array<Pixels, UrboarLogoFrameCount> poses;
    for (unsigned frame = 0; frame < poses.size(); ++frame) {
        poses[frame] = sprite(frame, 0);
        for (unsigned previous = 0; previous < frame; ++previous) {
            assert(poses[frame] != poses[previous]);
        }
        const auto turned = sprite(frame, 16384);
        for (int y = 0; y < side; ++y) {
            for (int x = 0; x < side; ++x) {
                const int index = y * side + x;
                assert(poses[frame][index] == ink || poses[frame][index] == backdrop[index]);
                // Clockwise around the intersection between the four central pixels.
                assert((poses[frame][index] == ink) == (turned[x * side + (side - 1 - y)] == ink));
            }
        }
    }
    assert(sprite(UrboarLogoFrameCount, 0) == poses[0]);

    const auto diagonal = sprite(2, 8192);
    auto edge = backdrop;
    Canvas clipped(edge.data(), side, side);
    clipped.setClip({0, 13, 29, 70});
    drawUrboarLogo(clipped, 0, center, 2, 8192, ink);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const bool visibleInk = x < 29 && y >= 13 && y < 70 && diagonal[y * side + x + center] == ink;
            assert(edge[y * side + x] == (visibleInk ? ink : backdrop[y * side + x]));
        }
    }
    const auto before = edge;
    for (int outside : {std::numeric_limits<int>::min(), std::numeric_limits<int>::max()}) {
        drawUrboarLogo(clipped, outside, center, 1, 8192, ink);
        drawUrboarLogo(clipped, center, outside, 1, 8192, ink);
    }
    assert(edge == before);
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

void milestoneFeedback() {
    struct Sample { unsigned progress; const char* percent; int filled; };
    constexpr Sample samples[] = {{0, "0%", 0}, {65, "65%", 14},
                                  {100, "100%", 22}, {UINT32_MAX, "100%", 22}};
    for (bool daylight : {false, true}) {
        const auto& palette = daylight ? Daylight : Classic;
        BootScreen screen(BootMode::Spectrum);
        for (const auto& sample : samples) {
            const auto pixels = render(screen, {"first frame captured", sample.progress}, 0, true, daylight);
            expectLargeText(pixels, 304 - 12 * int(std::strlen(sample.percent)), 157,
                            sample.percent, palette.secondary, palette);
            // Read across the middle of each segment. Empty cells have a visible dot.
            for (int cell = 0; cell < 22; ++cell) {
                const int index = 1 + Width * 186 + 28 + cell * 12;
                assert(pixels[index] == (cell < sample.filled ? palette.accent : palette.background));
                assert(pixels[index + 4] == (cell < sample.filled ? palette.accent : palette.muted));
            }
        }
        // The result tag takes the place of the number, even on a partial failure.
        const auto failed = render(screen, {"receiver init failed", 25, BootResult::Failed},
                                   0, true, daylight);
        assert(failed[1 + Width * 159 + 303] == palette.accent);
        assert(std::find(failed.begin(), failed.end(), palette.onAccent) != failed.end());
    }
}

void displayModes() {
    for (bool daylight : {false, true}) {
        BootScreen wardrive(BootMode::Wardrive), spectrum(BootMode::Spectrum);
        const auto wardrivePrompt = render(wardrive, Working, 0, true, daylight);
        const auto spectrumPrompt = render(spectrum, Working, 0, true, daylight);
        const auto& palette = daylight ? Daylight : Classic;
        expectWordmark(wardrivePrompt, palette);
        expectWordmark(spectrumPrompt, palette);
        expectBootLogo(wardrivePrompt, palette, 0, 0);
        expectBootLogo(spectrumPrompt, palette, 0, 0);
        expectLargeText(wardrivePrompt, 40, 110, "urboarOS wardrive", palette.text, palette);
        expectLargeText(spectrumPrompt, 40, 110, "urboarOS spectrum", palette.text, palette);
        assert(wardrivePrompt != spectrumPrompt);
        assert(!wardrive.presented(0));
        assert(!spectrum.presented(0));
        assert(wardrivePrompt == render(wardrive, Working, 4321, true, daylight));
        assert(spectrumPrompt == render(spectrum, Working, 4321, true, daylight));
        assert(wardrivePrompt != render(wardrive, Working, 4321, true, !daylight));

        BootScreen animated(BootMode::Spectrum);
        const auto firstFrame = render(animated, Working, 0, false, daylight);
        assert(!animated.presented(0));
        assert(firstFrame != spectrumPrompt);
        expectBootLogo(render(animated, Working, 800, false, daylight), palette, 1, 8192);
        const auto typed = render(animated, Working, 3000, false, daylight);
        assert(firstFrame != typed);
        expectLargeText(typed, 40, 110, "urboarOS spectrum", palette.text, palette);
        // A slow startup still reports the real stage after typing has stopped.
        const BootStatus moreProgress{Working.line, 90, BootResult::Working};
        assert(spectrumPrompt != render(spectrum, moreProgress, 4321, true, daylight));
        const BootStatus later{"checking channels", Working.progress, BootResult::Working};
        assert(spectrumPrompt != render(spectrum, later, 4321, true, daylight));
    }
}
} // namespace

int main() {
    logoPosesAndPivot();
    workingAndTerminalStates();
    changedTerminalGetsItsOwnHold();
    milestoneFeedback();
    displayModes();
}
