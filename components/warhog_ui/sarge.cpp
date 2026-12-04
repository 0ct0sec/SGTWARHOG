#include "warhog/ui.hpp"
#include "sarge_internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

// The companion's simulation: a body with weight, routines that pose it, and the context that
// decides what he does and says. sarge_scene.cpp draws the result.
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
constexpr float Gravity = 900.0f;
constexpr float SquashStiffness = 330.0f, SquashDamping = 11.0f;
constexpr float EarStiffness = 210.0f, EarDamping = 7.5f;
constexpr uint32_t TickMs = 16, GapMs = 4000, DrowsyAfterMs = 240000, QuietAfterMs = 150000;
constexpr uint32_t FamiliarMemoryMs = 35000;
constexpr float PigWidth = 74.0f; // In his usual plane, tucked tail included.
constexpr int StepBlocks = 6;     // The body travels this far over one planted foot.
constexpr float SeatedCompression = 0.12f;
// Room in front of him that dirt, a find or a wavefront needs to stay inside the window.
constexpr float EffectReach = 76.0f;
// How quickly a gliding mote's fall gathers, in pixels a second cubed. A shooting star stays
// almost level for its first half second, which carries it over his head, and has dropped
// about 21 pixels when it burns out 950 ms after it appeared.
constexpr float GlideSteepen = 146.0f;
// A new network this strong is in his face, and one this weak he has to strain for.
constexpr int NearDbm = -40, FaintDbm = -88;
constexpr int ScriptTopic = -1, BiomeTopic = -2;
enum : int {
    Dust, Bang, Heart, Note, Stars, Zed, Waves, Dots, Curse, Achoo, Sweat, Streak, Spinner, Query,
    Dirt, Gem, Hear, Meteor, Crumbs
};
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
void countUp(uint32_t& counter, uint32_t stepMs) {
    counter = counter > 0xF0000000u ? counter : counter + stepMs;
}
Topic careHint(const Model& model) {
    if (model.careReady) {
        const auto action = model.care.recommendedAction(1);
        if (action == CareAction::Feed) return Topic::Peckish;
        if (action == CareAction::Play) return Topic::Restless;
        if (action == CareAction::Nap) return Topic::Tired;
        if (action == CareAction::Scritch) return Topic::WantsScritch;
    }
    return Topic::Count;
}
Topic receiptTopic(const Model& model) {
    if (!model.storageReady || !model.receiptCountsValid) return Topic::Count;
    if (model.reviewFiles) return Topic::ReceiptReview;
    if (model.processingFiles) return Topic::ReceiptProcessing;
    if (model.queuedFiles) return Topic::ReceiptReady;
    if (model.uploadedFiles) return Topic::ReceiptProcessed;
    return Topic::Count;
}
bool exportResultTopic(Topic topic) {
    return topic >= Topic::ExportWritten && topic <= Topic::ExportFailed;
}
Topic exportTopic(ExportOutcome outcome) {
    switch (outcome) {
        case ExportOutcome::Written: return Topic::ExportWritten;
        case ExportOutcome::UpToDate: return Topic::ExportCurrent;
        case ExportOutcome::NoEligibleRows: return Topic::ExportNoEligible;
        case ExportOutcome::EmptyJournal: return Topic::ExportEmpty;
        case ExportOutcome::Failed: return Topic::ExportFailed;
    }
    return Topic::Count;
}
Topic savedObservationTopic(ObservationUpdate reason) {
    switch (reason) {
        case ObservationUpdate::FirstMapped: return Topic::KnownFirstPosition;
        case ObservationUpdate::FirstFused: return Topic::KnownFused;
        case ObservationUpdate::ReceiverMoved: return Topic::KnownMoved;
        case ObservationUpdate::RadioChanged: return Topic::KnownRadioChanged;
        case ObservationUpdate::Untracked: return Topic::ObservationSaved;
        default: return Topic::Count;
    }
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
    return restyleInk(palette.pig, cosmetic_, still_ ? 0u : nowMs_);
}

