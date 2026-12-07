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
    screen.setFpvInstalled(true);
    screen.setBattery({3900, 65, WARHOG_BATTERY_TREND_FALLING, 90}, false);
    screen.setGainMax(56);
    std::mt19937 generator(2405);
    std::uniform_int_distribution<int> noise(-10, 10);
    spectrum::Processor fft;
    spectrum::Frame frame{};
    std::array<uint32_t, 512> iq{};
    constexpr double tau = 6.283185307179586;
    auto makeIq = [&](auto addTones) {
        for (unsigned i = 0; i < iq.size(); ++i) {
            double real = noise(generator), imag = noise(generator);
            auto addTone = [&](double bin, double amplitude, double sweepBins = 0.0) {
                const double t = double(i) / iq.size();
                const double phase = tau * t * (bin + 0.5 * sweepBins * t);
                real += amplitude * std::cos(phase);
                imag += amplitude * std::sin(phase);
            };
            addTones(addTone);
            auto code = [](double v) { return uint32_t(std::clamp(int(std::lround(v)), -512, 511)) & 1023; };
            iq[i] = code(real) | (code(imag) << 10) | (18u << 20);
        }
    };
    // `overdrive` scales the hopping tone past full scale to exercise the clip tag.
    auto ingest = [&](int burst, double overdrive = 1.0) {
        makeIq([&](auto addTone) {
            addTone(-105.3, 84);
            addTone(-45 + burst * 2.75, 118 * overdrive);
            addTone(87.9, burst % 12 < 6 ? 155 : 12);
            // A linear chirp gives the heat fill a broad shoulder beside the narrow carriers.
            addTone(-205, 135, 80);
        });
        if (!fft.process(iq.data(), iq.size(), 20000000u, frame)) throw std::runtime_error("Invalid fixture");
        screen.ingest(frame);
    };
    auto capture = [&](const char* name) {
        screen.render(canvas);
        save(path / name, canvas);
    };
    capture("spectrum-waiting.ppm");
    for (int burst = 0; burst < 40; ++burst) ingest(burst);
    capture("spectrum-trace.ppm");
    // The mode sheet over the trace: the survey is a restart away and Vision plots this frequency.
    screen.touch(292, 17);
    capture("modes-spectrum.ppm");
    screen.touch(292, 17);
    screen.touch(120, 220);
    capture("spectrum-isometric.ppm");
    screen.touch(32, 220);
    capture("spectrum-controls.ppm");
    screen.touch(40, 180); // Fixed gain enables its step buttons and restarts the capture.
    capture("spectrum-controls-fixed.ppm");
    screen.setTuneFailed();
    capture("spectrum-controls-status.ppm");
    screen.touch(240, 220);
    screen.touch(100, 220);
    capture("spectrum-status.ppm");
    for (int burst = 0; burst < 20; ++burst) ingest(burst);
    screen.touch(200, 80);  // Manual marker.
    capture("spectrum-live-marker.ppm");
    screen.touch(260, 220); // Max hold.
    for (int burst = 20; burst < 31; ++burst) ingest(burst);
    ingest(31, 6.0);
    screen.touch(180, 220); // Freeze on the clipped burst.
    capture("spectrum-frozen.ppm");
    screen.touch(160, 122); // Inspect a burst eight rows behind the newest.
    capture("spectrum-history-marker.ppm");
    screen.touch(32, 220);
    for (int i = 0; i < 6; ++i) screen.touch(150, 220); // -10 dBFS.
    screen.touch(270, 220);
    screen.touch(295, 220); // Arm directly from the frozen trace.
    ingest(32);
    if (!screen.triggerArmed()) throw std::runtime_error("Expected a below-threshold burst");
    capture("spectrum-armed.ppm");
    screen.setStatus("MISSED CAPTURE / RETRYING", ui::SpectrumReceiver::Retrying);
    capture("spectrum-retrying.ppm");
    ingest(33, 2.8);
    if (!screen.frozen()) throw std::runtime_error("Expected a single-shot trigger");
    capture("spectrum-triggered.ppm");
    screen.touch(200, 188); // OLDER keeps the trigger frozen while inspecting the previous burst.
    capture("spectrum-history-peak.ppm");
    screen.touch(286, 167); // LATEST returns to the trigger burst.
    screen.touch(210, 18);
    for (bool highBand : {false, true}) {
        if (highBand) screen.touch(120, 220);
        const auto& sweep = screen.sweep();
        const double span = sweep.highMHz() - sweep.lowMHz();
        while (!sweep.passes()) {
            // Three stationary transmitters observed through each successive receiver window.
            makeIq([&](auto addTone) {
                for (double fraction : {0.15, 0.41, 0.86}) {
                    const double offset = sweep.lowMHz() + fraction * span - sweep.centerMHz();
                    if (std::abs(offset) < 9.0)
                        addTone(offset * iq.size() / spectrum::Sweep::RateMHz, 30 + 230 * fraction);
                }
            });
            spectrum::Sweep::Dwell dwell;
            if (!fft.processSweep(iq.data(), iq.size(), dwell)) throw std::runtime_error("Invalid sweep fixture");
            screen.finishSweepDwell(&dwell, (sweep.dwellIndex() + 1) * 80);
            if (!highBand && sweep.dwellIndex() == sweep.dwellCount() / 2) {
                capture("spectrum-sweep-partial.ppm");
                screen.touch(180, 220);
                capture("spectrum-sweep-paused.ppm");
                screen.touch(180, 220);
            }
        }
        capture(highBand ? "spectrum-sweep-5g.ppm" : "spectrum-sweep-24g.ppm");
    }
}
int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "Usage: spectrum_preview OUTPUT_DIR\n"; return 1; }
    render(argv[1], false);
    render(fs::path(argv[1]) / "daylight", true);
}
