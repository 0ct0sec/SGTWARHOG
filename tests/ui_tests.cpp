#include "warhog/ui.hpp"
#include "warhog/battery_page.hpp"
#include "../components/warhog_ui/src/graphics/theme.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iostream>
#include <utility>

using namespace warhog::ui;
using Frame = std::array<uint16_t, Width * Height + 2>;
static void sameRegion(const Frame& a, const Frame& b, int x, int y, int w, int h) {
    for (int py=y; py<y+h; ++py) for (int px=x; px<x+w; ++px)
        assert(a[1+py*Width+px] == b[1+py*Width+px]);
}
static void expectText(const Frame& actual, int x, int y, int width, const char* text,
                       uint16_t foreground, uint16_t background = Black, int scale = 1) {
    Frame expected{};
    Canvas canvas(expected.data()+1);
    canvas.fillRect(x,y,width,8*scale,background);
    canvas.text(x,y,text,foreground,scale);
    sameRegion(actual,expected,x,y,width,8*scale);
}
static void expectGrouped(const Frame& frame, int x, int y, int scale,
                          std::initializer_list<const char*> groups, uint16_t ink, const Palette& p) {
    for (const auto* group : groups) {
        const int width = static_cast<int>(std::strlen(group)) * 6 * scale;
        expectText(frame,x,y,width,group,ink,p.panel,scale);
        x += width + 2 * scale;
    }
}
static void expectHeading(const Frame& actual, const char* title, bool daylight, int width = 178) {
    Frame expected{};
    Canvas canvas(expected.data()+1);
    canvas.setDaylight(daylight);
    canvas.clear();
    theme::drawHeading(canvas, title);
    // The row's reading stands to the right of this, as far left as x=188 at its longest.
    sameRegion(actual, expected, 8, 24, width, 20);
}
static void expectPanelLabel(const Frame& actual, int x, int y, const char* label,
                             uint16_t color, const Palette& p) {
    Frame expected{};
    Canvas canvas(expected.data()+1);
    canvas.clear(p.panel);
    theme::drawLabel(canvas,x,y,label,color);
    sameRegion(actual,expected,x,y,theme::labelWidth(label),16);
}
// The caption row and its two rows of clearance above and below, y=149-160.
static void expectCaption(const Frame& actual, const char* text, const Palette& p) {
    Frame expected{};
    Canvas canvas(expected.data()+1);
    canvas.fillRect(8,149,304,12,p.background);
    canvas.text(8,151,text,p.secondary);
    sameRegion(actual,expected,8,149,304,12);
}
// A notice or fault fills the same rows with a panel strip, an accent bar and text ink.
static void expectMessage(const Frame& actual, const char* text, const Palette& p) {
    Frame expected{};
    Canvas canvas(expected.data()+1);
    canvas.fillRect(8,149,304,12,p.panel);
    canvas.fillRect(8,149,2,12,p.accent);
    canvas.text(15,151,text,p.text);
    sameRegion(actual,expected,8,149,304,12);
}
static void expectCareClockTag(const Frame& frame, const Palette& p) {
    expectText(frame, 164, 29, 78, "CLOCK UNSAVED", p.onAccent, p.accent);
}
// Decode the RGB565 framebuffer exactly as the preview does, then linearize sRGB.
static double luminance(uint16_t pixel) {
    const auto linear = [](int code, int maxCode) {
        const double value = (code * 255 / maxCode) / 255.0;
        return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(pixel >> 11, 31) + 0.7152 * linear((pixel >> 5) & 63, 63)
         + 0.0722 * linear(pixel & 31, 31);
}
static double contrast(uint16_t a, uint16_t b) {
    const double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + 0.05) / (std::min(x, y) + 0.05);
}
static void checkPalettes() {
    Frame frame{};
    Canvas canvas(frame.data()+1);
    Ui ui;
    Model model;
    for (bool daylight : {false, true}) {
        canvas.setDaylight(daylight);
        const auto& p = daylight ? Daylight : Classic;
        for (auto surface : {p.background, p.panel}) {
            for (auto ink : {p.text, p.secondary, p.muted, p.accent})
                assert(contrast(ink, surface) >= 7.0);
            assert(contrast(p.edge, surface) >= 3.0);
        }
        assert(contrast(p.onAccent, p.accent) >= 7.0);
        for (Page page : {Page::Survey, Page::Avatar, Page::Journal, Page::Settings}) {
            ui.setPage(page);
            ui.render(canvas,model,0);
            assert(canvas.readPixel(0,48) == p.background);
            expectText(frame,16,5,60,"SGT.WARHOG",p.text,p.panel);
            for (int tab = 0; tab < 4; ++tab) {
                assert(canvas.readPixel(tab * 80 + 40, 210) == (tab == int(page) ? p.accent : p.panel));
            }
        }
        ui.setPage(Page::Survey);
        ui.render(canvas,model,0);
        expectText(frame,14,139,180,"NO NETWORK RECEIVED YET",p.text,p.panel);
    }
}

static void checkCommsWifiProfile() {
    Ui ui;
    ui.setPage(Page::Settings);
    Model model;
    Frame frame{}, expected{};
    Canvas canvas(frame.data()+1), reference(expected.data()+1);
    for (bool daylight : {false, true}) {
        canvas.setDaylight(daylight);
        reference.setDaylight(daylight);
        const auto& colors = canvas.palette();
        const auto checkRow = [&](const char* status, const char* ssid) {
            ui.render(canvas, model, 0);
            reference.clear();
            reference.fillRect(8, 52, 304, 29, colors.panel);
            theme::drawLabel(reference, 88, ssid ? 54 : 59, status, colors.text);
            if (ssid) reference.text(88, 70, ssid, colors.secondary);
            sameRegion(frame, expected, 80, 52, 232, 29);
            for (int y : {52, 84, 116}) {
                assert(canvas.readPixel(79, y + 6) == colors.edge);
                assert(canvas.readPixel(80, y + 6) == colors.panel);
                assert(canvas.readPixel(80, y + 29) == colors.background);
            }
        };
        model.wifiConfigured = true;
        model.wifiConnected = false;
        std::strcpy(model.syncSsid, "0123456789abcdef0123456789abcdef");
        checkRow("SAVED / OFFLINE", model.syncSsid);
        model.wifiConnected = true;
        std::strcpy(model.syncSsid, u8"Café");
        checkRow("CONNECTED", "Caf?");
        model.wifiConfigured = model.wifiConnected = false;
        checkRow("NO PROFILE", nullptr);
    }
}

static void checkReconFusion() {
    using warhog::FusionMode;
    using warhog::SensorCalibration;
    Ui ui;
    Model model;
    model.gpsLink = GpsLink::Ready;
    Frame frame{};
    Canvas canvas(frame.data()+1);
    for (bool daylight : {false,true}) {
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        const auto checkFusion = [&](FusionMode mode, SensorCalibration calibration, const char* text) {
            model.fusion = {mode, calibration};
            ui.render(canvas, model, 0);
            expectText(frame,14,189,114,text,p.secondary,p.panel);
        };
        // ESF can arrive before a usable fix. NAV-PVT and GGA/RMC carry the position source.
        model.receiverFix = FixSource::None;
        model.gpsFresh = false;
        checkFusion(FusionMode::Initializing, SensorCalibration::Unknown, "FUSION INITIALIZING");
        expectText(frame,14,176,114,"WAITING FOR FIX",p.text,p.panel);
        model.gpsFresh = true;
        model.accuracyM = 2.0f;
        model.fixSource = FixSource::Gnss;
        model.accuracyEstimated = false;
        checkFusion(FusionMode::Active, SensorCalibration::Uncalibrated, "IMU UNCALIBRATED");
        expectPanelLabel(frame,14,173,"GNSS",p.text,p);
        checkFusion(FusionMode::Active, SensorCalibration::Calibrating, "IMU CALIBRATING");
        model.fixSource = FixSource::Fused;
        checkFusion(FusionMode::Active, SensorCalibration::Calibrated, "IMU CALIBRATED");
        expectPanelLabel(frame,14,173,"FUSED",p.text,p);
        model.fixSource = FixSource::DeadReckoning;
        checkFusion(FusionMode::Active, SensorCalibration::Calibrated, "IMU CALIBRATED");
        expectPanelLabel(frame,14,173,"DR",p.text,p);
        // The receiver is still navigating beyond the geotag accuracy limit.
        model.gpsFresh = false;
        model.fixSource = FixSource::None;
        model.receiverFix = FixSource::DeadReckoning;
        model.accuracyM = 100.1f;
        checkFusion(FusionMode::Active, SensorCalibration::Calibrated, "IMU CALIBRATED");
        expectPanelLabel(frame,14,173,"DR",p.text,p);
        expectText(frame,74,165,54,"NO GEOTAG",p.accent,p.panel);
        expectText(frame,74,177,54,"ACC >100m",p.secondary,p.panel);
        ui.setPage(Page::Settings);
        ui.render(canvas, model, 0);
        expectPanelLabel(frame,88,123,"DR / NO GEOTAG",p.text,p);
        ui.setPage(Page::Survey);
        model.receiverFix = FixSource::None;
        model.gpsFresh = true;
        model.accuracyM = 3.0f;
        model.fixSource = FixSource::Gnss;
        checkFusion(FusionMode::Active, SensorCalibration::Unknown, "IMU CAL UNKNOWN");
        model.accuracyEstimated = true;
        checkFusion(FusionMode::Unknown, SensorCalibration::Unknown, "FUSION UNKNOWN");
        expectPanelLabel(frame,14,173,"NMEA",p.text,p);
        checkFusion(FusionMode::Suspended, SensorCalibration::Calibrated, "FUSION SUSPENDED");
        checkFusion(FusionMode::Disabled, SensorCalibration::Unknown, "FUSION DISABLED");
    }
}

static void checkGpsLinkFeedback() {
    Ui ui;
    ui.setPage(Page::Settings);
    Model model;
    Frame frame{};
    Canvas canvas(frame.data()+1);
    std::strcpy(model.configError,"CONFIG FILE INVALID");
    const auto expectGps = [&](GpsLink state, const char* label) {
        model.gpsLink = state;
        ui.setPage(Page::Survey);
        ui.render(canvas,model,0);
        if (model.gpsFresh && state == GpsLink::Ready) {
            expectPanelLabel(frame,14,173,"GNSS",Classic.text,Classic);
            expectText(frame,92,165,36,"12 SAT",Classic.secondary,Classic.panel);
            expectText(frame,86,177,42,"ACC <1m",Classic.secondary,Classic.panel);
        } else {
            expectText(frame,14,176,115,label,Classic.text,Classic.panel);
            expectText(frame,86,165,42,"",Classic.secondary,Classic.panel);
        }
        ui.setPage(Page::Settings);
        ui.render(canvas,model,0);
        Frame expected{};
        Canvas row(expected.data()+1);
        row.fillRect(88,123,217,16,Classic.panel);
        theme::drawLabel(row,88,123,label,Classic.text);
        sameRegion(frame,expected,88,123,217,16);
        expectMessage(frame,"CONFIG FILE INVALID",Classic);
    };
    expectGps(GpsLink::Starting,"STARTING");
    expectGps(GpsLink::Ready,"WAITING FOR FIX");
    model.gpsFresh = true;
    model.fixSource = FixSource::Gnss;
    model.satellites = 12;
    model.accuracyM = 0.3f;
    expectGps(GpsLink::Ready,"GNSS / 12 SAT");
    expectGps(GpsLink::Retrying,"RETRYING LINK");
    expectGps(GpsLink::TaskFailed,"REBOOT FOR GPS");
    model.configError[0] = '\0';
    std::strcpy(model.uploadStatus,"TIME SYNC AND UPLOAD USE WI-FI");
    ui.render(canvas,model,0);
    expectCaption(frame,"TIME SYNC AND UPLOAD USE WI-FI",Classic);
    // The message strip also distinguishes faults on the light background.
    canvas.setDaylight(true);
    std::strcpy(model.configError,"CONFIG FILE INVALID");
    ui.render(canvas,model,0);
    expectMessage(frame,"CONFIG FILE INVALID",Daylight);
}

static void checkReviewReminder() {
    Ui ui;
    ui.setPage(Page::Journal);
    Model model;
    model.ownerReady = true;
    std::strcpy(model.uploadStatus,"CSV FILES UP TO DATE");
    Frame frame{}, expected{};
    Canvas canvas(frame.data()+1), reference(expected.data()+1);
    for (bool daylight : {false,true}) {
        canvas.setDaylight(daylight);
        reference.setDaylight(daylight);
        for (bool ready : {false,true}) for (bool known : {false,true}) for (unsigned count : {0u,2u}) {
            model.storageReady=ready; model.receiptCountsValid=known; model.reviewFiles=count;
            ui.render(canvas,model,0);
            const auto& p = canvas.palette();
            const bool flagged = ready && known && count;
            reference.fillRect(164,134,148,12,flagged ? p.accent : p.panel);
            if (flagged) reference.text(171,136,"CHECK WIGLE HISTORY",p.onAccent);
            sameRegion(frame,expected,164,134,148,12);
            assert(canvas.readPixel(156, 140) == p.background);
            if (ready) expectCaption(frame,model.uploadStatus,canvas.palette());
        }
    }
}

