#include "warhog/spectrum_ui.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <random>
#include <stdexcept>

using namespace warhog;
namespace fs = std::filesystem;

// Exercise the production DSP and touchscreen renderer with repeatable fixture I/Q.
static void save(const fs::path& path, const ui::Canvas& canvas) {
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << ui::Width << ' ' << ui::Height << "\n255\n";
    for (int y = 0; y < ui::Height; ++y) {
        for (int x = 0; x < ui::Width; ++x) {
            const uint16_t c = canvas.readPixel(x, y);
            const char rgb[] = { char((c >> 11) * 255 / 31), char(((c >> 5) & 63) * 255 / 63),
                                 char((c & 31) * 255 / 31) };
            out.write(rgb, 3);
        }
    }
    if (!out) throw std::runtime_error("Could not write preview " + path.string());
}
static void render(const fs::path& path, bool daylight) {
    fs::create_directories(path);
    std::array<uint16_t, ui::Width * ui::Height> pixels{};
    ui::Canvas canvas(pixels.data());
    canvas.setDaylight(daylight);
    ui::SpectrumUi screen;
    screen.setGainMax(56);
    std::mt19937 generator(2405);
    std::uniform_int_distribution<int> noise(-10, 10);
    spectrum::Processor fft;
    spectrum::Frame frame{};
    std::array<uint32_t, 512> iq{};
    constexpr double tau = 6.283185307179586;
    for (int burst = 0; burst < 40; ++burst) {
        for (unsigned i = 0; i < iq.size(); ++i) {
            double real = noise(generator), imag = noise(generator);
            auto addTone = [&](double bin, double amplitude) {
                const double phase = tau * i * bin / iq.size();
                real += amplitude * std::cos(phase);
                imag += amplitude * std::sin(phase);
            };
            addTone(-105.3, 84);
            addTone(-45 + burst * 2.75, 118);
            addTone(87.9, burst % 12 < 6 ? 155 : 12);
            auto code = [](double v) { return uint32_t(std::clamp(int(std::lround(v)), -512, 511)) & 1023; };
            iq[i] = code(real) | (code(imag) << 10) | (18u << 20);
        }
        if (!fft.process(iq.data(), iq.size(), 20000000u, frame)) throw std::runtime_error("Invalid fixture");
        screen.ingest(frame);
    }
    auto capture = [&](const char* name) {
        screen.render(canvas);
        save(path / name, canvas);
    };
    capture("spectrum-trace.ppm");
    screen.touch(120, 220);
    capture("spectrum-isometric.ppm");
    screen.touch(32, 220);
    capture("spectrum-controls.ppm");
}
int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "Usage: spectrum_preview OUTPUT_DIR\n"; return 1; }
    render(argv[1], false);
    render(fs::path(argv[1]) / "daylight", true);
}
