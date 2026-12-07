#include "warhog/ui.hpp"
#include "warhog/progression.hpp"
#include "../components/warhog_ui/src/companion/sarge_internal.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace warhog::ui;
using namespace warhog::ui::sarge;

namespace {
// The two scenes he is drawn in: the survey page's window and the companion page's.
constexpr int NarrowW = 142, NarrowH = 83, WideW = 302, WideH = 82;
constexpr uint32_t FrameMs = 40;

Model surveying() {
    Model m;
    m.ownerReady = m.radioReady = m.scanning = m.storageReady = m.journalCountsValid = true;
    m.timeValid = true;
    m.activity = Activity::Surveying;
    m.level = 42;
    m.networks24 = 1284;
    m.networks5 = 637;
    m.lastChannel = 6;
    m.lastRssi = -62;
    m.discoveriesThisBoot = 1;
    m.discovery = {m.networks24 + m.networks5, m.lastChannel, m.lastRssi, false, false};
    m.battery.percent = 65;
    std::strcpy(m.time, "14:32");
    std::strcpy(m.title, "SIGNAL SGT");
    return m;
}

// A scene with eight pixels of margin all round, so anything drawn outside it shows.
struct Rig {
    static constexpr int Margin = 8, W = WideW + 2 * Margin, H = NarrowH + 2 * Margin;
    static constexpr uint16_t Untouched = 0x1234;
    std::array<uint16_t, W * H> pixels{};
    Canvas canvas{pixels.data(), W, H};
    Sarge sarge;
    Model model = surveying();
    uint32_t now = 1000;
    int width = NarrowW, height = NarrowH;
    explicit Rig(uint32_t seed = 7, bool daylight = false) {
        sarge.seed(seed);
        canvas.setDaylight(daylight);
    }
    void frame() {
        sarge.update(model, now, width, height);
        now += FrameMs;
    }
    void run(uint32_t ms) {
        for (const uint32_t end = now + ms; now < end;) frame();
    }
    template <class Done> bool until(uint32_t limitMs, Done done) {
        for (const uint32_t end = now + limitMs; now < end;) {
            frame();
            if (done()) return true;
        }
        return false;
    }
    void draw() {
        pixels.fill(Untouched);
        sarge.draw(canvas, Margin, Margin, width, height);
    }
    bool inScene(int x, int y) const {
        return x >= Margin && y >= Margin && x < Margin + width && y < Margin + height;
    }
    int count(uint16_t color) {
        draw();
        return static_cast<int>(std::count(pixels.begin(), pixels.end(), color));
    }
    // A new network reaches the ledger.
    void discover(bool positioned = false, bool hidden = false) {
        ++model.networks24;
        ++model.discoveriesThisBoot;
        model.discovery = {model.networks24 + model.networks5, model.lastChannel, model.lastRssi, hidden, positioned};
    }
    // Lets him finish what he is saying.
    void silence() {
        assert(until(40000, [&] { return !sarge.speaking(); }));
        run(200);
    }
    // Waits out the boot line and the first small talk, until he is silent with nothing to do.
    void quietMoment() {
        run(30000);
        for (int attempt = 0; attempt < 8; ++attempt) {
            assert(until(40000, [&] { return !sarge.speaking(); }));
            run(6500);
            if (!sarge.speaking()) break;
        }
        assert(!sarge.speaking());
        sarge.perform(Gag::None);
    }
    bool hears(Topic topic, uint32_t limitMs) {
        return until(limitMs, [&] { return sarge.speaking() && sarge.topic() == topic; });
    }
};

bool printable(const char* text) {
    for (; *text; ++text) if (*text < 32 || *text > 126) return false;
    return true;
}
// Counts the beats of an expanded line and requires each to fit the narrowest balloon.
unsigned checkBeats(const std::string& text) {
    unsigned beats = 0;
    std::string previous;
    for (size_t at = 0; at <= text.size();) {
        const size_t end = std::min(text.find('|', at), text.size());
        assert(end > at); // No empty beat.
        // A beat that repeats the one before it would look like a balloon that never changed.
        assert(text.substr(at, end - at) != previous);
        previous = text.substr(at, end - at);
        assert(end - at < static_cast<size_t>(BeatCapacity));
        Wrap block;
        assert(wrap(text.data() + at, end - at, BeatColumns, block));
        assert(block.rows >= 1 && block.rows <= BeatRows && block.columns <= BeatColumns);
        // The rows cover the beat in order, without overlap.
        size_t covered = 0;
        for (int row = 0; row < block.rows; ++row) {
            assert(block.length[row] >= 1 && block.length[row] <= block.columns);
            assert(block.start[row] >= covered);
            covered = static_cast<size_t>(block.start[row]) + block.length[row];
        }
        assert(covered == end - at);
        ++beats;
        at = end + 1;
    }
    return beats;
}
void checkLine(const char* pattern, const Facts& worst) {
    assert(pattern && *pattern && printable(pattern));
    for (const char* at = pattern; *at; ++at) {
        if (*at != '%') continue;
        ++at;
        assert(*at && std::strchr("nxlopskmbechrtua%", *at)); // Only fields that expand() knows.
    }
    char expanded[200];
    const size_t length = expand(pattern, worst, expanded, sizeof(expanded));
    assert(length && length + 1 < sizeof(expanded) && printable(expanded));
    const unsigned beats = checkBeats(expanded);
    assert(beats >= 1 && beats <= 4);
}

void checkPool() {
    // The longest value each field can take.
    Facts worst;
    worst.networks = 4294967295u;
    worst.uptimeMinutes = 99999u * 60u;
    worst.kph = 999;
    worst.tour = 65535;
    worst.level = 100;
    worst.satellites = 255;
    worst.channel = worst.scanChannel = 177;
    worst.rssi = 127;
    worst.battery = 100;
    worst.runtimeMinutes = INT16_MAX;
    worst.rank = "WIRELESS WARRANT ACTUAL";
    worst.time = "23:59";
    std::set<std::string> seen;
    std::array<unsigned, static_cast<size_t>(Topic::Count)> perTopic{};
    for (size_t i = 0; i < LineCount; ++i) {
        const Line& line = Lines[i];
        assert(line.topic < Topic::Count && line.topic != Topic::Clock && line.topic != Topic::Milestone);
        checkLine(line.text, worst);
        assert(seen.insert(line.text).second); // No line twice.
        ++perTopic[static_cast<size_t>(line.topic)];
        if (line.topic == Topic::Sync)
            assert(std::count(line.text, line.text + std::strlen(line.text), '|') == 2);
        // A look is chosen on the page with the wide window, whose rows hold 26 characters. A line
        // that greets headwear keeps to one row a beat there, so its balloon clears what it is about.
        if (line.topic == Topic::LookFedora || line.topic == Topic::LookCrown || line.topic == Topic::LookAscended)
            for (const char* at = line.text; *at;) {
                const size_t beat = std::strcspn(at, "|");
                assert(beat <= 26);
                at += beat + (at[beat] == '|');
            }
    }
    for (size_t topic = 0; topic < perTopic.size(); ++topic) {
        const bool tabled = topic == static_cast<size_t>(Topic::Clock) || topic == static_cast<size_t>(Topic::Milestone);
        assert(tabled || perTopic[topic] >= 1);
    }
    // Small talk has to last, or he repeats himself within the hour.
    assert(perTopic[static_cast<size_t>(Topic::Idle)] >= 60);
    assert(perTopic[static_cast<size_t>(Topic::Found)] >= 10);
    for (Topic topic : {Topic::ReceiptReview, Topic::ReceiptProcessing, Topic::ReceiptReady, Topic::ReceiptProcessed})
        assert(perTopic[static_cast<size_t>(topic)] >= 3);
    assert(LineCount >= 250);
    uint32_t previous = 0;
    for (size_t i = 0; i < MilestoneCount; ++i) {
        assert(Milestones[i].networks > previous);
        previous = Milestones[i].networks;
        checkLine(Milestones[i].text, worst);
        assert(seen.insert(Milestones[i].text).second);
    }
    std::set<int> minutes;
    for (size_t i = 0; i < ClockLineCount; ++i) {
        assert(ClockLines[i].hour < 24 && ClockLines[i].minute < 60);
        assert(minutes.insert(ClockLines[i].hour * 60 + ClockLines[i].minute).second);
        checkLine(ClockLines[i].text, worst);
        assert(seen.insert(ClockLines[i].text).second);
    }
}

void checkLineRotation() {
    // These GPS lines have distinct opening beats. Some require a satellite count.
    unsigned withoutCount = 0, withCount = 0;
    for (size_t i = 0; i < LineCount; ++i) {
        if (Lines[i].topic != Topic::GpsBack) continue;
        if (std::strstr(Lines[i].text, "%s")) ++withCount;
        else ++withoutCount;
    }
    assert(withoutCount >= 2 && withCount >= 1);
    for (uint32_t seed = 1; seed <= 8; ++seed) {
        Rig rig(seed);
        rig.model.gpsFresh = true;
        rig.model.fixSource = FixSource::Gnss;
        rig.frame();
        const auto next = [&] {
            assert(rig.sarge.say(Topic::GpsBack));
            return std::string(rig.sarge.speech());
        };
        std::vector<std::string> first;
        for (unsigned i = 0; i < withoutCount; ++i) {
            const auto line = next();
            assert(std::find(first.begin(), first.end(), line) == first.end());
            first.push_back(line);
        }
        // Even after the history wraps, a repeated request gets the least recent choice.
        for (unsigned i = 0; i < 50; ++i) assert(next() == first[i % first.size()]);
        rig.model.satellites = 9;
        rig.frame();
        // Newly eligible lines all get a turn before any of the old ones comes back.
        for (unsigned i = 0; i < withCount; ++i) {
            const auto line = next();
            assert(std::find(first.begin(), first.end(), line) == first.end());
            first.push_back(line);
        }
    }
}

void checkWrap() {
    Wrap block;
    assert(wrap("A BB CCC", 8, 21, block) && block.rows == 1 && block.columns == 8);
    // Rows are balanced: the block narrows while the row count holds.
    assert(wrap("AA BB CC DD", 11, 8, block) && block.rows == 2 && block.columns == 5);
    assert(block.start[0] == 0 && block.length[0] == 5 && block.start[1] == 6 && block.length[1] == 5);
    assert(wrap("  LEADING AND TRAILING  ", 24, 21, block) && block.rows == 1 && block.start[0] == 2 && block.length[0] == 20);
    assert(wrap("ONE TWO THREE FOUR FIVE SIX SEVEN EIGHT NINE TEN ELEVEN", 55, 21, block) && block.rows == 3);
    assert(!wrap("ONE TWO THREE FOUR FIVE SIX SEVEN EIGHT NINE TEN ELEVEN TWELVE", 62, 21, block));
    assert(!wrap("ABCDEFGHIJKLMNOPQRSTUVWXYZ", 26, 21, block)); // One word wider than the balloon.
    assert(!wrap("AAAAAAAAAAAAAAAAAAAA BBBBBBBBBBBBBBBBBBBB CCCCCCCCCCCCCCCCCCCC DDDD", 67, 21, block)); // Four rows.
    assert(!wrap("", 0, 21, block) && !wrap(nullptr, 4, 21, block) && !wrap("A", 1, 0, block));
    assert(!wrap("     ", 5, 21, block));

    Facts facts;
    facts.networks = 1337;
    facts.level = 42;
    facts.tour = 3;
    facts.satellites = 14;
    facts.kph = 100;
    facts.battery = 9;
    facts.runtimeMinutes = 75;
    facts.channel = 6;
    facts.scanChannel = 44;
    facts.rssi = 71;
    facts.uptimeMinutes = 125;
    facts.rank = "SIGNAL SGT";
    facts.time = "13:37";
    char out[64];
    const auto expands = [&](const char* pattern, const char* expected) {
        const size_t length = expand(pattern, facts, out, sizeof(out));
        return length == std::strlen(expected) && !std::strcmp(out, expected);
    };
    assert(expands("%n %x %l %o %s", "1337 539 42 3 14"));
    assert(expands("%k KM/H %m M", "100 KM/H 4 M")); // 27.8 m/s for 140 ms.
    assert(expands("%b%% CH%c CH%h -%r DBM", "9% CH6 CH44 -71 DBM"));
    assert(expands("ABOUT %e MINUTES", "ABOUT 75 MINUTES"));
    assert(expands("%p AT %t UP %uH", "SIGNAL SGT AT 13:37 UP 2H"));
    assert(expands("NO FIELDS", "NO FIELDS") && expands("ODD %q FIELD%", "ODD  FIELD"));
    facts.battery = -1;
    assert(expands("%b", "0"));
    // A full buffer stays terminated.
    char tiny[6];
    assert(expand("%n NETWORKS", facts, tiny, sizeof(tiny)) == 5 && !std::strcmp(tiny, "1337 "));
    assert(expand("ABC", facts, tiny, 1) == 0 && tiny[0] == 0);
}

// At native size the only change to a resting donor frame is the tail's translation.
void checkSpriteMatchesDonorPath() {
    constexpr char Ears[7][2] = {{'?', '?'}, {'^', '^'}, {'!', '!'}, {'|', '|'}, {'v', 'v'}, {'.', '.'}, {'\\', '/'}};
    constexpr char Eyes[7] = {'o', '^', '@', '=', '-', 'T', '#'};
    std::array<uint16_t, Width * Height> posed{}, donor{};
    Canvas a(posed.data()), b(donor.data());
    for (bool daylight : {false, true}) {
        a.setDaylight(daylight);
        b.setDaylight(daylight);
        for (uint8_t mood = 0; mood < 7; ++mood) {
            for (bool right : {false, true}) {
                for (uint8_t look = 0; look < 8; ++look) {
                    a.clear();
                    b.clear();
                    PigSprite sprite;
                    sprite.x = 100 + 54;
                    sprite.y = 90 + 68;
                    sprite.ears[0] = Ears[mood][0];
                    sprite.ears[1] = Ears[mood][1];
                    sprite.eye = Eyes[mood];
                    sprite.faceRight = right;
                    sprite.cosmetic = look;
                    drawPigSprite(a, sprite, 0);
                    drawPig(b, 100, 90, 0, mood, right, false, look, true);
                    const int left = right ? 100 - 18 : 100 + 108;
                    const int bodyY = 90 + 44;
                    // The original tail occupies a separate character outside the body.
                    b.fillRect(left, bodyY, 15, 21, b.palette().background);
                    b.text(left + (right ? 9 : -9), bodyY, "z", restyleInk(b.palette().pig, look, 0), 3);
                    assert(posed == donor);
                }
            }
        }
    }
    // Two pixels per block gives about four ninths of the native sprite's area.
    a.setDaylight(false);
    a.clear();
    PigSprite small;
    small.x = 100;
    small.y = 120;
    small.cell = 2;
    drawPigSprite(a, small, 0);
    int painted = 0;
    for (int y = 0; y < Height; ++y) for (int x = 0; x < Width; ++x) painted += a.readPixel(x, y) != Classic.background;
    assert(painted > 1500 && painted < 3200);
    // A sprite far outside the target writes nothing out of bounds.
    std::array<uint16_t, Width * Height + 2> guarded{};
    guarded.front() = guarded.back() = 0xBEEF;
    Canvas c(guarded.data() + 1);
    for (int x : {-400, -40, 0, 160, 330, 700}) for (int y : {-300, 0, 120, 250, 600}) for (uint8_t cell = 1; cell <= 6; ++cell) {
        PigSprite far;
        far.x = x; far.y = y; far.cell = cell; far.showHoofTips = true; far.stretch = cell & 1 ? 180 : 330; far.cosmetic = 7;
        drawPigSprite(c, far, 0);
    }
    assert(guarded.front() == 0xBEEF && guarded.back() == 0xBEEF);
}

void checkTailsJoinBody() {
    std::array<uint16_t, Width * Height> bare{}, tailed{};
    Canvas a(bare.data()), b(tailed.data());
    PigSprite pig;
    pig.x = Width / 2;
    pig.y = Height / 2;
    for (bool right : {false, true}) for (uint8_t cell = 1; cell <= 6; ++cell) {
        pig.faceRight = right;
        pig.cell = cell;
        pig.tail = 0;
        a.clear();
        drawPigSprite(a, pig, 0);
        for (char tail : {'z', '~'}) {
            pig.tail = tail;
            b.clear();
            drawPigSprite(b, pig, 0);
            int added = 0, contacts = 0;
            for (int y = 0; y < Height; ++y) for (int x = 0; x < Width; ++x) {
                if (a.readPixel(x, y) == b.readPixel(x, y)) continue;
                assert(b.readPixel(x, y) == b.palette().pig.body);
                assert(right ? x < pig.x : x > pig.x);
                ++added;
                contacts += a.readPixel(x + (right ? 1 : -1), y) == a.palette().pig.body;
            }
            assert(added > 0 && contacts > 0);
        }
    }
}

void checkHoofTipPixels() {
    std::array<uint16_t, Width * Height> bare{}, jumping{};
    Canvas a(bare.data()), b(jumping.data());
    PigSprite pig;
    pig.x = Width / 2;
    pig.y = Height / 2;
    for (bool daylight : {false, true}) for (bool right : {false, true}) for (uint8_t cell = 1; cell <= 6; ++cell) {
        a.setDaylight(daylight);
        b.setDaylight(daylight);
        a.clear();
        b.clear();
        pig.cell = cell;
        pig.faceRight = right;
        pig.showHoofTips = false;
        drawPigSprite(a, pig, 0);
        pig.showHoofTips = true;
        drawPigSprite(b, pig, 0);
        // The belly stays put. The only added pixels are two attached, three-block-wide tips.
        const auto ground = bare.begin() + pig.y * Width;
        assert(std::equal(bare.begin(), ground, jumping.begin()));
        assert(std::all_of(ground, bare.end(), [&](uint16_t pixel) { return pixel == a.palette().background; }));
        const auto below = jumping.begin() + (pig.y + cell) * Width;
        assert(std::all_of(below, jumping.end(), [&](uint16_t pixel) { return pixel == b.palette().background; }));
        for (int x = 0; x < Width; ++x) {
            const int dx = x - pig.x;
            const bool tip = (-10 * cell <= dx && dx < -7 * cell) || (7 * cell <= dx && dx < 10 * cell);
            if (tip) assert(a.readPixel(x, pig.y - 1) == a.palette().pig.body);
            for (int y = pig.y; y < pig.y + cell; ++y)
                assert(b.readPixel(x, y) == (tip ? b.palette().pig.body : b.palette().background));
        }
    }
}

// A slot is a palette entry. Both schemes must draw every pixel from the same one.
bool sameSlot(uint16_t dark, uint16_t light) {
    const Palette& a = Classic;
    const Palette& b = Daylight;
    const std::pair<uint16_t, uint16_t> slots[] = {
        {a.background, b.background}, {a.panel, b.panel}, {a.text, b.text}, {a.secondary, b.secondary},
        {a.muted, b.muted}, {a.edge, b.edge}, {a.accent, b.accent}, {a.onAccent, b.onAccent},
        {a.pig.body, b.pig.body}, {a.pig.rose, b.pig.rose}, {a.pig.ice, b.pig.ice}, {a.pig.gold, b.pig.gold},
        {a.pig.green, b.pig.green}, {a.pig.violet, b.pig.violet}, {a.paper, b.paper}, {a.paperInk, b.paperInk}};
    for (const auto& slot : slots) if (slot.first == dark && slot.second == light) return true;
    const uint16_t darkInks[] = {a.pig.body, a.pig.rose, a.pig.gold, a.pig.green, a.pig.ice, a.pig.violet};
    const uint16_t lightInks[] = {b.pig.body, b.pig.rose, b.pig.gold, b.pig.green, b.pig.ice, b.pig.violet};
    for (int i = 0; i < 6; ++i) for (int step = 1; step <= 7; ++step)
        if (dark == windowShade(a, darkInks[i], step) && light == windowShade(b, lightInks[i], step)) return true;
    return false;
}

void checkBootAndSpeech() {
    Rig rig;
    rig.frame();
    assert(rig.sarge.gag() == Gag::Enter && !rig.sarge.speaking());
    // He starts above the window: the first frame holds scenery and no pig.
    assert(rig.count(Classic.pig.body) == 0);
    assert(rig.until(2500, [&] { return rig.count(Classic.pig.body) > 1500; }));
    assert(rig.hears(Topic::Boot, 4000));
    assert(rig.sarge.voice() == Voice::Say && std::strlen(rig.sarge.speech()) >= 1);
    // The balloon's fill is the first step off the background.
    rig.run(600);
    const uint16_t sheet = windowShade(Classic, Classic.pig.body, WindowSheet);
    assert(rig.count(sheet) > 100);
    // A line is told beat by beat and then he falls silent.
    std::set<std::string> beats;
    assert(rig.until(30000, [&] {
        if (rig.sarge.speaking()) beats.insert(rig.sarge.speech());
        return !rig.sarge.speaking();
    }));
    assert(!beats.empty() && beats.size() <= 4 && rig.sarge.speech()[0] == 0);
    for (const auto& beat : beats) assert(checkBeats(beat) == 1);
    assert(rig.count(sheet) == 0);
    // Small talk follows on its own, with silence in between.
    unsigned lines = 0, silent = 0, frames = 0;
    bool wasSpeaking = false;
    std::set<int> topics;
    for (; frames < 15 * 60 * 25; ++frames) {
        rig.frame();
        if (rig.sarge.speaking() && !wasSpeaking) { ++lines; topics.insert(static_cast<int>(rig.sarge.topic())); }
        if (!rig.sarge.speaking()) ++silent;
        wasSpeaking = rig.sarge.speaking();
    }
    // A quarter of an hour: a line every half minute or so, never a monologue.
    assert(lines >= 8 && lines <= 45);
    assert(silent > frames / 2);
    assert(topics.size() >= 2);
}

void checkDiscoveryContext() {
    bool withPosition = false, withoutPosition = false, heardBurst = false, heardQueuedChannel = false;
    for (uint32_t seed = 1; seed <= 120 && !(withPosition && withoutPosition && heardBurst && heardQueuedChannel); ++seed) {
        Rig rig(seed);
        const bool positioned = seed % 2 == 0;
        // The current GPS fix can differ from the fix committed with the observation.
        rig.model.gpsFresh = !positioned;
        rig.quietMoment();
        rig.discover(positioned);
        rig.model.lastRssi = -30; // A strong duplicate was the last AP returned by the dwell.
        std::strcpy(rig.model.lastSsid, "<HIDDEN>");
        rig.frame();
        assert(rig.sarge.gag() == Gag::Alert);
        assert(rig.sarge.topic() != Topic::FoundHidden && rig.sarge.topic() != Topic::FoundStrong);
        assert(rig.sarge.topic() != (positioned ? Topic::FoundWithoutPosition : Topic::FoundWithPosition));
        if (rig.sarge.speaking() && rig.sarge.topic() == Topic::FoundWithPosition) withPosition = true;
        if (rig.sarge.speaking() && rig.sarge.topic() == Topic::FoundWithoutPosition) withoutPosition = true;

        if (!heardBurst) {
            Rig batch(seed);
            batch.quietMoment();
            for (int i = 0; i < 6; ++i) batch.discover();
            heardBurst = batch.hears(Topic::FoundMany, 4000);
        }
        if (!heardQueuedChannel) {
            Rig queued(seed);
            queued.quietMoment();
            // A short balloon holds the remark in the queue while the next discovery comes in.
            for (unsigned attempt = 0; attempt < 100; ++attempt) {
                assert(queued.sarge.say(Topic::Found));
                if (!std::strcmp(queued.sarge.speech(), "BINGO.")) break;
            }
            assert(!std::strcmp(queued.sarge.speech(), "BINGO."));
            queued.model.lastChannel = 3;
            queued.discover();
            queued.frame();
            queued.model.lastChannel = 11;
            queued.discover();
            if (queued.hears(Topic::FoundOdd, 4000)) {
                assert(std::strstr(queued.sarge.speech(), "CHANNEL 3"));
                heardQueuedChannel = true;
            }
        }
    }
    assert(withPosition && withoutPosition && heardBurst && heardQueuedChannel);
}

void checkSurveyRecordRemarks() {
    using warhog::ObservationUpdate;
    const std::pair<ObservationUpdate, Topic> examples[] = {
        {ObservationUpdate::FirstMapped, Topic::KnownFirstPosition},
        {ObservationUpdate::FirstFused, Topic::KnownFused},
        {ObservationUpdate::ReceiverMoved, Topic::KnownMoved},
        {ObservationUpdate::RadioChanged, Topic::KnownRadioChanged},
        {ObservationUpdate::Untracked, Topic::ObservationSaved}
    };
    for (const auto& [reason, expected] : examples) {
        bool heardReason = false;
        for (uint32_t seed = 1; seed <= 12 && !heardReason; ++seed) {
            Rig rig(seed);
            rig.quietMoment();
            ++rig.model.updatesThisBoot;
            rig.model.lastUpdate = reason;
            // A duplicate later in the same dwell owns the RECON row.
            ++rig.model.unchangedThisBoot;
            rig.model.lastUnchanged = true;
            rig.model.lastSaved = false;
            assert(rig.until(400, [&] { return rig.sarge.speaking(); }));
            assert(rig.sarge.topic() == expected || rig.sarge.topic() == Topic::ObservationSaved);
            heardReason = rig.sarge.topic() == expected;
            assert(rig.sarge.gag() != Gag::Alert);
            rig.silence();
            ++rig.model.updatesThisBoot;
            assert(!rig.hears(expected, 1000)); // Several appends share the discovery remark cooldown.
        }
        assert(heardReason);
    }

    for (bool sameFrame : {true, false}) {
        Rig fused;
        fused.quietMoment();
        ++fused.model.updatesThisBoot;
        fused.model.lastUpdate = ObservationUpdate::FirstFused;
        if (!sameFrame) fused.frame();
        fused.model.achievements |= warhog::FusedTrail;
        assert(fused.hears(Topic::KnownFused, 1000));
        assert(fused.sarge.gag() == Gag::Cheer);
        assert(!fused.hears(Topic::Award, 12000));
    }

    Rig rig;
    rig.model.speedKph = 8; // Walk so spontaneous naps don't affect the speech count.
    rig.model.gpsFresh = true;
    rig.model.unchangedThisBoot = 17;
    rig.model.lastUnchanged = true;
    rig.model.updatesThisBoot = 4;
    rig.model.lastUpdate = ObservationUpdate::ReceiverMoved;
    // A sticky last-reception row and counts already on screen are not new events.
    assert(!rig.until(4 * 60000, [&] {
        return rig.sarge.speaking() && (rig.sarge.topic() == Topic::KnownUnchanged ||
               rig.sarge.topic() == Topic::KnownMoved || rig.sarge.topic() == Topic::ObservationSaved);
    }));
    unsigned remarks = 0;
    bool wasRemarking = false;
    for (int frame = 0; frame < 10 * 60000 / int(FrameMs); ++frame) {
        if (frame % 5 == 0) ++rig.model.unchangedThisBoot;
        rig.frame();
        const bool remarking = rig.sarge.speaking() && rig.sarge.topic() == Topic::KnownUnchanged;
        if (remarking && !wasRemarking) ++remarks;
        wasRemarking = remarking;
    }
    assert(remarks > 0 && remarks <= 22);
    rig.run(45000);
    assert(!rig.hears(Topic::KnownUnchanged, 3 * 60000)); // Receptions stopped, the old row is still up.
}

void checkReactions() {
    {
        // A new network always gives him a start. A remark follows some of the time.
        Rig rig;
        rig.quietMoment();
        rig.discover();
        rig.frame();
        assert(rig.sarge.gag() == Gag::Alert);
        const auto remarking = [&] {
            const Topic said = rig.sarge.topic();
            return rig.sarge.speaking() &&
                   (said == Topic::Found || said == Topic::FoundStrong || said == Topic::FoundWeak || said == Topic::FoundFive ||
                    said == Topic::FoundOdd || said == Topic::FoundDfs || said == Topic::FoundHidden || said == Topic::FoundMany ||
                    said == Topic::FoundWithPosition || said == Topic::FoundWithoutPosition);
        };
        bool remarked = rig.until(600, remarking);
        for (int find = 0; find < 12 && !remarked; ++find) {
            rig.run(6000);
            rig.discover();
            remarked = rig.until(4500, remarking);
        }
        assert(remarked);
        rig.silence();
        // A stream of networks does not become a stream of remarks.
        unsigned remarks = 0;
        bool wasSpeaking = true;
        for (int i = 0; i < 60 * 25; ++i) {
            if (i % 12 == 0) rig.discover();
            rig.frame();
            if (rig.sarge.speaking() && !wasSpeaking) ++remarks;
            wasSpeaking = rig.sarge.speaking();
        }
        assert(remarks <= 6);
    }
    {
        // The first network ever is announced at once.
        Rig rig;
        rig.model.networks24 = rig.model.networks5 = 0;
        rig.run(1200);
        rig.discover();
        assert(rig.hears(Topic::FoundFirst, 600));
        // A line that quotes a reading is not said without the reading.
        rig.silence();
        rig.model.scanChannel = 0;
        rig.model.satellites = 0;
        rig.model.battery.percent = -1;
        rig.frame();
        for (int attempt = 0; attempt < 300; ++attempt) {
            for (Topic topic : {Topic::Scan, Topic::GpsBack, Topic::LowBattery, Topic::Move, Topic::Fast}) {
                if (!rig.sarge.say(topic)) continue;
                assert(!std::strstr(rig.sarge.speech(), "CHANNEL 0") && !std::strstr(rig.sarge.speech(), "0 SATELLITES"));
                assert(!std::strstr(rig.sarge.speech(), "0 BIRDS") && !std::strstr(rig.sarge.speech(), "BATTERY 0"));
                assert(std::strncmp(rig.sarge.speech(), "0 KM/H", 6) != 0 && std::strncmp(rig.sarge.speech(), "0%", 2) != 0);
            }
        }
    }
    {
        // Totals that mean something to a certain kind of person.
        Rig rig;
        rig.model.networks24 = 41;
        rig.model.networks5 = 0;
        rig.run(1200);
        rig.discover();
        assert(rig.hears(Topic::Milestone, 600) && std::strstr(rig.sarge.speech(), "42"));
        // A replay finishing is not a survey passing a total.
        Rig loading;
        loading.model.journalCountsValid = false;
        loading.model.networks24 = loading.model.networks5 = 0;
        loading.run(1200);
        loading.model.journalCountsValid = true;
        loading.model.networks24 = 5000;
        assert(!loading.hears(Topic::Milestone, 20000));
    }
    {
        // Promotion, decoration and rebirth interrupt whatever he was saying.
        Rig rig;
        rig.run(2500);
        ++rig.model.level;
        rig.frame();
        assert(rig.sarge.gag() == Gag::Cheer);
        assert(rig.hears(Topic::LevelUp, 600) && std::strstr(rig.sarge.speech(), "LEVEL"));
        // News of the same weight waits its turn.
        rig.model.level = 50;
        std::strcpy(rig.model.title, "FIELD SCRIBE");
        rig.frame();
        assert(rig.sarge.topic() == Topic::LevelUp);
        assert(rig.sarge.gag() == Gag::Salute); // A new rank is received at attention.
        assert(rig.hears(Topic::NewRank, 11000));
        rig.silence();
        rig.model.achievements |= 4;
        assert(rig.hears(Topic::Award, 600));
        rig.silence();
        ++rig.model.reincarnations;
        assert(rig.hears(Topic::Rebirth, 600));
        rig.silence();
        rig.model.selectedCosmetic = 4;
        assert(rig.hears(Topic::LookFedora, 600));
    }
    {
        // The clock, the battery and the survey's own state.
        Rig rig;
        rig.quietMoment();
        std::strcpy(rig.model.time, "13:36");
        rig.run(200);
        std::strcpy(rig.model.time, "13:37");
        assert(rig.hears(Topic::Clock, 21000) && std::strstr(rig.sarge.speech(), "13:37"));
        rig.model.battery.percent = 18;
        assert(rig.hears(Topic::LowBattery, 600)); // Cuts in on the remark about the time.
        rig.silence();
        // Hovering around a threshold is not news.
        for (int percent : {21, 19, 22, 20, 24}) {
            rig.model.battery.percent = static_cast<int8_t>(percent);
            assert(!rig.hears(Topic::LowBattery, 400));
        }
        rig.silence();
        rig.model.battery.percent = 5;
        assert(rig.hears(Topic::CriticalBattery, 600));
        rig.silence();
        rig.model.battery.percent = 60;
        assert(rig.hears(Topic::PowerBack, 600));
        rig.silence();
        rig.model.storageReady = false;
        assert(rig.hears(Topic::SdFault, 600));
        rig.silence();
        rig.model.storageReady = true;
        rig.model.activity = Activity::RadioError;
        rig.model.radioReady = rig.model.scanning = false;
        assert(rig.hears(Topic::RadioFault, 600));
        rig.silence();
        rig.model.ledgerFull = true;
        assert(rig.hears(Topic::LedgerFull, 600));
    }
    {
        Rig rig;
        rig.quietMoment();
        rig.model.activity = Activity::Paused;
        rig.model.scanning = false;
        assert(rig.hears(Topic::Paused, 600));
        rig.silence();
        rig.model.activity = Activity::Surveying;
        rig.model.scanning = true;
        assert(rig.hears(Topic::Resumed, 600));
        rig.silence();
        rig.model.activity = Activity::Synchronizing;
        rig.model.uploadBusy = true;
        assert(rig.hears(Topic::Sync, 600));
        rig.silence();
        rig.model.activity = Activity::Surveying;
        rig.model.uploadBusy = false;
        assert(rig.hears(Topic::SyncDone, 600));
        rig.silence();
        rig.model.activity = Activity::Synchronizing;
        assert(rig.hears(Topic::Sync, 600));
        rig.model.activity = Activity::RadioError;
        rig.model.radioReady = false;
        assert(rig.hears(Topic::RadioFault, 600));
    }
    {
        // A short sync can finish while Sarge is still reading a promotion.
        Rig rig;
        rig.quietMoment();
        ++rig.model.level;
        assert(rig.hears(Topic::LevelUp, 600));
        rig.model.activity = Activity::Synchronizing;
        rig.frame();
        rig.model.activity = Activity::Surveying;
        assert(!rig.hears(Topic::Sync, 12000));
    }
    {
        // A pause line waiting behind a promotion is stale when the screen wakes to an active survey.
        Rig rig;
        rig.quietMoment();
        ++rig.model.level;
        assert(rig.hears(Topic::LevelUp, 600));
        rig.model.activity = Activity::Paused;
        rig.frame();
        rig.now += 60000;
        rig.model.activity = Activity::Surveying;
        assert(!rig.hears(Topic::Paused, 600));
    }
}

// A line is delivered with timing: the balloon comes down between beats, longest before the last.
void checkDelivery() {
    Rig rig;
    rig.quietMoment();
    const uint16_t sheet = windowShade(Classic, Classic.pig.body, WindowSheet);
    assert(rig.sarge.say(Topic::Sync)); // Every line on this topic has three beats.
    std::vector<unsigned> breaths;
    std::set<std::string> beats;
    unsigned down = 0;
    while (rig.sarge.speaking()) {
        beats.insert(rig.sarge.speech());
        if (rig.count(sheet) == 0) ++down;
        else if (down) { breaths.push_back(down); down = 0; }
        rig.frame();
    }
    assert(beats.size() == 3 && breaths.size() == 2);
    assert(breaths[0] >= 3 && breaths[1] > breaths[0] && breaths[1] <= 14);
    // Every line has one breath fewer than it has beats, so a line of one beat has none.
    bool single = false;
    for (int attempt = 0; attempt < 12; ++attempt) {
        rig.silence();
        assert(rig.sarge.say(Topic::Shake));
        beats.clear();
        unsigned pauses = 0;
        down = 0;
        while (rig.sarge.speaking()) {
            beats.insert(rig.sarge.speech());
            if (rig.count(sheet) == 0) ++down;
            else if (down) { ++pauses; down = 0; }
            rig.frame();
        }
        assert(pauses + 1 == beats.size());
        single |= beats.size() == 1;
    }
    assert(single);

    // A raised voice takes two rows of double-size lettering only once he has sat down under
    // them. In a routine he stands, so the same words keep the plain size and clear his ears.
    const auto raise = [&] {
        for (int attempt = 0; attempt < 4000; ++attempt)
            if (rig.sarge.say(Topic::Salute) && !std::strncmp(rig.sarge.speech(), "PRESENT", 7)) return true;
        return false;
    };
    rig.silence();
    rig.sarge.perform(Gag::None);
    assert(raise());
    rig.run(800);
    const int seated = rig.count(sheet);
    rig.silence();
    rig.sarge.perform(Gag::Salute);
    rig.run(400);
    assert(raise() && rig.sarge.gag() == Gag::Salute);
    rig.run(800);
    const int standing = rig.count(sheet);
    assert(standing > 300 && seated > 2 * standing);
}

// What the operator does around him: a tap beside him, a cable, the scheme and the other window.
void checkOperator() {
    {
        // Straight after his entrance he stands in the middle of the window, clear of both edges.
        Rig rig;
        rig.frame();
        assert(rig.until(8000, [&] { return rig.sarge.gag() == Gag::None; }));
        rig.sarge.poke(2);
        assert(!rig.sarge.facingRight());
        rig.sarge.poke(rig.width - 3);
        assert(rig.sarge.facingRight());
        rig.sarge.poke(2);
        assert(!rig.sarge.facingRight());
        // A tap on him, or one that gives no place, leaves him as he stands.
        rig.sarge.poke(rig.width / 2);
        rig.sarge.poke();
        assert(!rig.sarge.facingRight());
    }
    {
        // How loud a new network is decides how he takes it.
        Rig rig;
        rig.quietMoment();
        rig.model.lastRssi = -34;
        rig.discover();
        rig.frame();
        assert(rig.sarge.gag() == Gag::AlertNear);
        rig.run(8000);
        rig.sarge.perform(Gag::None);
        rig.model.lastRssi = -91;
        rig.discover();
        rig.frame();
        assert(rig.sarge.gag() == Gag::AlertFaint);
        // A strength of zero was never measured. It is not a loud one and he does not quote it.
        rig.run(8000);
        rig.sarge.perform(Gag::None);
        rig.model.lastRssi = 0;
        rig.discover();
        rig.frame();
        assert(rig.sarge.gag() == Gag::Alert);
        rig.silence();
        for (int attempt = 0; attempt < 200; ++attempt)
            if (rig.sarge.say(Topic::FoundStrong)) assert(!std::strstr(rig.sarge.speech(), "DBM"));
    }
    {
        // The scheme changes on another page. He remarks on it when he is next on screen.
        Rig rig;
        rig.quietMoment();
        rig.sarge.scheme(true);
        assert(rig.hears(Topic::SchemeDaylight, 600));
        rig.silence();
        rig.sarge.scheme(false);
        rig.now += 30000;
        assert(rig.hears(Topic::SchemeClassic, 5000));
        rig.silence();
        rig.sarge.scheme(false);
        assert(!rig.hears(Topic::SchemeClassic, 3000) && !rig.hears(Topic::SchemeDaylight, 3000));
    }
    {
        // A cable and the other window are remarked on some of the time, and never twice in a row.
        Rig rig;
        rig.quietMoment();
        bool cable = false, window = false;
        for (int attempt = 0; attempt < 10 && !(cable && window); ++attempt) {
            rig.model.usbHost = false;
            rig.run(125000);
            rig.silence();
            rig.model.usbHost = true;
            cable |= rig.hears(Topic::Usb, 9000);
            rig.silence();
            rig.width = WideW;
            rig.height = WideH;
            const bool remarked = rig.hears(Topic::WideWindow, 6000);
            window |= remarked;
            rig.silence();
            // Straight back to the first window: no second remark so soon.
            rig.width = NarrowW;
            rig.height = NarrowH;
            if (remarked) assert(!rig.hears(Topic::NarrowWindow, 3000));
        }
        assert(cable && window);
    }
    {
        // A line that is only true with the analyser image installed is not said without it.
        Rig rig;
        rig.run(2000);
        bool roommate = false;
        for (int attempt = 0; attempt < 1500; ++attempt)
            if (rig.sarge.say(Topic::Idle)) roommate |= std::strstr(rig.sarge.speech(), "ROOMMATE") != nullptr;
        assert(!roommate);
        rig.model.spectrumInstalled = true;
        rig.frame();
        for (int attempt = 0; attempt < 3000 && !roommate; ++attempt)
            if (rig.sarge.say(Topic::Idle)) roommate |= std::strstr(rig.sarge.speech(), "ROOMMATE") != nullptr;
        assert(roommate);
    }
}

// A routine that throws, hears or sends something ahead of his snout needs room for it. In the
// narrow window he turns to the side that has it. With room already, he stays as he stands.
void checkEffectsInView() {
    constexpr int Unseen = 9999;
    // Where his body is drawn: pixels right of the window's centre.
    const auto offset = [](Rig& rig) {
        rig.draw();
        long sum = 0, ink = 0;
        for (int y = Rig::Margin; y < Rig::Margin + rig.height; ++y)
            for (int x = Rig::Margin; x < Rig::Margin + rig.width; ++x)
                if (rig.canvas.readPixel(x, y) == Classic.pig.body) { sum += x; ++ink; }
        return ink > 1200 ? static_cast<int>(sum / ink) - (Rig::Margin + rig.width / 2) : Unseen;
    };
    int turned = 0, kept = 0;
    for (const Gag gag : {Gag::Sniff, Gag::Dig, Gag::Listen, Gag::Transmit}) {
        for (uint32_t seed = 1; seed <= 12; ++seed) {
            for (int wide = 0; wide < 2; ++wide) {
                Rig rig(seed);
                rig.width = wide ? WideW : NarrowW;
                rig.height = wide ? WideH : NarrowH;
                rig.run(9000 + 1400 * seed);
                rig.silence();
                rig.sarge.perform(Gag::None);
                const int at = offset(rig);
                if (at == Unseen || rig.sarge.speaking()) continue;
                const bool was = rig.sarge.facingRight();
                rig.sarge.perform(gag);
                rig.frame();
                const bool right = rig.sarge.facingRight();
                if (!wide && at <= -10) { assert(right); turned += !was; }
                else if (!wide && at >= 10) { assert(!right); turned += was; }
                else if (wide && std::abs(at) < 60) { assert(right == was); ++kept; }
            }
        }
    }
    assert(turned >= 8 && kept >= 8);
}

// The fewest rows from a run of fresh spark ink down to his own ink in the same column, or 99
// when nothing of him is under one. Fresh is spark ink that `before` did not have in that place,
// which leaves out the moon. A run is `shortest` to `longest` pixels across, and six or more
// leaves out a twinkling speck. `seen` is set when the scene as drawn has such a run.
int rowsOverHim(const Rig& rig, const std::array<uint16_t, Rig::W * Rig::H>& before, int shortest, int longest,
                bool& seen) {
    const uint16_t body = Classic.pig.body, spark = windowShade(Classic, body, WindowSpark);
    const auto at = [](int x, int y) { return static_cast<size_t>(y) * Rig::W + x; };
    const int right = Rig::Margin + rig.width, floor = Rig::Margin + rig.height;
    int closest = 99;
    for (int y = Rig::Margin; y < floor; ++y) {
        for (int x = Rig::Margin, run = 0; x <= right; ++x) {
            if (x < right && rig.pixels[at(x, y)] == spark && before[at(x, y)] != spark) { ++run; continue; }
            const int length = run;
            run = 0;
            if (length < shortest || length > longest) continue;
            seen = true;
            for (int column = x - length; column < x; ++column)
                for (int below = y + 1; below < floor; ++below)
                    if (rig.pixels[at(column, below)] == body) { closest = std::min(closest, below - y); break; }
        }
    }
    return closest;
}

// The shooting star passes over whatever he wears on his head. A fedora and a crown stand well
// above his ears, and he raises his head to look. The asterisk is fourteen pixels tall with a
// six-pixel row either side of its middle, and two more rows hang below the lower one. Its
// middle row and the streak behind it are ten pixels long.
void checkStarClearsHeadwear() {
    for (const uint8_t look : {0, 4, 6, 7}) {
        int flights = 0, star = 99, streak = 99;
        for (uint32_t seed = 1; seed <= 8; ++seed) {
            for (int wide = 0; wide < 2; ++wide) {
                Rig rig(seed);
                rig.model.selectedCosmetic = look;
                rig.width = wide ? WideW : NarrowW;
                rig.height = wide ? WideH : NarrowH;
                rig.run(9000 + 1400 * seed);
                rig.silence();
                rig.sarge.perform(Gag::None);
                rig.sarge.perform(Gag::Stargaze);
                rig.frame();
                rig.draw();
                const auto sky = rig.pixels;
                bool flew = false;
                // A balloon is drawn in his ink too, so the watch ends when he speaks.
                while (rig.sarge.gag() == Gag::Stargaze) {
                    rig.frame();
                    if (rig.sarge.speaking()) break;
                    rig.draw();
                    star = std::min(star, rowsOverHim(rig, sky, 6, 6, flew));
                    streak = std::min(streak, rowsOverHim(rig, sky, 7, 99, flew));
                }
                flights += flew;
            }
        }
        // Two clear rows under the asterisk's lowest point, and under the streak.
        assert(flights >= 12 && star >= 7 && streak >= 3);
    }
}

// A mark that pops up over his head starts above his headwear. The question mark that opens the
// tail chase is fourteen pixels tall, and the six-pixel run found here is its top row. In a fedora
// or a crown it also starts ahead of the brim or the outer point, so nothing he wears is under it.
void checkMarksClearHeadwear() {
    for (const uint8_t look : {0, 4, 6, 7}) {
        int marks = 0, closest = 99;
        for (uint32_t seed = 1; seed <= 8; ++seed) {
            Rig rig(seed);
            rig.model.selectedCosmetic = look;
            rig.run(9000 + 1400 * seed);
            rig.silence();
            rig.sarge.perform(Gag::None);
            rig.draw();
            const auto sky = rig.pixels;
            rig.sarge.perform(Gag::TailChase);
            bool popped = false;
            // He stands and wonders for 420 ms before the first spin.
            for (int frames = 0; frames < 9 && !rig.sarge.speaking(); ++frames) {
                rig.frame();
                rig.draw();
                closest = std::min(closest, rowsOverHim(rig, sky, 6, 6, popped));
            }
            marks += popped;
        }
        // Counted from the lower half of that row: thirteen more rows of the mark, then at least one
        // clear row at the instant it appears. The pop that follows opens the gap.
        assert(marks >= 6 && closest >= 14);
    }
}

// The exclamation keeps clear of him while he hops under it: at a new network, at one close by,
// at a tap that startles him and when a network wakes him. Its stem is two pixels across and ten
// tall, with a dot two rows below. He stretches as he takes off, so the top of him rises further
// than the hop alone. Over a bare head the mark starts high enough for that. In a fedora or a
// crown it starts ahead of the brim or the outer point, where nothing comes up under it.
void checkExclamationClearsHop() {
    const uint16_t body = Classic.pig.body, spark = windowShade(Classic, body, WindowSpark);
    const auto at = [](int x, int y) { return static_cast<size_t>(y) * Rig::W + x; };
    for (const Gag routine : {Gag::Alert, Gag::AlertNear, Gag::PokeStartled, Gag::WakeStartled}) {
        for (const uint8_t look : {0, 4, 6, 7}) {
            int marks = 0;
            for (uint32_t seed = 1; seed <= 8; ++seed) {
                for (int wide = 0; wide < 2; ++wide) {
                    Rig rig(seed);
                    rig.model.selectedCosmetic = look;
                    rig.width = wide ? WideW : NarrowW;
                    rig.height = wide ? WideH : NarrowH;
                    rig.run(9000 + 1400 * seed);
                    rig.silence();
                    rig.sarge.perform(Gag::None);
                    if (routine == Gag::WakeStartled) {
                        rig.sarge.perform(Gag::Doze);
                        assert(rig.until(20000, [&] { return rig.sarge.asleep(); }));
                        rig.silence();
                    }
                    rig.draw();
                    const auto sky = rig.pixels;
                    const auto fresh = [&](int x, int y) {
                        return rig.inScene(x, y) && rig.pixels[at(x, y)] == spark && sky[at(x, y)] != spark;
                    };
                    rig.sarge.perform(routine);
                    bool popped = false;
                    // He is back on the ground inside 350 ms. The mark starts to fade at 675.
                    for (int frames = 0; frames < 14 && !rig.sarge.speaking(); ++frames) {
                        rig.frame();
                        rig.draw();
                        for (int y = Rig::Margin; y < Rig::Margin + rig.height - 14; ++y) {
                            for (int x = Rig::Margin; x < Rig::Margin + rig.width - 1; ++x) {
                                if (fresh(x - 1, y) || fresh(x, y - 1)) continue;
                                int stem = 0;
                                while (fresh(x, y + stem) && fresh(x + 1, y + stem)) ++stem;
                                if (stem != 10 || !fresh(x, y + 12) || !fresh(x, y + 13) || fresh(x, y + 14)) continue;
                                popped = true;
                                // The whole mark is in the window, with two clear pixels either side
                                // of it and under its dot.
                                assert(y > Rig::Margin || look);
                                for (int row = y; row < y + 16; ++row)
                                    for (int column = x - 2; column < x + 4; ++column)
                                        assert(!rig.inScene(column, row) || rig.pixels[at(column, row)] != body);
                            }
                        }
                    }
                    marks += popped;
                }
            }
            assert(marks >= 12);
        }
    }
}

// The height each look's headwear is given is the height it is drawn at: the top of the look's
// ink at native size, measured against the bare head's.
void checkHeadwearHeight() {
    std::array<uint16_t, Width * Height> pixels{};
    Canvas canvas(pixels.data());
    const auto top = [&](uint8_t look) {
        canvas.clear();
        PigSprite sprite;
        sprite.x = Width / 2;
        sprite.y = Height - 40;
        sprite.cosmetic = look;
        drawPigSprite(canvas, sprite, 0);
        for (int y = 0; y < Height; ++y)
            for (int x = 0; x < Width; ++x)
                if (canvas.readPixel(x, y) != Classic.background) return y;
        return Height;
    };
    const int bare = top(0);
    assert(bare > 30 && bare < Height);
    for (uint8_t look = 0; look < 8; ++look) assert(bare - top(look) == headwearHeight(look));
    assert(headwearHeight(4) == 20 && headwearHeight(6) == 23 && headwearHeight(7) == 23);
    // How far it reaches from the middle of his head, in the rows above his ears. The wings of
    // the ascended look are lower and wider.
    const auto reach = [&](uint8_t look) {
        canvas.clear();
        PigSprite sprite;
        sprite.x = Width / 2;
        sprite.y = Height - 40;
        sprite.cosmetic = look;
        drawPigSprite(canvas, sprite, 0);
        int far = 0;
        for (int y = 0; y < bare; ++y)
            for (int x = 0; x < Width; ++x)
                if (canvas.readPixel(x, y) != Classic.background) far = std::max(far, x + 1 - Width / 2);
        return far;
    };
    for (uint8_t look = 0; look < 8; ++look) assert(reach(look) == headwearReach(look));
    assert(headwearReach(0) == 0 && headwearReach(4) == 27 && headwearReach(6) == 30);
}

// A one-row balloon leaves what he wears on his head in view. It sits above a fedora or a crown
// as it sits above bare ears: the lowest row of its sheet, tail included, is higher than the top
// of his own ink was before he spoke.
void checkBalloonAboveHeadwear() {
    const uint16_t body = Classic.pig.body, sheet = windowShade(Classic, body, WindowSheet);
    for (const uint8_t look : {0, 4, 6}) {
        int checked = 0;
        for (uint32_t seed = 1; seed <= 12; ++seed) {
            Rig rig(seed);
            rig.model.selectedCosmetic = look;
            rig.run(9000 + 1400 * seed);
            rig.silence();
            rig.sarge.perform(Gag::None);
            // The top of him at rest is the lowest it gets over a few frames. An ear twitch raises it.
            int head = 0, ink = 0;
            for (int frames = 0; frames < 8; ++frames) {
                rig.frame();
                rig.draw();
                int top = 0;
                ink = 0;
                for (int y = Rig::Margin; y < Rig::Margin + rig.height; ++y)
                    for (int x = Rig::Margin; x < Rig::Margin + rig.width; ++x)
                        if (rig.canvas.readPixel(x, y) == body) { ++ink; if (!top) top = y; }
                head = std::max(head, top);
            }
            // He has to be in view and at rest, and the line has to open with one plain row.
            if (ink < 1200 || rig.sarge.gag() != Gag::None || !rig.sarge.say(Topic::Idle) ||
                rig.sarge.voice() != Voice::Say || std::strlen(rig.sarge.speech()) > 21) continue;
            rig.run(600);
            rig.draw();
            int paper = 0;
            for (int y = Rig::Margin; y < Rig::Margin + rig.height; ++y)
                for (int x = Rig::Margin; x < Rig::Margin + rig.width; ++x)
                    if (rig.canvas.readPixel(x, y) == sheet) paper = y;
            assert(paper && paper < head);
            ++checked;
        }
        assert(checked >= 3);
    }
}

// The first row of the scene as last drawn that holds his own ink, or 0.
int topOfInk(const Rig& rig) {
    for (int y = Rig::Margin; y < Rig::Margin + rig.height; ++y)
        for (int x = Rig::Margin; x < Rig::Margin + rig.width; ++x)
            if (rig.canvas.readPixel(x, y) == Classic.pig.body) return y;
    return 0;
}
// The top of him at rest: the lowest it gets over a few frames, because an ear twitch raises it.
// 0 when he is out of view or busy.
int topAtRest(Rig& rig) {
    int rest = 0;
    for (int frames = 0; frames < 8; ++frames) {
        rig.frame();
        rig.draw();
        rest = std::max(rest, topOfInk(rig));
    }
    return rig.count(Classic.pig.body) < 1200 || rig.sarge.gag() != Gag::None ? 0 : rest;
}
// Follows the line he has just begun to the pause before its second beat, when the balloon is down
// and he has not moved. Returns the top of him there. `paper` gets the last row the first balloon's
// sheet reached, tail included.
int topBetweenBeats(Rig& rig, int& paper) {
    const uint16_t sheet = windowShade(Classic, Classic.pig.body, WindowSheet);
    paper = 0;
    while (rig.sarge.speaking()) {
        rig.frame();
        rig.draw();
        int lowest = 0;
        for (int y = Rig::Margin; y < Rig::Margin + rig.height; ++y)
            for (int x = Rig::Margin; x < Rig::Margin + rig.width; ++x)
                if (rig.canvas.readPixel(x, y) == sheet) lowest = y;
        if (lowest) paper = lowest;
        else if (paper) return topOfInk(rig);
    }
    return 0;
}
// A line whose first beat is 25 characters, which is two rows of the narrow window.
bool sayTwoRows(Rig& rig) {
    for (int attempt = 0; attempt < 4000; ++attempt)
        if (rig.sarge.say(Topic::NarrowWindow) && !std::strncmp(rig.sarge.speech(), "BACK IN THE", 11)) return true;
    return false;
}

// In a fedora or a crown he sits down under a two-row balloon, and seated it clears what he wears.
// Bare-headed two rows fit over his ears and he stays on his feet.
void checkHeadwearSitsUnderTwoRows() {
    for (const uint8_t look : {0, 4, 6}) {
        int checked = 0;
        for (uint32_t seed = 1; seed <= 12; ++seed) {
            Rig rig(seed);
            rig.model.selectedCosmetic = look;
            rig.run(9000 + 1400 * seed);
            rig.silence();
            rig.sarge.perform(Gag::None);
            const int rest = topAtRest(rig);
            if (!rest) continue;
            assert(sayTwoRows(rig));
            int paper = 0;
            const int between = topBetweenBeats(rig, paper);
            assert(paper && between);
            // Seated, the top of his headwear is at least a clear row below the last row of the tail.
            if (look) assert(between >= rest + 4 && paper + 1 < between);
            else assert(between >= rest - 2 && between <= rest + 2);
            ++checked;
        }
        assert(checked >= 3);
    }
}

// A routine that ends on its line lets go of him as the first balloon goes up. In headwear he sits
// for a tall one there and then. The sneeze ends that way a quarter of the time, and one of its
// lines opens with 26 characters.
void checkHeadwearSitsAsRoutineEnds() {
    for (const uint8_t look : {0, 4}) {
        int checked = 0;
        for (uint32_t seed = 1; seed <= 400 && checked < 2; ++seed) {
            Rig rig(seed);
            rig.model.selectedCosmetic = look;
            rig.run(9000 + 700 * (seed % 16));
            rig.silence();
            rig.sarge.perform(Gag::None);
            const int rest = topAtRest(rig);
            if (!rest) continue;
            rig.sarge.perform(Gag::Sneeze);
            rig.until(4000, [&] { return rig.sarge.gag() != Gag::Sneeze; });
            if (!rig.sarge.speaking() || std::strncmp(rig.sarge.speech(), "DUST IN THE", 11)) continue;
            int paper = 0;
            const int between = topBetweenBeats(rig, paper);
            assert(paper && between);
            if (look) assert(between >= rest + 4 && paper + 1 < between);
            else assert(between >= rest - 2 && between <= rest + 2);
            ++checked;
        }
        assert(checked >= 1);
    }
}

// A new network while he sits under a balloon makes him hop where he sits. When that reaction is
// over the balloon is still up, and he is still seated under it.
void checkHeadwearStaysSeatedThroughAlert() {
    int checked = 0;
    for (uint32_t seed = 1; seed <= 12; ++seed) {
        Rig rig(seed);
        rig.model.selectedCosmetic = 4;
        rig.run(9000 + 1400 * seed);
        rig.silence();
        rig.sarge.perform(Gag::None);
        const int rest = topAtRest(rig);
        if (!rest) continue;
        assert(sayTwoRows(rig));
        rig.run(300);
        rig.discover();
        rig.frame();
        assert(rig.sarge.gag() == Gag::Alert);
        assert(rig.until(3000, [&] { return rig.sarge.gag() == Gag::None; }) && rig.sarge.speaking());
        int paper = 0;
        const int between = topBetweenBeats(rig, paper);
        assert(paper && between >= rest + 4);
        ++checked;
    }
    assert(checked >= 3);
}

// Seven taps send him off in a huff. Tapped while he sits under a balloon, he says his piece
// sitting and is on his feet again by the time he walks.
void checkHeadwearStandsToLeave() {
    int checked = 0;
    for (uint32_t seed = 1; seed <= 12; ++seed) {
        Rig rig(seed);
        rig.model.selectedCosmetic = 4;
        rig.run(9000 + 1400 * seed);
        rig.silence();
        rig.sarge.perform(Gag::None);
        const int rest = topAtRest(rig);
        if (!rest) continue;
        assert(sayTwoRows(rig));
        rig.run(600);
        for (int tap = 0; tap < 7; ++tap) {
            rig.sarge.poke();
            rig.run(120);
        }
        assert(rig.sarge.gag() == Gag::Hide);
        assert(rig.until(12000, [&] { return !rig.sarge.speaking(); }));
        rig.run(400);
        rig.draw();
        if (rig.count(Classic.pig.body) < 1200) continue;
        assert(topOfInk(rig) <= rest + 2);
        ++checked;
    }
    assert(checked >= 3);
}

void checkTouch() {
    Rig rig;
    rig.frame();
    assert(rig.sarge.gag() == Gag::Enter);
    for (int i = 0; i < 6; ++i) rig.sarge.poke();
    assert(rig.until(6000, [&] { return rig.sarge.gag() != Gag::Enter; }));
    rig.sarge.poke();
    assert(rig.sarge.gag() == Gag::PokeHappy || rig.sarge.gag() == Gag::PokeStartled);
    rig.quietMoment();
    rig.sarge.poke();
    assert(rig.sarge.gag() == Gag::PokeHappy || rig.sarge.gag() == Gag::PokeStartled);
    rig.run(300);
    for (int i = 0; i < 3; ++i) { rig.sarge.poke(); rig.run(200); }
    assert(rig.sarge.gag() == Gag::PokeAnnoyed);
    assert(rig.hears(Topic::PokeMany, 600));
    for (int i = 0; i < 3; ++i) { rig.sarge.poke(); rig.run(200); }
    // Enough is enough: he says so, leaves the window, and comes back in his own time.
    assert(rig.sarge.gag() == Gag::Hide);
    assert(rig.hears(Topic::Hide, 600));
    assert(rig.until(30000, [&] { return rig.count(Classic.pig.body) == 0; }));
    rig.sarge.poke(); // Poking an empty window does nothing.
    assert(rig.sarge.gag() == Gag::Hide);
    assert(rig.until(30000, [&] {
        if (rig.sarge.gag() != Gag::Hide) return true;
        if (rig.now % 240 == 0) rig.sarge.poke();
        return false;
    }));
    assert(rig.count(Classic.pig.body) > 500);
    rig.sarge.poke();
    assert(rig.sarge.gag() == Gag::PokeHappy || rig.sarge.gag() == Gag::PokeStartled);

    // Time on another page counts toward his nine-second patience window.
    for (const uint32_t gap : {8999u, 9000u}) {
        Rig away;
        away.quietMoment();
        for (int i = 0; i < 3; ++i) away.sarge.poke();
        away.now += gap - FrameMs;
        away.frame();
        away.sarge.poke();
        if (gap < 9000) assert(away.sarge.gag() == Gag::PokeAnnoyed);
        else assert(away.sarge.gag() == Gag::PokeHappy || away.sarge.gag() == Gag::PokeStartled);
    }
}

void checkCareReactions() {
    using warhog::CareAction;
    // Let him wander before a scratch. By the time he leans in, his ears fit the care window.
    for (uint32_t seed = 1; seed <= 12; ++seed) {
        Rig roaming(seed);
        roaming.width = 158;
        roaming.height = 80;
        roaming.run(9000 + seed * 4500);
        roaming.sarge.care(CareAction::Scritch);
        roaming.run(400);
        assert(roaming.count(Classic.pig.body) > 1000);
        for (int y = Rig::Margin; y < Rig::Margin + roaming.height; ++y) {
            assert(roaming.canvas.readPixel(Rig::Margin, y) != Classic.pig.body);
            assert(roaming.canvas.readPixel(Rig::Margin + roaming.width - 1, y) != Classic.pig.body);
        }
    }
    for (auto food : {CareAction::Feed, CareAction::Snack}) {
        Rig eating;
        eating.quietMoment();
        assert(eating.sarge.say(Topic::Peckish));
        eating.sarge.care(food);
        assert(eating.sarge.gag() == Gag::EatRation && !eating.sarge.speaking());
        // A pause during the meal waits until he has given his answer.
        eating.model.activity = Activity::Paused;
        assert(eating.hears(food == CareAction::Feed ? Topic::Ration : Topic::Snack, 4000));
    }
    {
        Rig scritch;
        scritch.quietMoment();
        scritch.sarge.care(CareAction::Scritch);
        assert(scritch.sarge.gag() == Gag::EarScritch);
        assert(scritch.hears(Topic::Scritch, 3000));

        scritch.sarge.care(CareAction::Nap);
        assert(scritch.until(20000, [&] { return scritch.sarge.asleep(); }));
        scritch.sarge.care(CareAction::Scritch);
        assert(!scritch.sarge.asleep() && scritch.sarge.gag() == Gag::EarScritch);
        scritch.model.gpsFresh = true;
        scritch.model.speedKph = 36;
        scritch.discover();
        scritch.run(600);
        assert(scritch.sarge.gag() == Gag::EarScritch && !scritch.sarge.traveling());
        assert(scritch.until(3000, [&] { return scritch.sarge.traveling(); }));
    }
    Rig rig;
    rig.quietMoment();
    for (bool right : {true, false}) {
        rig.sarge.sniffToward(right);
        rig.run(400);
        assert(rig.sarge.gag() == Gag::TrackScent && rig.sarge.facingRight() == right);
    }
    rig.sarge.care(CareAction::Feed);
    assert(rig.sarge.gag() == Gag::EatRation);
    // An ordinary find leaves him time to eat. Alarms can still take the balloon.
    rig.discover();
    rig.frame();
    assert(rig.sarge.gag() == Gag::EatRation);
    rig.model.battery.percent = 5;
    assert(rig.hears(Topic::CriticalBattery, 1000));
    rig.run(2300);
    assert(rig.sarge.speaking() && rig.sarge.topic() == Topic::CriticalBattery);

    rig.sarge.care(CareAction::Play);
    assert(rig.sarge.gag() == Gag::HuntTruffle && rig.sarge.topic() == Topic::CriticalBattery &&
           rig.sarge.speaking());
    rig.sarge.care(CareAction::Nap);
    assert(rig.until(20000, [&] { return rig.sarge.asleep(); }));
    rig.run(3000);
    assert(rig.sarge.asleep());
    rig.sarge.care(CareAction::Feed);
    assert(!rig.sarge.asleep() && rig.sarge.gag() == Gag::EatRation);

    // He can nap on the road, then gets up while the receiver still reports movement.
    rig.model.gpsFresh = true;
    rig.model.speedKph = 36;
    rig.frame();
    assert(!rig.sarge.traveling() && rig.sarge.gag() == Gag::EatRation);
    assert(rig.until(4000, [&] { return rig.sarge.traveling(); }));
    rig.sarge.sniffToward(false);
    rig.run(400);
    assert(rig.sarge.gag() == Gag::TrackScent && !rig.sarge.facingRight());
    assert(rig.until(2000, [&] { return rig.sarge.traveling(); }));
    rig.sarge.care(CareAction::Play);
    assert(rig.sarge.gag() == Gag::HuntTruffle);
    rig.sarge.care(CareAction::Nap);
    assert(rig.until(20000, [&] { return rig.sarge.asleep() && !rig.sarge.traveling(); }));
    assert(rig.until(4000, [&] { return rig.sarge.traveling() && !rig.sarge.asleep(); }));

    rig.model.reducedMotion = true;
    rig.frame();
    rig.draw();
    const auto still = rig.pixels;
    for (auto action : {CareAction::Feed, CareAction::Play, CareAction::Nap, CareAction::Snack, CareAction::Scritch}) {
        rig.sarge.sniffToward(false);
        rig.sarge.care(action);
        rig.run(2000);
        rig.draw();
        assert(rig.pixels == still && rig.sarge.gag() == Gag::None && !rig.sarge.speaking());
    }
}

void checkBondTricks() {
    using warhog::BondTrick;
    struct Example { BondTrick trick; Gag gag; };
    constexpr Example examples[] = {
        {BondTrick::Salute, Gag::Salute}, {BondTrick::Spin, Gag::TailChase}, {BondTrick::Moonwalk, Gag::Moonwalk}
    };
    Rig rig;
    rig.width = 158; // Inner width of the care window.
    rig.quietMoment();
    rig.model.gpsFresh = true;
    for (const auto& example : examples) {
        rig.silence();
        assert(rig.sarge.say(Topic::Idle));
        rig.sarge.trick(example.trick);
        assert(!rig.sarge.speaking());
        rig.model.speedKph = 36;
        rig.discover();
        ++rig.model.level;
        rig.run(650);
        assert(rig.sarge.gag() == example.gag && !rig.sarge.traveling());
        assert(rig.count(Classic.pig.body) > 1000);
        assert(rig.until(8000, [&] { return rig.sarge.traveling(); }));
    }

    rig.model.reducedMotion = true;
    rig.frame();
    rig.draw();
    const auto still = rig.pixels;
    for (const auto& example : examples) {
        rig.sarge.trick(example.trick);
        rig.run(3000);
        rig.draw();
        assert(rig.sarge.gag() == Gag::None && !rig.sarge.speaking() && rig.pixels == still);
    }
}

void checkLowNeedRemarks() {
    const auto firstHint = [](warhog::CareState care, bool ready) {
        Rig rig;
        rig.model.care = care;
        rig.model.careReady = ready;
        const bool heard = rig.until(45 * 60000, [&] {
            if (!rig.sarge.speaking()) return false;
            const auto topic = rig.sarge.topic();
            return topic == Topic::Peckish || topic == Topic::Restless || topic == Topic::Tired ||
                   topic == Topic::WantsScritch;
        });
        return heard ? rig.sarge.topic() : Topic::Count;
    };
    warhog::CareState care;
    assert(firstHint(care, true) == Topic::Count);
    care.spirit = 1;
    assert(firstHint(care, true) == Topic::Restless);
    care.chow = 0;
    assert(firstHint(care, true) == Topic::Peckish);
    care.energy = 0;
    assert(firstHint(care, true) == Topic::Tired);
    care.chow = 4;
    care.spirit = 0;
    care.energy = 1;
    assert(firstHint(care, true) == Topic::WantsScritch);
    assert(firstHint(care, false) == Topic::Count);
}

void checkReceiptRemarks() {
    Rig rig;
    rig.run(1500);
    // The operator returns from AAR with fresh counts. A discovery each minute keeps him awake.
    const auto onReturn = [&] {
        rig.now += 6000;
        rig.frame();
        uint32_t nextFind = rig.now + 60000;
        const bool heard = rig.until(20 * 60000, [&] {
            if (rig.now >= nextFind) {
                rig.discover();
                nextFind = rig.now + 60000;
            }
            if (!rig.sarge.speaking()) return false;
            const Topic topic = rig.sarge.topic();
            return topic == Topic::ReceiptReview || topic == Topic::ReceiptProcessing ||
                   topic == Topic::ReceiptReady || topic == Topic::ReceiptProcessed;
        });
        return heard ? rig.sarge.topic() : Topic::Count;
    };
    rig.model.receiptCountsValid = true;
    rig.model.reviewFiles = rig.model.processingFiles = rig.model.queuedFiles = rig.model.uploadedFiles = 1;
    assert(onReturn() == Topic::ReceiptReview);
    rig.model.reviewFiles = 0;
    assert(onReturn() == Topic::ReceiptProcessing);
    rig.model.processingFiles = 0;
    assert(onReturn() == Topic::ReceiptReady);
    rig.model.queuedFiles = 0;
    assert(onReturn() == Topic::ReceiptProcessed);
    rig.model.uploadedFiles = 0;
    assert(onReturn() == Topic::Count);
    rig.model.reviewFiles = 1;
    rig.model.receiptCountsValid = false;
    assert(onReturn() == Topic::Count);
    rig.model.receiptCountsValid = true;
    rig.model.storageReady = false;
    assert(onReturn() == Topic::Count);
}

void checkBatteryAndPositionRemarks() {
    Rig rig;
    rig.model.gpsLink = GpsLink::Ready;
    rig.model.gpsFresh = true;
    rig.model.fixSource = FixSource::Gnss;
    rig.model.speedKph = 8; // Keep him walking through several ordinary small-talk slots.
    const auto onReturn = [&] {
        rig.now += 6000;
        rig.frame();
        const bool heard = rig.until(12 * 60000, [&] {
            if (!rig.sarge.speaking()) return false;
            const auto topic = rig.sarge.topic();
            return topic == Topic::VoltageLog || topic == Topic::PackEstimate || topic == Topic::RateEstimate ||
                   topic == Topic::FusedFix || topic == Topic::DeadReckoning;
        });
        return heard ? rig.sarge.topic() : Topic::Count;
    };
    rig.model.battery = {3850, 60, WARHOG_BATTERY_TREND_FALLING, 75};
    assert(onReturn() == Topic::RateEstimate);
    rig.model.usingPackEstimate = true;
    assert(onReturn() == Topic::PackEstimate);
    rig.model.battery.minutes_remaining = -1;
    rig.model.recordingVoltage = true;
    assert(onReturn() == Topic::VoltageLog);
    // A host can appear between SD worker replies. Both runtime and logging chatter go quiet.
    rig.model.battery.minutes_remaining = 75;
    rig.model.usbHost = true;
    assert(onReturn() == Topic::Count);
    rig.model.usbHost = rig.model.recordingVoltage = false;
    rig.model.battery.trend = WARHOG_BATTERY_TREND_RISING;
    assert(onReturn() == Topic::Count);
    rig.model.battery.millivolts = 0;
    rig.model.battery.trend = WARHOG_BATTERY_TREND_STEADY;
    assert(onReturn() == Topic::Count);

    rig.model.fixSource = FixSource::Fused;
    assert(onReturn() == Topic::FusedFix);
    rig.model.fixSource = FixSource::DeadReckoning;
    assert(onReturn() == Topic::DeadReckoning);
    rig.model.gpsFresh = false;
    rig.model.speedKph = 0;
    assert(onReturn() == Topic::Count);
}

void checkManualExportRemarks() {
    using warhog::ExportOutcome;
    {
        Ui ui;
        auto model = surveying();
        std::array<uint16_t, Width * Height> pixels{};
        Canvas canvas(pixels.data());
        ui.render(canvas, model, 1000);
        assert(ui.touch(200, 225, model) == Action::None && ui.page() == Page::Journal);
        assert(ui.touch(40, 180, model) == Action::Export);
        model.manualExport = {1100, 1, ExportOutcome::Written};
        ui.render(canvas, model, 8000);
        assert(!ui.sarge().speaking());
        assert(ui.touch(40, 225, model) == Action::None && ui.page() == Page::Survey);
        ui.render(canvas, model, 8040);
        ui.render(canvas, model, 8080);
        assert(ui.sarge().speaking() && ui.sarge().topic() == Topic::ExportWritten);
    }
    const auto report = [](Rig& rig, ExportOutcome outcome) {
        rig.model.manualExport = {rig.now, rig.model.manualExport.attempt + 1, outcome};
    };
    const auto hearsResult = [](Rig& rig, uint32_t limit) {
        return rig.until(limit, [&] {
            return rig.sarge.speaking() && rig.sarge.topic() >= Topic::ExportWritten &&
                   rig.sarge.topic() <= Topic::ExportFailed;
        });
    };

    Rig rig;
    // The operator can export before Sarge has ever been visible, or between two visits.
    for (const auto& example : {std::pair{ExportOutcome::Written, Topic::ExportWritten},
                                {ExportOutcome::UpToDate, Topic::ExportCurrent},
                                {ExportOutcome::NoEligibleRows, Topic::ExportNoEligible},
                                {ExportOutcome::EmptyJournal, Topic::ExportEmpty},
                                {ExportOutcome::Failed, Topic::ExportFailed}}) {
        report(rig, example.first);
        rig.now += 6000;
        assert(hearsResult(rig, 1000) && rig.sarge.topic() == example.second);
        rig.silence();
        rig.now += 5000;
        assert(!hearsResult(rig, 3000));
    }

    // A newer manual request invalidates an old answer, even while the old balloon is up.
    report(rig, ExportOutcome::Written);
    assert(hearsResult(rig, 12000));
    ++rig.model.manualExport.attempt;
    rig.model.manualExport.outcome.reset();
    assert(!hearsResult(rig, 1000));
    rig.model.manualExport.updatedMs = rig.now;
    rig.model.manualExport.outcome = ExportOutcome::Failed;
    assert(hearsResult(rig, 1000) && rig.sarge.topic() == Topic::ExportFailed);

    rig.silence();
    ++rig.model.level;
    assert(rig.hears(Topic::LevelUp, 600));
    report(rig, ExportOutcome::EmptyJournal);
    rig.frame();
    report(rig, ExportOutcome::UpToDate);
    rig.now += 5000;
    assert(hearsResult(rig, 1000) && rig.sarge.topic() == Topic::ExportCurrent);

    report(rig, ExportOutcome::Written);
    rig.now += 30000;
    assert(!hearsResult(rig, 3000)); // Expired off screen.
    report(rig, ExportOutcome::Written);
    rig.model.reducedMotion = true;
    rig.frame();
    rig.model.reducedMotion = false;
    assert(!hearsResult(rig, 15000)); // Enabling motion never replays a suppressed result.

    // A full wrap of the animation clock cannot make an old AAR result recent again.
    Rig longUptime;
    report(longUptime, ExportOutcome::Written);
    for (uint64_t frame = (uint64_t{1} << 32) + longUptime.now, end = frame + 2000; frame < end; frame += FrameMs) {
        longUptime.sarge.update(longUptime.model, frame, NarrowW, NarrowH);
        assert(!longUptime.sarge.speaking() || longUptime.sarge.topic() != Topic::ExportWritten);
    }
}

void checkBackgroundExportRemarks() {
    using warhog::ExportOutcome;
    Rig rig;
    const auto finish = [&](ExportOutcome outcome) {
        rig.model.backgroundExport = {rig.now, rig.model.backgroundExport.attempt + 1, outcome};
    };
    finish(ExportOutcome::EmptyJournal);
    assert(!rig.hears(Topic::ExportEmpty, 25000)); // No report from before his first frame.
    rig.quietMoment();
    finish(ExportOutcome::Written);
    assert(rig.hears(Topic::ExportWritten, 1000));
    rig.silence();
    assert(!rig.hears(Topic::ExportWritten, 6000));

    // A quick look at AAR is shorter than his normal animation gap. He still missed the export.
    rig.sarge.windowVisible(false);
    finish(ExportOutcome::Failed);
    rig.now += 400;
    rig.sarge.windowVisible(true);
    assert(!rig.hears(Topic::ExportFailed, 6000));
    rig.quietMoment();
    assert(rig.sarge.say(Topic::Sync)); // A background report waits only four seconds.
    finish(ExportOutcome::NoEligibleRows);
    assert(!rig.hears(Topic::ExportNoEligible, 15000));

    // An AAR request (and its answer) owns the next export remark.
    rig.quietMoment();
    rig.model.manualExport = {rig.now, 1, std::nullopt};
    finish(ExportOutcome::UpToDate);
    assert(!rig.hears(Topic::ExportCurrent, 1000));
    rig.model.manualExport = {rig.now, 1, ExportOutcome::Failed};
    assert(rig.hears(Topic::ExportFailed, 2000));
    rig.silence();
    finish(ExportOutcome::EmptyJournal);
    assert(!rig.hears(Topic::ExportEmpty, 6000));

    // Two snapshots can arrive in the same animation tick. Catch an actual queued start
    // remark, then finish the same export before speech has a chance to deliver it.
    bool exercised = false;
    for (uint32_t seed = 1; seed <= 32 && !exercised; ++seed) {
        Rig started(seed), completed(seed);
        for (Rig* run : {&started, &completed}) {
            run->quietMoment();
            run->sarge.update(run->model, run->now, NarrowW, NarrowH);
            run->model.activity = Activity::Exporting;
            run->sarge.update(run->model, run->now, NarrowW, NarrowH);
        }
        if (!started.hears(Topic::Export, 1000)) continue;
        exercised = true;
        completed.model.backgroundExport = {completed.now, 1, ExportOutcome::UpToDate};
        assert(completed.hears(Topic::ExportCurrent, 1000));
        assert(!completed.hears(Topic::Export, 5000));
    }
    assert(exercised);
}

void checkLongUptime() {
    constexpr uint64_t wrap = uint64_t{1} << 32;
    Rig rig;
    rig.frame();
    assert(rig.sarge.say(Topic::Found));
    // A window hidden for an entire animation clock cycle opens on a new visit.
    rig.sarge.update(rig.model, wrap + rig.now, NarrowW, NarrowH);
    assert(!rig.sarge.speaking());

    // Half an hour past the wrap is still many weeks after power-on.
    const uint64_t halfHour = wrap + 30 * 60000;
    rig.sarge.update(rig.model, halfHour - FrameMs, NarrowW, NarrowH);
    rig.sarge.perform(Gag::None);
    for (uint64_t time = halfHour; time < halfHour + 2000; time += FrameMs) {
        rig.sarge.update(rig.model, time, NarrowW, NarrowH);
        assert(!rig.sarge.speaking() || rig.sarge.topic() != Topic::Uptime30);
    }
}

void checkSleepAndTravel() {
    Rig rig;
    // Left alone on a quiet street he dozes off, then wakes at the next network.
    assert(rig.until(6 * 60000, [&] { return rig.sarge.asleep(); }));
    assert(rig.until(10000, [&] { return rig.sarge.gag() == Gag::None; }));
    assert(rig.hears(Topic::Dream, 80000) && rig.sarge.voice() == Voice::Think);
    rig.discover();
    rig.frame();
    assert(!rig.sarge.asleep() && rig.sarge.gag() == Gag::WakeStartled);
    assert(!rig.sarge.speaking() || rig.sarge.voice() != Voice::Think);
    // Asleep again, a tap wakes him too.
    rig.sarge.perform(Gag::Doze);
    assert(rig.until(20000, [&] { return rig.sarge.asleep(); }));
    rig.sarge.poke();
    rig.frame();
    assert(!rig.sarge.asleep() && rig.sarge.gag() == Gag::WakeStartled);
    assert(rig.until(6000, [&] { return rig.sarge.gag() == Gag::None; }));
    // A nap ends by itself.
    rig.sarge.perform(Gag::Doze);
    assert(rig.until(20000, [&] { return rig.sarge.asleep(); }));
    assert(rig.until(4 * 60000, [&] { return !rig.sarge.asleep(); }));

    // Starting to travel wakes him even when a dream is still being told.
    rig.sarge.perform(Gag::Doze);
    assert(rig.until(20000, [&] { return rig.sarge.asleep(); }));
    assert(rig.hears(Topic::Dream, 80000));
    rig.model.gpsFresh = true;
    rig.model.speedKph = 15;
    rig.frame();
    assert(rig.sarge.traveling() && !rig.sarge.asleep());
    assert(!rig.sarge.speaking() || rig.sarge.voice() != Voice::Think);

    // The receiver's speed sets him travelling, and the ground rolls under him.
    Rig road;
    road.run(8000);
    road.sarge.perform(Gag::None);
    road.draw();
    const auto parked = road.pixels;
    road.run(400);
    road.model.gpsFresh = true;
    road.model.speedKph = 30;
    road.frame();
    assert(road.sarge.traveling());
    unsigned inFrame = 0, frames = 0;
    std::set<int> country;
    auto previous = parked;
    unsigned moved = 0;
    for (; frames < 90 * 25; ++frames) {
        road.frame();
        assert(road.sarge.traveling() && !road.sarge.asleep());
        if (frames % 5 == 0) {
            inFrame += road.count(Classic.pig.body) > 1200;
            moved += road.pixels != previous;
            previous = road.pixels;
            country.insert(static_cast<int>(road.sarge.biome()));
        }
    }
    assert(inFrame == frames / 5); // He stays in his window while the device moves.
    assert(moved > frames / 5 * 9 / 10); // The picture keeps changing.
    assert(country.size() >= 2); // Ninety seconds at this pace crosses into other country.
    road.model.speedKph = 0;
    road.frame();
    assert(!road.sarge.traveling());
}

// Read the lowest visible body-ink row. A cropped or obscured silhouette can be indeterminate.
enum class Underside { Obscured, Belly, Tips };
struct LowerEdge {
    Underside shape;
    int y;
};

LowerEdge lowerEdge(Rig& rig) {
    rig.draw();
    const int floor = Rig::Margin + rig.height - GroundHeight + FeetBelowHorizon[2] - 1;
    for (int y = floor + 3; y >= floor - 28; --y) {
        std::vector<int> widths, starts;
        int ink = 0;
        for (int x = Rig::Margin; x < Rig::Margin + rig.width; ++x) {
            if (rig.canvas.readPixel(x, y) == Classic.pig.body) { if (!ink++) starts.push_back(x); }
            else if (ink) { widths.push_back(ink); ink = 0; }
        }
        if (ink) widths.push_back(ink);
        if (widths.empty()) continue;
        const int longest = *std::max_element(widths.begin(), widths.end());
        int visible = 0;
        for (int width : widths) visible += width;
        // A foreground prop may split an otherwise broad, flat belly into two runs.
        if (longest >= 32 && visible >= 38) return {Underside::Belly, y};
        // Two tips are three blocks wide and fourteen apart. A prop that hides most of the belly
        // also leaves two short runs, but not at that distance.
        if (widths.size() == 2 && std::all_of(widths.begin(), widths.end(), [](int w) { return 4 <= w && w <= 8; })) {
            const int gap = starts[1] - (starts[0] + widths[0]);
            if (gap >= 22 && gap <= 34) return {Underside::Tips, y};
        }
        return {Underside::Obscured, y};
    }
    return {Underside::Obscured, -1};
}

void checkJumpOnlyHooves() {
    for (int speed : {5, 90}) {
        Rig road;
        road.run(8000);
        road.sarge.perform(Gag::None);
        road.model.gpsFresh = true;
        road.model.speedKph = static_cast<float>(speed);
        road.run(1000);
        unsigned flat = 0;
        for (int i = 0; i < 5 * 25; ++i) {
            road.frame();
            assert(road.sarge.traveling());
            if (road.sarge.gag() != Gag::None) continue;
            const auto edge = lowerEdge(road);
            assert(edge.shape != Underside::Tips);
            flat += edge.shape == Underside::Belly;
        }
        assert(flat >= 25);
    }

    for (Gag jump : {Gag::Hop, Gag::Cheer}) {
        Rig rig;
        rig.run(3500);
        rig.sarge.perform(Gag::None);
        rig.sarge.perform(jump);
        const int floor = Rig::Margin + rig.height - GroundHeight + FeetBelowHorizon[2] - 1;
        bool sawTips = false, landed = false;
        for (int i = 0; i < 50; ++i) {
            rig.frame();
            const auto edge = lowerEdge(rig);
            if (edge.shape == Underside::Tips) {
                assert(edge.y <= floor);
                if (jump == Gag::Cheer) assert(!landed); // Cheer jumps once, then bounces and taps.
                sawTips = true;
            }
            if (sawTips && edge.shape == Underside::Belly && edge.y == floor) landed = true;
        }
        assert(sawTips && landed);
    }

    Rig entrance;
    unsigned flat = 0;
    for (int i = 0; i < 30; ++i) {
        entrance.frame();
        const auto edge = lowerEdge(entrance);
        assert(edge.shape != Underside::Tips);
        flat += edge.shape == Underside::Belly;
    }
    assert(flat > 0); // The scripted drop and its landing bounce are visible.
    entrance.model.reducedMotion = true;
    entrance.frame();
    entrance.sarge.perform(Gag::Hop);
    entrance.run(240);
    assert(lowerEdge(entrance).shape == Underside::Belly);
}

void checkStillness() {
    // Reduced motion: one pose per state, nothing scrolls, nothing is said.
    constexpr uint32_t seed = 7;
    Rig rig(seed);
    rig.model.reducedMotion = true;
    rig.run(3000);
    rig.draw();
    const auto still = rig.pixels;
    assert(rig.count(Classic.pig.body) > 1500);
    // Extra redraws in reduced motion leave the next truffle patches alone.
    Sarge justParked;
    justParked.seed(seed);
    justParked.update(rig.model, rig.now, rig.width, rig.height);
    for (int i = 0; i < 8; ++i) assert(rig.sarge.hideTruffle() == justParked.hideTruffle());
    rig.discover();
    ++rig.model.level;
    rig.sarge.poke();
    assert(!rig.sarge.say(Topic::Idle));
    rig.sarge.perform(Gag::Peek);
    rig.model.speedKph = 80;
    rig.model.gpsFresh = true;
    for (int i = 0; i < 400; ++i) {
        rig.frame();
        assert(!rig.sarge.speaking() && !rig.sarge.traveling() && !rig.sarge.asleep() && rig.sarge.gag() == Gag::None);
    }
    rig.now += 500000;
    rig.frame();
    rig.draw();
    assert(rig.pixels == still);
    // A fault still shows on his face, which is a change of state and not motion.
    rig.model.activity = Activity::RadioError;
    rig.model.radioReady = false;
    rig.frame();
    rig.draw();
    assert(rig.pixels != still);
    // So does the last of the battery: his ears droop.
    rig.model = surveying();
    rig.model.reducedMotion = true;
    rig.frame();
    rig.draw();
    assert(rig.pixels == still);
    rig.model.battery.percent = 5;
    rig.frame();
    rig.draw();
    assert(rig.pixels != still && !rig.sarge.speaking());
    // Motion comes back with a fresh entrance.
    rig.model = surveying();
    rig.frame();
    assert(rig.sarge.gag() == Gag::Enter);

    // Drawing twice at one time gives one picture, and a change he has no interest in changes nothing.
    Rig same;
    same.run(5000);
    same.draw();
    const auto first = same.pixels;
    same.now -= FrameMs;
    std::strcpy(same.model.status, "A NOTICE HE DOES NOT READ");
    same.model.noticeVisible = true;
    std::strcpy(same.model.lastSsid, "AN SSID HE DOES NOT READ");
    same.model.lastRssi = -20;
    same.model.lastChannel = 14;
    same.frame();
    same.draw();
    assert(same.pixels == first);

    // The same seed and the same inputs give the same life. Another seed gives another.
    Rig a(21), b(21), c(22);
    bool differs = false;
    for (int i = 0; i < 60 * 25; ++i) {
        if (i == 400) { a.discover(); b.discover(); c.discover(); }
        if (i == 700) { a.sarge.poke(); b.sarge.poke(); c.sarge.poke(); }
        a.frame(); b.frame(); c.frame();
        if (i % 25 == 0) {
            a.draw(); b.draw(); c.draw();
            assert(a.pixels == b.pixels);
            differs |= a.pixels != c.pixels;
        }
    }
    assert(differs);
}

// Every routine runs to its end from a standing start, in either window, and leaves him usable.
void checkRoutinesFinish() {
    for (int wide = 0; wide < 2; ++wide) {
        for (int gag = 1; gag < static_cast<int>(Gag::Count); ++gag) {
            Rig rig(static_cast<uint32_t>(100 + gag));
            rig.width = wide ? WideW : NarrowW;
            rig.height = wide ? WideH : NarrowH;
            rig.run(9000);
            rig.sarge.perform(Gag::None);
            rig.sarge.perform(static_cast<Gag>(gag));
            assert(rig.sarge.gag() == static_cast<Gag>(gag));
            assert(rig.until(40000, [&] { return rig.sarge.gag() != static_cast<Gag>(gag); }));
            // Afterwards he is back in the window, at his usual size, unless he went to sleep.
            assert(rig.until(60000, [&] { return rig.count(Classic.pig.body) > 1200; }));
        }
    }
    // Every topic with lines can be said in both windows.
    for (int wide = 0; wide < 2; ++wide) {
        Rig rig;
        rig.width = wide ? WideW : NarrowW;
        rig.height = wide ? WideH : NarrowH;
        rig.run(2000);
        for (int topic = 0; topic < static_cast<int>(Topic::Count); ++topic) {
            const bool tabled = topic == static_cast<int>(Topic::Clock) || topic == static_cast<int>(Topic::Milestone);
            assert(rig.sarge.say(static_cast<Topic>(topic)) == !tabled);
            if (tabled) continue;
            assert(rig.sarge.speaking() && rig.sarge.topic() == static_cast<Topic>(topic));
            rig.run(400);
            assert(rig.count(windowShade(Classic, Classic.pig.body, WindowSheet)) > 60); // A balloon is on screen.
        }
    }
}

// The clocks that move him also change the picture, and an idle device starts a routine on its own.
void checkPictureMoves() {
    Rig rig;
    rig.frame();
    rig.draw();
    const auto first = rig.pixels;
    bool changed = false;
    for (int i = 0; i < 50 && !changed; ++i) {
        rig.frame();
        rig.draw();
        changed = rig.pixels != first;
    }
    assert(changed);
    rig.run(1200); // On the ground, so the hop is the step that fires.
    rig.sarge.perform(Gag::Hop);
    assert(rig.sarge.gag() == Gag::Hop);
    rig.draw();
    const auto hopped = rig.pixels;
    rig.run(240);
    rig.draw();
    assert(rig.pixels != hopped);
    rig.sarge.perform(Gag::None);
    assert(rig.until(10000, [&] { return rig.sarge.gag() != Gag::None; }));
}

void checkSceneryParallax() {
    constexpr int W = WideW, H = WideH;
    const auto render = [](auto draw, std::array<uint16_t, W * H>& pixels, Biome biome, int camera, uint32_t ms, bool still) {
        Canvas canvas(pixels.data(), W, H);
        canvas.clear();
        std::array<uint8_t, 5> biomes;
        biomes.fill(static_cast<uint8_t>(biome));
        draw({canvas, 0, 0, W, H, H - GroundHeight, camera, floorDiv(camera, SegmentLength),
              biomes.data(), ms, still, Classic.pig.body});
    };
    std::array<uint16_t, W * H> base{}, moved{};
    for (Biome biome : {Biome::Board, Biome::Meadow, Biome::Road, Biome::Waste}) {
        // The camera is stationary. Each mechanism has several distinct poses, or a single
        // fixed one in reduced motion, even when its scene receives a non-zero clock.
        render(drawLandmarks, base, biome, 0, 0, false);
        assert(std::count(base.begin(), base.end(), Classic.background) < W * H);
        unsigned changes = 0;
        for (unsigned i = 1; i <= 12; ++i) {
            render(drawLandmarks, moved, biome, 0, i * 160, false);
            changes += moved != base;
        }
        assert(changes >= 6);
        render(drawLandmarks, moved, biome, 0, 9193, true);
        assert(base == moved);
        // Every overlapping pixel must survive a pan, including clipped rooflines and cables.
        const auto checkPan = [&](auto draw, int cameraStep, int screenStep) {
            for (int camera = -700; camera <= 700; camera += 9) {
                render(draw, base, biome, camera, 543, false);
                render(draw, moved, biome, camera + cameraStep, 543, false);
                for (int y = 0; y < H; ++y)
                    assert(std::equal(base.begin() + y * W + screenStep, base.begin() + (y + 1) * W, moved.begin() + y * W));
            }
        };
        checkPan(drawFar, 25, 4);
        checkPan(drawLandmarks, 3 * SceneCell, SceneCell);
    }
}

void checkSceneryGrid() {
    constexpr int W = WideW + 4, H = NarrowH + 4;
    std::array<uint16_t, W * H> pixels{};
    Canvas canvas(pixels.data(), W, H);
    for (int height : {NarrowH, WideH}) for (int camera : {-499, -1, 0, 3, 519}) {
        std::array<uint8_t, 5> biomes{};
        for (uint8_t biome = 0; biome < static_cast<uint8_t>(Biome::Count); ++biome) {
            biomes.fill(biome);
            const SceneView scene{canvas, 1, 3, WideW, height, 3 + height - GroundHeight, camera, 0,
                                  biomes.data(), 4393, false, Classic.pig.body};
            const Clipped clip(canvas, scene.x, scene.y, scene.width, scene.height);
            for (const auto draw : {drawSky, drawFar, drawLandmarks, drawMid, drawGround, drawNear}) {
                canvas.clear();
                draw(scene);
                for (int y = scene.y; y < scene.y + height; ++y)
                    for (int x = scene.x; x < scene.x + scene.width; ++x) {
                        const auto grid = scene.grid();
                        const int left = grid.screenX(grid.column(x));
                        const int top = std::max(scene.y, grid.screenY(grid.row(y)));
                        assert(canvas.readPixel(x, y) == canvas.readPixel(left, top));
                    }
            }
        }
    }
}

// A cloud is solid. Where one drifts across the moon or a star, nothing of them shows through its
// outline. The two clouds keep to different rows of the sky, so in any row everything from the
// first pixel of cloud ink to the last is cloud or background. The moon is the only thing up
// there three blocks wide, and the sweep has to carry a cloud over it for this to mean anything.
void checkCloudsAreSolid() {
    constexpr int W = WideW + 4, H = NarrowH + 4;
    std::array<uint16_t, W * H> pixels{};
    Canvas canvas(pixels.data(), W, H);
    const uint16_t cloud = windowShade(Classic, Classic.pig.body, WindowCloud);
    const uint16_t spark = windowShade(Classic, Classic.pig.body, WindowSpark);
    const std::array<uint8_t, 5> biomes{};
    for (int width : {NarrowW, WideW}) {
        int most = 0, least = W;
        // A cloud moves one pixel for every 16 the camera does, so this takes each across the window.
        for (int camera = 0; camera < 16 * (width + 60); camera += 16) {
            const SceneView scene{canvas, 1, 3, width, NarrowH, 3 + NarrowH - GroundHeight, camera, 0,
                                  biomes.data(), 0, true, Classic.pig.body};
            const Clipped clip(canvas, scene.x, scene.y, scene.width, scene.height);
            canvas.clear();
            drawSky(scene);
            int moon = 0;
            for (int y = scene.y; y < scene.y + scene.height; ++y) {
                int first = -1, last = -1;
                for (int x = scene.x, run = 0; x < scene.x + width; ++x) {
                    const uint16_t ink = canvas.readPixel(x, y);
                    if (ink == cloud) { if (first < 0) first = x; last = x; }
                    run = ink == spark ? run + 1 : 0;
                    if (run >= 3 * SceneCell) ++moon;
                }
                for (int x = first; first >= 0 && x <= last; ++x)
                    assert(canvas.readPixel(x, y) == cloud || canvas.readPixel(x, y) == Classic.background);
            }
            most = std::max(most, moon);
            least = std::min(least, moon);
        }
        assert(most > 0 && least < most);
    }
}

// A long, rough life in both windows and both schemes at once. Nothing is ever drawn outside
// the scene, and the two schemes always draw the same picture from the same palette entries.
void checkLongRun() {
    Rig dark(99, false), light(99, true);
    uint32_t state = 12345;
    const auto roll = [&](uint32_t n) {
        state = state * 1664525u + 1013904223u;
        return (state >> 8) % n;
    };
    const auto both = [&](auto&& act) { act(dark); act(light); };
    constexpr Activity Activities[] = {Activity::Starting, Activity::Surveying, Activity::Paused, Activity::Exporting,
                                       Activity::Synchronizing, Activity::Saving, Activity::RadioError, Activity::Retrying};
    unsigned spoke = 0, drawn = 0;
    std::set<int> gags, topics, country;
    for (int frame = 0; frame < 16000; ++frame) {
        const uint32_t event = roll(260);
        const uint32_t pick = roll(1000);
        both([&](Rig& rig) {
            Model& m = rig.model;
            switch (event) {
                case 0: case 1:
                    m.lastChannel = static_cast<uint8_t>(pick % 180);
                    m.lastRssi = static_cast<int8_t>(-20 - int(pick % 90));
                    rig.discover(m.gpsFresh);
                    break;
                case 2: case 3: rig.sarge.poke(); break;
                case 4: m.gpsFresh = pick % 3 != 0; m.speedKph = pick % 4 ? float(pick % 170) : 0.0f; break;
                case 5: m.speedKph = 0; break;
                case 6: m.activity = Activities[pick % 8]; m.scanning = m.activity == Activity::Surveying; m.uploadBusy = m.activity == Activity::Synchronizing; break;
                case 7: rig.now += 4500 + pick * 300; break; // The screen slept.
                case 8: rig.now -= 2000 + pick; break;       // The clock went backwards.
                case 9: m.reducedMotion = pick % 4 == 0; break;
                case 10: m.level = static_cast<uint8_t>(1 + pick % 100); break;
                case 11: m.selectedCosmetic = static_cast<uint8_t>(pick % 10); break;
                case 12: rig.sarge.perform(static_cast<Gag>(pick % static_cast<uint32_t>(Gag::Count))); break;
                case 13: rig.sarge.say(static_cast<Topic>(pick % static_cast<uint32_t>(Topic::Count))); break;
                case 14: m.battery.percent = static_cast<int8_t>(int(pick % 120) - 10); break;
                case 15: m.storageReady = pick % 3 != 0; m.ownerReady = pick % 7 != 0; m.radioReady = pick % 5 != 0; break;
                case 16: m.journalCountsValid = pick % 4 != 0; m.networks24 = pick * 37; m.networks5 = pick % 50; break;
                case 17: std::snprintf(m.time, sizeof(m.time), "%02u:%02u", unsigned(pick % 24), unsigned(pick % 60)); m.timeValid = pick % 9 != 0; break;
                case 18: m.achievements ^= uint64_t{1} << (pick % 13); m.reincarnations = static_cast<uint16_t>(pick % 5); break;
                case 19: m.satellites = static_cast<uint8_t>(pick % 30); m.fixSource = static_cast<FixSource>(pick % 4); break;
                case 20: std::memset(m.title, 'W', sizeof(m.title) - 1); m.title[pick % sizeof(m.title)] = 0; break;
                default: break;
            }
            const bool wide = (frame / 600) % 2;
            rig.width = wide ? WideW : NarrowW;
            rig.height = wide ? WideH : NarrowH;
            rig.frame();
        });
        assert(dark.sarge.speaking() == light.sarge.speaking() && dark.sarge.gag() == light.sarge.gag());
        assert(!std::strcmp(dark.sarge.speech(), light.sarge.speech()));
        spoke += dark.sarge.speaking();
        gags.insert(static_cast<int>(dark.sarge.gag()));
        if (dark.sarge.speaking()) {
            topics.insert(static_cast<int>(dark.sarge.topic()));
            assert(checkBeats(dark.sarge.speech()) == 1);
        }
        country.insert(static_cast<int>(dark.sarge.biome()));
        if (frame % 3) continue;
        dark.draw();
        light.draw();
        ++drawn;
        for (int y = 0; y < Rig::H; ++y) {
            for (int x = 0; x < Rig::W; ++x) {
                const uint16_t a = dark.pixels[static_cast<size_t>(y) * Rig::W + x];
                const uint16_t b = light.pixels[static_cast<size_t>(y) * Rig::W + x];
                if (!dark.inScene(x, y)) assert(a == Rig::Untouched && b == Rig::Untouched);
                else if (a != Classic.background || b != Daylight.background) assert(sameSlot(a, b));
            }
        }
    }
    // The run really did exercise him.
    assert(drawn > 5000 && spoke > 1000 && gags.size() >= 20 && topics.size() >= 30 && country.size() >= 3);
}
} // namespace