static void checkBandShare() {
    Frame frame{};
    Canvas canvas(frame.data()+1);
    Ui ui;
    Model m;
    m.journalCountsValid = true;
    m.reducedMotion = true;
    for (bool daylight : {false,true}) {
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        const auto check = [&](uint32_t low, uint32_t high, int split) {
            m.networks24 = low;
            m.networks5 = high;
            ui.render(canvas,m,0);
            for (int i=0; i<144; ++i) {
                assert(canvas.readPixel(14+i,89) == (i<split ? p.accent : p.secondary));
                const bool hollowEdge = i == split || i == 143;
                assert(canvas.readPixel(14+i,90) == (i<split ? p.accent : hollowEdge ? p.secondary : p.panel));
            }
        };
        check(3,1,108);
        check(0,1,0);
        check(1,0,144);
        check(1,UINT32_MAX,1);
        check(UINT32_MAX,1,143);
        check(UINT32_MAX,UINT32_MAX,72);
        expectGrouped(frame,14,65,2,{"8","589","934","590"},p.text,p);
        expectGrouped(frame,92,96,1,{"4","294","967","295"},p.text,p);
        expectGrouped(frame,92,112,1,{"4","294","967","295"},p.text,p);
        check(9999999,1,143);
        expectGrouped(frame,66,93,2,{"9","999","999"},p.text,p);
        expectText(frame,146,109,12,"1",p.text,p.panel,2);
        check(10000000,1,143);
        expectGrouped(frame,106,96,1,{"10","000","000"},p.text,p);
        expectText(frame,152,112,6,"1",p.text,p.panel);
        m.journalCountsValid = false;
        ui.render(canvas,m,0);
        assert(canvas.readPixel(14,89)==p.panel && canvas.readPixel(14,90)==p.edge);
        m.journalCountsValid = true;
        m.networks24 = m.networks5 = 0;
        ui.render(canvas,m,0);
        expectText(frame,14,65,84,"0",p.text,p.panel,3);
        assert(canvas.readPixel(14,89)==p.panel && canvas.readPixel(14,90)==p.edge);
    }
}

// The channel readout is a reading on every unit. The way into the instrument is the
// mode key's, so nothing in the action row leads there.
static void checkChannelReadout() {
    Frame frame{};
    Canvas canvas(frame.data()+1);
    Ui ui;
    Model m;
    m.ownerReady=m.radioReady=m.storageReady=m.journalCountsValid=true;
    m.scanning=true; m.activity=Activity::Surveying;
    m.scanChannel=m.channelIndex=m.channelCount=255;
    for (bool daylight : {false,true}) for (bool installed : {false,true}) {
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        m.spectrumInstalled=installed;
        m.activity=Activity::Surveying;
        ui.render(canvas,m,0);
        expectText(frame,148,167,30,"SCAN",p.secondary,p.panel);
        expectText(frame,182,167,42,"255/255",p.secondary,p.panel);
        expectPanelLabel(frame,148,178,"CH 255",p.text,p);
        for (int y=164; y<196; ++y) {
            assert(canvas.readPixel(133,y)==p.panel && canvas.readPixel(134,y)==p.background);
            assert(canvas.readPixel(141,y)==p.background && canvas.readPixel(142,y)==p.panel);
            assert(canvas.readPixel(229,y)==p.panel && canvas.readPixel(230,y)==p.background);
        }
        assert(ui.touch(154,180,m)==Action::None && !ui.asking() && !ui.choosingMode());
        assert(ui.touch(231,180,m)==Action::None && ui.touch(232,180,m)==Action::PauseResume);
        m.activity=Activity::Paused;
        ui.render(canvas,m,0);
        expectPanelLabel(frame,148,178,"--",p.muted,p);
        expectText(frame,182,167,42,"",p.secondary,p.panel);
        assert(ui.touch(232,180,m)==Action::PauseResume);
        m.activity=Activity::Surveying;
        m.uploadBusy=true;
        ui.render(canvas,m,0);
        expectPanelLabel(frame,148,178,"--",p.muted,p);
        expectText(frame,182,167,42,"",p.secondary,p.panel);
        m.uploadBusy=false;
        m.channelIndex=0;
        ui.render(canvas,m,0);
        expectPanelLabel(frame,148,178,"--",p.muted,p);
        expectText(frame,182,167,42,"",p.secondary,p.panel);
        m.channelIndex=255;
    }
}

static void checkSurveyStatus() {
    Frame frame{}, expected{};
    Canvas canvas(frame.data()+1), reference(expected.data()+1);
    Ui ui;
    for (bool daylight : {false,true}) {
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        Model m;
        m.reducedMotion = m.noticeVisible = true;
        std::strcpy(m.status,"SETTINGS UPDATED");
        const auto check = [&](Activity activity, const char* heading, const char* value,
                               theme::ActivityMark mark, const char* log, uint16_t logInk) {
            m.activity = activity;
            for (Page page : {Page::Journal, Page::Settings, Page::Survey}) {
                ui.setPage(page);
                ui.render(canvas,m,0);
                const int x = page == Page::Survey ? 82 : 152;
                expectText(frame,x+16,22,92,heading,p.secondary,p.panel);
                expectPanelLabel(frame,x+6,31,value,p.text,p);
                reference.clear(p.panel);
                theme::drawActivityMark(reference,x+6,22,mark,p.accent);
                sameRegion(frame,expected,x+6,22,7,7);
            }
            expectText(frame,204,22,54,"SD LOG",p.secondary,p.panel);
            expectText(frame,204,35,54,log,logInk,p.panel);
            assert(canvas.readPixel(193,33)==p.panel && canvas.readPixel(194,33)==p.background);
            assert(canvas.readPixel(197,33)==p.background && canvas.readPixel(198,33)==p.panel);
            if (activity != Activity::Synchronizing && !m.uploadBusy) expectMessage(frame,m.status,p);
        };
        using Mark = theme::ActivityMark;
        check(Activity::Starting,"SURVEY","STARTING",Mark::Idle,"--",p.muted);
        check(Activity::RadioError,"SURVEY","STOPPED",Mark::Idle,"--",p.muted);
        m.ownerReady = m.radioReady = m.scanning = true;
        check(Activity::Surveying,"SURVEY","SCANNING",Mark::Running,"OFFLINE",p.accent);
        m.storageReady = true;
        check(Activity::Surveying,"SURVEY","SCANNING",Mark::Running,"RECORDING",p.text);
        m.commandPending = true;
        check(Activity::Surveying,"COMMAND PENDING","SCANNING",Mark::Running,"READY",p.text);
        check(Activity::Paused,"COMMAND PENDING","PAUSED",Mark::Paused,"IDLE",p.text);
        check(Activity::Exporting,"SURVEY HELD","EXPORTING",Mark::Paused,"IDLE",p.text);
        check(Activity::Saving,"SURVEY HELD","SAVING",Mark::Paused,"IDLE",p.text);
        check(Activity::Synchronizing,"SURVEY HELD","SYNCING",Mark::Paused,"IDLE",p.text);
        m.commandPending = false;
        m.uploadBusy = true;
        check(Activity::Surveying,"SURVEY HELD","SYNCING",Mark::Paused,"IDLE",p.text);
        m.uploadBusy = false;
        check(Activity::Paused,"SURVEY","PAUSED",Mark::Paused,"IDLE",p.text);
        check(Activity::Retrying,"SURVEY","RETRYING",Mark::Idle,"IDLE",p.text);
        check(Activity::RadioError,"RADIO FAULT","STOPPED",Mark::Idle,"IDLE",p.text);
        m.scanning = false;
        check(Activity::Surveying,"SURVEY","WAITING",Mark::Idle,"IDLE",p.text);
        m.noticeVisible = false;
        ui.render(canvas,m,0);
        expectCaption(frame,"WAITING FOR SCAN",p);

        // A previous upload result can outlive a transfer. Every tab identifies the
        // current work until the survey resumes, then AAR and COMMS show results again.
        std::strcpy(m.uploadStatus,"UPLOAD UNKNOWN / CHECK ACCOUNT");
        m.commandPending = true;
        for (auto page : {Page::Survey, Page::Avatar, Page::Journal, Page::Settings}) {
            ui.setPage(page);
            m.activity = Activity::Exporting;
            m.pendingAction = Action::Export;
            ui.render(canvas,m,0);
            expectCaption(frame,"EXPORTING CSV / SURVEY HELD",p);
            m.pendingAction = Action::Sync;
            ui.render(canvas,m,0);
            expectCaption(frame,"PREPARING CSV FOR SYNC / SURVEY HELD",p);
            m.activity = Activity::Saving;
            m.pendingAction = Action::SaveConfig;
            ui.render(canvas,m,0);
            expectCaption(frame,"SAVING CHANGES / SURVEY HELD",p);
        }
        std::strcpy(m.configError,"CONFIG FILE INVALID");
        ui.render(canvas,m,0);
        expectMessage(frame,m.configError,p);
        m.configError[0] = '\0';
        m.commandPending = false;
        m.pendingAction = Action::None;
        m.activity = Activity::Surveying;
        for (auto page : {Page::Journal, Page::Settings}) {
            ui.setPage(page);
            ui.render(canvas,m,0);
            expectCaption(frame,m.uploadStatus,p);
        }
    }
}

// The mode key in the heading row's corner and the rows of the sheet it raises.
constexpr int KeyX = 292, KeyY = 33, ModeRowX = 160, WardriveRowY = 112, VisionRowY = 147, SpectrumRowY = 182, FpvRowY = 217;
static Action pickMode(Ui& ui, const Model& m, int rowY) {
    assert(!ui.choosingMode());
    assert(ui.touch(KeyX,KeyY,m)==Action::None && ui.choosingMode());
    return ui.touch(ModeRowX,rowY,m);
}

