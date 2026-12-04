#pragma once
#include "warhog_battery.h"
#include "warhog/care.hpp"
#include "warhog/core.hpp"
#include "warhog/modal.hpp"
#include "warhog/mode_menu.hpp"
#include "warhog/palette.hpp"
#include "warhog/sarge.hpp"
#include <cstdint>
#include <cstddef>
#include <optional>

namespace warhog::ui {
constexpr int Width = 320;
constexpr int Height = 240;

// A single UI task owns this non-owning RGB565 target. Storage is caller owned.
class Canvas {
public:
    struct Clip { int x0, y0, x1, y1; };
    Canvas(uint16_t* pixels, int width = Width, int height = Height)
        : pixels_(pixels), width_(width), height_(height), clip_{0, 0, width, height} {}
    int width() const { return width_; }
    int height() const { return height_; }
    void setDaylight(bool enabled) { palette_ = enabled ? &Daylight : &Classic; }
    const Palette& palette() const { return *palette_; }
    void* getBuffer() { return pixels_; }
    uint16_t readPixel(int x, int y) const;
    void drawPixel(int x, int y, uint16_t color);
    void fillRect(int x, int y, int w, int h, uint16_t color);
    void drawRect(int x, int y, int w, int h, uint16_t color);
    // Every other pixel of a rectangle, in a checkerboard fixed to the panel. What was
    // drawn there shows through at half strength.
    void shade(int x, int y, int w, int h, uint16_t color);
    void drawLine(int x0, int y0, int x1, int y1, uint16_t color);
    void text(int x, int y, const char* value) { text(x, y, value, palette().text); }
    void text(int x, int y, const char* value, uint16_t color, int scale = 1);
    void clear() { clear(palette().background); }
    void clear(uint16_t color) { fillRect(0, 0, width_, height_, color); }
    // Drawing outside the clip is discarded. It starts as the whole target.
    Clip clip() const { return clip_; }
    void setClip(const Clip& clip);
    // Narrows the clip to its overlap with a rectangle.
    void intersectClip(int x, int y, int w, int h);
private:
    const Palette* palette_ = &Classic;
    uint16_t* pixels_;
    int width_, height_;
    Clip clip_;
};
// Confines drawing to a rectangle until the end of a scope.
class Clipped {
public:
    Clipped(Canvas& canvas, int x, int y, int w, int h) : canvas_(canvas), saved_(canvas.clip()) {
        canvas.intersectClip(x, y, w, h);
    }
    ~Clipped() { canvas_.setClip(saved_); }
    Clipped(const Clipped&) = delete;
    Clipped& operator=(const Clipped&) = delete;
private:
    Canvas& canvas_;
    Canvas::Clip saved_;
};
// Eight rows of one glyph column from the panel font, top row in bit 0. Columns run 0 to 4.
uint8_t fontColumn(unsigned char glyph, int column);

enum class Page : uint8_t { Survey, Avatar, Journal, Settings };
enum class Action : uint8_t {
    None, PauseResume, Sync, Export, Reincarnate, NextCosmetic, DismissNotice,
    Configure, SaveConfig, AddWifi, OpenSpectrum, OpenVision, OpenRawVision,
    Feed, Play, Nap, Snack, Scritch
};
std::optional<CareAction> asCareAction(Action action);
enum class FixSource : uint8_t { None, Gnss, Fused, DeadReckoning };
enum class GpsLink : uint8_t { Starting, Ready, Retrying, TaskFailed };
enum class Activity : uint8_t { Starting, Surveying, Paused, Exporting, Synchronizing, Saving, RadioError, Retrying };
struct ExportFeedback {
    uint64_t updatedMs = 0;
    // A manual request advances this when admitted. Background work advances it on completion.
    uint32_t attempt = 0;
    std::optional<ExportOutcome> outcome;
};
struct Model {
    Activity activity = Activity::Starting;
    ExportFeedback manualExport, backgroundExport;
    bool ownerReady = false;
    bool spectrumInstalled = false;
    bool rawVisionInstalled = false;
    bool radioReady = false;
    bool commandPending = false;
    bool wifiConfigured = false;
    bool wigleConfigured = false;
    bool journalCountsValid = false;
    bool receiptCountsValid = false;
    bool ledgerFull = false;
    bool noticeVisible = false;
    bool lastSeen = false;
    bool lastSaved = false;
    bool lastUnchanged = false;
    uint8_t scanChannel = 0;
    uint8_t channelCount = 0;
    uint8_t channelIndex = 0;
    uint8_t lastChannel = 0;
    int8_t lastRssi = 0;
    bool scanning = false;
    bool storageReady = false;
    bool wifiConnected = false;
    bool uploadBusy = false;
    bool gpsFresh = false;
    bool accuracyEstimated = false;
    bool timeValid = false;
    bool timeFromGps = false;
    bool reducedMotion = false;
    CareState care{};
    bool careReady = false;
    bool careRecoveryPending = false;
    bool careCheckpointFailed = false;
    GpsLink gpsLink = GpsLink::Starting;
    FixSource fixSource = FixSource::None;
    uint8_t satellites = 0;
    uint8_t level = 1;
    uint8_t levelPercent = 0;
    uint8_t selectedCosmetic = 0;
    warhog_battery_status_t battery = WARHOG_BATTERY_UNKNOWN;
    bool usbHost = false;
    bool recordingVoltage = false;
    bool usingPackEstimate = false;
    uint16_t reincarnations = 0;
    uint32_t unlockedCosmetics = 1;
    uint64_t achievements = 0;
    uint32_t networks24 = 0;
    uint32_t networks5 = 0;
    uint32_t geotagged = 0;
    uint32_t observations = 0;
    uint32_t queuedFiles = 0;
    uint32_t processingFiles = 0;
    uint32_t reviewFiles = 0;
    uint32_t uploadedFiles = 0;
    uint32_t discoveriesThisBoot = 0;
    sarge::Discovery discovery{};
    uint32_t unchangedThisBoot = 0, updatesThisBoot = 0;
    ObservationUpdate lastUpdate = ObservationUpdate::None;
    float speedKph = 0;
    float accuracyM = 0;
    char time[6] = "--:--";
    char title[24] = "BOOT PIG";
    char syncSsid[33] = "";
    char lastSsid[33] = "WAITING FOR FIRST SCAN";
    char status[48] = "PASSIVE RECON";
    char storageStatus[32] = "NO SD CARD";
    char uploadStatus[32] = "WIGLE NOT CONFIGURED";
    char configError[48] = "";
    // Shown until the survey task reports. The owner adds the replay percentage.
    char loadStatus[32] = "LOADING JOURNAL / PLEASE WAIT";
};

// Runtime the battery rail can show, in minutes. Negative means unavailable.
int16_t batteryMinutesLeft(const warhog_battery_status_t& battery, bool usbHost);

// The renderer and input dispatcher share the same availability decisions.
bool actionAvailable(Action action, const Model& model);
// The word a page shows beside its heading for what the survey task is doing.
const char* activityLabel(const Model& model);
// The mode sheet's rows as the survey image words them, for a page that belongs to
// Wardrive or to Vision. rows holds ModeCount entries. A way that is closed says what it
// is waiting for.
void surveyModes(const Model& model, Mode here, ModeRow* rows);
// Whether SPECTRUM on that sheet has a running survey to ask about first.
bool spectrumAsks(const Model& model);

class Ui {
public:
    Page page() const { return page_; }
    void setPage(Page page) {
        page_ = page; rebirthConfirmation_ = false; recordView_ = RecordView::Closed;
        careView_ = CareView::Closed; careFeedback_[0] = '\0'; careActionFailed_ = false;
        question_.close();
        modes_.close();
    }
    void render(Canvas& canvas, const Model& model, uint64_t nowMs);
    // Call once on touch release; touch controller handles contact/drag rejection.
    Action touch(int x, int y, const Model& model);
    // A question is up over the page. It takes every tap until it is answered, so the
    // caller leaves its own tap targets on the page alone meanwhile.
    bool asking() const { return question_.active(); }
    // The mode sheet is up over the page, and takes every tap as a question does.
    bool choosingMode() const { return modes_.active(); }
    // The operator can see the companion on this page, with no sheet covering him.
    bool showsSarge() const;
    // Both kinds of hunt pause the care clock until the round ends.
    bool careClockRuns() const { return showsSarge() && careView_ != CareView::Hunt; }
    // Show the reaction once any meter change has been saved.
    void careFinished(CareAction action, const CareState& before, const CareState& after);
    void careActionFailed() { careActionFailed_ = true; }
    // The companion shown on the survey and companion pages.
    Sarge& sarge() { return sarge_; }
    const Sarge& sarge() const { return sarge_; }
private:
    Page page_ = Page::Survey;
    bool rebirthConfirmation_ = false;
    enum class RecordView : uint8_t { Closed, List, Award };
    RecordView recordView_ = RecordView::Closed;
    enum class CareView : uint8_t { Closed, Home, Hunt, Tricks, Tin };
    CareView careView_ = CareView::Closed;
    struct {
        HuntMode mode = HuntMode::Unavailable;
        uint8_t hidden = 0, tried = 0, last = 0;
        bool found = false;
    } hunt_;
    void renderHunt(Canvas& canvas, const Model& model) const;
    char careFeedback_[52] = "";
    bool careActionFailed_ = false;
    uint32_t careFrameMs_ = 0, careFeedbackMs_ = 0;
    uint8_t selectedAward_ = 0;
    // The action a yes to the open question issues.
    Modal question_;
    Action asked_ = Action::None;
    ModeMenu modes_;
    Sarge sarge_;
};

// Native-size current M5PORKCHOP renderer. Useful for parity fixtures and previews.
// mood: 0 neutral, 1 happy, 2 excited, 3 hunting, 4 sleepy, 5 sad, 6 angry.
void drawPig(Canvas& canvas, int x, int y, uint32_t nowMs, uint8_t mood = 0,
             bool faceRight = true, bool walking = false, uint8_t cosmetic = 0,
             bool reducedMotion = false);
} // namespace warhog::ui
