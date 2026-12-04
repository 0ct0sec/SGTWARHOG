#include "sarge_internal.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace warhog::ui {
using namespace sarge;

namespace {
constexpr float Gravity = 900.0f;
constexpr float SquashStiffness = 330.0f, SquashDamping = 11.0f;
constexpr float EarStiffness = 210.0f, EarDamping = 7.5f;
constexpr int StepBlocks = 6;     // The body travels this far over one planted foot.
// How quickly a gliding mote's fall gathers, in pixels a second cubed. A shooting star stays
// almost level for its first half second, which carries it over his head, and has dropped
// about 21 pixels when it burns out 950 ms after it appeared.
constexpr float GlideSteepen = 146.0f;
} // namespace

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
} // namespace warhog::ui