void Sarge::update(const Model& model, uint64_t frameMs, int sceneWidth, int sceneHeight) {
    const uint32_t nowMs = static_cast<uint32_t>(frameMs);
    sceneWidth = std::clamp(sceneWidth, 48, 400);
    sceneHeight = std::clamp(sceneHeight, 48, 240);
    const bool first = !started_;
    uint32_t elapsed = first ? 0 : nowMs - nowMs_;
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
    nowMs_ = nowMs;
    still_ = model.reducedMotion;
    const bool baseline = first || gap || parked_;
    observe(model, baseline);
    observeExports(model, frameMs, baseline);
    started_ = true;
    if (still_) { park(); return; }
    if (first || parked_) { begin(); return; }
    if (gap) {
        // A glance at another page finds him somewhere else. A longer absence earns an entrance.
        const bool away = elapsed >= 20000;
        elapsed = 0;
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
    while (elapsed) {
        const uint32_t step = std::min(elapsed, TickMs);
        tick(step);
        elapsed -= step;
    }
}

void Sarge::observeExports(const Model& model, uint64_t frameMs, bool baseline) {
    // AAR has no companion window. Keep its latest answer available across a page gap, but
    // never finish reporting the old attempt once the operator requests another.
    const auto& result = model.manualExport;
    if (reportingManualExport_ && (result.attempt != toldExport_ || !result.outcome))
        hush();
    exportAttempt_ = result.attempt;
    if (still_ && result.outcome) toldExport_ = exportAttempt_;
    const bool recentManual = result.attempt && (frameMs < result.updatedMs || frameMs - result.updatedMs < 30000);
    exportTopic_ = recentManual && result.outcome && frameMs >= result.updatedMs && exportAttempt_ != toldExport_
                 ? exportTopic(*result.outcome) : Topic::Count;
    const auto& background = model.backgroundExport;
    const bool finished = background.attempt != backgroundExport_;
    const bool watching = watchedExports_ && windowVisible_ && !baseline && !still_;
    // Drop a superseded background answer and any "exporting" remark left behind the result.
    for (uint8_t i = 0; i < wishCount_;) {
        const auto topic = wishes_[i].topic;
        if ((exportResultTopic(topic) && (finished || recentManual || !watching)) ||
            (topic == Topic::Export && (finished || exportTopic_ != Topic::Count || model.activity != Activity::Exporting)))
            wishes_[i] = wishes_[--wishCount_];
        else ++i;
    }
    if (finished && watching && !recentManual && background.outcome)
        request(exportTopic(*background.outcome), 1, 4000);
    backgroundExport_ = background.attempt;
    watchedExports_ = windowVisible_ && !still_;
}

void Sarge::begin() {
    parked_ = false;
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
    parked_ = true;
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

static void fillDiscoveryFacts(Facts& facts, const Discovery& found) {
    facts.networks = found.ordinal;
    facts.channel = found.channel;
    facts.rssi = found.rssi < 0 ? static_cast<uint8_t>(-found.rssi) : 0;
}

void Sarge::fillFacts(const Model& model) {
    fillDiscoveryFacts(facts_, model.discovery);
    facts_.networks = model.networks24 + model.networks5;
    facts_.uptimeMinutes = nowMs_ / 60000u;
    facts_.kph = static_cast<uint16_t>(std::clamp(model.speedKph, 0.0f, 999.0f) + 0.5f);
    facts_.tour = static_cast<uint16_t>(std::min<uint32_t>(model.reincarnations + 1u, 65535u));
    facts_.level = model.level;
    facts_.satellites = model.satellites;
    facts_.scanChannel = model.scanChannel;
    facts_.battery = model.battery.percent;
    facts_.runtimeMinutes = batteryMinutesLeft(model.battery, model.usbHost);
    facts_.analyser = model.spectrumInstalled;
    std::snprintf(rank_, sizeof(rank_), "%.*s", static_cast<int>(sizeof(model.title) - 1), model.title);
    std::snprintf(time_, sizeof(time_), "%.*s", static_cast<int>(sizeof(model.time) - 1), model.time);
    facts_.rank = rank_;
    facts_.time = time_;
}

// Reads his context and turns changes in the model into reactions and lines.
void Sarge::observe(const Model& model, bool quietly) {
    Seen now;
    now.activity = static_cast<uint8_t>(model.activity);
    now.ownerReady = model.ownerReady;
    now.storageReady = model.storageReady;
    now.radioReady = model.radioReady;
    now.gpsFresh = model.gpsFresh;
    now.countsValid = model.journalCountsValid;
    now.ledgerFull = model.ledgerFull;
    now.timeValid = model.timeValid;
    now.usbHost = model.usbHost;
    now.level = model.level;
    now.cosmetic = model.selectedCosmetic;
    now.tour = model.reincarnations;
    now.achievements = model.achievements;
    now.networks = model.networks24 + model.networks5;
    now.discoveries = model.discoveriesThisBoot;
    now.unchanged = model.unchangedThisBoot;
    now.updates = model.updatesThisBoot;
    now.rank = hash(0, 0);
    for (size_t i = 0; i < sizeof(model.title) && model.title[i]; ++i)
        now.rank = hash(static_cast<int32_t>(now.rank), static_cast<unsigned char>(model.title[i]));
    const bool digits = model.time[0] >= '0' && model.time[0] <= '2' && model.time[1] >= '0' &&
                        model.time[1] <= '9' && model.time[3] >= '0' && model.time[3] <= '5' &&
                        model.time[4] >= '0' && model.time[4] <= '9';
    now.minuteOfDay = model.timeValid && digits
        ? static_cast<int16_t>(((model.time[0] - '0') * 10 + model.time[1] - '0') * 60 +
                               (model.time[3] - '0') * 10 + model.time[4] - '0')
        : static_cast<int16_t>(-1);
    const int battery = model.battery.percent;
    // 1 critical, 2 low, 3 recovering, 4 comfortable. 0 is no reading.
    now.batteryBand = battery < 0 || battery > 100 ? 0 : battery <= 7 ? 1 : battery <= 20 ? 2 : battery >= 35 ? 4 : 3;
    const float kph = model.speedKph;
    now.speedBand = kph <= 2.0f ? 0 : kph <= 50.0f ? 1 : kph <= 130.0f ? 2 : 3;
    const uint32_t minutes = nowMs_ / 60000u;
    now.uptimeBand = minutes >= 360 ? 5 : minutes >= 180 ? 4 : minutes >= 120 ? 3 : minutes >= 60 ? 2 : minutes >= 30 ? 1 : 0;

    const Activity activity = model.activity;
    loading_ = !model.ownerReady && activity != Activity::RadioError;
    fault_ = activity == Activity::RadioError || (model.ownerReady && !model.radioReady);
    noJournal_ = model.ownerReady && !model.storageReady;
    scanning_ = model.scanning && (activity == Activity::Surveying || activity == Activity::Retrying);
    paused_ = activity == Activity::Paused;
    busy_ = activity == Activity::Exporting || activity == Activity::Saving;
    syncing_ = activity == Activity::Synchronizing || model.uploadBusy;
    gpsFresh_ = model.gpsFresh;
    const Topic previousPosition = positionTopic_;
    positionTopic_ = Topic::Count;
    if (model.gpsFresh && model.gpsLink == GpsLink::Ready) {
        if (model.fixSource == FixSource::Fused) positionTopic_ = Topic::FusedFix;
        if (model.fixSource == FixSource::DeadReckoning) positionTopic_ = Topic::DeadReckoning;
    }
    // The logger publishes its state asynchronously. A new USB connection pauses it.
    recordingVoltage_ = model.recordingVoltage && model.battery.millivolts && !model.usbHost;
    usingPackEstimate_ = model.usingPackEstimate;
    careHint_ = careHint(model);
    receiptTopic_ = receiptTopic(model);
    kph_ = still_ ? 0.0f : std::clamp(kph, 0.0f, 999.0f);
    cosmetic_ = model.journalCountsValid ? model.selectedCosmetic : 0;
    fillFacts(model);

    const Seen before = seen_;
    seen_ = now;
    if (quietly || still_ || !scanning_) familiarLeftMs_ = 0;
    else if (now.unchanged != before.unchanged) familiarLeftMs_ = FamiliarMemoryMs;
    if (quietly || still_) return;

    if (now.activity != before.activity) {
        stir();
        const Activity was = static_cast<Activity>(before.activity);
        if (activity == Activity::Paused) request(Topic::Paused, 2);
        else if (was == Activity::Paused && activity == Activity::Surveying) request(Topic::Resumed, 2);
        else if (activity == Activity::Synchronizing) request(Topic::Sync, 2);
        else if (activity == Activity::RadioError) request(Topic::RadioFault, 3);
        else if (was == Activity::Synchronizing) request(Topic::SyncDone, 2, 6000);
        else if (activity == Activity::Retrying && chance(50)) request(Topic::Retry, 1, 4000);
        else if (activity == Activity::Exporting && chance(35)) request(Topic::Export, 1, 3000);
        else if (activity == Activity::Saving && chance(40)) request(Topic::Saving, 1, 3000);
    }
    if (now.ownerReady && !now.storageReady && (before.storageReady || !before.ownerReady)) {
        request(Topic::SdFault, 3);
        feel(Mood::Sad, 20000);
    }
    if (now.ledgerFull && !before.ledgerFull) request(Topic::LedgerFull, 3);

    const bool career = now.countsValid && before.countsValid;
    const bool discovered = now.discoveries > before.discoveries;
    Topic captureTopic = Topic::Count;
    if (discovered) {
        const auto& found = model.discovery;
        const uint32_t added = now.discoveries - before.discoveries;
        stir();
        sinceFind_ = 0; quietMs_ = 0;
        if (burstMs_ >= 20000 || !burst_) { burstMs_ = 0; burst_ = 0; }
        burst_ = static_cast<uint8_t>(std::min<uint32_t>(burst_ + added, 50));
        // How loud it was decides how he takes it. Zero is a strength nobody measured.
        const int dbm = found.rssi;
        const bool loud = dbm < 0 && dbm >= NearDbm, faint = dbm <= FaintDbm;
        if (asleep_ && !fieldRoutine_) { scriptTopic_ = Topic::Wake; start(Gag::WakeStartled); }
        else if (sinceAlert_ > 3500 && interruptible() && !traveling_) {
            sinceAlert_ = 0;
            start(loud ? Gag::AlertNear : faint ? Gag::AlertFaint : Gag::Alert);
        } else emit(Bang);
        Topic topic = Topic::Found;
        const uint8_t channel = found.channel;
        if (found.ordinal == added) topic = Topic::FoundFirst;
        else if (burst_ >= 6) { topic = Topic::FoundMany; burst_ = 0; }
        else if (chance(45)) {
            if (found.hidden) topic = Topic::FoundHidden;
            else if (loud) topic = Topic::FoundStrong;
            else if (faint) topic = Topic::FoundWeak;
            else if (channel >= 52 && channel <= 144) topic = Topic::FoundDfs;
            else if (channel > 14) topic = Topic::FoundFive;
            else if (channel >= 2 && channel <= 13 && channel != 6 && channel != 11) topic = Topic::FoundOdd;
        }
        if (topic == Topic::Found && chance(35))
            topic = found.positioned ? Topic::FoundWithPosition : Topic::FoundWithoutPosition;
        if (topic == Topic::FoundFirst) request(topic, 3, 12000, found);
        else captureTopic = topic;
    } else if (now.updates != before.updates && scanning_ && !fault_ && !noJournal_ && !asleep_) {
        captureTopic = savedObservationTopic(model.lastUpdate);
    }
    // One remark budget for durable captures, however many APs a dwell returns.
    if (captureTopic != Topic::Count && sinceCaptureLine_ > captureLineGapMs_ && (!discovered || chance(65))) {
        if (!discovered && captureTopic != Topic::KnownFused && chance(25)) captureTopic = Topic::ObservationSaved;
        sinceCaptureLine_ = 0;
        captureLineGapMs_ = static_cast<uint32_t>(random(30000, 70000));
        // An update can earn an award of its own. Leave time to finish the award's balloon.
        request(captureTopic, 2, discovered ? 4000 : 12000, discovered ? model.discovery : Discovery{});
    }
    if (career && now.networks > before.networks) {
        for (size_t i = 0; i < MilestoneCount; ++i) {
            if (before.networks < Milestones[i].networks && now.networks >= Milestones[i].networks) {
                milestoneText_ = Milestones[i].text;
                request(Topic::Milestone, 3);
            }
        }
    }
    bool cheer = false, promoted = false;
    if (career && now.level > before.level) {
        cheer = true;
        promoted = now.rank != before.rank;
        request(promoted ? Topic::NewRank : Topic::LevelUp, 3);
    }
    const uint64_t earned = now.achievements & ~before.achievements;
    if (career && earned) {
        cheer = true;
        promoted = false;
        // The first saved fused fix on a familiar network explains its own award.
        // Progress and the observation can arrive in the same frame or in successive ones.
        const Topic award = (earned & FusedTrail) && model.lastUpdate == ObservationUpdate::FirstFused
                            ? Topic::KnownFused : Topic::Award;
        if (award == Topic::KnownFused && speaking_ && topic_ == award) linePriority_ = 3;
        else request(award, 3);
    }
    if (career && now.tour > before.tour) { cheer = true; promoted = false; request(Topic::Rebirth, 3); }
    // A level is cheered. A new rank on its own is received at attention.
    if (cheer && !fieldRoutine_) { stir(); start(promoted ? Gag::Salute : Gag::Cheer); }
    if (career && now.cosmetic != before.cosmetic && now.cosmetic < 8)
        request(static_cast<Topic>(static_cast<int>(Topic::LookClassic) + now.cosmetic), 2);

    if (now.gpsFresh != before.gpsFresh && sinceGpsLine_ > 45000 && chance(60)) {
        sinceGpsLine_ = 0;
        request(now.gpsFresh ? Topic::GpsBack : Topic::GpsLost, 1, 8000);
    }
    if (positionTopic_ == Topic::DeadReckoning && previousPosition != positionTopic_ && chance(50))
        request(Topic::DeadReckoning, 1, 8000);
    if (now.timeValid && !before.timeValid && chance(60)) request(Topic::ClockSet, 1, 8000);
    if (now.usbHost && !before.usbHost && sinceUsbLine_ > 60000 && chance(70)) {
        sinceUsbLine_ = 0;
        request(Topic::Usb, 1, 8000);
    }
    if (now.minuteOfDay >= 0 && before.minuteOfDay >= 0 && now.minuteOfDay != before.minuteOfDay) {
        for (size_t i = 0; i < ClockLineCount; ++i) {
            if (ClockLines[i].hour * 60 + ClockLines[i].minute == now.minuteOfDay) {
                clockText_ = ClockLines[i].text;
                request(Topic::Clock, 2, 20000);
            }
        }
    }
    // Each warning is given once. A reading that hovers at a threshold does not repeat it.
    if (now.batteryBand == 4) {
        if (lowWarned_) request(Topic::PowerBack, 2);
        lowWarned_ = criticalWarned_ = false;
    } else if (now.batteryBand == 3) criticalWarned_ = false;
    else if (now.batteryBand == 1 && !criticalWarned_) {
        criticalWarned_ = lowWarned_ = true;
        request(Topic::CriticalBattery, 3);
    } else if (now.batteryBand == 2 && !lowWarned_) {
        lowWarned_ = true;
        request(Topic::LowBattery, 3);
    }
    if (now.speedBand != before.speedBand) {
        if (now.speedBand > before.speedBand) {
            stir();
            if (now.speedBand == 3) request(Topic::Ludicrous, 2, 6000);
            else if (now.speedBand == 2) request(Topic::Fast, 2, 6000);
            else if (sinceMoveLine_ > 40000) { sinceMoveLine_ = 0; request(Topic::Move, 2, 6000); }
        } else if (!now.speedBand && movedMs_ > 20000 && chance(70)) request(Topic::Stop, 2, 6000);
        if (!now.speedBand) said88_ = false;
    }
    // 88 miles an hour.
    if (kph >= 141.0f && kph < 142.5f && !said88_) { said88_ = true; request(Topic::EightyEight, 3, 5000); }
    if (now.uptimeBand > before.uptimeBand)
        request(static_cast<Topic>(static_cast<int>(Topic::Uptime30) + now.uptimeBand - 1), 1, 30000);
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
    if (still_ || !started_ || parked_) return;
    pokes_ = sincePoke_ < 9000 ? static_cast<uint8_t>(std::min(pokes_ + 1, 20)) : 1;
    sincePoke_ = 0;
    stir();
    if (gag_ == Gag::Hide || gag_ == Gag::Enter) return;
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
    if (still_ || !started_ || parked_) return;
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
    if (still_ || !started_ || parked_) return;
    stir();
    switch (trick) {
        case BondTrick::Salute: start(Gag::Salute, true); break;
        case BondTrick::Spin: start(Gag::TailChase, true); break;
        case BondTrick::Moonwalk: start(Gag::Moonwalk, true); break;
    }
}

void Sarge::sniffToward(bool right) {
    if (still_ || !started_ || parked_) return;
    stir();
    start(Gag::TrackScent);
    faceRight_ = right;
}

void Sarge::perform(Gag gag) {
    if (still_ || !started_ || parked_) return;
    if (gag == Gag::None) { settle(); script_ = nullptr; gag_ = Gag::None; return; }
    scriptTopic_ = gag == Gag::Enter ? Topic::Boot : Topic::Wake;
    start(gag);
}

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
    countUp(sincePoke_, stepMs); countUp(sinceFind_, stepMs); countUp(sinceAlert_, stepMs);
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

void Sarge::physics(float dt) {
    // Slow to start and slower to stop: he has mass.
    float want = 0;
    if (traveling_) want = travelSpeed_;
    else if (walkLeft_ != 0.0f) want = walkLeft_ > 0 ? walkSpeed_ : -walkSpeed_;
    const float rate = (std::fabs(want) > std::fabs(vx_) ? 120.0f : 190.0f) * dt;
    vx_ += std::clamp(want - vx_, -rate, rate);
    float dx = vx_ * dt;
    if (!traveling_ && walkLeft_ != 0.0f) {
        if ((walkLeft_ > 0) == (dx > 0) && std::fabs(dx) >= std::fabs(walkLeft_)) { dx = walkLeft_; walkLeft_ = 0; }
        else walkLeft_ -= dx;
    }
    x_ += dx;

    const float speed = std::fabs(vx_);
    if (!grounded_) {
        vy_ -= Gravity * dt;
        y_ += vy_ * dt;
        if (y_ <= 0.0f) land(-vy_);
    } else if (dx != 0 && legs_ > 0.6f) {
        // One half-cycle per step. Reversing travel runs the same footpath backwards.
        const int support = static_cast<int>(stride_);
        const int cell = static_cast<int>(std::lround(depth_));
        stride_ += dx / (StepBlocks * cell);
        if (stride_ < 0) stride_ += 2.0f;
        if (stride_ >= 2.0f) stride_ -= 2.0f;
        if (static_cast<int>(stride_) != support && speed > 5.0f) footfall();
    }

    squashV_ += (-SquashStiffness * squash_ - SquashDamping * squashV_) * dt;
    squash_ = std::clamp(squash_ + squashV_ * dt, -0.32f, 0.28f);
    // Come to rest exactly, so a standing pig is drawn on whole pixels.
    if (std::fabs(squash_) < 0.003f && std::fabs(squashV_) < 0.03f) squash_ = squashV_ = 0;
    earV_ += (-EarStiffness * ear_ - EarDamping * earV_) * dt;
    ear_ = std::clamp(ear_ + earV_ * dt, -5.0f, 8.0f);
    if (std::fabs(ear_) < 0.05f && std::fabs(earV_) < 0.5f) ear_ = earV_ = 0;
    pose_ += (poseGoal_ - pose_) * std::min(1.0f, dt * 7.0f);
    if (std::fabs(poseGoal_ - pose_) < 0.003f) pose_ = poseGoal_;

    const float legGoal = standing_ ? 1.0f : 0.0f;
    if (legs_ != legGoal) {
        const float before = legs_;
        legs_ += std::clamp(legGoal - legs_, -6.0f * dt, 6.0f * dt);
        // The belly arrives with a thump.
        if (legs_ <= 0.0f && before > 0.0f) squashV_ -= 1.2f;
    }
    const float depthGoal = float(depthGoal_);
    if (depth_ != depthGoal) {
        const long before = std::lround(depth_);
        depth_ += std::clamp(depthGoal - depth_, -5.0f * dt, 5.0f * dt);
        if (std::lround(depth_) != before) squashV_ += 0.9f;
    }
    // Against the glass he keeps his whole face in the window.
    if (depthGoal_ >= 4) x_ -= x_ * std::min(1.0f, dt * 6.0f);

    if (follow_) {
        const float target = traveling_ ? -float(viewWidth_) * 0.14f : home_;
        const float shift = (x_ - target) * std::min(1.0f, dt * 2.6f);
        x_ -= shift;
        camera_ += shift;
        for (auto& mote : motes_) mote.x -= shift;
    }
    // A float keeps whole pixels up to a few million. Start over long before that.
    if (std::fabs(camera_) > 4.0e6f) camera_ = 0;
    const int32_t segment = floorDiv(static_cast<int>(std::floor(camera_)), SegmentLength);
    if (segment != segment_) shiftBiomes(segment);
}

void Sarge::land(float impact) {
    y_ = 0;
    hopping_ = false;
    squashV_ -= impact * 0.0125f;
    earV_ -= impact * 0.33f;
    if (impact > 125.0f) {
        // Heavy enough to bounce once.
        vy_ = impact * 0.3f;
        if (impact > 220.0f) emit(Dust);
    } else {
        vy_ = 0;
        grounded_ = true;
    }
}
void Sarge::footfall() {
    tailFlip_ = !tailFlip_;
    if (std::lround(depth_) == 2) {
        // The new support foot is level with the ground. Leave its print there
        // as the body and camera continue past it.
        const int8_t facing = faceRight_ ? 1 : -1;
        const int support = static_cast<int>(stride_);
        const int hip = support ? 10 : -10; // Blocks to either hidden foot.
        const float reach = (0.5f - (stride_ - support)) * StepBlocks;
        const int32_t worldX = static_cast<int32_t>(std::lround(camera_ + x_ + 2 * (hip + reach)));
        const int slot = std::clamp<int>(floorDiv(worldX, SegmentLength) - segment_ + 2, 0, 4);
        const auto surface = static_cast<Biome>(biomes_[slot]);
        const uint16_t life = surface == Biome::Waste || surface == Biome::Meadow ? 2800 : 1250;
        prints_[nextPrint_] = {worldX, life, facing};
        nextPrint_ = static_cast<uint8_t>((nextPrint_ + 1) % std::size(prints_));
    }
    const float speed = std::fabs(vx_);
    if (speed > 85.0f) {
        vy_ = 86.0f;
        grounded_ = false;
    }
    squashV_ -= 0.85f;
    earV_ -= 9.0f;
    if (speed > 70.0f && chance(60)) emit(Dust);
}

uint8_t Sarge::chooseBiome(uint8_t avoid) {
    for (int attempt = 0; attempt < 6; ++attempt) {
        const int roll = random(0, 99);
        uint8_t pick;
        // The scenery leans toward what the survey is seeing.
        if (traveling_ && kph_ >= 15.0f && roll < 60) pick = static_cast<uint8_t>(Biome::Road);
        else if (quiet_ && roll < 55) pick = static_cast<uint8_t>(Biome::Waste);
        else pick = static_cast<uint8_t>(random(0, static_cast<int>(Biome::Count) - 1));
        if (pick != avoid) return pick;
    }
    return static_cast<uint8_t>((avoid + 1) % static_cast<int>(Biome::Count));
}
void Sarge::shiftBiomes(int32_t segment) {
    const int32_t moved = segment - segment_;
    segment_ = segment;
    uint8_t next[5];
    for (int i = 0; i < 5; ++i) {
        const int32_t from = i + moved;
        next[i] = from >= 0 && from < 5 ? biomes_[from] : static_cast<uint8_t>(0xFF);
    }
    // Fill what came into range, working outward from what is already known.
    if (next[2] == 0xFF) next[2] = chooseBiome(biomes_[2]);
    for (int i = 3; i < 5; ++i) if (next[i] == 0xFF) next[i] = chooseBiome(next[i - 1]);
    for (int i = 1; i >= 0; --i) if (next[i] == 0xFF) next[i] = chooseBiome(next[i + 1]);
    std::memcpy(biomes_, next, sizeof(biomes_));
}
void Sarge::relocate() {
    const uint8_t here = biomes_[2];
    camera_ += float(SegmentLength * 5 + random(0, 900));
    shiftBiomes(floorDiv(static_cast<int>(std::floor(camera_)), SegmentLength));
    if (biomes_[2] == here) biomes_[2] = chooseBiome(here);
}

void Sarge::addMote(float x, float y, float vx, float vy, uint16_t lifeMs, const char* glyph, uint8_t ink, uint8_t kind) {
    // Take a free slot, or the mote with the least time left.
    Mote* slot = &motes_[0];
    for (auto& mote : motes_) {
        if (!mote.lifeMs) { slot = &mote; break; }
        if (mote.lifeMs - mote.ageMs < slot->lifeMs - slot->ageMs) slot = &mote;
    }
    *slot = Mote{x, y, vx, vy, 0, lifeMs, {0, 0, 0, 0}, ink, kind};
    std::memcpy(slot->glyph, glyph, std::min(std::strlen(glyph), sizeof(slot->glyph) - 1));
}
void Sarge::emit(int kind) {
    const float facing = faceRight_ ? 1.0f : -1.0f;
    const float scale = depth_ * 0.5f;
    const int cell = std::clamp(static_cast<int>(std::lround(depth_)), 1, 6);
    // Heights are measured up from the horizon.
    const float feet = -float(FeetBelowHorizon[cell]);
    const float top = feet + (y_ + 42.0f * (1.0f - SeatedCompression * (1.0f - legs_))) * scale;
    // A mark that appears over his head starts above what he wears on it, though no higher
    // than keeps its 16 rows and their 8 of travel inside the window.
    const float worn = float(headwearHeight(cosmetic_)) * (2.0f / 3.0f) * scale;
    const float over = std::max(top, std::min(top + worn, float(viewHeight_ - GroundHeight) - 25.0f));
    // The exclamation and the question mark start over his front ear. A fedora's brim and a
    // crown's outer point stand there, and the hop that follows an exclamation would carry them
    // up into the mark, so in headwear the two start six pixels ahead of it.
    const float reach = float(headwearReach(cosmetic_)) * (2.0f / 3.0f);
    const float brow = x_ + facing * (reach > 0.0f ? reach + 6.0f : 16.0f) * scale;
    const float snout = x_ + facing * 34.0f * scale;
    switch (kind) {
        case Dust:
            for (int i = 0; i < 3; ++i)
                addMote(x_ + float(random(-16, 16)) * scale, feet + 1.0f, float(random(-26, 26)),
                        float(random(14, 34)), 380, ".", InkMuted, MoteBurst);
            break;
        case Bang: {
            // He hops as it appears, and from a doze he gets to his feet first. The strongest of
            // those hops has brought his ears up 12 pixels by the time the mark has popped 5, so
            // over a bare head it starts 10 above where they stand. Ahead of headwear nothing
            // rises under it.
            const float standing = feet + (y_ + 42.0f) * scale;
            addMote(brow, worn > 0.0f ? over + 2.0f : standing + 10.0f * scale, 0, 70.0f, 900, "!", InkAccent, MotePop);
            break;
        }
        case Heart: addMote(x_ + facing * 10.0f * scale, over + 2.0f, facing * 6.0f, 22.0f, 1300, "\x03", InkAccent, MoteRise); break;
        case Note: addMote(x_ + facing * 22.0f * scale, top - 4.0f, facing * 9.0f, 20.0f, 1500, "\x0E", InkGold, MoteRise); break;
        case Stars:
            for (int i = 0; i < 5; ++i)
                addMote(x_ + float(random(-30, 30)) * scale, top - 6.0f, float(random(-50, 50)),
                        float(random(60, 120)), 800, "*", InkGold, MoteBurst);
            break;
        case Zed:
            addMote(x_ - facing * 4.0f * scale, over + 1.0f, -facing * 5.0f, 12.0f, 2600,
                    chance(50) ? "z" : "Z", InkMuted, MoteRise);
            break;
        case Waves:
            for (int i = 0; i < 3; ++i)
                addMote(snout + facing * float(4 + i * 7), feet + 18.0f * scale, facing * 34.0f, 0,
                        static_cast<uint16_t>(520 + i * 120), faceRight_ ? ")" : "(", InkIce, MoteStreak);
            break;
        case Dots: addMote(x_ + facing * 8.0f * scale, over + 2.0f, 0, 40.0f, 1200, "...", InkText, MotePop); break;
        case Query: addMote(brow, over + 2.0f, 0, 60.0f, 800, "?", InkGold, MotePop); break;
        case Spinner: addMote(x_ + facing * 8.0f * scale, over + 9.0f, 0, 0, 1500, "|", InkText, MoteSpin); break;
        case Curse: addMote(x_, over + 2.0f, 0, 60.0f, 1100, "#@!", InkAccent, MotePop); break;
        case Achoo:
            for (int i = 0; i < 4; ++i)
                addMote(snout, feet + 16.0f * scale, facing * float(random(50, 110)), float(random(-10, 40)),
                        420, i & 1 ? "'" : "*", InkIce, MoteBurst);
            break;
        case Sweat:
            addMote(x_ - facing * 20.0f * scale, top - 2.0f, -facing * 26.0f, 26.0f, 520, "'", InkIce, MoteBurst);
            break;
        case Streak:
            addMote(x_ + facing * 44.0f * scale, feet + float(random(8, 40)) * scale, -facing * 170.0f, 0,
                    420, "-", InkMuted, MoteStreak);
            break;
        case Dirt:
            // Thrown up and ahead of the snout, clear of his own outline.
            for (int i = 0; i < 3; ++i)
                addMote(snout + facing * 7.0f, feet + 4.0f, facing * float(random(18, 64)), float(random(64, 118)),
                        480, i & 1 ? "," : ".", InkText, MoteBurst);
            break;
        case Crumbs:
            for (int i = 0; i < 3; ++i)
                addMote(snout + facing * 4.0f, feet + 15.0f * scale, facing * float(random(15, 35)),
                        float(random(8, 24)), 350, ".", InkGold, MoteBurst);
            break;
        case Gem:
            addMote(snout + facing * 9.0f, feet + 12.0f * scale, 0, 82.0f, 1400,
                    gag_ == Gag::HuntTruffle ? "\x07" : "\x04", InkGold, MotePop);
            break;
        case Hear:
            // Wavefronts arriving at ear height, which is the only direction they travel for him.
            for (int i = 0; i < 3; ++i)
                addMote(snout + facing * float(30 - i * 8), top - 4.0f, -facing * 30.0f, 0,
                        static_cast<uint16_t>(520 + i * 110), faceRight_ ? "(" : ")", InkIce, MoteStreak);
            break;
        case Meteor: {
            // From just behind him, level along the top of the window while it passes over his head
            // and whatever he wears on it, then down toward the horizon ahead. It burns out inside
            // the window he is facing across. Over headwear it takes the last row the wide window
            // has, where its tip meets the frame. Over a bare head it keeps a gap below the frame.
            const float sky = float(viewHeight_ - GroundHeight);
            addMote(x_ - facing * float(viewWidth_) * 0.12f, sky - (worn > 0.0f ? 15.0f : 16.0f),
                    facing * float(viewWidth_) * 0.58f, 0, 950, faceRight_ ? "-*" : "*-", InkGold, MoteGlide);
            break;
        }
        default: break;
    }
}
void Sarge::moveMotes(uint32_t stepMs) {
    const float dt = float(stepMs) * 0.001f;
    for (auto& mote : motes_) {
        if (!mote.lifeMs) continue;
        if (mote.ageMs + stepMs >= mote.lifeMs) { mote.lifeMs = 0; continue; }
        mote.ageMs = static_cast<uint16_t>(mote.ageMs + stepMs);
        switch (mote.kind) {
            case MoteRise:
                mote.y += mote.vy * dt;
                mote.x += (mote.vx + std::sin(float(mote.ageMs) * 0.007f) * 10.0f) * dt;
                break;
            case MotePop:
                mote.y += mote.vy * dt;
                mote.vy -= mote.vy * std::min(1.0f, dt * 9.0f);
                break;
            case MoteBurst:
                mote.vy -= 260.0f * dt;
                mote.y += mote.vy * dt;
                mote.x += mote.vx * dt;
                break;
            case MoteSpin: mote.glyph[0] = "|/-\\"[(mote.ageMs / 110u) % 4u]; break;
            case MoteGlide:
                mote.vy -= GlideSteepen * float(mote.ageMs) * 0.001f * dt;
                mote.x += mote.vx * dt;
                mote.y += mote.vy * dt;
                break;
            default: mote.x += mote.vx * dt; break;
        }
    }
}

// Queues a line. A stronger wish replaces the weakest when the queue is full.
void Sarge::request(Topic topic, uint8_t priority, uint32_t patienceMs, Discovery discovery) {
    if (still_) return;
    Wish* slot = nullptr;
    for (uint8_t i = 0; i < wishCount_; ++i) if (wishes_[i].topic == topic) slot = &wishes_[i];
    if (!slot) {
        if (wishCount_ < 4) slot = &wishes_[wishCount_++];
        else {
            slot = &wishes_[0];
            for (auto& wish : wishes_) if (wish.priority < slot->priority) slot = &wish;
            if (slot->priority > priority) return;
        }
    }
    *slot = Wish{topic, priority, patienceMs, discovery};
}
Topic Sarge::ambientTopic() {
    if (loading_) return Topic::Loading;
    if (fault_ && chance(35)) return Topic::RadioFault;
    if (noJournal_ && chance(25)) return Topic::SdFault;
    // Read the same snapshot as the panel when a small-talk slot opens, even on the road.
    // Each eligible subject gets one place, so a busy receipt list cannot crowd out the GPS.
    const bool calm = !fault_ && !noJournal_ && !busy_ && !syncing_ &&
                      seen_.batteryBand != 1 && seen_.batteryBand != 2;
    if (calm) {
        // A familiar beacon can supply ordinary small talk. It never wakes him or queues a balloon per AP.
        if (familiarLeftMs_ && chance(quiet_ ? 45 : 30)) {
            familiarLeftMs_ = 0;
            return Topic::KnownUnchanged;
        }
        Topic choices[] = {receiptTopic_, positionTopic_, recordingVoltage_ ? Topic::VoltageLog : Topic::Count,
                           facts_.runtimeMinutes < 0 ? Topic::Count :
                           usingPackEstimate_ ? Topic::PackEstimate : Topic::RateEstimate};
        const auto end = std::remove(std::begin(choices), std::end(choices), Topic::Count);
        const int count = static_cast<int>(end - std::begin(choices));
        if (count && chance(35)) return choices[random(0, count - 1)];
    }
    if (traveling_) return chance(65) ? (kph_ > 50.0f ? Topic::Fast : Topic::Move) : Topic::Idle;
    if (paused_ && chance(40)) return Topic::Paused;
    if (quiet_ && chance(35)) return Topic::Quiet;
    if (scanning_ && noFixMs_ > 300000 && chance(12)) return Topic::NoGps;
    // A passing remark while idle, in the slot an ordinary piece of small talk would take.
    if (careHint_ != Topic::Count && calm && chance(20)) return careHint_;
    const int roll = random(0, 99);
    if (roll < 8) return static_cast<Topic>(static_cast<int>(Topic::BiomeBoard) + biomes_[2]);
    if (roll < 15) return Topic::Lore;
    if (roll < 38 && scanning_) return Topic::Scan;
    return Topic::Idle;
}
void Sarge::hush() {
    speaking_ = false;
    reportingManualExport_ = false;
    beat_[0] = 0;
    beatLength_ = shown_ = 0;
    breathMs_ = 0;
    linePriority_ = 0;
    mouthRestMs_ = static_cast<uint32_t>(random(2500, 5500));
    if (seated_) {
        seated_ = false;
        if (!asleep_ && !script_) standing_ = true;
    }
}
bool Sarge::nextBeat(bool first) {
    if (!line_[lineAt_]) return false;
    size_t end = lineAt_;
    while (line_[end] && line_[end] != '|') ++end;
    const size_t length = std::min<size_t>(end - lineAt_, BeatCapacity - 1);
    std::memcpy(beat_, line_ + lineAt_, length);
    beat_[length] = 0;
    beatLength_ = static_cast<uint16_t>(length);
    shown_ = 0;
    beatMs_ = 0;
    // He takes a breath between beats, and a longer one before the last. A dream just drifts on.
    breathMs_ = 0;
    if (!first) {
        const bool punchline = !line_[end];
        breathMs_ = voice_ == Voice::Think ? 320u : punchline ? 420u : 170u;
        // The deadpan: one slow blink before the punchline.
        if (punchline && !asleep_ && !noBlink_) { blinkMs_ = 190; blinkInMs_ = std::max<uint32_t>(blinkInMs_, 900); }
    }
    // Long enough to read, and no longer.
    holdMs_ = std::clamp<uint32_t>(static_cast<uint32_t>(650 + 46 * length), 1100, 3400);
    lineAt_ = static_cast<uint16_t>(line_[end] ? end + 1 : end);
    speaking_ = true;
    if (voice_ != Voice::Think && first) squashV_ += 0.45f;
    // He sits to make room for a tall balloon.
    if (tallBeat() && !script_ && !traveling_ && !asleep_ && grounded_) { standing_ = false; seated_ = true; }
    return true;
}
// A balloon he has to sit down for: three rows, or two at double size. A fedora or a crown stands
// where the second row would go, so in one of those two rows are tall already, and so is a single
// row at double size.
bool Sarge::tallBeat() const {
    const bool headwear = headwearHeight(cosmetic_) > 0;
    Wrap block;
    if (voice_ == Voice::Shout && wrap(beat_, beatLength_, (viewWidth_ - 16) / 12, block) && block.rows <= 2)
        return block.rows == 2 || headwear;
    return wrap(beat_, beatLength_, std::clamp((viewWidth_ - 12) / 6, 8, 26), block) && block.rows >= (headwear ? 2 : 3);
}
// False for a line that quotes a value he does not have.
bool Sarge::known(const char* pattern, const Facts& facts) const {
    for (const char* at = pattern; at && *at; ++at) {
        if (*at != '%' || !*++at) continue;
        const bool unknown = (*at == 'h' && !facts.scanChannel) || (*at == 'c' && !facts.channel) ||
                             (*at == 's' && !facts.satellites) || (*at == 'b' && facts.battery < 0) ||
                             (*at == 'e' && facts.runtimeMinutes < 0) ||
                             ((*at == 'k' || *at == 'm') && !facts.kph) || (*at == 'p' && !facts.rank[0]) ||
                             (*at == 'a' && !facts.analyser) || (*at == 'r' && !facts.rssi) ||
                             (*at == 't' && (facts.time[0] < '0' || facts.time[0] > '9'));
        if (unknown) return false;
    }
    return true;
}
bool Sarge::sayText(const char* pattern, Topic topic, Voice voice, const Facts& facts) {
    if (!known(pattern, facts)) return false;
    // Expanded apart from the line on display, which stays up if this one does not fit.
    char* const expanded = scratch_;
    const size_t length = expand(pattern, facts, expanded, sizeof(scratch_));
    if (!length || still_) return false;
    // Every beat has to fit the narrowest window, whichever page is showing.
    for (size_t at = 0; at < length;) {
        size_t end = at;
        while (end < length && expanded[end] != '|') ++end;
        Wrap block;
        if (end - at >= static_cast<size_t>(BeatCapacity) || !wrap(expanded + at, end - at, BeatColumns, block)) return false;
        at = end + 1;
    }
    std::memcpy(line_, expanded, length + 1);
    lineAt_ = 0;
    topic_ = topic;
    reportingManualExport_ = false;
    voice_ = voice;
    speaking_ = false;
    return nextBeat(true);
}
bool Sarge::say(Topic topic, bool allowRepeat, const Facts& facts) {
    if (still_ || !started_) return false;
    const int history = static_cast<int>(std::size(recent_));
    const auto ageOf = [&](size_t i) {
        // Search back from the newest entry: the same line can be in the history twice.
        int age = 0;
        while (age < history && recent_[(recentAt_ + history - 1 - age) % history] != i + 1) ++age;
        return age;
    };
    size_t chosen = LineCount;
    int freshCount = 0, oldestAge = -1;
    for (size_t i = 0; i < LineCount; ++i) {
        if (Lines[i].topic != topic || !known(Lines[i].text, facts)) continue;
        const int age = ageOf(i);
        if (age == history) {
            ++freshCount;
        } else if (allowRepeat && age > oldestAge) {
            oldestAge = age;
            chosen = i;
        }
    }
    if (freshCount) {
        int skip = random(0, freshCount - 1);
        for (size_t i = 0; i < LineCount; ++i) {
            if (Lines[i].topic != topic || !known(Lines[i].text, facts) || ageOf(i) != history) continue;
            if (!skip--) { chosen = i; break; }
        }
    }
    if (chosen == LineCount || !sayText(Lines[chosen].text, topic, Lines[chosen].voice, facts)) return false;
    recent_[recentAt_] = static_cast<uint16_t>(chosen + 1);
    recentAt_ = static_cast<uint8_t>((recentAt_ + 1) % history);
    return true;
}
void Sarge::speech(uint32_t stepMs) {
    for (uint8_t i = 0; i < wishCount_;) {
        const auto topic = wishes_[i].topic;
        const bool stale = (topic == Topic::Sync && !syncing_) || (topic == Topic::SyncDone && syncing_) ||
                           (topic == Topic::DeadReckoning && positionTopic_ != topic) ||
                           (topic == Topic::Quiet && !quiet_);
        if (!stale && wishes_[i].leftMs > stepMs) { wishes_[i].leftMs -= stepMs; ++i; }
        else wishes_[i] = wishes_[--wishCount_];
    }
    int best = -1;
    for (uint8_t i = 0; i < wishCount_; ++i)
        if (best < 0 || wishes_[i].priority > wishes_[best].priority) best = i;
    // He finishes a line. Only important news cuts one short.
    const bool interrupt = best >= 0 && wishes_[best].priority >= 3 && wishes_[best].priority > linePriority_;
    if (speaking_ && !interrupt) {
        if (breathMs_) {
            // The breath ends with the little push that starts the next balloon.
            if (breathMs_ > stepMs) { breathMs_ -= stepMs; return; }
            breathMs_ = 0;
            if (voice_ != Voice::Think) squashV_ += 0.45f;
        }
        beatMs_ += stepMs;
        shown_ = static_cast<uint16_t>(std::min<uint32_t>(beatLength_, beatMs_ / 26u));
        if (shown_ >= beatLength_) {
            if (holdMs_ > stepMs) holdMs_ -= stepMs;
            else if (!nextBeat()) hush();
        }
        return;
    }
    if (mouthRestMs_ > stepMs) mouthRestMs_ -= stepMs;
    else mouthRestMs_ = 0;
    if (exportTopic_ != Topic::Count && windowVisible_ && !fieldRoutine_ && (best < 0 || wishes_[best].priority < 2)) {
        if (asleep_) {
            scriptTopic_ = Topic::Wake;
            start(Gag::Wake);
            runScript(0);
        }
        if (say(exportTopic_, true)) {
            linePriority_ = 2;
            reportingManualExport_ = true;
            toldExport_ = exportAttempt_;
            exportTopic_ = Topic::Count;
        }
        return;
    }
    if (best >= 0) {
        const Wish wish = wishes_[best];
        const bool urgent = wish.priority >= 3;
        if (fieldRoutine_ && !urgent) return;
        const bool dream = wish.topic == Topic::Dream;
        if (dream != asleep_ && !urgent) {
            // A dream needs a sleeper, and a sleeper only dreams.
            wishes_[best] = wishes_[--wishCount_];
        } else if (wish.priority >= 2 || !mouthRestMs_) {
            wishes_[best] = wishes_[--wishCount_];
            bool said;
            if (wish.topic == Topic::Milestone || wish.topic == Topic::Clock) {
                const char*& text = wish.topic == Topic::Milestone ? milestoneText_ : clockText_;
                said = text && sayText(text, wish.topic, Voice::Say, facts_);
                text = nullptr;
            } else if (wish.discovery.ordinal) {
                Facts atCapture = facts_;
                fillDiscoveryFacts(atCapture, wish.discovery);
                said = say(wish.topic, true, atCapture);
            } else said = say(wish.topic, true);
            if (said) linePriority_ = wish.priority;
            return;
        }
    }
    if (speaking_ || mouthRestMs_) return;
    if (chatterMs_ > stepMs) { chatterMs_ -= stepMs; return; }
    chatterMs_ = static_cast<uint32_t>(random(28000, 60000));
    // Small talk waits for a quiet moment, and a line he used lately is not told again yet.
    if (asleep_ || !interruptible()) return;
    say(ambientTopic(), false);
    linePriority_ = 0;
}

PigSprite Sarge::sprite(int centerX, int horizon) const {
    PigSprite pig;
    const int cell = std::clamp(static_cast<int>(std::lround(depth_)), 1, 6);
    const float scale = float(cell) * 0.5f;
    pig.cell = static_cast<uint8_t>(cell);
    int shake = 0;
    if (jitterMs_) shake = (nowMs_ / 45u) & 1u ? jitter_ : -static_cast<int>(jitter_);
    pig.x = centerX + static_cast<int>(std::lround(x_)) + shake;
    pig.y = horizon + FeetBelowHorizon[cell] - static_cast<int>(std::lround(y_ * scale));

    // Sitting settles his body toward the ground while the belly covers his feet.
    float stretch = squash_ + pose_ - SeatedCompression * (1.0f - legs_);
    if (!grounded_) stretch += std::min(0.10f, std::fabs(vy_) * 0.0006f);
    if (asleep_) stretch -= 0.06f;
    if (!still_) {
        // Breathing moves the top of him by whole pixels, so the outline stays crisp.
        const uint32_t period = asleep_ ? 4800u : 3200u;
        const uint32_t phase = (nowMs_ % period) * 4u / period;
        // Seated under a balloon he keeps the breath in, so the top of him does not rise into it.
        if (asleep_) stretch += phase == 1 || phase == 3 ? 0.026f : phase == 2 ? 0.052f : 0.0f;
        else if (phase >= 2 && !seated_) stretch += 0.026f;
    }
    pig.stretch = static_cast<int16_t>(std::clamp(256.0f + stretch * 256.0f, 150.0f, 340.0f));

    char ears[2] = {'?', '?'}, eye = 'o';
    switch (mood()) {
        case Mood::Working: ears[0] = ears[1] = '|'; eye = '='; break;
        case Mood::Happy: ears[0] = ears[1] = '^'; eye = '^'; break;
        case Mood::Excited: ears[0] = ears[1] = '!'; eye = '@'; break;
        case Mood::Sleepy: ears[0] = ears[1] = 'v'; eye = '-'; break;
        case Mood::Sad: ears[0] = ears[1] = '.'; eye = 'T'; break;
        case Mood::Angry: ears[0] = '\\'; ears[1] = '/'; eye = '#'; break;
        case Mood::Weary: ears[0] = ears[1] = 'v'; eye = 'u'; break;
        default: break;
    }
    // At a gallop the wind lays them back.
    if (traveling_ && std::fabs(vx_) > 95.0f) ears[0] = ears[1] = faceRight_ ? '\\' : '/';
    if (earsOver_[0]) ears[0] = earsOver_[0];
    if (earsOver_[1]) ears[1] = earsOver_[1];
    if (flap_ && jitterMs_) {
        const bool odd = (nowMs_ / 80u) & 1u;
        ears[0] = odd ? '/' : '\\';
        ears[1] = odd ? '\\' : '/';
    }
    if (eyeOver_) eye = eyeOver_;
    if (blinkMs_ && !asleep_) eye = '-';
    pig.ears[0] = ears[0]; pig.ears[1] = ears[1];
    pig.eye = eye;

    const bool talking = speaking_ && !breathMs_ && shown_ < beatLength_ && voice_ != Voice::Think;
    if (noseOver_[0]) { pig.nose[0] = noseOver_[0]; pig.nose[1] = noseOver_[1] ? noseOver_[1] : noseOver_[0]; }
    else if (sniffMs_) {
        static constexpr char Cycle[3][2] = {{'o', 'o'}, {'o', 'O'}, {'O', 'o'}};
        const auto& nose = Cycle[(nowMs_ / 100u) % 3u];
        pig.nose[0] = nose[0]; pig.nose[1] = nose[1];
    } else if (talking && ((nowMs_ / 110u) & 1u)) pig.nose[0] = pig.nose[1] = 'o';
    pig.eyeForward = lean_ || sniffMs_ > 0;
    int head = headDrop_;
    if (sniffMs_) head += 3;
    else if (talking && ((nowMs_ / 220u) & 1u)) head += 1;
    if (asleep_) head += 2;
    pig.headDrop = static_cast<int8_t>(std::clamp(head, -4, 6));

    // The ears trail the body: pressed down on the way up, flying on the way down.
    float lift = ear_;
    if (!grounded_) lift += std::clamp(-vy_ * 0.02f, -2.0f, 5.0f);
    int lifts[2] = {static_cast<int>(std::lround(lift)), static_cast<int>(std::lround(lift))};
    if (twitchMs_) lifts[twitchEar_ & 1] += 3;
    pig.earLift[0] = static_cast<int8_t>(std::clamp(lifts[0], -4, 9));
    pig.earLift[1] = static_cast<int8_t>(std::clamp(lifts[1], -4, 9));
    const float hat = (grounded_ ? 0.0f : std::max(0.0f, -vy_ * 0.03f)) + std::max(0.0f, ear_);
    pig.hatLift = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(hat)), 0, 9));

    const bool wag = !still_ && (tapMs_ || mood() == Mood::Excited);
    pig.tail = (wag ? ((nowMs_ / 120u) & 1u) != 0 : tailFlip_) ? '~' : 'z';
    pig.faceRight = faceRight_;
    // Show a sliver only while a deliberate hop has at least two blocks of clearance.
    pig.showHoofTips = hopping_ && y_ >= 4.0f;
    pig.cosmetic = cosmetic_;
    return pig;
}