// One key leads to the other modes from every tab. It stands in the heading row's corner,
// and its sheet has a row for each mode with WARDRIVE filled.
static void checkModeSheet() {
    Model m;
    m.ownerReady=m.radioReady=m.storageReady=m.journalCountsValid=m.spectrumInstalled=true;
    m.scanning=true; m.activity=Activity::Surveying;
    // A still companion makes two frames of one moment comparable.
    m.reducedMotion=true;
    const char* const tabs[] = {"RECON","WARHOG","AAR LOG","COMMS"};
    for (bool daylight : {false,true}) {
        for (int tab=0; tab<4; ++tab) {
            Ui ui;
            ui.setPage(static_cast<Page>(tab));
            Frame frame{}, page{};
            Canvas canvas(frame.data()+1), beneath(page.data()+1);
            canvas.setDaylight(daylight);
            beneath.setDaylight(daylight);
            const auto& p = canvas.palette();
            ui.render(canvas,m,2100);
            // The shared MODE key keeps eight clear columns on either side.
            Frame expected{};
            Canvas reference(expected.data()+1);
            reference.setDaylight(daylight);
            reference.clear();
            ModeMenu{}.drawKey(reference);
            sameRegion(frame,expected,264,18,56,31);
            // What the heading row reads out ends eight columns short of the key.
            int readingX = 264-36;
            if (tab == int(Page::Survey)) {
                expectPanelLabel(frame,88,31,"SCANNING",p.text,p);
                readingX = 82;
            } else if (tab==1) expectText(frame,readingX,30,36,"TOUR 1",p.secondary,p.background);
            else {
                expectPanelLabel(frame,158,31,"SCANNING",p.text,p);
                readingX = 152;
            }
            // Only WARHOG adds an action between its title and its reading.
            if (tab == int(Page::Avatar)) theme::drawButton(reference,108,18,80,30,"CARE",true,false);
            const int afterTitle = 18 + theme::labelWidth(tabs[tab]);
            sameRegion(frame, expected, afterTitle, 19, readingX - afterTitle, 29);

            // A tap on the key raises the sheet over the page as it stands.
            ui.render(beneath,m,2100);
            const Frame before = page;
            assert(!ui.choosingMode());
            assert(ui.touch(KeyX,KeyY,m)==Action::None && ui.choosingMode() && !ui.asking());
            ui.render(canvas,m,2100);
            ModeRow rows[ModeCount];
            surveyModes(m,Mode::Wardrive,rows);
            ModeMenu sheet;
            assert(sheet.touch(KeyX,KeyY,Mode::Wardrive,rows)==ModeMenu::Pick::Taken);
            sheet.render(beneath,Mode::Wardrive,rows);
            assert(frame == page && frame != before);
            assert(canvas.readPixel(12,WardriveRowY)==p.accent && canvas.readPixel(12,VisionRowY)==p.panel);
            assert(canvas.readPixel(12,SpectrumRowY)==p.panel && canvas.readPixel(276,KeyY)==p.accent);
            if (tab==0) {
                // The page goes on under the sheet: a changed reading shows in its shaded part.
                Model later = m;
                later.battery.percent = 75;
                later.battery.millivolts = 3990;
                ui.render(canvas,later,2100);
                assert(frame != page);
                sameRegion(frame,page,0,ModeMenu::Top,Width,Height-ModeMenu::Top);
            }
            // Nothing else answers: the tabs under the sheet, his window above it, the
            // heading row beside the key, or the sheet's own margins and the gaps between
            // its rows.
            const std::pair<int,int> inert[] = {{240,90},{40,238},{200,238},{300,238},{160,34},{160,129},{4,150},{275,164},{275,199}};
            for (auto [x,y] : inert) {
                assert(ui.touch(x,y,m)==Action::None);
                assert(ui.choosingMode() && ui.page()==static_cast<Page>(tab));
            }
            // The filled row changes nothing and gives the page back as it was.
            assert(ui.touch(ModeRowX,WardriveRowY,m)==Action::None && !ui.choosingMode());
            ui.render(canvas,m,2100);
            assert(frame == before);
            // So does a second tap on the key.
            assert(ui.touch(KeyX,KeyY,m)==Action::None && ui.choosingMode());
            assert(ui.touch(KeyX,KeyY,m)==Action::None && !ui.choosingMode());
            ui.render(canvas,m,2100);
            assert(frame == before);
            // With the sheet away its rows' places belong to the page again.
            if (tab==0) assert(ui.touch(275,180,m)==Action::PauseResume);
            assert(ui.touch(ModeRowX,FpvRowY,m)==Action::None && ui.page()==Page::Journal);
            ui.setPage(static_cast<Page>(tab));
            // VISION opens the target list, once. WARDRIVE on the list's own sheet reads
            // BACK TO RECON, so RECON is the tab left under the list.
            assert(pickMode(ui,m,VisionRowY)==Action::OpenVision && !ui.choosingMode() && !ui.asking());
            assert(ui.page()==Page::Survey);
            ui.setPage(static_cast<Page>(tab));
            // Leaving the tab puts the sheet away.
            assert(ui.touch(KeyX,KeyY,m)==Action::None && ui.choosingMode());
            ui.setPage(Page::Journal);
            assert(!ui.choosingMode());
        }
    }

    // What each row says, and which of them a tap can take. A closed way names what it
    // is waiting for, and the sheet stays up under a tap on it.
    struct Want { const char* vision; bool visionOpen; const char* spectrum; bool spectrumOpen; };
    const auto expect = [](const Model& state, Want want) {
        ModeRow rows[ModeCount];
        surveyModes(state,Mode::Wardrive,rows);
        assert(!std::strcmp(rows[0].line,"LOGS NETWORKS AS YOU MOVE") && rows[0].open);
        assert(!std::strcmp(rows[1].line,want.vision) && rows[1].open==want.visionOpen);
        assert(!std::strcmp(rows[2].line,want.spectrum) && rows[2].open==want.spectrumOpen);
        assert(rows[1].open==actionAvailable(Action::OpenVision,state));
        assert(rows[2].open==actionAvailable(Action::OpenSpectrum,state));
        // From the target list the way back is named and Vision is where the page is.
        ModeRow list[ModeCount];
        surveyModes(state,Mode::Vision,list);
        assert(!std::strcmp(list[0].line,"BACK TO RECON") && list[0].open);
        assert(!std::strcmp(list[1].line,"PLOTS ONE SIGNAL AS YOU MOVE") && list[1].open);
        assert(!std::strcmp(list[2].line,want.spectrum) && list[2].open==want.spectrumOpen);
        for (const ModeRow* set : {rows, list}) {
            for (unsigned i=0; i<ModeCount; ++i) {
                assert(set[i].line && *set[i].line && std::strlen(set[i].line) <= size_t(ModeMenu::LineCells));
                for (const char* ch=set[i].line; *ch; ++ch) assert(!std::islower(static_cast<unsigned char>(*ch)));
            }
        }
        Ui ui;
        const Action vision = pickMode(ui,state,VisionRowY);
        assert(vision==(want.visionOpen ? Action::OpenVision : Action::None));
        assert(ui.choosingMode()==!want.visionOpen && !ui.asking());
        if (!ui.choosingMode()) assert(ui.touch(KeyX,KeyY,state)==Action::None);
        const Action spectrum = ui.touch(ModeRowX,SpectrumRowY,state);
        if (!want.spectrumOpen) assert(spectrum==Action::None && ui.choosingMode() && !ui.asking());
        else if (spectrumAsks(state)) assert(spectrum==Action::None && ui.asking() && !ui.choosingMode());
        else assert(spectrum==Action::OpenSpectrum && !ui.asking() && !ui.choosingMode());
    };
    const char* const pick = "PICK A NETWORK TO PLOT AS YOU MOVE";
    const char* const stops = "SWEEP THE BAND / WARDRIVE STOPS";
    const char* const unlogged = "SWEEP THE BAND / NOTHING IS LOGGED THERE";
    const char* const busy = "BUSY / TRY AGAIN WHEN THE WORK ENDS";
    const char* const loading = "LOADING THE JOURNAL / PLEASE WAIT";
    const char* const absent = "NOT INSTALLED ON THIS UNIT";
    expect(m,{pick,true,stops,true});
    Model state = m;
    state.activity=Activity::Retrying;
    expect(state,{pick,true,stops,true});
    assert(spectrumAsks(m) && spectrumAsks(state));
    state.activity=Activity::Paused; state.scanning=false;
    expect(state,{"RESUME THE SURVEY TO LIST NETWORKS",false,unlogged,true});
    assert(!spectrumAsks(state));
    state.activity=Activity::RadioError; state.radioReady=false;
    expect(state,{"RADIO NOT READY",false,unlogged,true});
    state.activity=Activity::Starting;
    expect(state,{"RADIO NOT READY",false,unlogged,true});
    state = m; state.spectrumInstalled=false;
    expect(state,{pick,true,absent,false});
    state = m; state.ownerReady=false;
    expect(state,{loading,false,loading,false});
    state.spectrumInstalled=false;
    expect(state,{loading,false,absent,false});
    state = m; state.commandPending=true;
    expect(state,{busy,false,busy,false});
    state = m; state.uploadBusy=true;
    expect(state,{busy,false,busy,false});
    for (Activity held : {Activity::Exporting,Activity::Synchronizing,Activity::Saving}) {
        state = m; state.activity=held;
        expect(state,{busy,false,busy,false});
        state.spectrumInstalled=false;
        expect(state,{busy,false,absent,false});
    }

    // A closed row is drawn with broken edges and muted lettering, in its own words.
    Ui ui;
    Frame frame{};
    Canvas canvas(frame.data()+1);
    state = m; state.activity=Activity::Paused; state.scanning=false; state.spectrumInstalled=false;
    assert(ui.touch(KeyX,KeyY,state)==Action::None);
    ui.render(canvas,state,0);
    expectText(frame,18,131+22,276,"RESUME THE SURVEY TO LIST NETWORKS",Classic.muted,Classic.background);
    expectText(frame,18,166+22,276,"NOT INSTALLED ON THIS UNIT",Classic.muted,Classic.background);
    expectText(frame,18,96+22,252,"LOGS NETWORKS AS YOU MOVE",Classic.onAccent,Classic.accent);
    assert(canvas.readPixel(12,VisionRowY)==Classic.background && canvas.readPixel(12,SpectrumRowY)==Classic.background);
    // The ways open again as their cause clears, under a sheet that stayed up.
    ui.render(canvas,m,0);
    expectText(frame,18,131+22,276,pick,Classic.secondary,Classic.panel);
    assert(ui.touch(ModeRowX,VisionRowY,m)==Action::OpenVision);

    // A page that takes the place of the tabs has its own footer and no key.
    ui.setPage(Page::Avatar);
    assert(ui.touch(40,180,m)==Action::None); // RECORD
    assert(ui.touch(KeyX,KeyY,m)==Action::None && !ui.choosingMode());
    assert(ui.touch(40,215,m)==Action::None); // TO WARHOG
    assert(ui.touch(KeyX,KeyY,m)==Action::None && ui.choosingMode());
}

// SPECTRUM restarts the unit into an image that runs no survey. A running survey is
// asked about first, on the shared question sheet.
static void checkSpectrumQuestion() {
    Model m;
    m.ownerReady=m.radioReady=m.storageReady=m.journalCountsValid=m.spectrumInstalled=true;
    m.scanning=true; m.activity=Activity::Surveying;
    {
        Ui viewer;
        assert(pickMode(viewer,m,FpvRowY)==Action::None && viewer.choosingMode());
        m.fpvInstalled=true;
        assert(viewer.touch(ModeRowX,FpvRowY,m)==Action::None && viewer.asking());
        m.uploadBusy=true;
        assert(viewer.touch(240,215,m)==Action::None && viewer.asking());
        m.uploadBusy=false;
        assert(viewer.touch(40,215,m)==Action::None && !viewer.asking());
        assert(pickMode(viewer,m,FpvRowY)==Action::None && viewer.asking());
        assert(viewer.touch(240,215,m)==Action::OpenFpv);
        m.activity=Activity::Paused;
        assert(pickMode(viewer,m,FpvRowY)==Action::OpenFpv && !viewer.asking());
        m.activity=Activity::Surveying;
    }
    // A still companion makes two frames of one moment comparable.
    m.reducedMotion=true;
    for (bool daylight : {false, true}) {
        Ui ui;
        Frame frame{}, page{};
        Canvas canvas(frame.data()+1), beneath(page.data()+1);
        canvas.setDaylight(daylight);
        beneath.setDaylight(daylight);
        const auto& p = canvas.palette();
        ui.render(beneath,m,2100);
        const Frame before = page;
        assert(!ui.asking());
        assert(pickMode(ui,m,SpectrumRowY)==Action::None && ui.asking() && !ui.choosingMode());
        // The frame is RECON as it stands, with the sheet drawn over it.
        ui.render(canvas,m,2100);
        Modal sheet;
        sheet.ask(questions::OpenSpectrum);
        sheet.render(beneath);
        assert(frame == page && frame != before);
        assert(canvas.readPixel(8+4,196+20) == p.accent);
        // The page goes on under the sheet: a changed reading shows in its shaded part.
        Model later = m;
        later.networks24 = 77;
        ui.render(canvas,later,2100);
        assert(frame != page);
        sameRegion(frame,page,0,sheet.top(),Width,Height-sheet.top());

        // Nothing on the page answers: not the mode key that led here, the channel
        // readout, PAUSE, his window, the gutter between the answers or the tabs under them.
        const std::pair<int,int> inert[] = {{KeyX,KeyY},{154,180},{275,180},{240,90},{160,215},{40,238},{200,238},{300,195}};
        for (auto [x,y] : inert) {
            assert(ui.touch(x,y,m)==Action::None);
            assert(ui.asking() && !ui.choosingMode() && ui.page()==Page::Survey);
        }
        // The filled answer changes nothing and gives the page back as it was.
        assert(ui.touch(40,215,m)==Action::None && !ui.asking() && ui.page()==Page::Survey);
        ui.render(canvas,m,2100);
        assert(frame == before);
        assert(ui.touch(275,180,m)==Action::PauseResume);
        // The outlined answer issues the action, once.
        assert(pickMode(ui,m,SpectrumRowY)==Action::None && ui.asking());
        assert(ui.touch(240,215,m)==Action::OpenSpectrum && !ui.asking());
        // With the sheet gone the same place is a tab again.
        assert(ui.touch(240,215,m)==Action::None && ui.page()==Page::Settings);
        ui.setPage(Page::Survey);

        // Work that starts by itself while the sheet is up holds the way ahead, and the
        // answer is taken again once it is done.
        assert(pickMode(ui,m,SpectrumRowY)==Action::None && ui.asking());
        Model busy = m;
        busy.commandPending = true;
        busy.activity = Activity::Exporting;
        ui.render(canvas,busy,2100);
        assert(canvas.readPixel(164+4,196+20) == p.background);
        // The page's EXPORTING is under the shade, so the sheet says it beside its heading.
        expectText(frame,312-54,sheet.top()+14,54,"EXPORTING",p.secondary,p.background);
        assert(ui.touch(240,215,busy)==Action::None && ui.asking());
        ui.render(canvas,m,2100);
        assert(canvas.readPixel(164+4,196+20) == p.panel);
        expectText(frame,312-54,sheet.top()+14,54,"",p.secondary,p.background);
        assert(ui.touch(240,215,m)==Action::OpenSpectrum);

        // Leaving the page withdraws the question.
        assert(pickMode(ui,m,SpectrumRowY)==Action::None && ui.asking());
        ui.setPage(Page::Journal);
        assert(!ui.asking());
        ui.setPage(Page::Survey);
        assert(!ui.asking());
    }
    // Only a survey that is running has anything to lose. A failed dwell that retries
    // counts as running. A paused or stopped survey opens the instrument at once.
    Ui ui;
    for (Activity running : {Activity::Surveying, Activity::Retrying}) {
        m.activity = running;
        assert(pickMode(ui,m,SpectrumRowY)==Action::None && ui.asking());
        assert(ui.touch(40,215,m)==Action::None && !ui.asking());
    }
    m.activity = Activity::Paused; m.scanning = false;
    assert(pickMode(ui,m,SpectrumRowY)==Action::OpenSpectrum && !ui.asking());
    m.activity = Activity::RadioError; m.radioReady = false;
    assert(pickMode(ui,m,SpectrumRowY)==Action::OpenSpectrum && !ui.asking());
    // The key is on every tab, and the question is the same from each.
    m.activity = Activity::Surveying; m.radioReady = m.scanning = true;
    for (Page tab : {Page::Avatar, Page::Journal, Page::Settings}) {
        ui.setPage(tab);
        assert(pickMode(ui,m,SpectrumRowY)==Action::None && ui.asking() && ui.page()==tab);
        assert(ui.touch(240,215,m)==Action::OpenSpectrum && !ui.asking() && ui.page()==tab);
    }
}
static void checkSyncControl() {
    Frame actual{}, expected{};
    Canvas canvas(actual.data()+1), reference(expected.data()+1);
    Model m;
    Ui ui;
    m.ownerReady = m.radioReady = true;
    const auto check = [&](const char* label, Action action) {
        for (Page page : {Page::Journal, Page::Settings}) {
            ui.setPage(page);
            ui.render(canvas, m, 0);
            theme::drawButton(reference,164,164,148,32,label,true,page==Page::Journal || !m.wifiConfigured);
            sameRegion(actual,expected,164,164,148,32);
            assert(ui.touch(240,180,m)==action);
        }
    };
    check("ADD WI-FI", Action::AddWifi);
    m.wifiConfigured = true;
    m.storageReady = true;
    check("SYNC TIME", Action::Sync);
    m.wigleConfigured = true;
    check("SYNC WIGLE", Action::Sync);
    m.storageReady = false;
    check("SYNC TIME", Action::Sync);

    ui.setPage(Page::Journal);
    m.storageReady = true;
    for (bool daylight : {false, true}) {
        canvas.setDaylight(daylight);
        reference.setDaylight(daylight);
        for (bool radioReady : {false, true}) {
            m.radioReady = radioReady;
            m.activity = radioReady ? Activity::Surveying : Activity::RadioError;
            ui.render(canvas, m, 0);
            reference.clear();
            theme::drawButton(reference,8,164,148,32,"EXPORT CSV",true,!radioReady);
            theme::drawButton(reference,164,164,148,32,"SYNC WIGLE",radioReady,true);
            sameRegion(actual,expected,8,164,304,32);
            assert(ui.touch(40,180,m) == Action::Export);
            assert(ui.touch(240,180,m) == (radioReady ? Action::Sync : Action::None));
        }
    }
}