int main() {
    checkPool();
    checkLineRotation();
    checkWrap();
    checkSpriteMatchesDonorPath();
    checkTailsJoinBody();
    checkSceneryGrid();
    checkCloudsAreSolid();
    checkHoofTipPixels();
    checkBootAndSpeech();
    checkDiscoveryContext();
    checkSurveyRecordRemarks();
    checkReactions();
    checkDelivery();
    checkOperator();
    checkEffectsInView();
    checkStarClearsHeadwear();
    checkMarksClearHeadwear();
    checkExclamationClearsHop();
    checkHeadwearHeight();
    checkBalloonAboveHeadwear();
    checkHeadwearSitsUnderTwoRows();
    checkHeadwearSitsAsRoutineEnds();
    checkHeadwearStaysSeatedThroughAlert();
    checkHeadwearStandsToLeave();
    checkTouch();
    checkCareReactions();
    checkBondTricks();
    checkLowNeedRemarks();
    checkReceiptRemarks();
    checkManualExportRemarks();
    checkBackgroundExportRemarks();
    checkLongUptime();
    checkBatteryAndPositionRemarks();
    checkSleepAndTravel();
    checkJumpOnlyHooves();
    checkStillness();
    checkPictureMoves();
    checkSceneryParallax();
    checkRoutinesFinish();
    checkLongRun();
    std::cout << "Companion contracts: " << LineCount << " lines that fit, clipping, both schemes, reactions, delivery, rest, travel, stillness\n";
}
