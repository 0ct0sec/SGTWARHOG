#include "sarge_internal.hpp"
#include <algorithm>
#include <cmath>

namespace warhog::ui {
namespace sarge {
// A routine is a list of steps. Walk, Goto, Wait, Land, Depth and Hush hold it until they finish.
enum class Op : uint8_t {
    End,
    Wait,     // a ms, plus up to b more
    Ears,     // left and right characters, 0 for the mood's own
    Eye,
    Nose,
    Lean,     // the eye moves toward the snout
    Reset,    // back to the mood's face and an upright head
    Face,     // a direction below
    Side,     // which edge the next Goto and Place mean
    Walk,     // a pixels of ground, plus up to b more, at c px/s. Negative walks backward
    Goto,     // to a percent of the way to the chosen edge, plus up to b more, at c px/s
    Place,    // the same position at once
    Hop,      // launch at a px/s
    Land,
    Squash,   // a tenths of an impulse. Negative flattens
    Pose,     // hold a percent of extra height
    Depth,    // pixels per block: 1 far, 2 his usual plane, up to 6 against the glass
    Follow,   // the camera keeps him in frame, so walking rolls the ground
    Roam,     // a new place in the window for the camera to settle him
    Legs,     // 0 tucks them under
    Jitter,   // a ms, b pixels, c flaps the ears
    Head,     // authored pixels down
    Emit,
    Say,      // topic a with b percent probability. At 100 it cuts in on whatever he was saying
    Hush,
    Relocate, // somewhere else in the world, with other scenery
    Tap,      // feet drumming for a ms
    Sniff,    // nose working for a ms
    Spin,     // a quick turns
    Kick,     // a px/s forward
    Asleep,
    Chance,   // a percent chance to continue. Otherwise skip the next b steps
    NoBlink,
    Drop,     // start above the window
    Feel,     // mood a for b ms, or until Reset when b is 0
    Brow      // the ear over his eye: character a when he faces right, b when he faces left
};
struct Step {
    Op op;
    int16_t a, b, c;
    constexpr Step(Op code, int first = 0, int second = 0, int third = 0)
        : op(code), a(static_cast<int16_t>(first)), b(static_cast<int16_t>(second)),
          c(static_cast<int16_t>(third)) {}
};
} // namespace sarge
using namespace sarge;

namespace {
// Room in front of him that dirt, a find or a wavefront needs to stay inside the window.
constexpr float EffectReach = 76.0f;
constexpr int ScriptTopic = -1, BiomeTopic = -2;
enum : int { Flip, Right, Left, Center, TowardSide, Either, Inward, Open };
enum : int { Nearer, RightEdge, LeftEdge, AnyEdge };
enum : int { Working = 1, Angry = 6 };
constexpr int about(Topic topic) { return static_cast<int>(topic); }

// He lands, and some of the time comes to attention before he reports.
constexpr Step EnterScript[] = {
    {Op::Follow, 0}, {Op::Drop}, {Op::Land}, {Op::Wait, 350, 250}, {Op::Chance, 40, 4}, {Op::NoBlink, 1},
    {Op::Pose, 9}, {Op::Ears, '|', '|'}, {Op::Brow, '/', '\\'}, {Op::Say, ScriptTopic, 99}, {Op::Wait, 800},
    {Op::Reset}, {Op::End}};
constexpr Step StrollScript[] = {
    {Op::Face, Either}, {Op::Roam}, {Op::Walk, 34, 74, 30}, {Op::Chance, 45, 2}, {Op::Sniff, 950},
    {Op::Wait, 1000}, {Op::End}};
constexpr Step SniffScript[] = {
    {Op::Face, Open}, {Op::Sniff, 1300}, {Op::Emit, Waves}, {Op::Wait, 1350},
    {Op::Say, about(Topic::Sniff), 6}, {Op::End}};
constexpr Step TrackScentScript[] = {
    {Op::Sniff, 750}, {Op::Ears, '?', '?'}, {Op::Wait, 800}, {Op::End}};
constexpr Step LookScript[] = {
    {Op::Eye, 'O'}, {Op::Face, Flip}, {Op::Chance, 40, 1}, {Op::Emit, Query}, {Op::Wait, 520, 500},
    {Op::Face, Flip}, {Op::Wait, 320, 400}, {Op::Reset}, {Op::End}};
// Half out of the frame, nose down in something the window does not show.
constexpr Step LurkScript[] = {
    {Op::Follow, 0}, {Op::Side, AnyEdge}, {Op::Face, TowardSide}, {Op::Goto, 96, 14, 28}, {Op::Sniff, 1500},
    {Op::Wait, 1600, 2600}, {Op::Face, Inward}, {Op::Wait, 400, 600}, {Op::Roam}, {Op::Follow, 1},
    {Op::Walk, 20, 30, 30}, {Op::End}};
constexpr Step HopScript[] = {
    {Op::Hop, 150}, {Op::Land}, {Op::Chance, 50, 2}, {Op::Hop, 112}, {Op::Land},
    {Op::Say, about(Topic::Hop), 6}, {Op::End}};
constexpr Step YawnScript[] = {
    {Op::Ears, 'v', 'v'}, {Op::Eye, '-'}, {Op::Nose, 'O', 'O'}, {Op::Pose, 12}, {Op::Wait, 1100, 300},
    {Op::Pose, 0}, {Op::Squash, -10}, {Op::Reset}, {Op::Say, about(Topic::Yawn), 15}, {Op::End}};
constexpr Step ShakeScript[] = {
    {Op::Jitter, 650, 3, 1}, {Op::Wait, 700}, {Op::Emit, Dust}, {Op::Reset},
    {Op::Say, about(Topic::Shake), 12}, {Op::End}};
constexpr Step SneezeScript[] = {
    {Op::Eye, '>'}, {Op::Ears, '|', '|'}, {Op::Head, -2}, {Op::Pose, 13}, {Op::Wait, 480, 220},
    {Op::Pose, 0}, {Op::Squash, -30}, {Op::Head, 3}, {Op::Eye, '-'}, {Op::Emit, Achoo}, {Op::Kick, -68},
    {Op::Wait, 380}, {Op::Reset}, {Op::Say, about(Topic::Sneeze), 25}, {Op::End}};
constexpr Step StareScript[] = {
    {Op::Face, Center}, {Op::NoBlink, 1}, {Op::Eye, 'O'}, {Op::Wait, 3200, 900}, {Op::Eye, '-'},
    {Op::Wait, 170}, {Op::Reset}, {Op::Say, about(Topic::Stare), 35}, {Op::End}};
// Leaves by the nearer edge, then shows his snout and one eye around it.
constexpr Step PeekScript[] = {
    {Op::Follow, 0}, {Op::Side, Nearer}, {Op::Face, TowardSide}, {Op::Goto, 165, 0, 50},
    {Op::Wait, 700, 1200}, {Op::Face, Inward}, {Op::Eye, 'O'}, {Op::Lean, 1}, {Op::Goto, 140, 0, 60},
    {Op::Goto, 112, 0, 14}, {Op::Wait, 600, 500}, {Op::Goto, 95, 0, 12}, {Op::Wait, 600, 500},
    {Op::Say, about(Topic::Peek), 40}, {Op::Hush}, {Op::Wait, 250}, {Op::Reset}, {Op::Goto, 20, 25, 34},
    {Op::Follow, 1}, {Op::End}};
// Off the right edge and back in from the left, somewhere new.
constexpr Step WrapScript[] = {
    {Op::Follow, 0}, {Op::Side, RightEdge}, {Op::Face, Right}, {Op::Goto, 165, 0, 46}, {Op::Relocate},
    {Op::Side, LeftEdge}, {Op::Place, 165}, {Op::Goto, 10, 25, 40}, {Op::Follow, 1},
    {Op::Chance, 25, 2}, {Op::Say, about(Topic::Wrap), 99}, {Op::Chance, 0, 1},
    {Op::Say, BiomeTopic, 30}, {Op::End}};
// Comes up to the glass until his face fills the window.
constexpr Step CloseUpScript[] = {
    {Op::Follow, 0}, {Op::Face, Center}, {Op::Depth, 3}, {Op::Wait, 120}, {Op::Depth, 5}, {Op::Eye, 'O'},
    {Op::Wait, 600, 500}, {Op::Eye, '-'}, {Op::Wait, 140}, {Op::Eye, 'O'}, {Op::Wait, 450, 300},
    {Op::Say, about(Topic::CloseUp), 45}, {Op::Hush}, {Op::Wait, 250}, {Op::Reset}, {Op::Depth, 2},
    {Op::Follow, 1}, {Op::End}};
// Wanders off toward the horizon and comes back.
constexpr Step FarScript[] = {
    {Op::Follow, 0}, {Op::Depth, 1}, {Op::Wait, 300}, {Op::Face, Either}, {Op::Walk, 26, 30, 14},
    {Op::Wait, 400, 400}, {Op::Say, about(Topic::Far), 35}, {Op::Hush}, {Op::Face, Flip},
    {Op::Walk, 10, 20, 14}, {Op::Depth, 2}, {Op::Follow, 1}, {Op::End}};
constexpr Step TripScript[] = {
    {Op::Face, Either}, {Op::Walk, 22, 30, 36}, {Op::Kick, 55}, {Op::Legs, 0}, {Op::Squash, -34},
    {Op::Head, 4}, {Op::Eye, 'x'}, {Op::Ears, '\\', '/'}, {Op::Emit, Dust}, {Op::Jitter, 160, 2},
    {Op::Wait, 900, 500}, {Op::Eye, 'o'}, {Op::Head, 0}, {Op::Wait, 380}, {Op::Face, Flip}, {Op::Wait, 320},
    {Op::Face, Flip}, {Op::Wait, 260}, {Op::Legs, 1}, {Op::Hop, 72}, {Op::Land}, {Op::Reset},
    {Op::Say, about(Topic::Trip), 45}, {Op::End}};
constexpr Step MoonwalkScript[] = {
    {Op::Face, Either}, {Op::Ears, '^', '^'}, {Op::Eye, '-'}, {Op::Emit, Note}, {Op::Walk, -34, 0, 30},
    {Op::Emit, Note}, {Op::Walk, -34, 0, 30}, {Op::Face, Flip}, {Op::Hop, 105}, {Op::Land}, {Op::Reset},
    {Op::Say, about(Topic::Moonwalk), 30}, {Op::End}};
constexpr Step AlertScript[] = {
    {Op::Ears, '!', '!'}, {Op::Eye, '@'}, {Op::Emit, Bang}, {Op::Hop, 132}, {Op::Land}, {Op::Tap, 420},
    {Op::Wait, 520}, {Op::Reset}, {Op::End}};
constexpr Step CheerScript[] = {
    {Op::Ears, '^', '^'}, {Op::Eye, '^'}, {Op::Emit, Stars}, {Op::Hop, 188}, {Op::Spin, 4}, {Op::Land},
    {Op::Emit, Stars}, {Op::Tap, 650}, {Op::Wait, 800}, {Op::Reset}, {Op::End}};
constexpr Step PokeHappyScript[] = {
    {Op::Squash, -22}, {Op::Eye, '^'}, {Op::Ears, '^', '^'}, {Op::Emit, Heart}, {Op::Tap, 560},
    {Op::Wait, 700}, {Op::Reset}, {Op::End}};
constexpr Step PokeStartledScript[] = {
    {Op::Eye, 'O'}, {Op::Ears, '!', '!'}, {Op::Emit, Bang}, {Op::Hop, 118}, {Op::Land}, {Op::Wait, 350},
    {Op::Reset}, {Op::End}};
constexpr Step PokeAnnoyedScript[] = {
    {Op::Feel, Angry}, {Op::Emit, Curse}, {Op::Jitter, 320, 2}, {Op::Wait, 1000}, {Op::Reset}, {Op::End}};
// He tips one ear into the hand, closes his eye and lets a heart drift up.
constexpr Step EarScritchScript[] = {
    {Op::Lean, 1}, {Op::Ears, '^', '^'}, {Op::Brow, '/', '\\'}, {Op::Head, 2}, {Op::Wait, 300},
    {Op::Eye, '-'}, {Op::Emit, Heart}, {Op::Wait, 680}, {Op::Head, 0}, {Op::Eye, '^'},
    {Op::Wait, 260}, {Op::Reset}, {Op::Say, about(Topic::Scritch), 99}, {Op::End}};
// He sniffs the biscuit, takes two bites, then accounts for the crumbs.
constexpr Step EatRationScript[] = {
    {Op::Face, Open}, {Op::Sniff, 420}, {Op::Wait, 450}, {Op::Eye, '^'}, {Op::Head, 3},
    {Op::Nose, 'o', 'o'}, {Op::Emit, Crumbs}, {Op::Wait, 220}, {Op::Nose, '0', '0'}, {Op::Head, 0},
    {Op::Wait, 240}, {Op::Head, 3}, {Op::Nose, 'o', 'o'}, {Op::Emit, Crumbs}, {Op::Wait, 220},
    {Op::Head, -1}, {Op::Nose, '0', '0'}, {Op::Tap, 400}, {Op::Wait, 450}, {Op::Reset},
    {Op::Say, ScriptTopic, 99}, {Op::End}};
// Tuck in and close the eye. Parked, he can keep sleeping. On the road he takes a short break.
constexpr Step FieldNapScript[] = {
    {Op::Legs, 0}, {Op::Ears, 'v', 'v'}, {Op::Eye, '-'}, {Op::Wait, 420}, {Op::Hush},
    {Op::Asleep, 1}, {Op::Reset}, {Op::Emit, Zed}, {Op::Wait, 1600}, {Op::End}};
// Storms off, sulks out of sight, then checks whether it is safe.
constexpr Step HideScript[] = {
    {Op::Follow, 0}, {Op::Feel, Angry}, {Op::Say, about(Topic::Hide), 100}, {Op::Hush}, {Op::Side, Nearer},
    {Op::Face, TowardSide}, {Op::Goto, 165, 0, 96}, {Op::Reset}, {Op::Wait, 2600, 2000},
    {Op::Face, Inward}, {Op::Eye, 'O'}, {Op::Lean, 1}, {Op::Goto, 140, 0, 60}, {Op::Goto, 108, 0, 12},
    {Op::Wait, 900, 700}, {Op::Reset}, {Op::Goto, 15, 30, 30}, {Op::Follow, 1}, {Op::End}};
constexpr Step DozeScript[] = {
    {Op::Ears, 'v', 'v'}, {Op::Eye, '-'}, {Op::Nose, 'O', 'O'}, {Op::Pose, 11}, {Op::Wait, 950, 300},
    {Op::Pose, 0}, {Op::Nose, 0, 0}, {Op::Wait, 300}, {Op::Legs, 0}, {Op::Wait, 450},
    {Op::Say, about(Topic::Sleep), 40}, {Op::Hush}, {Op::Asleep, 1}, {Op::Reset}, {Op::End}};
constexpr Step WakeScript[] = {
    {Op::Asleep, 0}, {Op::Eye, '-'}, {Op::Wait, 320}, {Op::Eye, 'o'}, {Op::Legs, 1}, {Op::Pose, 10},
    {Op::Wait, 520}, {Op::Pose, 0}, {Op::Reset}, {Op::Say, ScriptTopic, 45}, {Op::End}};
constexpr Step WakeStartledScript[] = {
    {Op::Asleep, 0}, {Op::Emit, Bang}, {Op::Ears, '!', '!'}, {Op::Eye, 'O'}, {Op::Legs, 1}, {Op::Hop, 148},
    {Op::Land}, {Op::Wait, 200}, {Op::Reset}, {Op::Say, ScriptTopic, 55}, {Op::End}};
constexpr Step PaperworkScript[] = {
    {Op::Feel, Working}, {Op::Emit, Spinner}, {Op::Wait, 1500, 400}, {Op::Reset}, {Op::End}};
constexpr Step TransmitScript[] = {
    {Op::Face, Open}, {Op::Ears, '|', '|'}, {Op::Emit, Waves}, {Op::Wait, 800}, {Op::Emit, Waves},
    {Op::Wait, 800, 300}, {Op::Reset}, {Op::End}};
constexpr Step SulkScript[] = {
    {Op::Legs, 0}, {Op::Wait, 3500, 2500}, {Op::Face, Flip}, {Op::Wait, 2000, 1500}, {Op::Legs, 1},
    {Op::End}};
// Attention. He has no arms, so an ear does it.
constexpr Step SaluteScript[] = {
    {Op::NoBlink, 1}, {Op::Pose, 9}, {Op::Ears, '|', '|'}, {Op::Wait, 280}, {Op::Brow, '/', '\\'},
    {Op::Wait, 950, 350}, {Op::Say, about(Topic::Salute), 40}, {Op::Wait, 650}, {Op::Reset}, {Op::Squash, -8},
    {Op::End}};
// He notices his tail, goes after it and gets nowhere twice.
constexpr Step TailChaseScript[] = {
    {Op::Eye, 'O'}, {Op::Emit, Query}, {Op::Wait, 420, 200}, {Op::Tap, 2400}, {Op::Spin, 8},
    {Op::Wait, 1160}, {Op::Spin, 6}, {Op::Wait, 680}, {Op::Eye, '@'}, {Op::Emit, Stars}, {Op::Jitter, 420, 1},
    {Op::Wait, 950, 300}, {Op::Reset}, {Op::Say, about(Topic::TailChase), 45}, {Op::End}};
// Snout in the ground, dirt flying ahead of it, and something comes up.
constexpr Step DigScript[] = {
    {Op::Face, Open}, {Op::Sniff, 2300}, {Op::Wait, 500}, {Op::Head, 3}, {Op::Pose, -7},
    {Op::Jitter, 1700, 1}, {Op::Emit, Dirt},
    {Op::Wait, 420}, {Op::Emit, Dirt}, {Op::Wait, 420}, {Op::Emit, Dirt}, {Op::Wait, 420}, {Op::Emit, Dirt},
    {Op::Wait, 520}, {Op::Head, 0}, {Op::Pose, 0}, {Op::Eye, '^'}, {Op::Ears, '!', '!'}, {Op::Emit, Gem},
    {Op::Hop, 104}, {Op::Land},
    {Op::Wait, 520, 300}, {Op::Reset}, {Op::Say, ScriptTopic, 45}, {Op::End}};
// A few frames of the wrong characters. He is firmware and it shows.
constexpr Step GlitchScript[] = {
    {Op::NoBlink, 1}, {Op::Jitter, 560, 2}, {Op::Ears, '#', '%'}, {Op::Eye, '&'}, {Op::Nose, '?', '!'},
    {Op::Wait, 140}, {Op::Ears, '%', '$'}, {Op::Eye, '#'}, {Op::Nose, '/', '/'}, {Op::Wait, 140},
    {Op::Ears, '&', '#'}, {Op::Eye, '%'}, {Op::Nose, '!', '?'}, {Op::Wait, 140}, {Op::Ears, '$', '&'},
    {Op::Eye, '?'}, {Op::Nose, '0', '1'}, {Op::Wait, 140}, {Op::Reset}, {Op::NoBlink, 1}, {Op::Eye, 'O'},
    {Op::Wait, 620, 300}, {Op::Reset}, {Op::Say, about(Topic::Glitch), 50}, {Op::End}};
// Ears cupped one way and then the other while the scan goes round.
constexpr Step ListenScript[] = {
    {Op::Face, Open}, {Op::Ears, '(', '('}, {Op::Eye, '='}, {Op::Emit, Hear}, {Op::Wait, 620}, {Op::Ears, '|', '|'},
    {Op::Wait, 160}, {Op::Ears, ')', ')'}, {Op::Wait, 620}, {Op::Ears, '|', '|'}, {Op::Wait, 160},
    {Op::Ears, '(', ')'}, {Op::Emit, Hear}, {Op::Wait, 700, 300}, {Op::Reset},
    {Op::Say, about(Topic::Scan), 14}, {Op::End}};
// Physical training: three squats and a sit-down.
constexpr Step DrillScript[] = {
    {Op::Ears, '|', '|'}, {Op::Pose, -13}, {Op::Wait, 300}, {Op::Pose, 11}, {Op::Wait, 300}, {Op::Pose, -13},
    {Op::Wait, 300}, {Op::Pose, 11}, {Op::Wait, 300}, {Op::Pose, -13}, {Op::Wait, 340}, {Op::Pose, 7},
    {Op::Wait, 380}, {Op::Pose, 0}, {Op::Ears, 'v', 'v'}, {Op::Eye, '-'}, {Op::Emit, Sweat}, {Op::Legs, 0},
    {Op::Wait, 1000, 400}, {Op::Legs, 1}, {Op::Reset}, {Op::Say, about(Topic::Drill), 45}, {Op::End}};
// He looks up in time to see something cross the sky. It comes down on the roomier side.
constexpr Step StargazeScript[] = {
    {Op::Face, Center}, {Op::NoBlink, 1}, {Op::Head, -2}, {Op::Eye, 'O'}, {Op::Wait, 520, 400},
    {Op::Emit, Meteor}, {Op::Wait, 300}, {Op::Eye, '*'}, {Op::Ears, '^', '^'}, {Op::Wait, 1300, 400},
    {Op::Reset}, {Op::Say, about(Topic::Star), 50}, {Op::End}};
// A signal close enough to make him jump back, and one so faint he has to lean in for it.
constexpr Step AlertNearScript[] = {
    {Op::Ears, '!', '!'}, {Op::Eye, 'O'}, {Op::Emit, Bang}, {Op::Kick, -62}, {Op::Hop, 150}, {Op::Land},
    {Op::Jitter, 240, 1}, {Op::Wait, 560}, {Op::Reset}, {Op::End}};
constexpr Step AlertFaintScript[] = {
    {Op::Ears, '?', '?'}, {Op::Brow, '(', ')'}, {Op::Eye, '-'}, {Op::Lean, 1}, {Op::Head, 1}, {Op::Emit, Query},
    {Op::Wait, 950, 300}, {Op::Reset}, {Op::End}};

const Step* scriptFor(Gag gag) {
    switch (gag) {
        case Gag::Enter: return EnterScript;
        case Gag::Stroll: return StrollScript;
        case Gag::Sniff: return SniffScript;
        case Gag::TrackScent: return TrackScentScript;
        case Gag::Look: return LookScript;
        case Gag::Hop: return HopScript;
        case Gag::Yawn: return YawnScript;
        case Gag::Shake: return ShakeScript;
        case Gag::Sneeze: return SneezeScript;
        case Gag::Stare: return StareScript;
        case Gag::Lurk: return LurkScript;
        case Gag::Peek: return PeekScript;
        case Gag::Wrap: return WrapScript;
        case Gag::CloseUp: return CloseUpScript;
        case Gag::Far: return FarScript;
        case Gag::Trip: return TripScript;
        case Gag::Moonwalk: return MoonwalkScript;
        case Gag::Alert: return AlertScript;
        case Gag::Cheer: return CheerScript;
        case Gag::PokeHappy: return PokeHappyScript;
        case Gag::PokeStartled: return PokeStartledScript;
        case Gag::PokeAnnoyed: return PokeAnnoyedScript;
        case Gag::Hide: return HideScript;
        case Gag::Doze: return DozeScript;
        case Gag::Wake: return WakeScript;
        case Gag::WakeStartled: return WakeStartledScript;
        case Gag::Paperwork: return PaperworkScript;
        case Gag::Transmit: return TransmitScript;
        case Gag::Sulk: return SulkScript;
        case Gag::Salute: return SaluteScript;
        case Gag::TailChase: return TailChaseScript;
        case Gag::Dig: case Gag::HuntTruffle: return DigScript;
        case Gag::Glitch: return GlitchScript;
        case Gag::Listen: return ListenScript;
        case Gag::Drill: return DrillScript;
        case Gag::Stargaze: return StargazeScript;
        case Gag::AlertNear: return AlertNearScript;
        case Gag::AlertFaint: return AlertFaintScript;
        case Gag::EatRation: return EatRationScript;
        case Gag::FieldNap: return FieldNapScript;
        case Gag::EarScritch: return EarScritchScript;
        default: return nullptr;
    }
}
} // namespace

void Sarge::clearFace() {
    earsOver_[0] = earsOver_[1] = eyeOver_ = noseOver_[0] = noseOver_[1] = 0;
    headDrop_ = 0;
    poseGoal_ = 0;
    lean_ = noBlink_ = flap_ = moodHeld_ = false;
    moodMs_ = 0;
}
// Leaves him as any routine may assume to find him. Under a balloon he sat down for he stays
// down until it closes, so a reaction in the middle of a line does not stand him up into it.
void Sarge::settle() {
    clearFace();
    fieldRoutine_ = false;
    follow_ = true;
    depthGoal_ = 2;
    standing_ = !asleep_ && !seated_;
    walkLeft_ = 0;
    backward_ = waiting_ = false;
    spins_ = 0;
    tapMs_ = sniffMs_ = jitterMs_ = 0;
}
// He gets to his feet when a routine walks him somewhere. A line he sat down for can leave him
// seated as the routine begins, and he is slow enough off the mark to be up before he has moved.
void Sarge::getUp() {
    standing_ = true;
    seated_ = false;
}
bool Sarge::interruptible() const {
    if (fieldRoutine_) return false;
    switch (gag_) {
        case Gag::Peek: case Gag::Wrap: case Gag::CloseUp: case Gag::Far: case Gag::Trip:
        case Gag::Hide: case Gag::Enter: case Gag::Doze: return false;
        default: return true;
    }
}
void Sarge::start(Gag gag, bool calledTrick) {
    const Step* script = scriptFor(gag);
    if (!script) return;
    if (gag == Gag::Dig) scriptTopic_ = Topic::Dig;
    if (gag == Gag::HuntTruffle) scriptTopic_ = Topic::Truffle;
    if (gag == Gag::EatRation) scriptTopic_ = Topic::Ration;
    const bool fieldRoutine = calledTrick || gag == Gag::EatRation || gag == Gag::TrackScent ||
                              gag == Gag::FieldNap || gag == Gag::HuntTruffle || gag == Gag::EarScritch;
    if (fieldRoutine) {
        // Bring his snout and ears back into view if he was roaming at the edge.
        home_ = 0;
        // He breaks off ordinary chatter to answer the operator. Important news keeps its balloon.
        if (linePriority_ < 3) {
            if (speaking_) hush();
            mouthRestMs_ = 0;
        }
    }
    if (script_) settle();
    if (asleep_ && gag != Gag::Wake && gag != Gag::WakeStartled) { wake(); standing_ = true; }
    fieldRoutine_ = fieldRoutine;
    script_ = script;
    gag_ = gag;
    pc_ = 0;
    waiting_ = false;
}
void Sarge::finish() {
    settle();
    script_ = nullptr;
    gag_ = Gag::None;
    idleMs_ = static_cast<uint32_t>(random(1200, 4200));
    // A routine that ends on its line leaves him standing under the first balloon. Bare-headed
    // that balloon clears his ears. In a fedora or a crown two rows would cover it, so there he
    // sits as the routine lets go of him, before any of the balloon is up.
    if (speaking_ && !beatMs_ && headwearHeight(cosmetic_) > 0 && tallBeat() && !traveling_ && !asleep_ && grounded_) {
        standing_ = false;
        seated_ = true;
    }
}
void Sarge::wake() {
    asleep_ = false;
    drowsyMs_ = 0;
    if (speaking_ && voice_ == Voice::Think) hush();
}
// A position on the way to the window edge. Past 100 it counts in widths of the pig beyond it.
float Sarge::edge(int percent) const {
    const float half = float(viewWidth_) * 0.5f;
    if (percent <= 100) return half * float(percent) * 0.01f;
    return half + PigWidth * depth_ * 0.5f * float(percent - 100) * 0.01f;
}

void Sarge::runScript(uint32_t stepMs) {
    for (int guard = 0; script_ && guard < 32; ++guard) {
        const Step& step = script_[pc_];
        const float facing = faceRight_ ? 1.0f : -1.0f;
        const int spread = step.b > 0 ? random(0, step.b) : 0;
        switch (step.op) {
            case Op::End: finish(); return;
            case Op::Wait:
                if (!waiting_) { waiting_ = true; waitMs_ = static_cast<uint32_t>(step.a + spread); }
                if (waitMs_ > stepMs) { waitMs_ -= stepMs; return; }
                break;
            case Op::Ears: earsOver_[0] = static_cast<char>(step.a); earsOver_[1] = static_cast<char>(step.b); break;
            case Op::Eye: eyeOver_ = static_cast<char>(step.a); break;
            case Op::Nose: noseOver_[0] = static_cast<char>(step.a); noseOver_[1] = static_cast<char>(step.b); break;
            case Op::Lean: lean_ = step.a != 0; break;
            case Op::Reset: clearFace(); break;
            case Op::Face:
                switch (step.a) {
                    case Right: faceRight_ = true; break;
                    case Left: faceRight_ = false; break;
                    case Center: faceRight_ = x_ < 0; break;
                    case TowardSide: faceRight_ = side_ > 0; break;
                    case Inward: faceRight_ = side_ < 0; break;
                    case Either: faceRight_ = chance(50); break;
                    // Short of room in front, he turns to the side of the window that has it.
                    case Open:
                        if (float(viewWidth_) * 0.5f - facing * x_ < EffectReach) faceRight_ = x_ < 0;
                        break;
                    default: faceRight_ = !faceRight_; break;
                }
                break;
            case Op::Side:
                side_ = step.a == RightEdge ? 1 : step.a == LeftEdge ? -1
                      : step.a == AnyEdge ? (chance(50) ? 1 : -1) : x_ >= 0 ? 1 : -1;
                break;
            case Op::Walk:
                if (!waiting_) {
                    getUp();
                    waiting_ = true;
                    backward_ = step.a < 0;
                    walkLeft_ = facing * float(step.a < 0 ? step.a - spread : step.a + spread);
                    walkSpeed_ = float(step.c);
                }
                if (walkLeft_ != 0.0f && walkSpeed_ >= 1.0f) return;
                walkLeft_ = 0; backward_ = false;
                break;
            case Op::Goto:
                if (!waiting_) {
                    getUp();
                    waiting_ = true;
                    walkLeft_ = float(side_) * edge(step.a + spread) - x_;
                    walkSpeed_ = float(step.c);
                    backward_ = (walkLeft_ > 0) != faceRight_;
                    if (std::fabs(walkLeft_) < 0.5f) walkLeft_ = 0;
                }
                if (walkLeft_ != 0.0f && walkSpeed_ >= 1.0f) return;
                walkLeft_ = 0; backward_ = false;
                break;
            case Op::Place: x_ = float(side_) * edge(step.a); vx_ = 0; break;
            case Op::Hop:
                if (grounded_) {
                    vy_ = float(step.a);
                    grounded_ = false;
                    hopping_ = true;
                    squashV_ += 1.1f; earV_ -= float(step.a) * 0.25f;
                }
                break;
            case Op::Land: if (!grounded_) return; break;
            case Op::Squash: squashV_ += float(step.a) * 0.1f; break;
            case Op::Pose: poseGoal_ = float(step.a) * 0.01f; break;
            case Op::Depth:
                depthGoal_ = static_cast<uint8_t>(std::clamp<int>(step.a, 1, 6));
                if (std::fabs(depth_ - float(depthGoal_)) > 0.05f) return;
                break;
            case Op::Follow: follow_ = step.a != 0; break;
            case Op::Roam: {
                // Anywhere in the window, or a little past its edge so that part of him is out of frame.
                // Two throws out of five times, which favours the middle.
                const int reach = std::max(0, (viewWidth_ - static_cast<int>(PigWidth)) / 2 + 30);
                home_ = chance(40) ? float(random(-reach, reach) + random(-reach, reach)) * 0.5f
                                   : float(random(-reach, reach));
                break;
            }
            case Op::Legs: standing_ = step.a != 0; break;
            case Op::Jitter:
                jitterMs_ = static_cast<uint32_t>(step.a);
                jitter_ = static_cast<uint8_t>(step.b);
                flap_ = step.c != 0;
                break;
            case Op::Head: headDrop_ = static_cast<int8_t>(step.a); break;
            case Op::Emit: emit(step.a); break;
            case Op::Say: {
                const bool forced = step.b >= 100;
                // A punchline waits for silence, keeps the pause between lines and is not retold.
                if ((forced || chance(step.b)) && (forced || (!speaking_ && !mouthRestMs_))) {
                    const Topic topic = step.a == ScriptTopic ? scriptTopic_
                        : step.a == BiomeTopic ? static_cast<Topic>(static_cast<int>(Topic::BiomeBoard) + biomes_[2])
                        : static_cast<Topic>(step.a);
                    if (say(topic, forced || step.b >= 99)) linePriority_ = forced ? 3 : 2;
                }
                break;
            }
            case Op::Hush: if (speaking_) return; break;
            case Op::Relocate: relocate(); break;
            case Op::Tap: tapMs_ = static_cast<uint32_t>(step.a); break;
            case Op::Sniff: sniffMs_ = static_cast<uint32_t>(step.a); break;
            case Op::Spin: spins_ = static_cast<uint8_t>(step.a); spinMs_ = 0; break;
            case Op::Kick: vx_ += facing * float(step.a); break;
            case Op::Asleep:
                if (step.a) {
                    asleep_ = true;
                    drowsyMs_ = 0;
                    napMs_ = static_cast<uint32_t>(random(90000, 180000));
                    dreamMs_ = static_cast<uint32_t>(random(12000, 30000));
                    zMs_ = 600;
                } else wake();
                break;
            case Op::Chance: if (!chance(step.a)) pc_ = static_cast<uint8_t>(pc_ + step.b); break;
            case Op::NoBlink: noBlink_ = step.a != 0; break;
            case Op::Drop:
                y_ = float(viewHeight_);
                vy_ = 0;
                grounded_ = false;
                hopping_ = false;
                break;
            case Op::Feel:
                moodOver_ = static_cast<Mood>(step.a);
                moodHeld_ = step.b == 0;
                moodMs_ = static_cast<uint32_t>(step.b);
                break;
            case Op::Brow: earsOver_[faceRight_ ? 0 : 1] = static_cast<char>(faceRight_ ? step.a : step.b); break;
        }
        waiting_ = false;
        ++pc_;
    }
}
} // namespace warhog::ui