struct CompanionWindow {
    Page page;
    int x, y, w, h, plate;
};
// The frame of each window. The companion page adds a nameplate below the scene.
constexpr CompanionWindow CompanionWindows[] = {{Page::Survey,168,52,144,85,0}, {Page::Avatar,8,50,304,96,12}};

// Both pages frame the sergeant's window. With motion reduced he stands still in the middle
// of it, drawn in the look's ink on the page background of either scheme.
static void checkCompanionWindows() {
    // Body, rose, ice, gold, green and violet in the original RGB565 artwork.
    constexpr uint16_t original[] = {0xF92A,0xFC30,0x6E5F,0xFEA0,0x77EC,0xC39F};
    const auto& p = Daylight.pig;
    const uint16_t daylightInks[] = {p.body,p.rose,p.ice,p.gold,p.green,p.violet};
    for (int ink=0; ink<6; ++ink) {
        assert(daylightInks[ink]!=Black && daylightInks[ink]!=Pink);
        assert(contrast(original[ink],Classic.background)>=4.5 && contrast(daylightInks[ink],Daylight.background)>=4.5);
    }
    // The palette still carries a paper pair. The window itself is a restyle ramp:
    // letters on the first step, and the frame against the page background.
    assert(contrast(Classic.paperInk,Classic.paper)>=7.0 && contrast(Daylight.paperInk,Daylight.paper)>=7.0);
    for (bool daylight : {false, true}) {
        const Palette& p = daylight ? Daylight : Classic;
        for (uint32_t hue = 0; hue < 6 * 360; hue += 360) {
            const uint16_t fg = restyleInk(p.pig, 5, hue);
            assert(contrast(fg, p.background) >= 4.5);
            assert(contrast(fg, windowShade(p, fg, WindowSheet)) >= 4.5);
            assert(contrast(windowShade(p, fg, WindowFrame), p.background) >= 3.0);
        }
    }
    constexpr int inkByLook[] = {0,1,2,3,0,0,0,0};
    Frame dark{}, light{};
    Canvas classic(dark.data()+1), daylight(light.data()+1);
    Ui ui;
    Model model;
    model.journalCountsValid=true;
    model.reducedMotion=true;
    for (const auto& window : CompanionWindows) {
        ui.setPage(window.page);
        daylight.setDaylight(true);
        const int sx=window.x+1, sy=window.y+1, sw=window.w-2, sh=window.h-2-window.plate;
        std::array<int,8> painted{};
        for (uint8_t look=0; look<8; ++look) {
            model.selectedCosmetic=look;
            ui.render(classic,model,200);
            ui.render(daylight,model,200);
            const uint16_t darkFrame = windowShade(Classic, restyleInk(Classic.pig, look, 0), WindowFrame);
            const uint16_t lightFrame = windowShade(Daylight, restyleInk(Daylight.pig, look, 0), WindowFrame);
            for (int x=window.x; x<window.x+window.w; ++x) {
                for (int y : {window.y, window.y+window.h-1})
                    assert(classic.readPixel(x,y)==darkFrame && daylight.readPixel(x,y)==lightFrame);
            }
            for (int y=window.y; y<window.y+window.h; ++y) {
                for (int x : {window.x, window.x+window.w-1})
                    assert(classic.readPixel(x,y)==darkFrame && daylight.readPixel(x,y)==lightFrame);
            }
            const uint16_t ink=original[inkByLook[look]], lightInk=daylightInks[inkByLook[look]];
            for (int y=sy; y<sy+sh; ++y) {
                for (int x=sx; x<sx+sw; ++x) {
                    const auto darkPixel=classic.readPixel(x,y), lightPixel=daylight.readPixel(x,y);
                    // Both schemes paint the same pixels.
                    assert((darkPixel==Classic.background)==(lightPixel==Daylight.background));
                    assert((darkPixel==ink)==(lightPixel==lightInk));
                    painted[look]+=darkPixel==ink;
                }
            }
            // About 2,300 pixels of pig at two pixels to the block.
            assert(painted[look]>1800 && painted[look]<4200);
        }
        // Headwear adds to the plain pig: the fedora, the three stars, then the wings as well.
        assert(painted[4]>painted[0] && painted[6]>painted[0] && painted[7]>painted[6]);
        // HYPE holds its first ink while motion is reduced.
        assert(painted[5]==painted[0]);
        // Switch the same populated framebuffer back to Classic; every pixel must repaint.
        daylight.setDaylight(false);
        ui.render(daylight,model,200);
        sameRegion(light,dark,window.x,window.y,window.w,window.h);
    }
    // The nameplate carries rank, level and progress.
    model.level=42; model.levelPercent=63;
    std::strcpy(model.title,"SIGNAL SGT");
    ui.setPage(Page::Avatar);
    ui.render(classic,model,200);
    expectText(dark,14,135,150,"SIGNAL SGT",Classic.text,Classic.panel);
    expectText(dark,170,135,30,"LV 42",Classic.accent,Classic.panel);
    expectText(dark,288,135,18,"63%",Classic.text,Classic.panel);
    assert(classic.readPixel(206,136)==Classic.edge && classic.readPixel(248,138)==Classic.accent);
    assert(classic.readPixel(249,138)==Classic.panel && classic.readPixel(275,141)==Classic.edge);
    std::memset(model.title,'W',sizeof(model.title)-1); model.title[sizeof(model.title)-1]=0;
    model.level=100; model.levelPercent=100;
    ui.render(classic,model,200);
    expectText(dark,14,135,150,model.title,Classic.text,Classic.panel); // The longest rank clears the level.
    expectText(dark,164,135,36,"LV 100",Classic.accent,Classic.panel);
    expectText(dark,282,135,24,"100%",Classic.text,Classic.panel);
}

// A new restyle recolors the frame and the world inside it. The page around the frame,
// and the companion nameplate, stay on the page palette. HYPE's clock does the same.
static void checkRestyleStaysInTheFrame() {
    Frame frame{};
    Canvas canvas(frame.data()+1);
    Model model;
    model.ownerReady = model.journalCountsValid = model.storageReady = true;
    model.reducedMotion = true;
    model.level = 4;
    model.levelPercent = 40;
    std::strcpy(model.title, "SIGNAL SGT");
    for (const auto& window : CompanionWindows) {
        Ui ui;
        ui.setPage(window.page);
        model.selectedCosmetic = 0;
        ui.render(canvas, model, 2000);
        const auto classic = frame;
        model.selectedCosmetic = 3;
        ui.render(canvas, model, 2000);
        unsigned inside = 0;
        for (int y = 0; y < Height; ++y) for (int x = 0; x < Width; ++x) {
            const bool in = x >= window.x && y >= window.y && x < window.x + window.w && y < window.y + window.h;
            // The RESTYLE button names the look. It is the control, not the window.
            const bool restyleButton = window.page == Page::Avatar && x >= 112 && x < 208 && y >= 164 && y < 196;
            if (!in && !restyleButton)
                assert(frame[1 + y * Width + x] == classic[1 + y * Width + x]);
            else if (in) inside += frame[1 + y * Width + x] != classic[1 + y * Width + x];
        }
        assert(inside > 100);
        assert(canvas.readPixel(window.x, window.y) == windowShade(Classic, Classic.pig.gold, WindowFrame));
        if (window.plate)
            expectText(frame, 14, 135, 150, "SIGNAL SGT", Classic.text, Classic.panel);
    }
    Ui ui;
    ui.setPage(Page::Survey);
    model.reducedMotion = false;
    model.selectedCosmetic = 5;
    model.activity = Activity::Surveying;
    model.scanning = model.radioReady = true;
    ui.render(canvas, model, 2000);
    const auto held = frame;
    ui.render(canvas, model, 2360);
    const auto& window = CompanionWindows[0];
    unsigned inside = 0;
    for (int y = 0; y < Height; ++y) for (int x = 0; x < Width; ++x) {
        const bool in = x >= window.x && y >= window.y && x < window.x + window.w && y < window.y + window.h;
        if (!in) assert(frame[1 + y * Width + x] == held[1 + y * Width + x]);
        else inside += frame[1 + y * Width + x] != held[1 + y * Width + x];
    }
    assert(inside > 50);
}

// Whatever he does, the rest of the page is untouched and a tap on his window is only a poke.
static void checkCompanionStaysInWindow() {
    Frame frame{};
    frame.front()=frame.back()=0xBEEF;
    Canvas canvas(frame.data()+1);
    Model model;
    model.ownerReady=model.radioReady=model.storageReady=model.journalCountsValid=model.scanning=true;
    model.activity=Activity::Surveying;
    for (const auto& window : CompanionWindows) {
        Ui ui;
        ui.setPage(window.page);
        const int sx=window.x+1, sy=window.y+1, sw=window.w-2, sh=window.h-2-window.plate;
        ui.render(canvas,model,0);
        const auto first=frame;
        unsigned changed=0;
        for (uint32_t now=40; now<45000; now+=40) {
            if (now%5000==3000) {
                assert(ui.touch(window.x+window.w/2,window.y+window.h/2,model)==Action::None);
                const auto gag=ui.sarge().gag();
                assert(gag==sarge::Gag::PokeHappy || gag==sarge::Gag::PokeStartled || gag==sarge::Gag::PokeAnnoyed ||
                       gag==sarge::Gag::Hide);
            }
            const auto before=frame;
            ui.render(canvas,model,now);
            changed+=frame!=before;
            for (int y=0; y<Height; ++y) {
                for (int x=0; x<Width; ++x) {
                    const bool scene=x>=sx && x<sx+sw && y>=sy && y<sy+sh;
                    if (!scene) assert(frame[1+y*Width+x]==first[1+y*Width+x]);
                }
            }
        }
        assert(changed>500); // He is in motion more often than not.
        assert(frame.front()==0xBEEF && frame.back()==0xBEEF);
    }
}

static void checkServiceRecord() {
    constexpr const char* names[] = {
        "FIRST CONTACT", "TEN ON FILE", "CENTURION", "1K FIELD NOTES", "5K PAPER TRAIL",
        "5 GHZ SCOUT", "DUAL BAND", "MAP DETAIL", "FUSED FIX", "HIDDEN SSID",
        "WPA3 SPOTTER", "LEVEL 100", "RE-ENLISTED"
    };
    // How each is earned, as lettered: in capitals like every line of explanation on the
    // panel, with a unit in its own case.
    constexpr const char* requirements[][3] = {
        {"LOG YOUR FIRST NETWORK."},
        {"LOG 10 DIFFERENT", "NETWORKS."},
        {"LOG 100 DIFFERENT", "NETWORKS."},
        {"LOG 1,000 DIFFERENT", "NETWORKS."},
        {"LOG 5,000 DIFFERENT", "NETWORKS."},
        {"LOG A NEW NETWORK", "ON 5 GHz."},
        {"LOG ONE NEW NETWORK ON", "2.4 GHz AND ANOTHER", "ON 5 GHz."},
        {"MAP 100 DIFFERENT", "NETWORKS WITH A USABLE", "FIX AND VALID UTC."},
        {"LOG A NETWORK WITH A", "USABLE FUSED FIX AND", "VALID UTC."},
        {"LOG A NEW NETWORK", "WITH A HIDDEN SSID."},
        {"LOG A NEW WPA3 OR", "WPA2/WPA3 NETWORK."},
        {"REACH LEVEL 100", "IN ONE TOUR."},
        {"REACH LEVEL 100, THEN", "CONFIRM REINCARNATE."},
    };
    static_assert(sizeof(requirements) / sizeof(requirements[0]) == sizeof(names) / sizeof(names[0]));
    Frame frame{};
    Canvas canvas(frame.data()+1);
    Ui ui;
    Model m;
    for (bool daylight : {false,true}) {
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        ui.setPage(Page::Avatar);
        m.journalCountsValid = true;
        m.achievements = 0;
        assert(ui.touch(40,177,m)==Action::None);
        ui.render(canvas,m,0);
        const auto list = frame;
        // The title and earned state share the award's surface, down to the row gutter.
        assert(canvas.readPixel(100,77)==p.panel && canvas.readPixel(100,84)==p.background);
        for (auto point : {std::array<int,2>{160,80}, {200,84}, {160,43}, {0,220}, {190,216}}) {
            assert(ui.touch(point[0],point[1],m)==Action::None);
            ui.render(canvas,m,0);
            assert(frame==list);
        }
        for (unsigned i=0; i<13; ++i) {
            m.achievements = 0;
            if (i==8) {
                assert(ui.touch(260,216,m)==Action::None); // next
                ui.render(canvas,m,0);
                expectText(frame,166,212,36,"2 OF 2",p.secondary,p.background);
                const auto secondPage = frame;
                assert(ui.touch(200,140,m)==Action::None); // empty slot
                ui.render(canvas,m,0);
                assert(frame==secondPage);
                assert(ui.touch(260,216,m)==Action::None); // previous
                ui.render(canvas,m,0);
                assert(frame==list);
                assert(ui.touch(260,216,m)==Action::None);
            }
            const unsigned slot = i % 8;
            const int x = slot%2 ? 311 : 8;
            const int y = 50 + int(slot/2)*36 + (slot%2 ? 32 : 0);
            assert(ui.touch(x,y,m)==Action::None);
            ui.render(canvas,m,0);
            expectHeading(frame,names[i],daylight);
            expectText(frame,276,30,36,"LOCKED",p.secondary,p.background);
            // A hollow square is locked and a filled one earned, whatever ink the scheme gives them.
            assert(canvas.readPixel(267,31)==p.secondary && canvas.readPixel(269,33)==p.background);
            // A row of double-size lettering for each line of the requirement, and nothing
            // in the rows it does not use.
            for (int row=0; row<3; ++row) {
                const char* line = requirements[i][row];
                expectText(frame,18,95+row*24,286,line ? line : "",p.text,p.background,2);
            }
            m.achievements = uint64_t{1} << i;
            assert(ui.touch(160,210,m)==Action::None); // footer gutter keeps this detail open
            ui.render(canvas,m,0);
            expectText(frame,276,30,36,"EARNED",p.accent,p.background);
            assert(canvas.readPixel(267,31)==p.accent && canvas.readPixel(269,33)==p.accent);
            m.journalCountsValid = false;
            ui.render(canvas,m,0);
            expectText(frame,246,30,66,"UNAVAILABLE",p.secondary,p.background);
            assert(canvas.readPixel(237,31)==p.background && canvas.readPixel(239,33)==p.background);
            m.journalCountsValid = true;
            assert(ui.touch(80,215,m)==Action::None);
            ui.render(canvas,m,0);
            expectHeading(frame,"SERVICE RECORD",daylight);
            expectText(frame,166,212,36,i<8 ? "1 OF 2" : "2 OF 2",p.secondary,p.background);
        }
        assert(ui.touch(40,59,m)==Action::None);
        assert(ui.touch(235,215,m)==Action::None);
        assert(ui.page()==Page::Avatar);
        ui.render(canvas,m,0);
        expectHeading(frame, "WARHOG", daylight, 92); // CARE shares the heading row.
        m.achievements = 0;
        assert(ui.touch(40,177,m)==Action::None);
        ui.render(canvas,m,0);
        assert(frame==list); // entering a fresh record starts at the first page
    }
}

