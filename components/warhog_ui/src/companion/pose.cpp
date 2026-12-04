#include "sarge_internal.hpp"
#include <algorithm>
#include <cmath>

namespace warhog::ui {
using namespace sarge;

PigSprite Sarge::sprite(int centerX, int horizon) const {
    const uint32_t phaseMs = static_cast<uint32_t>(frameMs_);
    PigSprite pig;
    const int cell = std::clamp(static_cast<int>(std::lround(depth_)), 1, 6);
    const float scale = float(cell) * 0.5f;
    pig.cell = static_cast<uint8_t>(cell);
    int shake = 0;
    if (jitterMs_) shake = (phaseMs / 45u) & 1u ? jitter_ : -static_cast<int>(jitter_);
    pig.x = centerX + static_cast<int>(std::lround(x_)) + shake;
    pig.y = horizon + FeetBelowHorizon[cell] - static_cast<int>(std::lround(y_ * scale));

    // Sitting settles his body toward the ground while the belly covers his feet.
    float stretch = squash_ + pose_ - SeatedCompression * (1.0f - legs_);
    if (!grounded_) stretch += std::min(0.10f, std::fabs(vy_) * 0.0006f);
    if (asleep_) stretch -= 0.06f;
    if (!still_) {
        // Breathing moves the top of him by whole pixels, so the outline stays crisp.
        const uint32_t period = asleep_ ? 4800u : 3200u;
        const uint32_t phase = (phaseMs % period) * 4u / period;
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
        const bool odd = (phaseMs / 80u) & 1u;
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
        const auto& nose = Cycle[(phaseMs / 100u) % 3u];
        pig.nose[0] = nose[0]; pig.nose[1] = nose[1];
    } else if (talking && ((phaseMs / 110u) & 1u)) pig.nose[0] = pig.nose[1] = 'o';
    pig.eyeForward = lean_ || sniffMs_ > 0;
    int head = headDrop_;
    if (sniffMs_) head += 3;
    else if (talking && ((phaseMs / 220u) & 1u)) head += 1;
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
    pig.tail = (wag ? ((phaseMs / 120u) & 1u) != 0 : tailFlip_) ? '~' : 'z';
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
