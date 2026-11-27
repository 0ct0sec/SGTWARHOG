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
                     uint16_t ink, uint16_t background) {
    const int width = int(std::strlen(text)) * 12;
    Pixels expected(width * 16, background);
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
    // Check the native wordmark beside the independently rotating logo tile.
    constexpr int left = 91, top = 43, scale = 5, advance = 28;
    for (int y = 22; y < 98; ++y) {
        for (int x = 84; x < Width; ++x) {
            auto expected = palette.background;
            if (x >= left && y >= top && y < top + glyphHeight * scale) {
                const int glyph = (x - left) / advance;
                const int offset = (x - left) % advance;
                if (glyph < 8 && offset < 5 * scale)
                    expected = reference.readPixel(glyph * 6 + offset / scale, (y - top) / scale);
            }
            assert(pixels[1 + y * Width + x] == expected);
        }
    }
}

void expectBootLogo(const Pixels& pixels, const Palette& palette, unsigned frame, uint16_t angle) {
    constexpr int left = 10, top = 24, width = 72, height = 72;
    Pixels expected(width * height, palette.accent);
    Canvas reference(expected.data(), width, height);
    drawUrboarLogo(reference, 46 - left, 60 - top, frame, angle, palette.onAccent);
    assert(std::count(expected.begin(), expected.end(), palette.onAccent) > 0);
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
    // The pixels stay square on the LCD, including between quarter turns.
    constexpr int cell = UrboarLogoPixelSize;
    static_assert(cell == 3 && center % cell == 0 && side % cell == 0);
    for (auto angle : {0, 8192, 13133, 49152}) {
        const auto pixels = sprite(4, angle);
        for (int y = 0; y < side; ++y)
            for (int x = 0; x < side; ++x)
                assert((pixels[y * side + x] == ink) == (pixels[(y - y % cell) * side + x - x % cell] == ink));
    }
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
            const uint32_t hold = result == BootResult::Ready ? 320 : 1600;
            assert(!present(screen, terminal, firstVisible + hold - 1, reducedMotion));
            assert(present(screen, terminal, firstVisible + hold, reducedMotion));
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

    // Two warnings can follow one another without changing severity. A
    // reused caller buffer and a dropped display frame must not steal the hold.
    char detail[32] = "retrying GPS link";
    const BootStatus warning{detail, 100, BootResult::Limited};
    assert(!present(screen, warning, 11000, false));
    std::strcpy(detail, "GPS unavailable");
    render(screen, warning, 12800, false);
    std::strcpy(detail, "retrying GPS link");
    assert(present(screen, warning, 12900, false));
    std::strcpy(detail, "GPS unavailable");
    assert(!present(screen, warning, 13000, false));
    assert(present(screen, warning, 14600, false));
}

void milestoneFeedback() {
    struct Sample { unsigned progress; const char* percent; int filled; };
    constexpr Sample samples[] = {{0, "0%", 0}, {1, "1%", 2}, {65, "65%", 185},
                                  {100, "100%", 286}, {UINT32_MAX, "100%", 286}};
    for (bool daylight : {false, true}) {
        const auto& palette = daylight ? Daylight : Classic;
        BootScreen screen(BootMode::Spectrum);
        for (const auto& sample : samples) {
            const auto pixels = render(screen, {"first frame captured", sample.progress}, 0, true, daylight);
            expectLargeText(pixels, 304 - 12 * int(std::strlen(sample.percent)), 155,
                            sample.percent, palette.text, palette.panel);
            for (int x = 1; x < 287; ++x) {
                const bool gap = x % 72 == 0 || x % 72 == 71;
                const auto ink = x <= sample.filled && !gap ? palette.accent : palette.panel;
                assert(pixels[1 + Width * 213 + 16 + x] == ink);
            }
        }
        // A partial failure shows the result and retains the real percentage.
        const auto failed = render(screen, {"receiver init failed", 25, BootResult::Failed},
                                   0, true, daylight);
        expectLargeText(failed, 268, 155, "25%", palette.text, palette.panel);
        Pixels tag(29 * 11, palette.accent);
        Canvas reference(tag.data(), 29, 11);
        reference.text(3, 2, "FAIL", palette.onAccent);
        for (int y = 0; y < 11; ++y) {
            const auto start = tag.begin() + y * 29;
            assert(std::equal(start, start + 29, failed.begin() + 1 + (157 + y) * Width + 16));
        }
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
        expectLargeText(wardrivePrompt, 40, 119, "urboarOS wardrive", palette.text, palette.panel);
        expectLargeText(spectrumPrompt, 40, 119, "urboarOS spectrum", palette.text, palette.panel);
        assert(wardrivePrompt != spectrumPrompt);
        assert(!wardrive.presented(0));
        assert(!spectrum.presented(0));
        assert(wardrivePrompt == render(wardrive, Working, 4321, true, daylight));
        assert(spectrumPrompt == render(spectrum, Working, 4321, true, daylight));
        assert(wardrivePrompt != render(wardrive, Working, 4321, true, !daylight));

        BootScreen animated(BootMode::Spectrum);
        const auto firstFrame = render(animated, Working, 0, false, daylight);
        expectLargeText(firstFrame, 40, 119, "urboarOS", palette.text, palette.panel);
        const auto earlyFault = render(animated, {"tune failed", 50, BootResult::Failed}, 0, false, daylight);
        expectLargeText(earlyFault, 40, 119, "urboarOS spectrum", palette.text, palette.panel);
        render(animated, Working, 0, false, daylight);
        assert(!animated.presented(0));
        assert(firstFrame != spectrumPrompt);
        expectBootLogo(render(animated, Working, 800, false, daylight), palette, 1, 8192);
        const auto typed = render(animated, Working, 3000, false, daylight);
        assert(firstFrame != typed);
        expectLargeText(typed, 40, 119, "urboarOS spectrum", palette.text, palette.panel);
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