static void batteryCalibrationPage() {
    using Header = BatteryPage::Header;
    assert(BatteryPage::hitHeader(Header::Wardrive, 78, 0)); // The gauge's left edge.
    assert(!BatteryPage::hitHeader(Header::Wardrive, 77, 0)); // Brand
    assert(!BatteryPage::hitHeader(Header::Wardrive, 234, 5)); // UTC
    assert(!BatteryPage::hitHeader(Header::Spectrum, 179, 22)); // Sweep
    assert(BatteryPage::hitHeader(Header::Sweep, 246, 30));
    assert(!BatteryPage::hitHeader(Header::Sweep, 247, 30)); // Recon
    for (bool daylight : {false, true}) {
        BatteryPage page;
        BatteryDetails info;
        page.open();
        assert(!page.touch(220, 214, info)); // No candidate.
        Frame image{};
        image.front() = image.back() = 0xBEEF;
        Canvas c(image.data() + 1);
        c.setDaylight(daylight);
        const auto& p = c.palette();
        const warhog_battery_status_t battery{3900, 65, WARHOG_BATTERY_TREND_FALLING, 90};
        auto expectRowValue = [&](int y, const char* value) {
            Frame expected{};
            Canvas row(expected.data() + 1);
            row.clear(p.panel);
            theme::drawLabel(row, 15, y, value, p.text);
            sameRegion(image, expected, 8, y, 304, 14);
            assert(theme::labelWidth(value) <= 312 - 15);
        };
        auto expectRowHeading = [&](int y, const char* title, const char* detail) {
            Frame expected{};
            Canvas row(expected.data() + 1);
            row.clear(p.panel);
            row.text(15, y, title, p.secondary);
            const int detailX = 305 - int(std::strlen(detail)) * 6;
            assert(15 + int(std::strlen(title)) * 6 + 6 <= detailX);
            row.text(detailX, y, detail, p.secondary);
            sameRegion(image, expected, 8, y, 304, 8);
        };
        auto expectFooter = [&](const char* left, const char* right, bool enabled, bool leftPrimary) {
            Frame expected{};
            Canvas footer(expected.data() + 1);
            footer.setDaylight(daylight);
            footer.clear();
            theme::drawButton(footer, 8, 194, 148, 41, left, true, leftPrimary);
            theme::drawButton(footer, 164, 194, 148, 41, right, enabled, !leftPrimary);
            sameRegion(image, expected, 8, 194, 304, 41);
        };
        // A line of explanation under the rows: in capitals, on the page color, and
        // alone on its rows from its first column to the right margin.
        auto expectLine = [&](int x, int y, const char* line, uint16_t ink) {
            expectText(image, x, y, 312 - x, line, ink, p.background);
        };
        // When to take a run as the pack's profile.
        auto expectAdvice = [&] {
            expectLine(15, 137, "USE THIS RUN IF THE PACK STARTED FULL,", p.text);
            expectLine(15, 152, "ALL POWER CABLES STAYED UNPLUGGED, AND", p.text);
            expectLine(15, 167, "THE UNIT SHUT DOWN ON BATTERY.", p.text);
        };
        page.render(c, info, false, battery, false);
        expectRowValue(143, "--");
        expectFooter("BACK", "REVIEW RUN", false, true);
        expectLine(8, 174, "CSV FILES  /battery/", p.secondary); // A folder as the card names it.
        info.log = BatteryLogState::NoCard;
        page.render(c, info, false, battery, false);
        expectRowValue(67, "SD NOT MOUNTED");
        expectRowValue(143, "--");
        expectText(image, 15, 174, 295, "POWER OFF, CHECK THE SD CARD, THEN RESTART.", p.text, p.panel);
        info.log = BatteryLogState::Error;
        info.save = BatterySave::Saved;
        page.render(c, info, false, battery, false);
        expectText(image, 15, 174, 295, "IF THIS PERSISTS, POWER OFF AND CHECK THE CARD.", p.text, p.panel);
        info.save = BatterySave::None;
        info.log = BatteryLogState::Recording;
        info.recordingId = 99999999;
        info.profileSeconds = 48 * 3600;
        page.render(c, info, false, battery, false);
        expectText(image, 8, 5, 114, "WARDRIVE / BATTERY", p.secondary, p.panel);
        expectText(image, 182, 5, 33, "~65%", p.muted, p.panel);
        expectText(image, 215, 5, 36, "3.90V", p.text, p.panel);
        expectText(image, 251, 5, 61, "~90m LEFT", p.secondary, p.panel);
        expectRowHeading(55, "VOLTAGE LOG", "RUN 99999999");
        expectRowValue(67, "RECORDING TO SD");
        expectRowHeading(93, "RUNTIME PROFILE", "PACK CURVE SAVED");
        expectRowValue(105, "48h 00m");
        expectRowValue(143, "NONE TO REVIEW");
        info.log = BatteryLogState::Waiting;
        const warhog_battery_status_t held{3900, 65, WARHOG_BATTERY_TREND_NO_SAMPLE, -1};
        page.render(c, info, false, held, false);
        expectRowHeading(55, "VOLTAGE LOG", "RUN 99999999");
        expectRowValue(67, "WAITING FOR SAMPLE");
        expectText(image, 251, 5, 61, "V HELD", p.secondary, p.panel);
        info.log = BatteryLogState::Recording;
        page.render(c, info, true, WARHOG_BATTERY_UNKNOWN, true);
        expectText(image, 8, 5, 114, "SPECTRUM / BATTERY", p.secondary, p.panel);
        expectText(image, 215, 5, 36, "-- V", p.text, p.panel);
        expectText(image, 251, 5, 61, "USB HOST", p.secondary, p.panel);
        info.candidateId = 4;
        info.candidateSeconds = 9000;
        info.usingProfile = true;
        page.render(c, info, false, battery, false);
        expectRowHeading(93, "RUNTIME PROFILE", "PACK ETA IN USE");
        expectRowHeading(131, "RUN TO REVIEW", "RUN 00000004");
        expectRowValue(143, "2h 30m");
        expectFooter("BACK", "REVIEW RUN", true, false);
        assert(!page.touch(220, 214, info)); // Review doesn't apply a profile.
        page.render(c, info, false, battery, false);
        expectHeading(image, "REPLACE PROFILE?", daylight);
        expectRowHeading(55, "SELECTED RUNTIME", "RUN 00000004");
        expectRowValue(67, "2h 30m");
        expectRowValue(105, "48h 00m");
        expectAdvice();
        expectFooter("KEEP PROFILE", "REPLACE", true, true);
        assert(!page.touch(60, 214, info) && page.active()); // Cancel returns to details.
        assert(!page.touch(220, 214, info));
        info.candidateId = 5;
        info.candidateSeconds = 3600;
        page.render(c, info, false, battery, false);
        expectHeading(image, "RUN UNAVAILABLE", daylight);
        expectRowValue(67, "00000004");
        expectLine(15, 106, "THIS RUN IS NO LONGER AVAILABLE.", p.text);
        expectLine(15, 124, "GO BACK TO CHECK THE CURRENT LOG.", p.text);
        expectFooter("BACK", "USE RUN", false, true);
        const Frame unavailable = image;
        assert(!page.touch(220, 214, info)); // The disabled button cannot apply or dismiss the review.
        page.render(c, info, false, battery, false);
        assert(image == unavailable);
        assert(!page.touch(60, 214, info) && page.active());
        info.profileSeconds = 0;
        assert(!page.touch(220, 214, info));
        page.render(c, info, false, battery, false);
        expectHeading(image, "USE THIS RUN?", daylight);
        expectRowHeading(55, "SELECTED RUNTIME", "RUN 00000005");
        expectRowValue(67, "1h 00m");
        expectRowValue(105, "GENERIC ESTIMATE");
        expectAdvice();
        expectFooter("CANCEL", "USE RUN", true, false);
        assert(page.touch(220, 214, info) == 5);
        info.save = BatterySave::Pending;
        assert(!page.touch(220, 214, info));
        assert(!page.touch(60, 214, info) && !page.active());
        assert(image.front() == 0xBEEF && image.back() == 0xBEEF);
    }
}

