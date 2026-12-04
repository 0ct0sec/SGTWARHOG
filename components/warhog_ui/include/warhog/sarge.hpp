#pragma once
#include "warhog/care.hpp"
#include "warhog/palette.hpp"
#include <cstddef>
#include <cstdint>

namespace warhog::ui {
class Canvas;
struct Model;

// Native-size current M5PORKCHOP renderer. Useful for parity fixtures and previews.
// mood: 0 neutral, 1 happy, 2 excited, 3 hunting, 4 sleepy, 5 sad, 6 angry.
void drawPig(Canvas& canvas, int x, int y, uint32_t nowMs, uint8_t mood = 0,
             bool faceRight = true, bool walking = false, uint8_t cosmetic = 0,
             bool reducedMotion = false);

// One frame of the character. The geometry is the donor's and these fields pose it.
struct PigSprite {
    int x = 0, y = 0;            // Screen pixel just below the middle of the belly.
    uint8_t cell = 3;            // Pixels per authored block. The donor draws at 3.
    int16_t stretch = 256;       // Height in 1/256. The width gives part of the difference back.
    char ears[2] = {'?', '?'};   // Left and right as they appear on screen.
    char eye = 'o';
    char nose[2] = {'0', '0'};
    char tail = 'z';             // 0 leaves it off.
    bool faceRight = true;
    bool eyeForward = false;     // Moves the eye one character toward the snout.
    int8_t earLift[2] = {0, 0};  // Authored pixels. Positive raises that ear.
    int8_t headDrop = 0;         // Authored pixels the head sinks into the body. Negative lifts it.
    int8_t hatLift = 0;          // Authored pixels the headwear floats above the head.
    bool showHoofTips = false;   // A single row peeks out in mid-jump.
    uint8_t cosmetic = 0;
};
// hueMs steps the HYPE look through its inks.
void drawPigSprite(Canvas& canvas, const PigSprite& sprite, uint32_t hueMs);
// Authored pixels a look's headwear stands above the tops of his ears. Zero for a bare head.
int headwearHeight(uint8_t cosmetic);
// Authored pixels from the middle of his head out to the edge of what he wears above his ears:
// the fedora's brim or the crown's outer point. Zero for a bare head.
int headwearReach(uint8_t cosmetic);

namespace sarge {
// What a line is about. The companion asks for a topic and the pool supplies the wording.
enum class Topic : uint8_t {
    Boot, Loading, Return, Idle, Scan, Lore,
    Found, FoundFirst, FoundStrong, FoundWeak, FoundFive, FoundOdd, FoundDfs, FoundHidden, FoundMany,
    FoundWithPosition, FoundWithoutPosition,
    KnownUnchanged, KnownFirstPosition, KnownFused, KnownMoved, KnownRadioChanged, ObservationSaved,
    Quiet, Move, Fast, Ludicrous, EightyEight, Stop,
    GpsBack, GpsLost, NoGps, FusedFix, DeadReckoning, ClockSet,
    Paused, Resumed, Export, Saving, Sync, SyncDone, ReceiptReview, ReceiptProcessing, ReceiptReady, ReceiptProcessed,
    ExportWritten, ExportCurrent, ExportNoEligible, ExportEmpty, ExportFailed,
    SdFault, RadioFault, Retry, LedgerFull,
    LowBattery, CriticalBattery, PowerBack, VoltageLog, RateEstimate, PackEstimate,
    Sleep, Dream, Wake, Poke, PokeMany, PokeAsleep,
    LevelUp, NewRank, Award, Rebirth,
    LookClassic, LookRose, LookIce, LookGold, LookFedora, LookHype, LookCrown, LookAscended,
    Uptime30, Uptime60, Uptime120, Uptime180, Uptime360,
    Trip, Peek, CloseUp, Wrap, Far, Moonwalk, Sneeze, Yawn, Stare, Shake, Sniff, Hop, Hide,
    BiomeBoard, BiomeMeadow, BiomeRoad, BiomeWaste,
    Salute, TailChase, Dig, Glitch, Drill, Star,
    Usb, SchemeDaylight, SchemeClassic, WideWindow, NarrowWindow,
    Clock, Milestone, Ration, Peckish, Restless, Tired, Truffle, Snack, WantsScritch, Scritch,
    Count
};
// The balloon each line is lettered in.
enum class Voice : uint8_t { Say, Shout, Think, Mutter };
struct Line {
    Topic topic;
    Voice voice;
    const char* text; // Beats are separated by '|'. Each gets its own balloon.
};
// Said once when the saved-network total passes this value during a survey.
struct Milestone {
    uint32_t networks;
    const char* text;
};
// Said when UTC reaches this minute.
struct ClockLine {
    uint8_t hour, minute;
    const char* text;
};
extern const Line Lines[];
extern const size_t LineCount;
extern const Milestone Milestones[];
extern const size_t MilestoneCount;
extern const ClockLine ClockLines[];
extern const size_t ClockLineCount;

// Every beat in the pool fits the narrowest window: three rows of 21 characters.
constexpr int BeatColumns = 21, BeatRows = 3, BeatCapacity = BeatColumns * BeatRows + 1;
struct Wrap {
    uint8_t rows = 0, columns = 0;
    uint8_t start[BeatRows] = {}, length[BeatRows] = {};
};
// Breaks a beat at its spaces into the fewest rows, then narrows the block until the rows balance.
// False when a word is wider than maxColumns or the beat needs more than BeatRows.
bool wrap(const char* text, size_t length, int maxColumns, Wrap& out);

// The values a line may quote. Each comes from the model, never from the companion.
struct Facts {
    uint32_t networks = 0, uptimeMinutes = 0;
    uint16_t kph = 0, tour = 1;
    uint8_t level = 1, satellites = 0, channel = 0, scanChannel = 0, rssi = 0;
    int8_t battery = -1;
    int16_t runtimeMinutes = -1;
    bool analyser = false; // The spectrum analyser image is installed beside this one.
    const char* rank = "";
    const char* time = "--:--";
};
// The most recent new identity committed to the journal. Ordinary repeat receptions leave it alone.
struct Discovery {
    uint32_t ordinal = 0;
    uint8_t channel = 0;
    int8_t rssi = 0;
    bool hidden = false, positioned = false;
};
// Copies a line and fills its %-fields. Returns the length written. The result is terminated.
size_t expand(const char* pattern, const Facts& facts, char* out, size_t capacity);

// Routines the companion can run. He chooses his own; previews and tests can ask for one.
enum class Gag : uint8_t {
    None, Enter, Stroll, Sniff, Look, Hop, Yawn, Shake, Sneeze, Stare, Lurk,
    Peek, Wrap, CloseUp, Far, Trip, Moonwalk,
    Alert, Cheer, PokeHappy, PokeStartled, PokeAnnoyed, Hide,
    Doze, Wake, WakeStartled, Paperwork, Transmit, Sulk,
    Salute, TailChase, Dig, Glitch, Listen, Drill, Stargaze, AlertNear, AlertFaint,
    EatRation, FieldNap, HuntTruffle, TrackScent, EarScritch,
    Count
};
enum class Biome : uint8_t { Board, Meadow, Road, Waste, Count };
struct Step;
struct SceneGrid;
} // namespace sarge


// The sergeant living in his window: a small simulation with weight, routines, scenery that
// rolls under him and a balloon for what he says. One instance serves both pages that show him.
class Sarge {
public:
    // The device seeds this once from its hardware generator. A host keeps the fixed default.
    void seed(uint32_t value);
    // Advances to nowMs for a scene of this size in pixels. Reads the model for his context.
    void update(const Model& model, uint64_t nowMs, int sceneWidth, int sceneHeight);
    void windowVisible(bool visible) {
        windowVisible_ = visible;
        if (!visible) watchedExports_ = false;
    }
    // Draws the scene, the companion and his balloon. Nothing lands outside the rectangle.
    void draw(Canvas& canvas, int x, int y, int width, int height) const;
    // Foreground of the window: the restyle on screen. Reduced motion holds HYPE on its first ink.
    uint16_t restyle(const Palette& palette) const;
    // The scheme the page is drawn in. He remarks on a change the next time he is free.
    void scheme(bool daylight) { daylight_ = daylight; }
    // A tap on his window. sceneX counts pixels from the window's left edge, and a tap beside
    // him turns him toward it. Negative means the place is not known.
    void poke(int sceneX = -1);
    // Play the character's response to a completed care interaction.
    void care(CareAction action);
    // The operator asked for one of his learned tricks.
    void trick(BondTrick trick);
    // Choose one of three patches with the same per-boot seed, including in reduced motion.
    uint8_t hideTruffle() { return static_cast<uint8_t>(random(0, 2)); }
    // A missed patch gives a directional sniff toward the truffle.
    void sniffToward(bool right);
    // Starts a routine or a line at once, whatever he was doing.
    void perform(sarge::Gag gag);
    bool say(sarge::Topic topic) { return say(topic, true); }

