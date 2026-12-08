#include "warhog/fpv_ui.hpp"
#include "warhog/spectrum_ui.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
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
// The FPV Video image's page, over a test card in place of a camera: a gray staircase,
// a ramp, fine bars at the decoder's 128 samples a line, and a white frame at the edges
// of the picture so a cropped or shifted one shows.
static void renderFpv(const fs::path& path, bool daylight) {
    std::array<uint16_t, ui::Width * ui::Height> pixels{};
    ui::Canvas canvas(pixels.data());
    canvas.setDaylight(daylight);
    auto card = [&] {
        for (int y = 0; y < ui::Height; ++y) {
            uint8_t row[ui::FpvUi::PictureColumns];
            for (int x = 0; x < ui::FpvUi::PictureColumns; ++x) {
                int level = y < 96 ? (x / 16) * 255 / 7 : y < 160 ? x * 255 / 127 : y < 200 ? (x & 1 ? 235 : 20)
                                                                                    : (x / 8 & 1 ? 200 : 60);
                if (x < 1 || x >= ui::FpvUi::PictureColumns - 1 || y < 2 || y >= ui::Height - 2) level = 255;
                row[x] = uint8_t(level);
            }
            ui::FpvUi::drawRow(canvas, y, row);
        }
    };
    // A channel's index from its name: band letter and number.
    const auto channel = [](char band, unsigned number) {
        return uint8_t((std::strchr(ui::FpvChannels::Letters, band) - ui::FpvChannels::Letters) *
                       ui::FpvChannels::PerBand + number - 1);
    };
    // What the page reads out: the pack, and the converter's own noise at the top of the
    // gain table with nothing on the air.
    const warhog_battery_status_t pack{3900, 65, WARHOG_BATTERY_TREND_FALLING, 90};
    const auto quiet = [&] {
        ui::FpvStatus status;
        status.battery = pack;
        status.level = true; status.dbfs = -42; status.gain = 50;
        return status;
    };
    ui::FpvStatus status = quiet();
    ui::FpvUi page;
    page.setModes(true, true, true);
    // Without a picture the page is the table of channels.
    page.render(canvas, status);
    save(path / "fpv-waiting.ppm", canvas);
    // A search a third of the way round its first pass, with one transmitter heard so far.
    status.searching = true;
    status.pass = 1; status.searchAt = 14; status.searchOf = 39;
    status.channel = channel('B', 2);
    status.heard = uint64_t(1) << channel('E', 3);
    page.render(canvas, status);
    save(path / "fpv-searching.ppm", canvas);
    // The search heard two, tuned to the nearer, and that one has since gone off.
    status = quiet();
    status.channel = channel('E', 3);
    status.heard = uint64_t(1) << channel('E', 3) | uint64_t(1) << channel('R', 5);
    page.render(canvas, status);
    save(path / "fpv-heard.ppm", canvas);
    status = {};
    status.battery = pack;
    status.fault = "RADIO CAPTURE TIMED OUT";
    page.render(canvas, status);
    save(path / "fpv-fault.ppm", canvas);
    // A picture from a transmitter across the room, and a weaker one on a low pack.
    status = quiet();
    status.standard = 1;
    status.sync = 99; status.dbfs = -9; status.gain = 44;
    card();
    page.render(canvas, status);
    save(path / "fpv-picture.ppm", canvas);
    status.standard = 2;
    status.channel = channel('E', 8);
    status.sync = 87; status.dbfs = -31; status.gain = 50;
    status.battery = {3420, 10, WARHOG_BATTERY_TREND_FALLING, 9};
    card();
    page.render(canvas, status);
    save(path / "fpv-picture-ntsc.ppm", canvas);
    // BANDS puts the table over the picture.
    page.touch(40, 220, status);
    page.render(canvas, status);
    save(path / "fpv-bands.ppm", canvas);
    page.touch(40, 220, status);
    // The mode sheet over the picture, which keeps the rows above it, and over the table.
    page.touch(292, 17, status);
    card();
    page.render(canvas, status);
    save(path / "modes-fpv-picture.ppm", canvas);
    {
        ui::FpvStatus waiting = quiet();
        page.render(canvas, waiting);
        save(path / "modes-fpv.ppm", canvas);
        // A restart that did not happen says so in the header.
        page.touch(292, 17, waiting);
        waiting.notice = "SPECTRUM BOOT FAILED";
        page.render(canvas, waiting);
        save(path / "fpv-notice.ppm", canvas);
    }
    // A tap on the picture puts the header and the rail away.
    page.touch(160, 120, status);
    card();
    page.render(canvas, status);
    save(path / "fpv-picture-clear.ppm", canvas);
}

int main(int argc, char** argv) {
    if (argc != 2) { std::cerr << "Usage: spectrum_preview OUTPUT_DIR\n"; return 1; }
    render(argv[1], false);
    render(fs::path(argv[1]) / "daylight", true);
    renderFpv(argv[1], false);
    renderFpv(fs::path(argv[1]) / "daylight", true);
}