static void checkFieldCare() {
    using warhog::CareAction;
    for (bool daylight : {false, true}) {
        Frame frame{};
        frame.front() = frame.back() = 0xBEEF;
        Canvas canvas(frame.data()+1);
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        Ui ui;
        Model m;
        m.reducedMotion = true;
        ui.setPage(Page::Avatar);
        assert(ui.showsSarge());
        ui.touch(148, 32, m);
        ui.render(canvas, m, 1000);
        expectHeading(frame, "FIELD CARE", daylight);
        expectMessage(frame, "CARE RECORD UNAVAILABLE", p);
        expectText(frame, 282, 56, 24, "--/5", p.muted, p.panel);
        assert(canvas.readPixel(182, 69) == p.panel); // Unavailable has no empty meter.
        for (int x : {202, 300}) assert(canvas.readPixel(x, 210) == p.background);
        assert(ui.showsSarge());
        assert(ui.touch(80,100,m) == Action::None);
        assert(ui.touch(48,180,m) == Action::None);
        assert(ui.touch(148,180,m) == Action::None);
        assert(ui.touch(248,180,m) == Action::None);

        m.careReady = true;
        m.commandPending = true; // Survey commands and SD availability do not own these controls.
        m.care.chow = 1; m.care.spirit = 3; m.care.energy = 2;
        ui.render(canvas, m, 1040);
        expectCaption(frame, "CHOW IS LOWEST / OFFER A RATION", p);
        assert(canvas.readPixel(11, 177) == p.accent && canvas.readPixel(115, 177) == p.panel);
        for (int x : {202, 300}) assert(canvas.readPixel(x, 210) == p.accent);
        expectText(frame, 182, 56, 48, "CHOW", p.text, p.panel);
        expectText(frame, 288, 56, 18, "1/5", p.text, p.panel);
        expectText(frame, 288, 86, 18, "3/5", p.text, p.panel);
        expectText(frame, 288, 116, 18, "2/5", p.text, p.panel);
        m.care.spirit = 0;
        ui.render(canvas, m, 1040);
        expectCaption(frame, "SPIRIT IS LOWEST / PLAY A ROUND", p);
        assert(canvas.readPixel(182, 99) == p.edge); // A measured zero has five outlined cells.
        assert(canvas.readPixel(11, 177) == p.panel && canvas.readPixel(115, 177) == p.accent);
        m.care.spirit = 3;
        assert(ui.touch(148,180,m) == Action::None); // Entering PLAY starts a hunt without spending energy.
        ui.render(canvas, m, 1040);
        expectHeading(frame, "TRUFFLE HUNT", daylight);
        expectCaption(frame, "FIND THE TRUFFLE / PICK A PATCH", p);
        expectText(frame, 114, 210, 198, "A FIND FILLS SPIRIT FOR 1 ENERGY.", p.secondary, p.background);
        expectText(frame, 114, 222, 198, "THE TRUFFLE GOES IN THE TIN.", p.text, p.background);
        assert(ui.showsSarge());
        assert(ui.touch(48,220,m) == Action::None);
        assert(ui.touch(248,180,m) == Action::Nap);
        assert(ui.touch(48,180,m) == Action::Feed);
        const auto beforeFeed = m.care;
        assert(m.care.apply(CareAction::Feed));
        ui.careFinished(CareAction::Feed, beforeFeed, m.care);
        ui.render(canvas, m, 1080);
        expectMessage(frame, "RATION EATEN / +1 BOND", p);
        assert(canvas.readPixel(219, 177) == p.panel); // No new action is urged over a result.
        assert(!ui.sarge().speaking() && ui.touch(48,180,m) == Action::None);
        const auto still = frame;
        ui.render(canvas, m, 1800);
        assert(still == frame);
        ui.render(canvas, m, 5700);
        expectCaption(frame, "ENERGY IS LOWEST / LET HIM NAP", p);
        assert(canvas.readPixel(219, 177) == p.accent);

        assert(ui.touch(148,180,m) == Action::None);
        m.care.energy = 1;
        ui.render(canvas, m, 5740); // Eligibility changed during a hunt.
        expectHeading(frame, "FIELD CARE", daylight);
        expectCaption(frame, "NAP BEFORE PLAY / PLAY NEEDS 2 ENERGY", p);
        assert(ui.touch(148,180,m) == Action::None);
        assert(ui.touch(248,180,m) == Action::Nap);
        m.care.spirit = warhog::CareState::Full;
        assert(ui.touch(148,180,m) == Action::None && ui.careClockRuns());
        m.care.spirit = 0;
        ui.render(canvas, m, 5750);
        expectCaption(frame, "SPIRIT IS LOWEST / SCRATCH HIS EAR", p);
        expectText(frame, 13, 133, 138, "TAP TO SCRATCH HIS EAR", p.onAccent, p.accent);
        m.care.chow = 0; // A ration can meet the equally urgent need right now.
        ui.render(canvas, m, 5760);
        expectCaption(frame, "CHOW IS LOWEST / OFFER A RATION", p);
        m.careCheckpointFailed = true;
        ui.render(canvas, m, 5765);
        expectCareClockTag(frame, p);
        expectCaption(frame, "CHOW IS LOWEST / OFFER A RATION", p);
        m.careCheckpointFailed = false;
        ui.careActionFailed();
        ui.render(canvas, m, 5780);
        expectMessage(frame, "CARE SAVE FAILED / TRY AGAIN", p);
        assert(canvas.readPixel(11, 177) == p.panel);
        assert(ui.touch(248,180,m) == Action::Nap); // Retry is possible.
        m.care.chow = m.care.spirit = 5;
        m.care.energy = 4;
        const auto beforeNap = m.care;
        assert(m.care.apply(CareAction::Nap));
        ui.careFinished(CareAction::Nap, beforeNap, m.care);
        ui.render(canvas, m, 5820);
        expectMessage(frame, "NAP TAKEN", p);
        assert(ui.touch(248,180,m) == Action::None && ui.touch(148,180,m) == Action::None);
        assert(!ui.careClockRuns());
        assert(ui.touch(48,220,m) == Action::None && ui.careClockRuns());
        m.care.spirit = 2;
        Sarge reference;
        reference.seed(6174);
        const int hidden = reference.hideTruffle();
        const int miss = (hidden+1)%3;
        const auto patchX = [](int i) { return 56 + 104*i; };
        ui.sarge().seed(6174);
        assert(ui.touch(148,180,m) == Action::None);
        assert(ui.touch(patchX(miss),180,m) == Action::None);
        ui.render(canvas, m, 5840);
        expectCaption(frame, miss < hidden ? "EMPTY / SARGE SNIFFS TO THE RIGHT" :
                                             "EMPTY / SARGE SNIFFS TO THE LEFT", p);
        expectText(frame, patchX(miss)-15, 186, 30, "EMPTY", p.muted, p.background);
        assert(ui.touch(patchX(miss),180,m) == Action::None);
        assert(ui.touch(patchX(hidden),180,m) == Action::Play);
        ui.careActionFailed();
        ui.render(canvas, m, 5850);
        expectMessage(frame, "FIND DID NOT SAVE / TAP THE TRUFFLE TO RETRY", p);
        assert(m.care.truffles == 0);
        assert(ui.touch(patchX(miss),180,m) == Action::None);
        assert(ui.touch(patchX(hidden),180,m) == Action::Play);
        const auto beforePlay = m.care;
        assert(m.care.apply(CareAction::Play));
        ui.careFinished(CareAction::Play, beforePlay, m.care);
        assert(m.care.truffles == 1);
        ui.render(canvas, m, 5860);
        expectHeading(frame, "FIELD CARE", daylight);
        expectMessage(frame, "TRUFFLE STORED / +1 BOND", p);
        // Full spirit opens practice. A find gives feedback directly, including with reduced motion.
        ui.sarge().seed(6174);
        assert(ui.touch(148,180,m) == Action::None && !ui.careClockRuns());
        assert(ui.touch(patchX(miss),180,m) == Action::None);
        m.careCheckpointFailed = true;
        m.care.bond = UINT16_MAX; // The longest title and bond count still fit around the tag.
        ui.render(canvas, m, 5870);
        expectHeading(frame, "PRACTICE HUNT", daylight, 153);
        expectCareClockTag(frame, p);
        expectText(frame, 252, 22, 60, "BOND 65535", p.secondary, p.background);
        expectCaption(frame, miss < hidden ? "EMPTY / SARGE SNIFFS TO THE RIGHT" :
                                             "EMPTY / SARGE SNIFFS TO THE LEFT", p);
        expectText(frame, 114, 222, 198, "THE FIND STAYS IN THE FIELD.", p.text, p.background);
        assert(ui.touch(patchX(hidden),180,m) == Action::None && ui.careClockRuns());
        ui.render(canvas, m, 5880);
        expectHeading(frame, "FIELD CARE", daylight, 153);
        expectCareClockTag(frame, p);
        expectMessage(frame, "PRACTICE TRUFFLE FOUND", p);
        m.careCheckpointFailed = false;
        assert(m.care.truffles == 1);
        ui.touch(108, 220, m); // The footer gutter does not hit a tab beneath the care page.
        ui.touch(292, 33, m);
        assert(ui.page() == Page::Avatar && !ui.choosingMode());
        ui.touch(48, 220, m);
        ui.touch(148, 32, m);
        ui.render(canvas, m, 5900);
        expectCaption(frame, "ENERGY IS LOWEST / LET HIM NAP", p);
        m.care.energy = 5;
        ui.render(canvas, m, 5940);
        expectCaption(frame, "ALL SET / SARGE IS AT EASE", p);
        ui.touch(48, 220, m);
        ui.touch(40, 180, m);
        assert(!ui.showsSarge()); // Service record.
        ui.setPage(Page::Survey);
        ui.touch(292, 33, m);
        assert(!ui.showsSarge()); // Mode sheet.
        ui.setPage(Page::Journal);
        assert(!ui.showsSarge());
        assert(frame.front() == 0xBEEF && frame.back() == 0xBEEF);
    }
}

static void checkCareRecovery() {
    for (bool daylight : {false, true}) {
        Frame frame{};
        Canvas canvas(frame.data()+1);
        canvas.setDaylight(daylight);
        // A failed save can arrive on Home, in a hunt or in the tin. The clock
        // can also fail while Sarge is showing a trick.
        for (auto entry : {std::pair{0, 0}, {148, 180}, {264, 220}, {160, 220}}) {
            Ui ui;
            Model m;
            m.careReady = m.reducedMotion = true;
            m.care.bond = 25;
            m.care.truffles = 1;
            ui.setPage(Page::Avatar);
            ui.touch(148, 32, m);
            ui.touch(entry.first, entry.second, m);
            m.careReady = false;
            m.careRecoveryPending = true;
            ui.careActionFailed();
            ui.render(canvas, m, 1000);
            expectMessage(frame, "RESTART TO RECOVER CARE RECORD", canvas.palette());
            if (entry.first == 264) {
                expectText(frame, 282, 56, 24, "--/3", canvas.palette().muted, canvas.palette().panel);
                assert(canvas.readPixel(182, 69) == canvas.palette().panel);
            }
            assert(ui.careClockRuns()); // An open hunt returns to Home.
            for (int x : {48, 148, 248}) assert(ui.touch(x, 180, m) == Action::None);
            ui.render(canvas, m, 1040);
            expectMessage(frame, "RESTART TO RECOVER CARE RECORD", canvas.palette());
        }
    }
}

static void checkEarScratches() {
    using warhog::CareAction;
    for (bool daylight : {false, true}) {
        Frame frame{};
        Canvas canvas(frame.data()+1);
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        Ui ui;
        Model m;
        m.reducedMotion = m.careReady = true;
        m.care.spirit = m.care.energy = 0;
        ui.setPage(Page::Avatar);
        ui.touch(148, 32, m);
        ui.render(canvas, m, 1000);
        expectText(frame, 13, 133, 138, "TAP TO SCRATCH HIS EAR", p.accent, p.panel);

        assert(ui.touch(175,100,m) == Action::None); // Meter panel beside the window.
        assert(ui.touch(80,100,m) == Action::Scritch);
        assert(asCareAction(Action::Scritch) == CareAction::Scritch);
        ui.careActionFailed();
        ui.render(canvas, m, 1040);
        expectMessage(frame, "CARE SAVE FAILED / TRY AGAIN", p);
        expectText(frame, 288, 86, 18, "0/5", p.text, p.panel);

        assert(ui.touch(80,138,m) == Action::Scritch); // The label belongs to the same target.
        const auto before = m.care;
        assert(m.care.apply(CareAction::Scritch));
        ui.careFinished(CareAction::Scritch, before, m.care);
        ui.render(canvas, m, 1080);
        expectMessage(frame, "SARGE LEANS IN / SPIRIT 3/5", p);
        expectText(frame, 288, 86, 18, "3/5", p.text, p.panel);
        assert(ui.careClockRuns() && !ui.sarge().speaking());

        assert(ui.touch(80,100,m) == Action::None); // Already comfortable: just the reaction.
        ui.render(canvas, m, 1120);
        expectMessage(frame, "SARGE LEANS INTO YOUR HAND.", p);
        const auto still = frame;
        ui.render(canvas, m, 1160);
        assert(frame == still);

        m.care.spirit = 2;
        m.care.energy = 3;
        ui.touch(148, 180, m);
        assert(!ui.careClockRuns() && ui.touch(80,100,m) == Action::None);
        ui.touch(48, 220, m);
        ui.touch(264, 220, m); // Tin.
        assert(ui.touch(80,100,m) == Action::None);
        ui.touch(48, 220, m);
        ui.touch(160, 220, m); // Tricks.
        assert(ui.touch(80,100,m) == Action::None);

        ui.touch(48, 220, m);
        m.reducedMotion = m.careReady = false;
        ui.render(canvas, m, 1200);
        ui.sarge().perform(sarge::Gag::None);
        assert(ui.touch(80,100,m) == Action::None);
        assert(ui.sarge().gag() == sarge::Gag::PokeHappy || ui.sarge().gag() == sarge::Gag::PokeStartled);
        m.careReady = true;
        m.care.spirit = 4;
        assert(ui.touch(80,100,m) == Action::None);
        assert(ui.sarge().gag() == sarge::Gag::EarScritch);
    }
}

static void checkTruffleTin() {
    using warhog::CareAction;
    for (bool daylight : {false, true}) {
        Frame frame{}, expected{};
        Canvas canvas(frame.data()+1), reference(expected.data()+1);
        canvas.setDaylight(daylight);
        reference.setDaylight(daylight);
        const auto& p = canvas.palette();
        const auto expectSnackButton = [&](const char* detail, bool enabled) {
            reference.fillRect(8, 164, 304, 32, p.background);
            theme::drawStackedButton(reference, 8, 164, 304, 32, "GIVE SNACK", detail, enabled, true, false);
            sameRegion(frame, expected, 8, 164, 304, 32);
        };
        Model m;
        m.reducedMotion = true;
        Ui ui;
        ui.setPage(Page::Avatar);
        ui.touch(148,32,m);
        ui.touch(264,220,m);
        ui.render(canvas, m, 1000);
        expectHeading(frame, "FIELD CARE", daylight);
        assert(!actionAvailable(Action::Snack, m));

        m.careReady = true;
        ui.touch(264,220,m);
        ui.render(canvas, m, 1040);
        expectHeading(frame, "TRUFFLE TIN", daylight);
        expectCaption(frame, "PLAY TO FIND TRUFFLES FOR THE TIN", p);
        expectText(frame, 288, 56, 18, "0/3", p.text, p.panel);
        assert(canvas.readPixel(182, 69) == p.edge);
        assert(canvas.readPixel(174, 92) == p.panel && canvas.readPixel(174, 96) == p.panel);
        for (int y = 93; y <= 95; ++y) assert(canvas.readPixel(174, y) == p.background);
        expectSnackButton("TIN EMPTY", false);
        assert(ui.careClockRuns() && ui.touch(160,180,m) == Action::None);

        m.care.spirit = warhog::CareState::Full;
        ui.render(canvas, m, 1050);
        expectCaption(frame, "PLAY CAN STOCK THE TIN WHEN SPIRIT DROPS", p);
        m.care.energy = 1;
        ui.render(canvas, m, 1060);
        expectCaption(frame, "LET SARGE NAP BEFORE HUNTING FOR TRUFFLES", p);
        m.care.energy = 4;
        m.care.truffles = 2;
        const auto beforeSnack = m.care;
        ui.render(canvas, m, 1080);
        expectText(frame, 288, 56, 18, "2/3", p.text, p.panel);
        expectCaption(frame, "GIVE SARGE A TRUFFLE FROM THE TIN", p);
        expectSnackButton("USE 1 TRUFFLE", true);
        assert(ui.touch(48,220,m) == Action::None);
        ui.render(canvas, m, 1120);
        expectHeading(frame, "FIELD CARE", daylight);
        ui.touch(264,220,m);
        assert(ui.touch(160,180,m) == Action::Snack);
        ui.careActionFailed();
        m.careCheckpointFailed = true;
        ui.render(canvas, m, 1160);
        expectHeading(frame, "TRUFFLE TIN", daylight, 153);
        expectCareClockTag(frame, p);
        expectMessage(frame, "SNACK DID NOT SAVE / TAP GIVE SNACK TO RETRY", p);
        expectText(frame, 288, 56, 18, "2/3", p.text, p.panel);
        assert(m.care.encode() == beforeSnack.encode());
        assert(ui.touch(160,180,m) == Action::Snack);
        assert(m.care.apply(CareAction::Snack));
        m.careCheckpointFailed = false;
        ui.careFinished(CareAction::Snack, beforeSnack, m.care);
        ui.render(canvas, m, 1200);
        expectHeading(frame, "TRUFFLE TIN", daylight);
        expectMessage(frame, "TRUFFLE EATEN / +1 BOND", p);
        expectText(frame, 288, 56, 18, "1/3", p.text, p.panel);
        assert(m.care.truffles == 1 && m.care.chow == 4 && m.care.energy == 5 && m.care.bond == 1);
        const auto still = frame;
        ui.render(canvas, m, 1700);
        assert(frame == still);

        const auto beforeTopUp = m.care;
        assert(ui.touch(160,180,m) == Action::Snack && m.care.apply(CareAction::Snack));
        ui.careFinished(CareAction::Snack, beforeTopUp, m.care);
        ui.render(canvas, m, 1740);
        expectMessage(frame, "TRUFFLE EATEN", p);
        expectSnackButton("TIN EMPTY", false);
        assert(m.care.truffles == 0 && m.care.chow == 5 && m.care.bond == 1);

        m.care.truffles = warhog::CareState::TinCapacity;
        ui.render(canvas, m, 6500); // The last snack notice has expired.
        expectCaption(frame, "SARGE IS FULL / SAVE HIS SNACK FOR LATER", p);
        expectSnackButton("CHOW AND ENERGY FULL", false);
        assert(ui.touch(160,180,m) == Action::None && m.care.truffles == warhog::CareState::TinCapacity);

        ui.touch(48,220,m);
        m.care.bond = 24;
        m.care.spirit = 2;
        ui.touch(148,180,m);
        ui.render(canvas, m, 6520);
        expectHeading(frame, "TRUFFLE HUNT", daylight);
        expectText(frame, 114, 210, 198, "A FIND FILLS SPIRIT FOR 1 ENERGY.", p.secondary, p.background);
        expectText(frame, 114, 222, 198, "TIN FULL. THE TRUFFLE STAYS HERE.", p.text, p.background);
        const auto beforeFullTinHunt = m.care;
        assert(m.care.apply(CareAction::Play));
        ui.careFinished(CareAction::Play, beforeFullTinHunt, m.care);
        ui.render(canvas, m, 6540);
        expectMessage(frame, "FOUND / TIN FULL / OLD GUARD / MOONWALK LEARNED", p);
    }
}

