static inline int16_t snapPx(int16_t v) {
    return (v >= 0) ? (v / PX) * PX : ((v - 2) / PX) * PX;
}

static void fatLine(M5Canvas& canvas, int16_t x1, int16_t y1,
                    int16_t x2, int16_t y2, uint16_t color) {
    int gx1 = x1 / PX, gy1 = y1 / PX;
    int gx2 = x2 / PX, gy2 = y2 / PX;
    int dx = abs(gx2 - gx1), dy = abs(gy2 - gy1);
    int sx = (gx1 < gx2) ? 1 : -1, sy = (gy1 < gy2) ? 1 : -1;
    int err = dx - dy;
    while (true) {
        canvas.fillRect(gx1 * PX, gy1 * PX, PX, PX, color);
        if (gx1 == gx2 && gy1 == gy2) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; gx1 += sx; }
        if (e2 < dx)  { err += dx; gy1 += sy; }
    }
}

void Avatar::drawGrass(M5Canvas& canvas) {
    updateGrass();

    uint32_t now = millis();
    uint16_t color = getDrawColor();  // Thunder-aware color
    const int16_t baseY = 106;  // Ground line (pixel-adjacent with bottom bar)

    // Query shake state once per frame
    bool shakeActive = Display::isShaking();
    float shakeDecay = shakeActive ? Display::getShakeDecay() : 0.0f;
    uint8_t shakeIntensity = shakeActive ? Display::getShakeIntensity() : 0;

    // Solid ground line (fat-pixel aligned)
    canvas.fillRect(0, snapPx(baseY - 1), 240, PX, color);

    // Pig body footprint for grass bending (6 chars x 18px at text size 3)
    bool pigOnGround = !jumpActive && !attackHopActive;
    int pigLeft  = currentX + 9;   // Inside ( curve
    int pigRight = currentX + 99;  // Inside ) curve at widest
    int pigCenter = (pigLeft + pigRight) / 2;
    int pigHalf  = (pigRight - pigLeft) / 2;

    // Tree screen X for grass collision ripple
    int16_t treeScreenX = treeTrunk.baseX + treeScrollOffset;
    while (treeScreenX > 260) treeScreenX -= 300;
    while (treeScreenX < -60) treeScreenX += 300;

    // Draw fat-pixel grass blades (vertical fatLine from base to tip)
    for (int i = 0; i < GRASS_BLADE_COUNT; i++) {
        int16_t cx = i * GRASS_STRIDE + grassOffset;
        if (cx < -GRASS_STRIDE) cx += 240 + GRASS_STRIDE;
        if (cx >= 240) continue;

        const GrassBlade& b = grassBlades[i];
        int16_t drawHeight = b.height;
        int8_t drawLean = b.lean;

        // Ambient wind sway - triangle wave, ~2.5s period, per-blade phase
        {
            uint32_t phase = now + (uint32_t)i * 197;
            int wave = (int)(phase % 2500);
            int sway = (wave < 1250) ? (wave - 625) : (1875 - wave);
            sway = sway * PX / 625;  // scale to +/- PX
            drawLean += (int8_t)sway;
        }

        // Bend grass under pig body
        if (pigOnGround && cx >= pigLeft && cx <= pigRight) {
            int distFromCenter = cx - pigCenter;
            if (distFromCenter < 0) distFromCenter = -distFromCenter;
            float bend = 1.0f - (float)distFromCenter / (float)pigHalf;
            drawHeight = b.height - (int16_t)((float)b.height * 0.7f * bend);
            if (drawHeight < PX) drawHeight = PX;
            int8_t leanPush = (int8_t)(4.0f * bend);
            drawLean = (cx < pigCenter) ? (b.lean - leanPush) : (b.lean + leanPush);
        }

        // Shake impact: jitter from center, dissipates toward edges
        bool bladeInverted = false;
        if (shakeActive && shakeDecay > 0.05f) {
            // 1.0 at center (x=120), 0.0 at screen edges
            float edgeDist = 1.0f - (float)(cx > 120 ? cx - 120 : 120 - cx) / 120.0f;
            if (edgeDist < 0.0f) edgeDist = 0.0f;
            float impact = edgeDist * shakeDecay * ((float)shakeIntensity / 5.0f);

            if (impact > 0.15f) {
                // Rapid ±PX alternation matching tree-collision jitter
                int8_t jitter = ((now / 33) % 2 == 0) ? PX : -PX;
                drawLean += jitter;
            }
            if (impact > 0.5f) bladeInverted = true;
        }

        // Tree collision: radial jitter ripple from tree trunk
        if (treeColliding) {
            int16_t dist = cx > treeScreenX ? cx - treeScreenX : treeScreenX - cx;
            // Effect radius: 3x crown radius (~70px), full jitter near trunk
            int16_t radius = (int16_t)treeTrunk.crownRadius * 3;
            if (dist < radius) {
                float falloff = 1.0f - (float)dist / (float)radius;
                // Per-blade phase: stagger the ±PX flip so blades don't all move together
                uint32_t phase = now + (uint32_t)(dist * 7);
                int8_t jitter = ((phase / 33) % 2 == 0) ? PX : -PX;
                drawLean += (int8_t)((float)jitter * falloff);
            }
        }

        int16_t tipX = snapPx(cx + drawLean);
        int16_t tipY = snapPx(baseY - drawHeight);
        uint16_t bladeColor;
        if (bladeInverted) {
            bladeColor = getBGColor();
        } else if (pigOnGround && cx >= pigLeft && cx <= pigRight) {
            bladeColor = getBGColor();
        } else {
            bladeColor = color;
        }
        fatLine(canvas, snapPx(cx), baseY, tipX, tipY, bladeColor);
    }

}
