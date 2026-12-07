#include "warhog/ui.hpp"
#include "warhog/progression.hpp"
#include "warhog/battery_page.hpp"
#include "warhog/boot_screen.hpp"
#include "warhog/urboar_logo.hpp"
#include "warhog/settings.hpp"
#include "warhog/signal_views.hpp"
#include "preview_reel.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

using namespace warhog::ui;
static void ppm(const std::filesystem::path& path, const uint16_t* data, int width, int height) {
    std::ofstream out(path, std::ios::binary);
    out << "P6\n" << width << ' ' << height << "\n255\n";
    for (int i = 0; i < width * height; ++i) {
        const auto c = data[i];
        const char rgb[] = {static_cast<char>(((c >> 11) & 31) * 255 / 31),
                            static_cast<char>(((c >> 5) & 63) * 255 / 63),
                            static_cast<char>((c & 31) * 255 / 31)};
        out.write(rgb, 3);
    }
    if (!out) throw std::runtime_error("preview write failed");
}
static void bootPreview(const std::filesystem::path& dir, Canvas& canvas,
                        const std::array<uint16_t, Width * Height>& pixels, BootMode mode) {
    const bool survey = mode == BootMode::Wardrive;
    const std::string name = survey ? "boot-wardrive" : "boot-spectrum";
    constexpr BootStatus wardrive[] = {
        {"checking GPS link", 0}, {"preparing survey", 5}, {"reading journal", 10}, {"starting radio", 65},
        {"checking channels", 85}, {"survey ready", 100, BootResult::Ready},
    };
    constexpr BootStatus spectrum[] = {
        {"starting receiver", 25}, {"tuning receiver", 50}, {"awaiting first frame", 75},
        {"first frame captured", 100, BootResult::Ready},
    };
    const auto* stages = survey ? wardrive : spectrum;
    const size_t count = survey ? std::size(wardrive) : std::size(spectrum);
    BootScreen boot(mode);
    PreviewReel reel;
    constexpr unsigned frameMs = 40, stageMs = 400; // Synthetic milestone times.
    for (unsigned now = 0; ; now += frameMs) {
        const auto stage = std::min<size_t>(now / stageMs, count - 1);
        boot.render(canvas, stages[stage], now, false);
        reel.append(pixels);
        if (boot.presented(now)) break;
        if (now >= 5000) throw std::runtime_error("boot preview never reached handoff");
    }
    reel.save(dir / ("reel-" + name + ".idx"), frameMs);

    // Replay the lines so the still shows the log, not only the latest row.
    BootScreen still(mode);
    for (size_t stage = 0; stage <= 2; ++stage)
        still.render(canvas, stages[stage], 0, true);
    ppm(dir / (name + ".ppm"), pixels.data(), Width, Height);
    const BootStatus fault = survey ? BootStatus{"journal offline", 100, BootResult::Limited}
                                    : BootStatus{"receiver init failed", 25, BootResult::Failed};
    BootScreen failed(mode);
    if (survey) {
        for (size_t stage = 0; stage + 1 < count; ++stage)
            failed.render(canvas, stages[stage], 0, true);
    } else {
        failed.render(canvas, stages[0], 0, true);
    }
    failed.render(canvas, fault, 0, true);
    ppm(dir / (name + "-fault.ppm"), pixels.data(), Width, Height);
}
// Vision draws what the trackers hold. The fixtures give the production trackers three
// quarters of a turn past one transmitter, and the raw frames are the production FFT of
// fixture I/Q.
static void visionPreview(const std::filesystem::path& dir, Canvas& c,
                          const std::array<uint16_t, Width * Height>& pixels) {
    namespace signal = warhog::signal;
    const auto save = [&](const char* name) {
        ppm(dir / (std::string(name) + ".ppm"), pixels.data(), Width, Height);
    };
    const auto network = [](uint8_t id, const char* ssid, uint16_t channel, int16_t rssi) {
        warhog::ScanObservation ap;
        ap.bssid = {0x3C, 0x84, 0x6A, 0x10, 0x20, id};
        std::snprintf(ap.ssid.data(), ap.ssid.size(), "%s", ssid);
        ap.channel = channel;
        ap.rssi = rssi;
        ap.auth = warhog::Auth::Wpa2;
        return ap;
    };
    // How far a heading is off the transmitter, from 0 facing it to 1 with the operator's
    // back to it. It lies 20 degrees right of the heading the plots are shot from.
    const auto offLobe = [](float yaw) { return 0.5f - 0.5f * std::cos((yaw - 20.f) * 0.01745329252f); };
    const auto incline = [](int step) { return 24.f + 3.f * std::sin(step * 0.7f); };
    // A reading every five degrees, from behind the left shoulder round to the right.
    constexpr int steps = 54;
    const auto heading = [](int step) { return -170.f + step * 5.f; };

    SignalViews views;
    SignalViews::Bssid picked{};
    signal::Tracker tracker;
    signal::Snapshot snapshot;
    views.open();
    views.render(c, snapshot, {});
    save("vision-targets-empty");
    const struct { const char* ssid; uint16_t channel; int16_t rssi; } heard[] = {
        {"COFFEE_AND_POOR_DECISIONS", 44, -62}, {"", 1, -91},
        {"0123456789ABCDEFGHIJKLMNOPQRSTUV", 165, -100}, {"Guest WiFi", 6, -38},
        {"Hidden Lab", 11, -77}, {"Guest Annex", 36, -55},
    };
    uint64_t now = 1000;
    for (uint8_t i = 0; i < std::size(heard); ++i, now += 2500)
        tracker.observe(network(i, heard[i].ssid, heard[i].channel, heard[i].rssi), now);
    const auto target = network(0, heard[0].ssid, heard[0].channel, heard[0].rssi);
    // Nothing is marked until a network is picked.
    tracker.snapshot(now, {}, snapshot);
    views.render(c, snapshot, tracker.targets(now));
    save("vision-targets");
    {
        // With the Spectrum image ready to take a pick, the list asks before the survey stops.
        SignalViews asking;
        SignalViews::Bssid unanswered{};
        asking.open();
        asking.setHandoff(true);
        asking.render(c, snapshot, tracker.targets(now));
        asking.touch(20, 60, unanswered);
        asking.render(c, snapshot, tracker.targets(now));
        save("ask-vision");
    }
    {
        // The list belongs to Vision. Its mode sheet leads back to RECON or on to Spectrum,
        // in the words the survey image gives a running survey.
        Model surveying;
        surveying.ownerReady = surveying.radioReady = surveying.spectrumInstalled = surveying.fpvInstalled = true;
        surveying.activity = Activity::Surveying;
        ModeRow rows[ModeCount];
        surveyModes(surveying, Mode::Vision, rows);
        SignalViews choosing;
        SignalViews::Bssid none{};
        choosing.open();
        choosing.setModes(rows, spectrumAsks(surveying));
        choosing.render(c, snapshot, tracker.targets(now));
        choosing.touch(292, 33, none);
        choosing.render(c, snapshot, tracker.targets(now));
        save("modes-targets");
    }
    // The list stands strongest first, so the network the plots follow is tapped where it stands.
    bool found = false;
    for (int row = 0; row < 4 && !found; ++row)
        found = views.touch(20, 60 + row * 35, picked) && picked == target.bssid;
    if (!found || !tracker.select(picked, now))
        throw std::runtime_error("Vision preview could not pick its target");
    // A pick goes to the Spectrum image. The list marks it and says so until the unit restarts.
    tracker.snapshot(now, {}, snapshot);
    views.render(c, snapshot, tracker.targets(now), false, nullptr, Mode::Vision);
    save("vision-targets-opening");
    views.render(c, snapshot, tracker.targets(now));
    // A page on, the mark is out of sight, and the line under the rows says where it is.
    views.touch(240, 220, picked);
    views.render(c, snapshot, tracker.targets(now));
    save("vision-targets-page-two");
    views.touch(80, 220, picked);
    views.render(c, snapshot, tracker.targets(now));
    views.selectionResult(true);

    const auto listen = [&](float yaw, float tilt) {
        auto reading = target;
        reading.rssi = int16_t(std::lround(-48.f - 26.f * offLobe(yaw)));
        tracker.focus(reading, now, {true, 1, yaw, tilt, now});
    };
    const auto shoot = [&](const char* name, const signal::Pose& live) {
        tracker.snapshot(now, live, snapshot);
        // A pick is plotted here only while the Spectrum image cannot take it, as during an
        // export. Once it can, the way there is on offer beside the plot.
        views.render(c, snapshot, tracker.targets(now), true);
        save(name);
    };
    for (int step = 0; step <= steps; ++step, now += 300) listen(heading(step), incline(step));
    shoot("vision-rad", {true, 1, 0.f, 24.f, now});
    shoot("vision-rad-no-pose", {});
    // Six seconds on with nothing heard: the bearing stands as it was last fitted, marked old.
    now += 6000;
    shoot("vision-rad-old-lock", {true, 1, 30.f, 24.f, now});
    {
        // A faint network, turned to and faced: its lock plots at the rim of the fan, under
        // the title row that holds its tag. The other fixtures peak at -48 dBm, well inside.
        signal::Tracker far;
        signal::Snapshot weak;
        auto faint = target;
        faint.rssi = -84;
        uint64_t at = 1000;
        far.observe(faint, at);
        if (!far.select(faint.bssid, at)) throw std::runtime_error("Vision preview could not pick its faint target");
        for (int step = 0; step <= steps + 4; ++step, at += 300) {
            auto reading = faint;
            reading.rssi = int16_t(std::lround(-84.f - 12.f * offLobe(heading(step) + 20.f)));
            far.focus(reading, at, {true, 1, heading(step), incline(step), at});
        }
        far.focus(faint, at, {true, 1, 0.f, 24.f, at});
        at += 300;
        far.snapshot(at, {true, 1, 0.f, 24.f, at}, weak);
        views.render(c, weak, far.targets(at), true);
        save("vision-rad-faint");
    }
    views.touch(200, 220, picked); // THRU, held
    shoot("vision-thru-held", {true, 1, 30.f, 50.f, now});
    views.touch(200, 220, picked); // and back to following the tilt
    shoot("vision-thru", {true, 1, 30.f, 50.f, now});
    shoot("vision-thru-out-of-view", {true, 1, 200.f, 50.f, now});
    views.touch(30, 220, picked); // Browse from the local plot, then page away from its network.
    views.render(c, snapshot, tracker.targets(now));
    views.touch(280, 220, picked);
    views.render(c, snapshot, tracker.targets(now));
    save("vision-targets-return");

    warhog::spectrum::Processor fft;
    std::mt19937 generator(1129);
    std::uniform_real_distribution<double> phase(0.0, 6.283185307179586);
    std::uniform_int_distribution<int> noise(-2, 2);
    std::array<uint32_t, 512> iq{};
    // A 20 MHz OFDM-shaped burst: 52 carriers eight FFT bins apart, around an empty centre.
    const auto burstAt = [&](double dbfs) {
        const double amplitude = 512.0 * std::pow(10.0, dbfs / 20.0) / std::sqrt(52.0);
        std::array<double, 53> phases;
        for (auto& value : phases) value = phase(generator);
        for (unsigned i = 0; i < iq.size(); ++i) {
            double real = noise(generator), imag = noise(generator);
            for (int carrier = -26; carrier <= 26; ++carrier) {
                if (!carrier) continue;
                const double angle = 6.283185307179586 * 8 * carrier * i / iq.size() + phases[carrier + 26];
                real += amplitude * std::cos(angle);
                imag += amplitude * std::sin(angle);
            }
            const auto code = [](double v) { return uint32_t(std::clamp(int(std::lround(v)), -512, 511)) & 1023; };
            iq[i] = code(real) | (code(imag) << 10) | (18u << 20);
        }
        warhog::spectrum::Frame frame{};
        if (!fft.process(iq.data(), iq.size(), 20000000u, frame)) throw std::runtime_error("Invalid Vision fixture");
        return frame;
    };
    signal::RawTracker raw;
    signal::RawSnapshot burst;
    SignalViews iq_views;
    iq_views.openRaw();
    raw.reset(5220, 20);
    const auto shootRaw = [&](const char* name, const signal::Pose& live) {
        raw.snapshot(now, live, burst);
        iq_views.renderRaw(c, burst);
        save(name);
    };
    shootRaw("vision-iq-waiting", {true, 1, 0.f, 24.f, now});
    for (int step = 0; step <= steps; ++step, now += 250) {
        const float yaw = heading(step);
        raw.ingest(burstAt(-24.0 - 28.0 * offLobe(yaw)), now, {true, 1, yaw, incline(step), now});
    }
    now -= 150;
    shootRaw("vision-iq-rad", {true, 1, 0.f, 24.f, now});
    iq_views.touchRaw(200, 220);
    iq_views.touchRaw(200, 220);
    shootRaw("vision-iq-thru", {true, 1, 30.f, 50.f, now});

    // The one Vision of the Spectrum image: the same turn, measured two ways at once. The
    // network's beacons peak on its lobe. The raw power of the channel peaks on a second
    // emitter, 50 degrees to the left of it.
    signal::BeaconTracker beacons;
    signal::BeaconSnapshot heardNetwork;
    signal::RawTracker power;
    SignalViews both;
    both.setFpvInstalled(true);
    both.openRaw();
    beacons.watch(target);
    power.reset(5220, 20);
    const auto shootBoth = [&](const char* name, const signal::Pose& live) {
        power.snapshot(now, live, burst);
        beacons.snapshot(now, live, heardNetwork);
        both.renderRaw(c, burst, nullptr, &heardNetwork);
        save(name);
    };
    now += 5000;
    shootBoth("vision-both-waiting", {true, 1, 0.f, 24.f, now});
    for (int step = 0; step <= steps; ++step, now += 200) {
        const float yaw = heading(step);
        // Two beacons to a step, a tenth of a second apart, as a network sends them.
        for (uint64_t beat = 0; beat < 2; ++beat) {
            const uint64_t at = now - 100 + beat * 100;
            beacons.ingest(int(std::lround(-48.f - 26.f * offLobe(yaw))), at, {true, 1, yaw, incline(step), at});
        }
        power.ingest(burstAt(-30.0 - 26.0 * offLobe(yaw + 50.f)), now, {true, 1, yaw, incline(step), now});
    }
    now -= 100;
    shootBoth("vision-both-rad", {true, 1, 0.f, 24.f, now});
    // The mode sheet over the instrument image's plot: the survey is a restart away and
    // the trace a tap.
    both.touchRaw(292, 33);
    shootBoth("modes-vision", {true, 1, 0.f, 24.f, now});
    both.touchRaw(292, 33);
    both.touchRaw(250, 30); // PLOT RAW I/Q
    shootBoth("vision-both-raw-rad", {true, 1, 0.f, 24.f, now});
    both.touchRaw(250, 30); // PLOT NETWORK
    both.touchRaw(200, 220); // THRU, held
    both.touchRaw(200, 220); // and back to following the tilt
    shootBoth("vision-both-thru", {true, 1, 0.f, 50.f, now});
    // Four seconds on, the bursts still come and the network has gone quiet.
    now += 4000;
    power.ingest(burstAt(-38.0), now - 60, {true, 1, 0.f, 50.f, now - 60});
    shootBoth("vision-both-lost", {true, 1, 0.f, 50.f, now});
}
static void renderFrames(const std::filesystem::path& dir, bool daylight) {
    std::filesystem::create_directories(dir);
    std::array<uint16_t, Width * Height> data{};
    Canvas c(data.data());
    c.setDaylight(daylight);
    bootPreview(dir, c, data, BootMode::Wardrive);
    bootPreview(dir, c, data, BootMode::Spectrum);
    visionPreview(dir, c, data);
    constexpr int logoCell = UrboarLogoSize + 8;
    std::array<uint16_t, logoCell * logoCell * UrboarLogoFrameCount> logoPixels{};
    Canvas logos(logoPixels.data(), logoCell * UrboarLogoFrameCount, logoCell);
    logos.setDaylight(daylight);
    logos.clear();
    for (unsigned pose = 0; pose < UrboarLogoFrameCount; ++pose) {
        drawUrboarLogo(logos, int(pose) * logoCell + logoCell / 2, logoCell / 2, pose, 0,
                      logos.palette().text);
    }
    ppm(dir / "urboar-chew.ppm", logoPixels.data(), logos.width(), logos.height());
    Ui ui;
    // The companion moves, so each screen is run for a moment and its last frame kept. Whatever
    // he is doing in a frame is incidental. sarge_preview shows his routines on purpose.
    uint32_t clock = 0;
    const auto show = [&](const Model& model, uint32_t forMs = 400) {
        for (const uint32_t end = clock + forMs; clock < end; clock += 40) ui.render(c, model, clock);
    };
    Model m;
    m.ownerReady = m.radioReady = m.scanning = m.wifiConfigured = m.wigleConfigured = true;
    m.journalCountsValid = m.receiptCountsValid = m.lastSeen = m.lastSaved = true;
    m.spectrumInstalled = m.fpvInstalled = true;
    m.activity = Activity::Surveying;
    m.scanChannel = m.lastChannel = 44; m.lastRssi = -62;
    m.channelIndex = 15; m.channelCount = 40;
    m.storageReady = m.gpsFresh = m.timeValid = m.timeFromGps = true;
    m.gpsLink = GpsLink::Ready;
    m.fixSource = FixSource::Fused;
    m.fusion = {warhog::FusionMode::Active, warhog::SensorCalibration::Calibrated};
    m.satellites = 14;
    m.level = 42;
    m.levelPercent = 63;
    m.battery = {3900, 65, WARHOG_BATTERY_TREND_FALLING, 90};
    BatteryPage batteryPage;
    batteryPage.open();
    BatteryDetails batteryLog;
    batteryLog.log = BatteryLogState::Recording;
    batteryLog.recordingId = 12;
    batteryLog.profileSeconds = 10800;
    batteryLog.usingProfile = true;
    batteryPage.render(c, batteryLog, false, m.battery, false);
    ppm(dir / "battery-log.ppm", data.data(), Width, Height);
    auto missed = batteryLog;
    missed.log = BatteryLogState::Waiting;
    missed.usingProfile = false;
    batteryPage.render(c, missed, false, {3900, 65, WARHOG_BATTERY_TREND_NO_SAMPLE, -1}, false);
    ppm(dir / "battery-held.ppm", data.data(), Width, Height);
    BatteryDetails logFault;
    logFault.log = BatteryLogState::Error;
    batteryPage.render(c, logFault, false, m.battery, false);
    ppm(dir / "battery-sd-error.ppm", data.data(), Width, Height);
    batteryLog.log = BatteryLogState::Host;
    batteryLog.candidateId = 11;
    batteryLog.candidateSeconds = 9000;
    batteryLog.usingProfile = false;
    batteryPage.touch(235, 215, batteryLog);
    batteryPage.render(c, batteryLog, true, {3850, 55, WARHOG_BATTERY_TREND_STEADY, -1}, true);
    ppm(dir / "battery-review.ppm", data.data(), Width, Height);
    m.networks24 = 1284;
    m.networks5 = 637;
    m.geotagged = 1830;
    m.observations = 8192;
    m.queuedFiles = 3;
    m.processingFiles = 2;
    m.reviewFiles = 1;
    m.uploadedFiles = 27;
    m.accuracyM = 2.1f;
    m.speedKph = 27.0f;
    m.achievements = warhog::FirstSniff | warhog::TenNetworks | warhog::Centurion |
                     warhog::ThousandSnouts | warhog::HighFive | warhog::BothBands |
                     warhog::Cartographer | warhog::FusedTrail;
    m.unlockedCosmetics = 7;
    std::strcpy(m.time, "14:32");
    std::strcpy(m.syncSsid, "COFFEE_AND_POOR_DECISIONS");
    std::strcpy(m.title, "SIGNAL SGT");
    std::strcpy(m.lastSsid, "COFFEE_AND_POOR_DECISIONS");
    std::strcpy(m.storageStatus, "SD JOURNAL OK");
    std::strcpy(m.uploadStatus, "WI-FI AND WIGLE KEY SAVED");
    std::strcpy(m.status, "SURVEY RESUMED");
    {
        // RECON five seconds after it opens, before the sergeant has said anything. The
        // design guide draws its anatomy and scheme plates over this frame.
        Ui quiet;
        for (uint32_t at = 0; at < 5000; at += 40) quiet.render(c, m, at);
        ppm(dir / "survey-quiet.ppm", data.data(), Width, Height);
        Model tunnel = m;
        tunnel.fixSource = FixSource::DeadReckoning;
        tunnel.satellites = 0;
        tunnel.accuracyM = 12.0f;
        quiet.render(c, tunnel, 5000);
        ppm(dir / "survey-dr.ppm", data.data(), Width, Height);
    }
    {
        // What RECON asks before SPECTRUM takes the radio from a running survey: the
        // mode key, then the sheet's SPECTRUM row.
        Ui asking;
        for (uint32_t at = 0; at < 5000; at += 40) asking.render(c, m, at);
        asking.touch(292, 33, m);
        asking.touch(160, 182, m);
        asking.render(c, m, 5000);
        ppm(dir / "ask-spectrum.ppm", data.data(), Width, Height);
        // The same question for the sheet's FPV VIDEO row.
        Ui viewing;
        for (uint32_t at = 0; at < 5000; at += 40) viewing.render(c, m, at);
        viewing.touch(292, 33, m);
        viewing.touch(160, 217, m);
        viewing.render(c, m, 5000);
        ppm(dir / "ask-fpv.ppm", data.data(), Width, Height);
        // An export that starts by itself holds the way ahead until it is done.
        Model exporting = m;
        exporting.commandPending = true;
        exporting.activity = Activity::Exporting;
        exporting.scanning = false;
        asking.render(c, exporting, 5040);
        ppm(dir / "ask-spectrum-held.ppm", data.data(), Width, Height);
    }
    {
        // The mode sheet over RECON with every way open, then with two of them closed:
        // a paused survey lists no networks, and this unit has no instrument image.
        Ui choosing;
        for (uint32_t at = 0; at < 5000; at += 40) choosing.render(c, m, at);
        choosing.touch(292, 33, m);
        choosing.render(c, m, 5000);
        ppm(dir / "modes.ppm", data.data(), Width, Height);
        Model limited = m;
        limited.activity = Activity::Paused;
        limited.scanning = false;
        limited.spectrumInstalled = limited.fpvInstalled = false;
        choosing.render(c, limited, 5040);
        ppm(dir / "modes-closed.ppm", data.data(), Width, Height);
    }
    const char* names[] = {"survey", "avatar", "journal", "settings"};
    show(m, 14000);
    for (unsigned page = 0; page < 4; ++page) {
        ui.setPage(static_cast<Page>(page));
        show(m);
        ppm(dir / (std::string(names[page]) + ".ppm"), data.data(), Width, Height);
    }
    {
        Model offline = m;
        offline.radioReady = offline.scanning = false;
        offline.activity = Activity::RadioError;
        ui.setPage(Page::Journal);
        ui.render(c, offline, clock);
        ppm(dir / "journal-radio-offline.ppm", data.data(), Width, Height);
    }
    {
        Model care = m;
        care.careReady = true;
        care.care.chow = 1; care.care.spirit = 2; care.care.energy = 4;
        care.care.bond = 9;
        ui.setPage(Page::Avatar);
        ui.touch(148, 32, care);
        show(care);
        ppm(dir / "field-care.ppm", data.data(), Width, Height);
        // Stage a miss on the left and a find in the center in both palettes.
        ui.sarge().seed(6174);
        ui.touch(148, 180, care);
        care.careCheckpointFailed = true; // Simulate the checkpoint at hunt entry failing.
        show(care);
        ppm(dir / "field-care-hunt.ppm", data.data(), Width, Height);
        Model fullTin = care;
        fullTin.care.truffles = warhog::CareState::TinCapacity;
        fullTin.careCheckpointFailed = false;
        ui.render(c, fullTin, clock);
        ppm(dir / "field-care-hunt-full-tin.ppm", data.data(), Width, Height);
        if (ui.touch(56, 180, care) != Action::None || ui.careClockRuns())
            throw std::runtime_error("expected an empty patch");
        show(care);
        ppm(dir / "field-care-hunt-clue.ppm", data.data(), Width, Height);
        if (ui.touch(160, 180, care) != Action::Play)
            throw std::runtime_error("expected a truffle in the center patch");
        ui.careActionFailed();
        show(care);
        ppm(dir / "field-care-hunt-retry.ppm", data.data(), Width, Height);
        const auto beforeFind = care.care;
        if (ui.touch(160, 180, care) != Action::Play || !care.care.apply(warhog::CareAction::Play))
            throw std::runtime_error("could not retry the truffle find");
        care.careCheckpointFailed = false; // The find also saves the clock.
        ui.careFinished(warhog::CareAction::Play, beforeFind, care.care);
        show(care);
        ppm(dir / "field-care-learned.ppm", data.data(), Width, Height);
        ui.touch(160, 220, care);
        ui.touch(160, 180, care);
        show(care, 880);
        ppm(dir / "field-care-tricks.ppm", data.data(), Width, Height);
        ui.touch(48, 220, care);
        show(care);
        ppm(dir / "field-care-practice-ready.ppm", data.data(), Width, Height);
        ui.touch(148, 180, care);
        if (ui.careClockRuns()) throw std::runtime_error("practice hunt did not open");
        show(care);
        ppm(dir / "field-care-practice.ppm", data.data(), Width, Height);
        ui.touch(48, 220, care);
        ui.touch(264, 220, care);
        show(care);
        ppm(dir / "field-care-tin.ppm", data.data(), Width, Height);
        const auto beforeSnack = care.care;
        if (ui.touch(160, 180, care) != Action::Snack || !care.care.apply(warhog::CareAction::Snack))
            throw std::runtime_error("truffle snack was unavailable");
        ui.careFinished(warhog::CareAction::Snack, beforeSnack, care.care);
        show(care);
        ppm(dir / "field-care-snack.ppm", data.data(), Width, Height);
        ui.touch(48, 220, care);
        care.care.energy = 1;
        care.care.spirit = 0;
        show(care);
        ppm(dir / "field-care-low-energy.ppm", data.data(), Width, Height);
        const auto beforeScritch = care.care;
        if (ui.touch(80, 100, care) != Action::Scritch)
            throw std::runtime_error("ear scratch was unavailable");
        ui.careActionFailed();
        show(care);
        ppm(dir / "field-care-save-failed.ppm", data.data(), Width, Height);
        if (ui.touch(80, 100, care) != Action::Scritch || !care.care.apply(warhog::CareAction::Scritch))
            throw std::runtime_error("could not retry the ear scratch");
        ui.careFinished(warhog::CareAction::Scritch, beforeScritch, care.care);
        show(care);
        ppm(dir / "field-care-scritch.ppm", data.data(), Width, Height);
        Ui unavailable;
        unavailable.setPage(Page::Avatar);
        care.careReady = false;
        // Show the error with Sarge settled in his window after startup.
        for (uint32_t at = 0; at < 5000; at += 40) unavailable.render(c, care, at);
        unavailable.touch(148, 32, care);
        unavailable.render(c, care, 5000);
        ppm(dir / "field-care-unavailable.ppm", data.data(), Width, Height);
        care.careRecoveryPending = true;
        unavailable.render(c, care, 5040);
        ppm(dir / "field-care-recovery.ppm", data.data(), Width, Height);
    }
    // A timed notice replaces the page caption for eight seconds on the device.
    Model notified = m;
    notified.noticeVisible = true;
    ui.setPage(Page::Survey); show(notified);
    ppm(dir / "survey-notice.ppm", data.data(), Width, Height);
    std::strcpy(notified.status, "2 CSV FILES SAVED");
    ui.setPage(Page::Journal); show(notified);
    ppm(dir / "journal-notice.ppm", data.data(), Width, Height);
    Model busy = m;
    busy.commandPending = true;
    ui.setPage(Page::Survey); show(busy);
    ppm(dir / "survey-working.ppm", data.data(), Width, Height);
    // Fixture credentials only: previews never read the user's SD configuration.
    warhog::Config config;
    config.daylight = daylight;
    config.apiName = "preview-account";
    config.apiToken = "example-token-for-local-ui-preview";
    config.wifiNetworks = {{"COFFEE_AND_POOR_DECISIONS", "test-pass;123", false},
                           {"Guest WiFi", "", false}, {"Hidden Lab", "not-a-real-key", true}};
    SettingsEditor editor;
    editor.start(config);
    auto editorFrame = [&](const char* name) {
        editor.render(c); ppm(dir / (std::string(name) + ".ppm"), data.data(), Width, Height);
    };
    editorFrame("config-editor");
    editor.touch(150,160); editorFrame("display");
    editor.touch(150,215);
    editor.touch(20,125); editorFrame("config-dirty");
    editor.touch(20,215); editorFrame("config-discard");
    editor.touch(20,215); editor.saving(); editorFrame("config-saving");
    editor.saveFinished(false,"SD WRITE FAILED / CHANGES NOT SAVED"); editorFrame("config-save-failure");
    editor.start(config);
    editor.touch(20,60); editorFrame("wifi-profiles");
    editor.touch(270,60); editorFrame("wifi-qr");
    editor.touch(10,10); editor.touch(20,60); editorFrame("wifi-edit");
    editor.touch(20,60); editorFrame("keyboard-ssid");
    editor.touch(20,215); editorFrame("keyboard-upper");
    editor.touch(20,215); editorFrame("keyboard-symbols");
    editor.touch(280,215); editor.touch(20,105); editorFrame("keyboard-password-masked");
    editor.touch(280,10); editorFrame("keyboard-password-shown");
    editor.touch(280,215); editor.touch(20,170); editorFrame("wifi-forget");
    editor.start(config); editor.touch(180,60); editorFrame("wigle-edit");
    editor.touch(20,60);
    editor.touch(20,215); editor.touch(20,215); editorFrame("keyboard-api-name-symbols");
    editor.touch(280,215);
    editor.touch(20,105); editorFrame("keyboard-api-token");

    warhog::Config empty;
    empty.daylight = daylight;
    editor.start(empty);
    editor.touch(20,60); editorFrame("wifi-empty");
    editor.touch(220,215); editorFrame("wifi-add");
    editor.touch(220,215); editorFrame("wifi-add-invalid");

    auto full = config;
    full.wifiNetworks.push_back({"Guest Annex", "", false});
    full.wifiNetworks.push_back({"0123456789ABCDEFGHIJKLMNOPQRSTUV", "example-only", true});
    full.activeWifi = full.wifiNetworks.size() - 1;
    editor.start(full);
    editor.touch(20,60); editorFrame("wifi-full");
    editor.touch(20,164); editor.touch(20,60); editorFrame("keyboard-full");
    editor.touch(220,215); editor.touch(220,215); editorFrame("wifi-kept");

    for (uint8_t brightness : {5, 100}) {
        auto atLimit = config;
        atLimit.brightness = brightness;
        editor.start(atLimit);
        editor.touch(150,160);
        editorFrame(brightness == 5 ? "display-minimum" : "display-maximum");
    }

    Model repeat = m;
    repeat.lastSaved = false;
    repeat.lastUnchanged = true;
    repeat.lastChannel = 165;
    repeat.lastRssi = -110;
    std::strcpy(repeat.lastSsid, "0123456789ABCDEFGHIJKLMNOPQRSTUV");
    ui.setPage(Page::Survey); show(repeat);
    ppm(dir / "survey-unchanged.ppm", data.data(), Width, Height);
    Model failedSync = m;
    failedSync.wifiConnected = false;
    std::strcpy(failedSync.uploadStatus, "WI-FI CONNECT FAILED");
    ui.setPage(Page::Settings); show(failedSync);
    ppm(dir / "settings-sync-error.ppm", data.data(), Width, Height);
    Model badConfig = m;
    badConfig.gpsFresh = false;
    badConfig.gpsLink = GpsLink::TaskFailed;
    std::strcpy(badConfig.configError, "INVALID WARHOG.JSON");
    show(badConfig);
    ppm(dir / "comms-config-error.ppm", data.data(), Width, Height);
    Model setup;
    setup.activity = Activity::Surveying;
    setup.scanning = setup.ownerReady = setup.radioReady = setup.storageReady = true;
    setup.journalCountsValid = setup.receiptCountsValid = true;
    setup.gpsLink = GpsLink::Ready;
    std::strcpy(setup.uploadStatus, "TIME SYNC AND UPLOAD USE WI-FI");
    show(setup);
    ppm(dir / "comms-add-wifi.ppm", data.data(), Width, Height);
    setup.wifiConfigured = true;
    std::strcpy(setup.syncSsid, "Guest WiFi");
    setup.gpsLink = GpsLink::Retrying;
    std::strcpy(setup.uploadStatus, "ADD A WIGLE KEY FOR UPLOADS");
    show(setup);
    ppm(dir / "comms-time-sync.ppm", data.data(), Width, Height);
    ui.setPage(Page::Avatar); ui.touch(40, 177, m); show(m);
    ppm(dir / "achievements.ppm", data.data(), Width, Height);
    ui.touch(60, 66, m); show(m);
    ppm(dir / "award-earned.ppm", data.data(), Width, Height);
    ui.touch(80, 216, m); ui.touch(260, 216, m); show(m);
    ppm(dir / "achievements-page-two.ppm", data.data(), Width, Height);
    ui.touch(220, 66, m); show(m);
    ppm(dir / "award-locked.ppm", data.data(), Width, Height);
    Model veteran = m;
    veteran.level = veteran.levelPercent = 100;
    veteran.achievements |= warhog::LevelHundred;
    std::strcpy(veteran.title, "BRASS LIABILITY");
    ui.setPage(Page::Avatar); ui.touch(270, 177, veteran); show(veteran);
    ppm(dir / "rebirth.ppm", data.data(), Width, Height);
    ui.setPage(Page::Survey); m.scanning = false; m.activity = Activity::Paused; std::strcpy(m.status, "SURVEY PAUSED"); show(m);
    ppm(dir / "paused.ppm", data.data(), Width, Height);
    m.uploadBusy = true; m.activity = Activity::Synchronizing; std::strcpy(m.uploadStatus, "CHECKING RECEIPTS / PAGE 2"); show(m);
    ppm(dir / "syncing.ppm", data.data(), Width, Height);
    m.uploadBusy = false; m.activity = Activity::Paused; m.storageReady = false; std::strcpy(m.storageStatus, "JOURNAL WRITE FAILED");
    ui.setPage(Page::Avatar); show(m);
    ppm(dir / "avatar-sd-unavailable.ppm", data.data(), Width, Height);
    m.storageReady = true; m.scanning = true; m.activity = Activity::Surveying; m.selectedCosmetic = 7;
    m.unlockedCosmetics = 0xFF;
    m.networks5 = 999999; m.networks24 = UINT32_MAX;
    std::strcpy(m.status, "CAPTURE ON / XP LEDGER FULL");
    m.ledgerFull = true;
    ui.setPage(Page::Survey); show(m);
    ppm(dir / "survey-ascended.ppm", data.data(), Width, Height);
    m.gpsFresh = false; m.fixSource = FixSource::None;
    std::strcpy(m.status, "RECORD NOT SAVED / CHECK SD");
    m.storageReady = false;
    m.lastSaved = false;
    show(m);
    ppm(dir / "survey-sd-error.ppm", data.data(), Width, Height);
    m = Model{}; m.storageReady = m.ownerReady = m.radioReady = m.scanning = m.wifiConfigured = m.receiptCountsValid = true;
    m.journalCountsValid = true;
    m.activity = Activity::Surveying;
    m.queuedFiles = m.uploadedFiles = m.processingFiles = m.reviewFiles = m.geotagged = m.observations = UINT32_MAX;
    std::strcpy(m.storageStatus, "SD READY / JOURNAL OPEN");
    std::strcpy(m.uploadStatus, "UPLOAD UNKNOWN / CHECK ACCOUNT");
    ui.setPage(Page::Journal); show(m);
    ppm(dir / "journal-max-counters.ppm", data.data(), Width, Height);
    m.receiptCountsValid = false; show(m);
    ppm(dir / "journal-unavailable-counts.ppm",data.data(),Width,Height);
    m.commandPending = true; m.activity = Activity::Exporting; m.scanning = false;
    show(m); ppm(dir / "journal-exporting.ppm",data.data(),Width,Height);
    m.commandPending = false; m.activity = Activity::RadioError; m.radioReady = false;
    ui.setPage(Page::Survey); show(m);
    ppm(dir / "survey-radio-error.ppm",data.data(),Width,Height);
    m.activity = Activity::Retrying; m.radioReady = true;
    std::strcpy(m.status,"SCAN FAILED / RETRYING"); m.noticeVisible=true;
    show(m); ppm(dir / "survey-retrying.ppm",data.data(),Width,Height);
    m = Model{}; m.ownerReady = m.storageReady = m.journalCountsValid = true;
    ui.setPage(Page::Avatar); show(m);
    ui.sarge().perform(sarge::Gag::Doze);
    show(m, 24000);
    ppm(dir / "avatar-resting.ppm", data.data(), Width, Height);
    m.reducedMotion = true;
    show(m);
    ppm(dir / "avatar-reduced-motion.ppm", data.data(), Width, Height);
    m.reducedMotion = false;
    // Before the survey task has read the card, every page reports the load rather than a fault.
    ui.setPage(Page::Survey); m = Model{}; m.scanning = false;
    ui = Ui{};
    show(m, 3600);
    ppm(dir / "first-boot.ppm", data.data(), Width, Height);
    // The owner replaces the wait with the share of the journal replayed so far.
    std::strcpy(m.loadStatus, "LOADING JOURNAL / 42%");
    ui.setPage(Page::Journal); show(m);
    ppm(dir / "journal-loading.ppm", data.data(), Width, Height);
    m.ownerReady = m.radioReady = m.scanning = true;
    m.activity = Activity::Surveying;
    ui.setPage(Page::Journal); show(m);
    ppm(dir / "journal-no-sd.ppm", data.data(), Width, Height);
    ui.setPage(Page::Avatar); show(m);
    ppm(dir / "avatar-no-sd.ppm", data.data(), Width, Height);
    constexpr int cellWidth = 144, cellHeight = 112;
    constexpr const char* moods[] = {"NEUTRAL", "HAPPY", "EXCITED", "HUNTING", "SLEEPY", "SAD", "ANGRY"};
    std::vector<uint16_t> atlas(7 * cellWidth * 2 * cellHeight);
    Canvas poses(atlas.data(), 7 * cellWidth, 2 * cellHeight);
    poses.setDaylight(daylight);
    poses.clear();
    for (int face = 0; face < 2; ++face) {
        for (int mood = 0; mood < 7; ++mood) {
            const int x = mood * cellWidth, y = face * cellHeight;
            drawPig(poses, x + 20, y + 20, 2100, mood, face != 0, false, 0, true);
            char label[24];
            std::snprintf(label, sizeof(label), "%s / %s", moods[mood], face ? "RIGHT" : "LEFT");
            poses.text(x + 8, y + 96, label);
        }
    }
    ppm(dir / "porkchop-atlas.ppm", atlas.data(), poses.width(), poses.height());

    std::vector<uint16_t> looks(4 * cellWidth * 2 * cellHeight);
    Canvas cosmetics(looks.data(), 4 * cellWidth, 2 * cellHeight);
    cosmetics.setDaylight(daylight);
    cosmetics.clear();
    for (int id = 0; id < 8; ++id) {
        const int x = (id % 4) * cellWidth, y = (id / 4) * cellHeight;
        drawPig(cosmetics, x + 20, y + 20, 1080, 0, true, false, id);
        cosmetics.text(x + 8, y + 96, warhog::cosmeticName(id));
    }
    ppm(dir / "porkchop-cosmetics.ppm", looks.data(), cosmetics.width(), cosmetics.height());

    std::vector<uint16_t> animation(12 * cellWidth * 96);
    Canvas walk(animation.data(), 12 * cellWidth, 96);
    walk.setDaylight(daylight);
    walk.clear();
    for (int frame = 0; frame < 12; ++frame)
        drawPig(walk, frame * cellWidth + 20, 14, frame * 80u, 0, true, true);
    ppm(dir / "porkchop-walk.ppm", animation.data(), walk.width(), walk.height());
}
int main(int argc, char** argv) {
    if (argc < 2) return 0;
    const std::filesystem::path dir(argv[1]);
    renderFrames(dir, false);
    renderFrames(dir / "daylight", true);
    std::cout << "Rendered Classic and Daylight previews into " << dir << '\n';
}