static void checkBondTricks() {
    using warhog::CareAction;
    struct Unlock { uint16_t bond; int keyX; const char* learned; const char* performed; };
    constexpr Unlock unlocks[] = {
        {3, 56, "RATION EATEN / MESS MATE / SALUTE LEARNED", "SARGE STANDS TALL AND SALUTES."},
        {10, 160, "RATION EATEN / BUNK MATE / SPIN LEARNED", "HE CHASES HIS TAIL. THE TAIL WINS."},
        {25, 264, "RATION EATEN / OLD GUARD / MOONWALK LEARNED", "SARGE SLIDES BACKWARD ON HIS HOOVES."},
    };
    for (bool daylight : {false, true}) {
        Frame frame{};
        Canvas canvas(frame.data()+1);
        canvas.setDaylight(daylight);
        const auto& p = canvas.palette();
        for (const auto& unlock : unlocks) {
            Ui ui;
            Model m;
            m.careReady = m.reducedMotion = true;
            m.care.bond = unlock.bond - 1;
            ui.setPage(Page::Avatar);
            ui.touch(148,32,m);
            ui.touch(160,220,m);
            ui.render(canvas, m, 1000);
            expectHeading(frame, "BOND TRICKS", daylight);
            const auto locked = frame;
            assert(ui.touch(unlock.keyX,180,m) == Action::None);
            ui.render(canvas, m, 1040);
            assert(frame == locked);
            ui.touch(48,220,m);
            assert(ui.touch(48,180,m) == Action::Feed);
            const auto beforeFeed = m.care;
            ui.careActionFailed();
            ui.render(canvas, m, 1080);
            expectMessage(frame, "CARE SAVE FAILED / TRY AGAIN", p);
            assert(m.care.apply(CareAction::Feed));
            ui.careFinished(CareAction::Feed, beforeFeed, m.care);
            ui.render(canvas, m, 1120);
            expectMessage(frame, unlock.learned, p);
            // A new view reads the learned tricks from the restored bond without replaying the promotion.
            Ui restored;
            restored.setPage(Page::Avatar);
            restored.touch(148,32,m);
            restored.touch(160,220,m);
            restored.render(canvas, m, 2000);
            expectCaption(frame, "PICK A TRICK FOR SARGE", p);
            assert(restored.careClockRuns());
            assert(restored.touch(unlock.keyX,180,m) == Action::None);
            m.careCheckpointFailed = true;
            // A delayed redraw still gives the operator the full time to read the trick.
            restored.render(canvas, m, 7000);
            expectCareClockTag(frame, p);
            expectMessage(frame, unlock.performed, p);
            const auto still = frame;
            restored.render(canvas, m, 11499);
            assert(frame == still);
            restored.render(canvas, m, 11500);
            expectCaption(frame, "PICK A TRICK FOR SARGE", p);
            m.careCheckpointFailed = false;
            restored.touch(48,220,m);
            restored.render(canvas, m, 11540);
            expectHeading(frame, "FIELD CARE", daylight);
        }
    }
}

static void checkClippedFont() {
    constexpr int width = 32, height = 22;
    constexpr uint16_t background = 0x4321, ink = 0x9876;
    constexpr char label[] = "j\xDB*";
    constexpr Canvas::Clip clip{3, 2, width - 2, height - 1};
    std::array<uint16_t, width * height + 2> pixels, expected;
    Canvas canvas(pixels.data() + 1, width, height), reference(expected.data() + 1, width, height);
    canvas.setClip(clip);
    reference.setClip(clip);
    for (int scale = 1; scale <= 5; ++scale) {
        for (auto [x, y] : {std::pair{3, 2}, {-3, -2}, {15, 14}, {30, 21}}) {
            pixels.fill(background);
            expected.fill(background);
            canvas.text(x, y, label, ink, scale);
            for (int i = 0; label[i]; ++i) {
                for (int col = 0; col < 5; ++col) {
                    const unsigned bits = fontColumn(label[i], col);
                    for (int row = 0; row < 8; ++row)
                        if (bits & (1u << row))
                            reference.fillRect(x + (6 * i + col) * scale, y + row * scale, scale, scale, ink);
                }
            }
            assert(pixels == expected);
        }
    }
}