    bool asleep() const { return asleep_; }
    bool traveling() const { return traveling_; }
    bool speaking() const { return speaking_; }
    bool facingRight() const { return faceRight_; }
    sarge::Gag gag() const { return gag_; }
    sarge::Topic topic() const { return topic_; }
    sarge::Voice voice() const { return voice_; }
    sarge::Biome biome() const;
    // The beat on display. Empty between lines.
    const char* speech() const { return speaking_ ? beat_ : ""; }

private:
    struct Mote {
        float x, y, vx, vy;
        uint16_t ageMs, lifeMs;
        char glyph[4];
        uint8_t ink, kind;
    };
    struct Hoofprint {
        int32_t worldX;
        uint16_t leftMs;
        int8_t facing;
    };
    // The model values whose changes he reacts to.
    struct Seen {
        uint64_t achievements = 0;
        uint32_t networks = 0, discoveries = 0, rank = 0;
        uint32_t unchanged = 0, updates = 0;
        int16_t minuteOfDay = -1;
        uint16_t tour = 0;
        uint8_t activity = 0, level = 0, cosmetic = 0, batteryBand = 0, speedBand = 0, uptimeBand = 0;
        bool ownerReady = false, storageReady = false, radioReady = false, gpsFresh = false;
        bool countsValid = false, ledgerFull = false, timeValid = false, usbHost = false;
    };
    struct Wish {
        sarge::Topic topic;
        uint8_t priority;
        uint32_t leftMs;
        sarge::Discovery discovery;
    };
    enum class Mood : uint8_t { Content, Working, Happy, Excited, Sleepy, Sad, Angry, Weary };