void Sarge::drawFooting(const SceneGrid& grid, int centerX, const PigSprite& pig) const {
    if (still_) return;
    const auto& palette = grid.target.palette();
    const uint16_t fg = restyle(palette);
    const int camera = static_cast<int>(std::floor(camera_));
    for (const auto& print : prints_) {
        if (!print.leftMs) continue;
        const int px = grid.column(centerX + print.worldX - camera);
        const int py = FeetBelowHorizon[SceneCell] / SceneCell - 1;
        const int step = print.leftMs > 700 ? WindowFrame : print.leftMs > 260 ? WindowFar : WindowCloud;
        const uint16_t ink = windowShade(palette, fg, step);
        // A split toe and heel, three blocks across in his own plane.
        grid.fillRect(px, py, 2, 1, ink);
        grid.fillRect(px, py + 2, 2, 1, ink);
        grid.fillRect(px + (print.facing > 0 ? -1 : 2), py + 1, 1, 1, ink);
    }

    // The far sprite and its feet are already behind the props on the horizon.
    if (pig.cell < 2) return;
    const int groundY = grid.horizon + FeetBelowHorizon[pig.cell];
    const int lift = groundY - pig.y;
    if (lift > 24 * pig.cell) return;
    const int radius = std::max(3 * pig.cell, 10 * pig.cell - lift / 2);
    const int cx = grid.column(centerX + static_cast<int>(std::lround(x_)));
    const int half = radius / SceneCell, row = grid.row(groundY);
    const uint16_t edge = windowShade(palette, fg, WindowCloud);
    grid.fillRect(cx - half, row, 2 * half + 1, 1, edge);
    if (lift < 6 * pig.cell) {
        const uint16_t core = windowShade(palette, fg, WindowFar);
        grid.fillRect(cx - half + 2, row + 1, 2 * half - 3, 1, core);
    }
}
} // namespace warhog::ui