int main() {
    checkClippedFont();
    checkCareRecovery();
    checkEarScratches();
    checkTruffleTin();
    checkBondTricks();
    checkFieldCare();
    batteryCalibrationPage();
    checkServiceRecord();
    checkPalettes();
    checkSyncControl();
    checkGpsLinkFeedback();
    checkReconFusion();
    checkCommsWifiProfile();
    checkReviewReminder();
    checkBandShare();
    checkChannelReadout();
    checkSurveyStatus();
    checkModeSheet();
    checkSpectrumQuestion();
    checkCompanionWindows();
    checkRestyleStaysInTheFrame();
    checkCompanionStaysInWindow();
    Frame target{}; target.front()=target.back()=0xBEEF;
    Canvas c(target.data()+1);
    for (int x : {-80,-4,0,80,248,310,400}) for (int y : {-60,0,100,232,260})
        for (int mood=0;mood<7;++mood) for (bool right : {false,true})
            drawPig(c,x,y,5280,mood,right,true,4);
    assert(target.front()==0xBEEF && target.back()==0xBEEF);

    Ui ui; Model m;
    m.timeValid=m.timeFromGps=true;
    std::strcpy(m.time,"23:59");
    for (Page page : {Page::Survey, Page::Avatar, Page::Journal, Page::Settings}) {
        ui.setPage(page);
        auto checkBattery = [&](warhog_battery_status_t battery, bool usbHost, const char* level,
                                int filled, const char* voltage, const char* detail) {
            m.battery = battery;
            m.usbHost = usbHost;
            ui.render(c,m,0);
            expectText(target,100,5,33,level,Classic.muted,Classic.panel);
            expectText(target,133,5,36,voltage,Classic.text,Classic.panel);
            // The detail's cell runs up to the clock. Ten characters leave six clear columns.
            expectText(target,169,5,65,detail,Classic.secondary,Classic.panel);
            assert(std::strlen(detail) <= 10);
            for (int x=0; x<13; ++x)
                assert(c.readPixel(80+x,8)==(x<filled ? Classic.muted : Classic.panel));
            // The brand keeps three clear columns before the gauge.
            for (int x=75; x<78; ++x) for (int y=0; y<17; ++y) assert(c.readPixel(x,y)==Classic.panel);
            expectText(target,234,5,78,"23:59 GPS UTC",Classic.muted,Classic.panel);
        };
        checkBattery(WARHOG_BATTERY_UNKNOWN, false, "--", 0, "-- V", "");
        checkBattery(WARHOG_BATTERY_UNKNOWN, true, "--", 0, "-- V", "USB HOST");
        checkBattery({3890, 65, WARHOG_BATTERY_TREND_NO_SAMPLE, -1}, false, "~65%", 8, "3.89V", "V HELD");
        checkBattery({3890, 65, WARHOG_BATTERY_TREND_NO_SAMPLE, -1}, true, "~65%", 8, "3.89V", "USB V HELD");
        checkBattery({0, -1, WARHOG_BATTERY_TREND_NO_SAMPLE, -1}, false, "--", 0, "-- V", "NO SAMPLE");
        checkBattery({0, -1, WARHOG_BATTERY_TREND_NO_SAMPLE, -1}, true, "--", 0, "-- V", "USB / NO V");
        checkBattery({3355, 0, WARHOG_BATTERY_TREND_UNKNOWN, -1}, false, "~0%", 0, "3.36V", "SAMPLING");
        checkBattery({3784, 50, WARHOG_BATTERY_TREND_STEADY, -1}, false, "~50%", 7, "3.78V", "V STEADY");
        checkBattery({3789, 50, WARHOG_BATTERY_TREND_RISING, -1}, false, "~50%", 7, "3.79V", "V RISING");
        checkBattery({3780, 50, WARHOG_BATTERY_TREND_FALLING, -1}, false, "~50%", 7, "3.78V", "V FALLING");
        checkBattery({3780, 50, WARHOG_BATTERY_TREND_FALLING, 45}, false, "~50%", 7, "3.78V", "~45m LEFT");
        checkBattery({3780, 50, WARHOG_BATTERY_TREND_STEADY, 47}, false, "~50%", 7, "3.78V", "~47m LEFT");
        checkBattery({4199, 100, WARHOG_BATTERY_TREND_FALLING, 135}, false, "~100%", 13, "4.20V", "~2h15 LEFT");
        checkBattery({4199, 100, WARHOG_BATTERY_TREND_FALLING, 135}, true, "~100%", 13, "4.20V", "USB V DOWN");
        checkBattery({4199, 100, WARHOG_BATTERY_TREND_STEADY, -1}, true, "~100%", 13, "4.20V", "USB V FLAT");
        checkBattery({3700, 42, WARHOG_BATTERY_TREND_FALLING, 599}, false, "~42%", 5, "3.70V", "~9h59 LEFT");
        checkBattery({3700, 42, WARHOG_BATTERY_TREND_FALLING, 600}, false, "~42%", 5, "3.70V", "~10h LEFT");
        checkBattery({4201, 101, WARHOG_BATTERY_TREND_RISING, -1}, true, "--", 0, "4.20V", "USB V UP");
    }
    m=Model{};
    ui.setPage(Page::Survey);
    assert(!actionAvailable(Action::PauseResume,m));
    assert(!actionAvailable(Action::Sync,m));
    assert(actionAvailable(Action::Configure,m)); // can prepare a draft during boot
    assert(ui.touch(275,180,m)==Action::None);
    m.ownerReady=m.radioReady=m.storageReady=m.journalCountsValid=m.wifiConfigured=true;
    m.scanning=true; m.activity=Activity::Surveying;
    assert(ui.touch(275,180,m)==Action::PauseResume);
    // The places VISION and SPECTRUM once had on RECON take no tap. checkModeSheet
    // follows the key that leads to both.
    for (bool installed : {false,true}) {
        m.spectrumInstalled=installed;
        assert(ui.touch(151,34,m)==Action::None && ui.touch(154,180,m)==Action::None);
        assert(!ui.asking() && !ui.choosingMode());
    }
    assert(ui.touch(231,180,m)==Action::None);
    assert(ui.touch(312,180,m)==Action::None);
    assert(ui.touch(275,163,m)==Action::None);
    assert(ui.touch(275,196,m)==Action::None);
    for (int i=0;i<4;++i) { ui.touch(i*80+40,220,m); assert(ui.page()==static_cast<Page>(i)); }
    ui.setPage(Page::Journal);
    assert(ui.touch(40,180,m)==Action::Export);
    assert(ui.touch(240,180,m)==Action::Sync);
    assert(ui.touch(160,180,m)==Action::None);
    m.storageReady=false;
    assert(ui.touch(40,180,m)==Action::None);
    assert(ui.touch(240,180,m)==Action::Sync); // WiFi/NTP remains useful without SD
    m.wifiConfigured=false;
    assert(ui.touch(240,180,m)==Action::AddWifi);
    ui.setPage(Page::Settings);
    assert(ui.touch(240,180,m)==Action::AddWifi);
    m.commandPending=true;
    assert(ui.touch(240,180,m)==Action::None);
    m.commandPending=false;
    m.wifiConfigured=m.storageReady=true;

    // Reservation closes the interval before the owner starts blocking work.
    m.commandPending=true;
    for (Action a : {Action::PauseResume,Action::OpenSpectrum,Action::Export,Action::Sync,Action::Configure,
                     Action::NextCosmetic,Action::Reincarnate}) assert(!actionAvailable(a,m));
    ui.touch(100,220,m); assert(ui.page()==Page::Avatar); // navigation still works
    m.commandPending=false;
    for (Activity activity : {Activity::Exporting,Activity::Saving,Activity::Synchronizing}) {
        m.activity=activity;
        assert(!actionAvailable(Action::PauseResume,m));
        assert(!actionAvailable(Action::Configure,m));
        assert(!actionAvailable(Action::Sync,m));
    }
    m.activity=Activity::RadioError; m.radioReady=false;
    assert(!actionAvailable(Action::PauseResume,m));
    assert(!actionAvailable(Action::Sync,m));
    assert(actionAvailable(Action::Export,m)); // healthy SD usable independently
    m.radioReady=true; m.activity=Activity::Surveying;

    ui.setPage(Page::Avatar);
    assert(ui.touch(150,180,m)==Action::None);
    m.unlockedCosmetics=3;
    assert(ui.touch(150,180,m)==Action::NextCosmetic);
    assert(ui.touch(270,180,m)==Action::None); // level gate
    m.level=100;
    ui.render(c,m,2100);
    const auto avatarPage=target;
    auto checkModalFooter = [&] {
        ui.render(c,m,2100);
        constexpr int firstFooterPixel=1+204*Width;
        assert(!std::equal(target.begin()+firstFooterPixel,target.end()-1,
                           avatarPage.begin()+firstFooterPixel));
    };
    assert(ui.touch(270,180,m)==Action::None); // arms confirmation only
    checkModalFooter();
    expectText(target,17,162,150,"BOND, TRICKS AND TRUFFLES",Classic.text,Classic.background);
    assert(ui.touch(160,215,m)==Action::None); // footer gutter
    assert(ui.touch(240,180,m)==Action::None); // repeated tap at the initiating button
    ui.touch(240,239,m); assert(ui.page()==Page::Avatar); // modal consumes nav
    m.commandPending=true;
    assert(ui.touch(240,215,m)==Action::None); // execution-time state is rechecked
    m.commandPending=false; m.storageReady=false;
    assert(ui.touch(240,215,m)==Action::None);
    m.storageReady=true; m.level=1;
    assert(ui.touch(240,215,m)==Action::None);
    ui.touch(40,215,m); // cancel remains enabled
    m.level=100; ui.touch(270,180,m);
    assert(ui.touch(240,215,m)==Action::Reincarnate);
    assert(ui.touch(212,180,m)==Action::None); // avatar action gutter after modal closes
    ui.touch(40,180,m); // record modal
    checkModalFooter();
    ui.touch(20,220,m); assert(ui.page()==Page::Avatar); // dismissal never clicks through
    ui.touch(20,220,m); assert(ui.page()==Page::Survey);

    m.reducedMotion=true;
    for (Page page : {Page::Survey,Page::Avatar,Page::Journal,Page::Settings}) {
        ui.setPage(page);
        for (uint8_t look : {0,1,5,7}) {
            m.selectedCosmetic=look; ui.render(c,m,2100); const auto frame=target;
            ui.render(c,m,7000); assert(target==frame);
        }
    }
    // Accessories cannot overwrite page chrome, saved totals or controls.
    ui.setPage(Page::Survey); m.networks24=UINT32_MAX; m.networks5=UINT32_MAX;
    m.selectedCosmetic=0; ui.render(c,m,2100); const auto plain=target;
    for (uint8_t look : {4,6,7}) {
        m.selectedCosmetic=look; ui.render(c,m,2100);
        sameRegion(target,plain,0,0,320,46);
        sameRegion(target,plain,0,54,166,67); // includes both complete ten-digit band values
        sameRegion(target,plain,0,139,320,101);
    }
    // SSIDs, metadata and operation messages have separate, bounded regions.
    ui.render(c,m,2100); const auto noRx=target;
    std::strcpy(m.lastSsid,"STALE NETWORK"); m.lastChannel=255; m.lastRssi=-128;
    ui.render(c,m,2100); assert(target==noRx);
    m.lastSeen=m.lastSaved=true;
    std::strcpy(m.lastSsid,"SHORT"); ui.render(c,m,2100); const auto shortSsid=target;
    std::strcpy(m.lastSsid,"ABCDEFGHIJKLMNOPQRSTUVWXYZ012345"); ui.render(c,m,2100);
    expectText(target,14,139,192,m.lastSsid,Classic.text,Classic.panel);
    expectText(target,210,139,96,"CH 255  -128 dBm",Classic.secondary,Classic.panel);
    expectText(target,128,129,30,"SAVED",Classic.text,Classic.panel);
    m.lastSaved=false; m.lastUnchanged=true; ui.render(c,m,2100);
    expectText(target,104,129,54,"UNCHANGED",Classic.text,Classic.panel);
    m.lastUnchanged=false; ui.render(c,m,2100);
    expectText(target,104,129,54,"NOT SAVED",Classic.accent,Classic.panel);
    sameRegion(target,shortSsid,210,139,110,8);
    sameRegion(target,shortSsid,0,151,320,89);
    m.noticeVisible=true; m.status[0]=0; ui.render(c,m,2100); const auto blank=target;
    std::memset(m.status,'M',sizeof(m.status)-1); m.status[sizeof(m.status)-1]=0;
    ui.render(c,m,2100); assert(target!=blank);
    sameRegion(target,blank,0,0,320,151); sameRegion(target,blank,0,159,320,81);
    expectMessage(target,m.status,Classic); // a full-width notice stays inside its strip
    m.activity=Activity::Synchronizing; m.uploadBusy=true;
    std::strcpy(m.uploadStatus,"CONNECTING TO SAVED WI-FI"); ui.render(c,m,2100); const auto sync=target;
    expectCaption(target,"CONNECTING TO SAVED WI-FI",Classic); // progress is a caption, not a notice
    std::strcpy(m.status,"STALE SCAN ERROR"); ui.render(c,m,2100); assert(target==sync);
    std::strcpy(m.uploadStatus,"CHECKING RECEIPT 2"); ui.render(c,m,2100); assert(target!=sync);
    m.uploadBusy=false; m.activity=Activity::Surveying; m.noticeVisible=false;

    // A timed-out notice cannot turn a held or failing survey into 'recording'.
    // Faults keep the message strip after their notice expires. Held work is a plain caption.
    auto expectStatus = [&](Activity activity, const char* text, bool fault) {
        m.activity=activity; m.ledgerFull=false;
        ui.render(c,m,2100);
        if (fault) expectMessage(target,text,Classic);
        else expectCaption(target,text,Classic);
    };
    expectStatus(Activity::Retrying,"SCAN FAILED / RETRYING",true);
    expectStatus(Activity::Exporting,"EXPORTING CSV / SURVEY HELD",false);
    expectStatus(Activity::Saving,"SAVING CHANGES / SURVEY HELD",false);
    expectStatus(Activity::Paused,"SURVEY PAUSED BY YOU",false);
    expectStatus(Activity::Surveying,"PASSIVE SURVEY / RECORDING TO SD",false);
    m.commandPending=true;
    expectStatus(Activity::Surveying,"WORKING / PLEASE WAIT",false);
    m.commandPending=false;
    expectStatus(Activity::RadioError,"RADIO UNAVAILABLE / SURVEY STOPPED",true);
    m.ownerReady=false;
    expectStatus(Activity::RadioError,"SURVEY TASK UNAVAILABLE",true);
    // Before the survey task reports, the SD state is unknown rather than failed.
    m.storageReady=m.journalCountsValid=false;
    for (Page page : {Page::Survey,Page::Avatar,Page::Journal}) {
        ui.setPage(page);
        expectStatus(Activity::Starting,"LOADING JOURNAL / PLEASE WAIT",false);
        // The survey task reports replay progress in the same caption.
        std::strcpy(m.loadStatus,"LOADING JOURNAL / 42%");
        expectStatus(Activity::Starting,"LOADING JOURNAL / 42%",false);
        if (page == Page::Avatar) expectText(target,231,185,66,"UNAVAILABLE",Classic.muted,Classic.background);
        std::strcpy(m.loadStatus,"LOADING JOURNAL / PLEASE WAIT");
    }
    ui.setPage(Page::Survey);
    m.ownerReady=m.storageReady=m.journalCountsValid=true; m.activity=Activity::Surveying;

    m.gpsLink=GpsLink::Ready; m.gpsFresh=true; m.fixSource=FixSource::Fused; m.satellites=255;
    m.accuracyM=100; m.accuracyEstimated=false;
    ui.render(c,m,2100);
    expectPanelLabel(target,14,173,"FUSED",Classic.text,Classic);
    expectText(target,86,165,42,"255 SAT",Classic.secondary,Classic.panel);
    expectText(target,80,177,48,"ACC 100m",Classic.secondary,Classic.panel);
    m.accuracyM=0.2f;
    ui.render(c,m,2100);
    expectText(target,86,177,42,"ACC <1m",Classic.secondary,Classic.panel);
    m.fixSource=FixSource::Gnss; m.satellites=99; m.accuracyM=100; m.accuracyEstimated=true;
    ui.render(c,m,2100);
    expectPanelLabel(target,14,173,"NMEA",Classic.text,Classic);
    expectText(target,92,165,36,"99 SAT",Classic.secondary,Classic.panel);
    expectText(target,74,177,54,"ACC ~100m",Classic.secondary,Classic.panel);

    // A running radio and a partial replay do not establish survey or career totals.
    m.journalCountsValid=false; m.storageReady=false; m.level=42; m.achievements=7;
    ui.render(c,m,2100);
    expectText(target,14,65,136,"--",Classic.muted,Classic.panel,3);
    // The band counts are as quiet as the total, and no divider adjoins the current tab.
    for (int y : {93,109}) expectText(target,134,y,24,"--",Classic.muted,Classic.panel,2);
    assert(c.readPixel(80,220)==Classic.panel && c.readPixel(160,220)==Classic.edge);
    ui.setPage(Page::Avatar); ui.render(c,m,2100);
    expectText(target,14,135,126,"RANK UNAVAILABLE",Classic.secondary,Classic.panel);
    expectText(target,170,135,30,"LV --",Classic.muted,Classic.panel);
    expectText(target,294,135,12,"--",Classic.text,Classic.panel);
    expectText(target,231,185,66,"SD REQUIRED",Classic.muted,Classic.background);
    ui.touch(40,180,m); ui.render(c,m,2100);
    expectText(target,246,30,66,"UNAVAILABLE",Classic.secondary);
    ui.setPage(Page::Journal); ui.render(c,m,2100);
    expectText(target,15,81,134,"--",Classic.muted,Classic.panel,3);
    m.journalCountsValid=true; m.observations=42; ui.render(c,m,2100);
    expectText(target,15,81,134,"42",Classic.text,Classic.panel,3);

    // Unavailable receipt inventory is distinct from an honest zero.
    ui.setPage(Page::Journal); m.receiptCountsValid=false;
    ui.render(c,m,2100); const auto unknown=target;
    for (int y : {70,86,102,118})
        expectText(target,281,y,24,"--",Classic.muted,Classic.panel,2);
    m.receiptCountsValid=true; ui.render(c,m,2100); assert(target!=unknown);
    for (int y : {70,86,102,118})
        expectText(target,293,y,12,"0",Classic.text,Classic.panel,2);
    m.observations=m.geotagged=m.queuedFiles=UINT32_MAX;
    m.processingFiles=4000000001u; m.reviewFiles=4000000002u; m.uploadedFiles=4000000003u;
    ui.render(c,m,2100); assert(target.front()==0xBEEF && target.back()==0xBEEF);
    // The longest state name and ten-digit counts fit on the same row.
    expectGrouped(target,15,81,2,{"4","294","967","295"},Classic.text,Classic);
    expectGrouped(target,15,119,2,{"4","294","967","295"},Classic.text,Classic);
    expectText(target,171,89,68,"PROCESSING",Classic.secondary,Classic.panel);
    expectGrouped(target,239,73,1,{"4","294","967","295"},Classic.text,Classic);
    expectGrouped(target,239,89,1,{"4","000","000","001"},Classic.text,Classic);
    expectGrouped(target,239,105,1,{"4","000","000","003"},Classic.text,Classic);
    expectGrouped(target,239,121,1,{"4","000","000","002"},Classic.text,Classic);
    // With the card readable, a file awaiting review is marked like its reminder.
    m.storageReady=true; ui.render(c,m,2100);
    expectGrouped(target,239,121,1,{"4","000","000","002"},Classic.accent,Classic);
    m.storageReady=false;
    ui.setPage(Page::Avatar); ui.render(c,m,1000);
    assert(ui.touch(80,100,m)==Action::None); // visual-only companionship
    ui.render(c,m,1400);
    m.storageReady=false; std::strcpy(m.storageStatus,"JOURNAL WRITE FAILED");
    ui.render(c,m,2100);
    expectMessage(target,"JOURNAL WRITE FAILED",Classic);
    ui.setPage(Page::Journal); ui.render(c,m,2100);
    expectMessage(target,"JOURNAL WRITE FAILED",Classic);
    assert(ui.touch(-1,240,m)==Action::None);
    std::cout << "UI contracts: operation admission, modal isolation, independent health, bounded rendering, "
                 "reduced motion, companion windows\n";
}