    uint32_t random();
    int random(int low, int high);
    bool chance(int percent);

    void begin();
    void park();
    void observe(const Model& model, bool quietly);
    void observeExports(const Model& model, uint64_t frameMs, bool baseline);
    void fillFacts(const Model& model);
    void tick(uint32_t stepMs);
    void direct(uint32_t stepMs);
    void runScript(uint32_t stepMs);
    void start(sarge::Gag gag, bool calledTrick = false);
    bool interruptible() const;
    void finish();
    void settle();
    void getUp();
    void clearFace();
    void physics(float dt);
    void land(float impact);
    void footfall();
    void wake();
    void stir();
    void feel(Mood mood, uint32_t forMs);
    Mood mood() const;
    float edge(int percent) const;

    void relocate();
    void shiftBiomes(int32_t segment);
    uint8_t chooseBiome(uint8_t avoid);

    void emit(int kind);
    void addMote(float x, float y, float vx, float vy, uint16_t lifeMs, const char* glyph, uint8_t ink, uint8_t kind);
    void moveMotes(uint32_t stepMs);

    void request(sarge::Topic topic, uint8_t priority, uint32_t patienceMs = 12000, sarge::Discovery discovery = {});
    bool say(sarge::Topic topic, bool allowRepeat) { return say(topic, allowRepeat, facts_); }
    bool say(sarge::Topic topic, bool allowRepeat, const sarge::Facts& facts);
    bool known(const char* pattern, const sarge::Facts& facts) const;
    bool sayText(const char* pattern, sarge::Topic topic, sarge::Voice voice, const sarge::Facts& facts);
    bool nextBeat(bool first = false);
    bool tallBeat() const;
    void hush();
    void speech(uint32_t stepMs);
    sarge::Topic ambientTopic();

    PigSprite sprite(int centerX, int horizon) const;
    void drawFooting(const sarge::SceneGrid& grid, int centerX, const PigSprite& pig) const;
    void drawMotes(const sarge::SceneGrid& grid, int centerX) const;
    void drawBalloon(Canvas& canvas, int x, int y, int width, int height, const PigSprite& pig) const;

    // Randomness and time.
    uint32_t rng_ = 0x5A17C0DEu;
    uint32_t nowMs_ = 0;
    bool started_ = false, still_ = false, parked_ = false, worldMade_ = false;
    bool daylight_ = false, daylightSeen_ = false;
    int16_t viewWidth_ = 0, viewHeight_ = 0;

    // Body. Distances are scene pixels and his own plane uses two per block.
    float x_ = 0, vx_ = 0, y_ = 0, vy_ = 0;
    float squash_ = 0, squashV_ = 0, ear_ = 0, earV_ = 0;
    float depth_ = 2, legs_ = 1, stride_ = 0, camera_ = 0;
    float walkLeft_ = 0, walkSpeed_ = 0, travelSpeed_ = 0, pose_ = 0, poseGoal_ = 0, kph_ = 0;
    float home_ = 0; // Where the camera lets him settle. Not always the middle of the window.
    uint8_t depthGoal_ = 2;
    bool faceRight_ = true, grounded_ = true, follow_ = true, standing_ = true, backward_ = false;
    bool hopping_ = false; // From a scripted takeoff until first contact.
    bool asleep_ = false, traveling_ = false, tailFlip_ = false;

