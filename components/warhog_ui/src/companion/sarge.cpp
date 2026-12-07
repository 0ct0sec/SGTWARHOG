#include "sarge_internal.hpp"
#include "warhog/ui_model.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>

// Advances the simulation clock, directs idle behavior and handles touch reactions.
namespace warhog::ui {
namespace sarge {
uint32_t hash(int32_t a, uint32_t b) {
    uint32_t v = static_cast<uint32_t>(a) * 0x9E3779B1u ^ (b + 0x85EBCA6Bu);
    v ^= v >> 16; v *= 0x7FEB352Du;
    v ^= v >> 15; v *= 0x846CA68Bu;
    return v ^ (v >> 16);
}
int floorDiv(int a, int b) {
    const int quotient = a / b;
    return a % b != 0 && a < 0 ? quotient - 1 : quotient;
}

} // namespace sarge
using namespace sarge;

namespace {
constexpr uint32_t TickMs = 16, GapMs = 4000, DrowsyAfterMs = 240000, QuietAfterMs = 150000;
constexpr uint32_t PokeWindowMs = 9000;
void countUp(uint32_t& counter, uint32_t stepMs) {
    counter = counter > 0xF0000000u ? counter : counter + stepMs;
}
} // namespace

void Sarge::seed(uint32_t value) { rng_ = value ? value : 0x5A17C0DEu; }
uint32_t Sarge::random() {
    rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5;
    return rng_;
}
int Sarge::random(int low, int high) {
    return high <= low ? low : low + static_cast<int>(random() % static_cast<uint32_t>(high - low + 1));
}
bool Sarge::chance(int percent) { return static_cast<int>(random() % 100u) < percent; }
Biome Sarge::biome() const { return static_cast<Biome>(biomes_[2]); }
uint16_t Sarge::restyle(const Palette& palette) const {
    return restyleInk(palette.pig, cosmetic_, still_ ? 0u : static_cast<uint32_t>(frameMs_));
}

void Sarge::update(const Model& model, uint64_t frameMs, int sceneWidth, int sceneHeight) {
    sceneWidth = std::clamp(sceneWidth, 48, 400);
    sceneHeight = std::clamp(sceneHeight, 48, 240);
    const bool first = !started_;
    const uint64_t elapsed = first ? 0 : frameMs - frameMs_;
    // Pokes age in real time, including while the scene is hidden or parked.
    countUp(sincePoke_, static_cast<uint32_t>(std::min<uint64_t>(elapsed, PokeWindowMs)));
    // The page was hidden, the screen slept or the clock went backwards.
    const bool gap = elapsed > GapMs;
    // The operator moved him to his other window, or changed the scheme he is drawn in.
    const int resized = viewWidth_ && sceneWidth != viewWidth_ ? sceneWidth - viewWidth_ : 0;
    const bool rescheme = !first && daylight_ != daylightSeen_;
    daylightSeen_ = daylight_;
    if (resized) {
        x_ = x_ * float(sceneWidth) / float(viewWidth_);
        home_ = home_ * float(sceneWidth) / float(viewWidth_);
    }
    viewWidth_ = static_cast<int16_t>(sceneWidth);
    viewHeight_ = static_cast<int16_t>(sceneHeight);
    frameMs_ = frameMs;
    const bool wasStill = still_;
    still_ = model.reducedMotion;
    const bool baseline = first || gap || wasStill;
    observe(model, baseline);
    observeExports(model, baseline);
    started_ = true;
    if (still_) {
        if (!wasStill) park();
        return;
    }
    if (first || wasStill) { begin(); return; }
    if (gap) {
        // A glance at another page finds him somewhere else. A longer absence earns an entrance.
        const bool away = elapsed >= 20000;
        settle();
        script_ = nullptr; gag_ = Gag::None;
        hush();
        // These reactions belonged to the last visible state of the survey.
        wishCount_ = 0;
        burst_ = 0;
        mouthRestMs_ = 0;
        for (auto& mote : motes_) mote.lifeMs = 0;
        for (auto& print : prints_) print.leftMs = 0;
        vx_ = vy_ = y_ = squash_ = squashV_ = ear_ = earV_ = pose_ = 0;
        grounded_ = true;
        hopping_ = false;
        depth_ = 2;
        const int roam = std::max(0, (viewWidth_ - static_cast<int>(PigWidth)) / 2 - 6);
        x_ = float(random(-roam, roam));
        faceRight_ = chance(50);
        quietMs_ = 0;
        blinkInMs_ = static_cast<uint32_t>(random(1200, 3600));
        if (asleep_) legs_ = 0;
        else {
            drowsyMs_ = 0;
            legs_ = 1;
            if (away && chance(55)) { scriptTopic_ = Topic::Return; start(Gag::Enter); runScript(0); }
            else idleMs_ = static_cast<uint32_t>(random(600, 2000));
        }
    }
    if (rescheme && !asleep_) {
        // The scheme is changed on another page, so this is usually his first frame back.
        const Topic topic = daylight_ ? Topic::SchemeDaylight : Topic::SchemeClassic;
        if (gag_ == Gag::Enter) scriptTopic_ = topic;
        else request(topic, 2, 8000);
    } else if (resized && !gap && !asleep_ && sinceWindowLine_ > 120000 && chance(40)) {
        sinceWindowLine_ = 0;
        request(resized > 0 ? Topic::WideWindow : Topic::NarrowWindow, 1, 5000);
    }
    for (uint32_t remaining = gap ? 0 : static_cast<uint32_t>(elapsed); remaining;) {
        const uint32_t step = std::min(remaining, TickMs);
        tick(step);
        remaining -= step;
    }
}

void Sarge::begin() {
    if (!worldMade_) {
        worldMade_ = true;
        // He starts at home, inside the device.
        biomes_[2] = static_cast<uint8_t>(Biome::Board);
        biomes_[1] = chooseBiome(biomes_[2]); biomes_[0] = chooseBiome(biomes_[1]);
        biomes_[3] = chooseBiome(biomes_[2]); biomes_[4] = chooseBiome(biomes_[3]);
        // The middle of a stretch, away from where two kinds of country meet.
        camera_ = float(SegmentLength / 2);
    }
    blinkInMs_ = static_cast<uint32_t>(random(1500, 4000));
    twitchInMs_ = static_cast<uint32_t>(random(3000, 8000));
    shiftInMs_ = static_cast<uint32_t>(random(5000, 11000));
    chatterMs_ = static_cast<uint32_t>(random(9000, 17000));
    bigInMs_ = static_cast<uint32_t>(random(20000, 45000));
    home_ = 0;
    drowsyMs_ = 0; quietMs_ = 0; burst_ = 0;
    mouthRestMs_ = 0;
    scriptTopic_ = Topic::Boot;
    start(Gag::Enter);
    // Put him above the window before the first frame is drawn.
    runScript(0);
}

// Reduced motion: one still pose for the state, no scrolling, nothing said.
void Sarge::park() {
    settle();
    hush();
    wishCount_ = 0;
    for (auto& mote : motes_) mote.lifeMs = 0;
    for (auto& print : prints_) print.leftMs = 0;
    x_ = vx_ = y_ = vy_ = squash_ = squashV_ = ear_ = earV_ = pose_ = stride_ = 0;
    depth_ = 2; legs_ = 1;
    grounded_ = standing_ = faceRight_ = true;
    hopping_ = false;
    asleep_ = traveling_ = tailFlip_ = false;
    blinkMs_ = twitchMs_ = 0;
    script_ = nullptr; gag_ = Gag::None;
}

void Sarge::stir() { drowsyMs_ = 0; }
void Sarge::feel(Mood mood, uint32_t forMs) {
    moodOver_ = mood;
    moodHeld_ = false;
    moodMs_ = forMs;
}
Sarge::Mood Sarge::mood() const {
    if (moodHeld_ || moodMs_) return moodOver_;
    if (asleep_) return Mood::Sleepy;
    if (fault_) return Mood::Sad;
    // On the last of the battery he droops, whatever else he is doing.
    const bool weary = seen_.batteryBand == 1;
    if (still_) return weary ? Mood::Weary : scanning_ ? Mood::Working : Mood::Content;
    if (sinceFind_ < 1300) return Mood::Excited;
    if (sincePoke_ < 2500) return Mood::Happy;
    if (weary) return Mood::Weary;
    if (traveling_) return Mood::Happy;
    if (drowsyMs_ + 15000 > DrowsyAfterMs) return Mood::Sleepy;
    if (scanning_ && (std::fabs(vx_) > 4.0f || sniffMs_)) return Mood::Working;
    return Mood::Content;
}

void Sarge::poke(int sceneX) {
    if (still_ || !started_ || gag_ == Gag::Hide || gag_ == Gag::Enter) return;
    pokes_ = sincePoke_ < PokeWindowMs ? static_cast<uint8_t>(std::min(pokes_ + 1, 20)) : 1;
    sincePoke_ = 0;
    stir();
    // A tap beside him gets his attention from that side.
    if (sceneX >= 0 && viewWidth_ && !traveling_ && depthGoal_ == 2) {
        const float tap = float(sceneX) - float(viewWidth_) * 0.5f;
        if (std::fabs(tap - x_) > PigWidth * 0.5f) faceRight_ = tap > x_;
    }
    if (asleep_) { scriptTopic_ = Topic::PokeAsleep; start(Gag::WakeStartled); return; }
    if (pokes_ >= 7) { pokes_ = 0; wishCount_ = 0; start(Gag::Hide); return; }
    if (pokes_ >= 4) { start(Gag::PokeAnnoyed); request(Topic::PokeMany, 3, 3000); return; }
    start(chance(60) ? Gag::PokeHappy : Gag::PokeStartled);
    if (chance(65)) request(Topic::Poke, 2, 3000);
}

void Sarge::care(CareAction action) {
    if (still_ || !started_) return;
    stir();
    switch (action) {
        case CareAction::Feed: start(Gag::EatRation); break;
        case CareAction::Snack:
            start(Gag::EatRation);
            scriptTopic_ = Topic::Snack;
            break;
        case CareAction::Play: start(Gag::HuntTruffle); break;
        case CareAction::Scritch: start(Gag::EarScritch); break;
        case CareAction::Nap:
            if (!asleep_) start(Gag::FieldNap);
            break;
    }
}

void Sarge::trick(BondTrick trick) {
    if (still_ || !started_) return;
    stir();
    switch (trick) {
        case BondTrick::Salute: start(Gag::Salute, true); break;
        case BondTrick::Spin: start(Gag::TailChase, true); break;
        case BondTrick::Moonwalk: start(Gag::Moonwalk, true); break;
    }
}

void Sarge::sniffToward(bool right) {
    if (still_ || !started_) return;
    stir();
    start(Gag::TrackScent);
    faceRight_ = right;
}

void Sarge::perform(Gag gag) {
    if (still_ || !started_) return;
    if (gag == Gag::None) { settle(); script_ = nullptr; gag_ = Gag::None; return; }
    scriptTopic_ = gag == Gag::Enter ? Topic::Boot : Topic::Wake;
    start(gag);
}

// Chooses what he does next when nothing else is going on.
void Sarge::direct(uint32_t stepMs) {
    const auto drain = [stepMs](uint32_t& timer) {
        if (timer > stepMs) { timer -= stepMs; return false; }
        timer = 0;
        return true;
    };
    if (asleep_) {
        if (script_) return;
        if (drain(zMs_)) { zMs_ = static_cast<uint32_t>(random(1500, 2100)); emit(Zed); }
        if (drain(dreamMs_)) { dreamMs_ = static_cast<uint32_t>(random(30000, 70000)); request(Topic::Dream, 1, 6000); }
        if (drain(napMs_)) { scriptTopic_ = Topic::Wake; start(Gag::Wake); }
        return;
    }
    countUp(drowsyMs_, stepMs);
    drain(bigInMs_);
    if (script_ || !drain(idleMs_)) return;
    if (traveling_) {
        if (chance(22)) start(Gag::Hop);
        else idleMs_ = static_cast<uint32_t>(random(2500, 6000));
        return;
    }
    // He stands still to finish a line.
    if (speaking_) { idleMs_ = 400; return; }
    if (syncing_) { start(Gag::Transmit); return; }
    if (busy_) { start(Gag::Paperwork); return; }
    if (fault_) { start(chance(60) ? Gag::Sulk : Gag::Look); return; }
    if (drowsyMs_ > DrowsyAfterMs && !loading_) { start(Gag::Doze); return; }
    if (!bigInMs_ && !loading_) {
        static constexpr Gag Big[] = {Gag::Peek, Gag::Wrap, Gag::CloseUp, Gag::Far, Gag::Trip, Gag::Moonwalk,
                                      Gag::TailChase, Gag::Dig, Gag::Glitch, Gag::Drill, Gag::Stargaze};
        bigInMs_ = static_cast<uint32_t>(random(30000, 70000));
        start(Big[random(0, static_cast<int>(std::size(Big)) - 1)]);
        return;
    }
    const int roll = random(0, 99);
    if (roll < 40) start(Gag::Stroll);
    else if (roll < 51) start(Gag::Sniff);
    else if (roll < 63) start(Gag::Look);
    else if (roll < 70) start(Gag::Lurk);
    else if (roll < 75) start(scanning_ ? Gag::Listen : Gag::Look);
    else if (roll < 80) start(Gag::Hop);
    else if (roll < 84) start(Gag::Yawn);
    else if (roll < 88) start(Gag::Shake);
    else if (roll < 91) start(Gag::Sneeze);
    else if (roll < 94) start(Gag::Stare);
    else if (roll < 95) start(Gag::Salute);
    else idleMs_ = static_cast<uint32_t>(random(1500, 4000));
}

void Sarge::tick(uint32_t stepMs) {
    const float dt = float(stepMs) * 0.001f;
    const auto drain = [stepMs](uint32_t& timer) {
        if (timer > stepMs) { timer -= stepMs; return false; }
        timer = 0;
        return true;
    };
    drain(blinkMs_); drain(twitchMs_); drain(jitterMs_); drain(tapMs_); drain(sniffMs_); drain(moodMs_);
    for (auto& print : prints_)
        print.leftMs = print.leftMs > stepMs ? static_cast<uint16_t>(print.leftMs - stepMs) : 0;
    countUp(sinceFind_, stepMs); countUp(sinceAlert_, stepMs);
    countUp(sinceCaptureLine_, stepMs); countUp(sinceMoveLine_, stepMs); countUp(sinceGpsLine_, stepMs);
    drain(familiarLeftMs_);
    countUp(burstMs_, stepMs); countUp(sinceUsbLine_, stepMs); countUp(sinceWindowLine_, stepMs);
    if (spins_) {
        spinMs_ += stepMs;
        if (spinMs_ >= 110) { spinMs_ = 0; faceRight_ = !faceRight_; --spins_; }
    }
    if (drain(blinkInMs_)) {
        blinkInMs_ = chance(18) ? 260u : static_cast<uint32_t>(random(2200, 5600));
        if (!noBlink_ && !asleep_) blinkMs_ = 120;
    }
    if (drain(twitchInMs_)) {
        twitchInMs_ = static_cast<uint32_t>(random(4000, 10000));
        twitchMs_ = 170;
        twitchEar_ = static_cast<uint8_t>(random(0, 1));
    }
    if (drain(shiftInMs_)) {
        shiftInMs_ = static_cast<uint32_t>(random(6000, 13000));
        // He shifts his weight when left standing.
        if (grounded_ && !script_ && std::fabs(vx_) < 2.0f && !asleep_) squashV_ -= 0.45f;
    }

    // The receiver's speed sets him travelling. The ground then rolls at his pace.
    const bool moving = kph_ > 2.0f && !fieldRoutine_;
    if (moving != traveling_) {
        traveling_ = moving;
        if (moving) {
            if (script_) { settle(); script_ = nullptr; gag_ = Gag::None; }
            wake();
            seated_ = false;
            standing_ = faceRight_ = follow_ = true;
            depthGoal_ = 2;
            movedMs_ = 0;
        } else idleMs_ = static_cast<uint32_t>(random(900, 2200));
    }
    travelSpeed_ = traveling_ ? std::clamp(18.0f + kph_ * 2.2f, 24.0f, 150.0f) : 0.0f;
    if (traveling_) {
        countUp(movedMs_, stepMs);
        if (std::fabs(vx_) > 95.0f && drain(effectMs_)) {
            effectMs_ = static_cast<uint32_t>(random(180, 420));
            emit(chance(22) ? Sweat : Streak);
        }
    }
    if (scanning_ && seen_.countsValid && !fault_ && !noJournal_ && !seen_.ledgerFull) countUp(quietMs_, stepMs);
    else quietMs_ = 0;
    quiet_ = quietMs_ > QuietAfterMs;
    if (quiet_ && !quietSaid_) { quietSaid_ = true; request(Topic::Quiet, 1, 20000); }
    if (!quiet_) quietSaid_ = false;
    if (gpsFresh_) noFixMs_ = 0;
    else countUp(noFixMs_, stepMs);

    direct(stepMs);
    runScript(stepMs);
    physics(dt);
    moveMotes(stepMs);
    speech(stepMs);
}
} // namespace warhog::ui