    // Face. A zero leaves the mood's own character in place.
    char earsOver_[2] = {0, 0}, eyeOver_ = 0, noseOver_[2] = {0, 0};
    int8_t headDrop_ = 0, side_ = 1;
    bool lean_ = false, noBlink_ = false, flap_ = false, moodHeld_ = false;
    uint8_t jitter_ = 0, twitchEar_ = 0, spins_ = 0;
    Mood moodOver_ = Mood::Content;
    uint32_t blinkMs_ = 0, twitchMs_ = 0, jitterMs_ = 0, tapMs_ = 0, sniffMs_ = 0, spinMs_ = 0, moodMs_ = 0;
    uint32_t blinkInMs_ = 0, twitchInMs_ = 0, shiftInMs_ = 0, effectMs_ = 0;

    // Routine in progress.
    const sarge::Step* script_ = nullptr;
    sarge::Gag gag_ = sarge::Gag::None;
    bool fieldRoutine_ = false; // Finish the care action or called trick before resuming travel.
    uint8_t pc_ = 0;
    bool waiting_ = false;
    uint32_t waitMs_ = 0, idleMs_ = 0, bigInMs_ = 0, drowsyMs_ = 0, napMs_ = 0, dreamMs_ = 0, zMs_ = 0;
    sarge::Topic scriptTopic_ = sarge::Topic::Boot;

    // Context taken from the model.
    Seen seen_{};
    sarge::Facts facts_{};
    sarge::Topic careHint_ = sarge::Topic::Count;
    sarge::Topic positionTopic_ = sarge::Topic::Count;
    bool recordingVoltage_ = false, usingPackEstimate_ = false;
    sarge::Topic receiptTopic_ = sarge::Topic::Count;
    sarge::Topic exportTopic_ = sarge::Topic::Count;
    uint32_t exportAttempt_ = 0, toldExport_ = 0;
    uint32_t backgroundExport_ = 0;
    bool windowVisible_ = true, watchedExports_ = false, reportingManualExport_ = false;
    char rank_[24] = "", time_[6] = "--:--";
    bool scanning_ = false, paused_ = false, fault_ = false, noJournal_ = false, busy_ = false;
    bool syncing_ = false, loading_ = true, quiet_ = false, quietSaid_ = false, gpsFresh_ = false;
    bool said88_ = false, lowWarned_ = false, criticalWarned_ = false;
    uint8_t cosmetic_ = 0, pokes_ = 0, burst_ = 0;
    // Milliseconds since each event. They start long ago.
    uint32_t sincePoke_ = 1000000, sinceFind_ = 1000000, sinceAlert_ = 1000000, sinceCaptureLine_ = 1000000;
    uint32_t sinceMoveLine_ = 1000000, sinceGpsLine_ = 1000000, burstMs_ = 1000000;
    uint32_t sinceUsbLine_ = 1000000, sinceWindowLine_ = 1000000;
    uint32_t movedMs_ = 0, noFixMs_ = 0, quietMs_ = 0, captureLineGapMs_ = 0, familiarLeftMs_ = 0;

    // Scenery. Each stretch of the world keeps the biome chosen when it came into range.
    int32_t segment_ = 0;
    uint8_t biomes_[5] = {0, 0, 0, 0, 0};

    // Speech.
    Wish wishes_[4] = {};
    uint8_t wishCount_ = 0, linePriority_ = 0;
    const char* milestoneText_ = nullptr;
    const char* clockText_ = nullptr;
    char line_[200] = "", scratch_[200] = "", beat_[sarge::BeatCapacity] = "";
    uint16_t lineAt_ = 0, beatLength_ = 0, shown_ = 0;
    uint32_t beatMs_ = 0, holdMs_ = 0, chatterMs_ = 0, mouthRestMs_ = 0;
    uint32_t breathMs_ = 0; // The balloon is down between two beats of one line.
    bool speaking_ = false, seated_ = false;
    sarge::Topic topic_ = sarge::Topic::Boot;
    sarge::Voice voice_ = sarge::Voice::Say;
    uint16_t recent_[24] = {};
    uint8_t recentAt_ = 0;

    Mote motes_[12] = {};
    Hoofprint prints_[8] = {};
    uint8_t nextPrint_ = 0;
};
} // namespace warhog::ui
