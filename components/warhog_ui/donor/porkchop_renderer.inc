static void drawFilledPigLine(M5Canvas& canvas, const char* line, int x, int y,
                              uint16_t fgColor, uint16_t bgColor, int lineIndex = -1) {
    const int charW = 18;  // char width at text size 3
    const int charH = 22;  // line height
    int len = strlen(line);

    // Find paren positions
    int openIdx = -1, closeIdx = -1;
    for (int i = 0; i < len; i++) {
        if (line[i] == '(' && openIdx < 0) openIdx = i;
        if (line[i] == ')') closeIdx = i;
    }

    if (openIdx < 0 || closeIdx <= openIdx) {
        // No parens — draw normally (ear line, etc.)
        canvas.setTextColor(fgColor);
        canvas.drawString(line, x, y);
        return;
    }

    // Draw prefix chars (tail "z"/"~") in FG
    canvas.setTextColor(fgColor);
    for (int i = 0; i < openIdx; i++) {
        canvas.drawChar(line[i], x + i * charW, y);
    }

    // Draw ( in FG
    canvas.drawChar('(', x + openIdx * charW, y);

    // Fill interior with FG, following ( ) glyph curves per font-pixel row
    // Pixel offsets from cell left edge where fill starts/ends (interior side of glyph)
    static const int8_t openCurve[7]  = {12, 9, 6, 6, 6, 9, 12};  // px from ( cell left
    static const int8_t closeCurve[7] = { 3, 6, 9, 9, 9, 6,  3};  // px from ) cell left

    int parenLX = x + openIdx * charW;   // left edge of ( cell
    int parenRX = x + closeIdx * charW;  // left edge of ) cell

    for (int r = 0; r < 7; r++) {
        int sy = y + r * 3;
        int sh = (r < 6) ? 3 : (charH - 18);  // last row = 4px (22 - 6*3)

        int li = openCurve[r];
        int ri = closeCurve[r];

        int fX = parenLX + li;
        int fW = (parenRX + ri) - fX;
        if (fW > 0) canvas.fillRect(fX, sy, fW, sh, fgColor);
    }

    // Connection bumps: small nubs that bridge to ears (top) and ground (bottom)
    int bodyCenter = (parenLX + parenRX + charW) / 2;
    if (lineIndex == 1) {
        // Head top bump — bridges gap between ears above
        int bw = 56;
        canvas.fillRect(bodyCenter - bw / 2, y - 2, bw, 2, fgColor);
    } else if (lineIndex == 2) {
        // Body bottom fill — full width pixel-art belly line
        int fillLeft = parenLX + openCurve[6];     // Inside ( at bottom row
        int fillRight = parenRX + closeCurve[6];   // Inside ) at bottom row
        canvas.fillRect(fillLeft, y + charH, fillRight - fillLeft, 2, fgColor);
    }

    // Draw non-space interior chars in BG (holes/details)
    canvas.setTextColor(bgColor);
    for (int i = openIdx + 1; i < closeIdx; i++) {
        if (line[i] != ' ') {
            canvas.drawChar(line[i], x + i * charW, y);
        }
    }

    // Draw ) in FG
    canvas.setTextColor(fgColor);
    canvas.drawChar(')', x + closeIdx * charW, y);

    // Draw suffix chars (tail "z"/"~") in FG
    for (int i = closeIdx + 1; i < len; i++) {
        canvas.drawChar(line[i], x + i * charW, y);
    }
}

const char* AVATAR_NEUTRAL_R[] = {
    " ?  ? ",
    "(o 00)",
    "(    )"
};

const char* AVATAR_HAPPY_R[] = {
    " ^  ^ ",
    "(^ 00)",
    "(    )"
};

const char* AVATAR_EXCITED_R[] = {
    " !  ! ",
    "(@ 00)",
    "(    )"
};

const char* AVATAR_HUNTING_R[] = {
    " |  | ",
    "(= 00)",
    "(    )"
};

const char* AVATAR_SLEEPY_R[] = {
    " v  v ",
    "(- 00)",
    "(    )"
};

const char* AVATAR_SAD_R[] = {
    " .  . ",
    "(T 00)",
    "(    )"
};

const char* AVATAR_ANGRY_R[] = {
    " \\  / ",
    "(# 00)",
    "(    )"
};

// Left-looking frames (snout 00 on left side of face, pig looks LEFT, z pigtail)
const char* AVATAR_NEUTRAL_L[] = {
    " ?  ? ",
    "(00 o)",
    "(    )z"
};

const char* AVATAR_HAPPY_L[] = {
    " ^  ^ ",
    "(00 ^)",
    "(    )z"
};

const char* AVATAR_EXCITED_L[] = {
    " !  ! ",
    "(00 @)",
    "(    )z"
};

const char* AVATAR_HUNTING_L[] = {
    " |  | ",
    "(00 =)",
    "(    )z"
};

const char* AVATAR_SLEEPY_L[] = {
    " v  v ",
    "(00 -)",
    "(    )z"
};

const char* AVATAR_SAD_L[] = {
    " .  . ",
    "(00 T)",
    "(    )z"
};

const char* AVATAR_ANGRY_L[] = {
    " \\  / ",
    "(00 #)",
    "(    )z"
};

void Avatar::drawFrame(M5Canvas& canvas, const char** frame, uint8_t lines, bool blink, bool faceRight, bool sniff) {
    // Star system background layer (behind pig)
    updateStars();
    drawStars(canvas);
    drawTree(canvas);  // Fruit tree behind pig

    canvas.setTextDatum(top_left);
    canvas.setTextSize(3);
    canvas.setTextColor(getDrawColor());  // Thunder-aware color

    uint32_t now = millis();

    // Watchdog: if caller stops refreshing attack shake, auto-disable after 250ms
    if (attackShakeRefreshTime == 0 || (now - attackShakeRefreshTime) > 250) {
        attackShakeActive = false;
        attackShakeStrong = false;
    }

    // Handle cute jump timeout
    if (jumpActive && (now - jumpStartTime > JUMP_DURATION_MS)) {
        jumpActive = false;
    }

    // === Attack hop animation update ===
    if (attackHopActive) {
        uint32_t hopElapsed = now - attackHopStartTime;
        uint32_t totalHopTime = (uint32_t)attackHopTotal * ATTACK_HOP_MS;

        if (hopElapsed >= totalHopTime) {
            // Animation complete - return to origin
            attackHopActive = false;
            currentX = attackHopOriginX;
            if (grassMoving) facingRight = !grassDirection;
        } else {
            // Determine current hop index
            uint8_t hopIdx = hopElapsed / ATTACK_HOP_MS;
            if (hopIdx >= attackHopTotal) hopIdx = attackHopTotal - 1;
            attackHopIndex = hopIdx;

            // Interpolate X: smooth-step from previous position to target
            float hopT = (float)(hopElapsed - hopIdx * ATTACK_HOP_MS) / (float)ATTACK_HOP_MS;
            // Smooth step: 3t^2 - 2t^3
            float smoothT = hopT * hopT * (3.0f - 2.0f * hopT);
            int16_t fromX = (hopIdx == 0) ? attackHopOriginX : attackHopTargets[hopIdx - 1];
            int16_t toX = attackHopTargets[hopIdx];
            currentX = fromX + (int)((toX - fromX) * smoothT);

            // Face hop direction
            facingRight = (toX > fromX);
        }
    }

    // --- Tree-pig collision detection ---
    // Pig body spans currentX+9 to currentX+99 (inside parens)
    // Tree effective X = baseX + scrollOffset (wrapped)
    treeColliding = false;
    treeCollisionShake = 0;
    if (treePhase == TreePhase::ALIVE || treePhase == TreePhase::GROWING) {
        int16_t tbx = treeTrunk.baseX + treeScrollOffset;
        while (tbx > 260) tbx -= 300;
        while (tbx < -60) tbx += 300;
        // Tree collision zone: trunk center ± crown radius
        int16_t treeLeft  = tbx - treeTrunk.crownRadius;
        int16_t treeRight = tbx + treeTrunk.crownRadius;
        int16_t pigL = currentX + 18;   // snug body left
        int16_t pigR = currentX + 90;   // snug body right
        // Overlap check
        if (pigR > treeLeft && pigL < treeRight) {
            treeColliding = true;
            // Rapid alternating jitter for tree: ±PX at ~60Hz
            treeCollisionShake = ((now / 33) % 2 == 0) ? PX : -PX;
        }
    }

    // Grunt on first frame of tree collision (edge detect)
    if (treeColliding && !wasTreeColliding) {
        SFX::play(SFX::OINK_GRUNT);
    }
    wasTreeColliding = treeColliding;

    // Calculate vertical shake/jump offset
    int shakeY = 0;
    if (attackHopActive) {
        // Attack hop: parabolic arc per hop
        uint32_t hopElapsed = now - attackHopStartTime;
        uint32_t hopLocal = hopElapsed - (uint32_t)attackHopIndex * ATTACK_HOP_MS;
        float t = (float)hopLocal / (float)ATTACK_HOP_MS;
        float arc = 4.0f * t * (1.0f - t);  // 0 -> 1 -> 0
        shakeY = -(int)(arc * ATTACK_HOP_HEIGHT);
    } else if (jumpActive) {
        // Cute jump: smooth arc up and down (sine-like)
        // First half: go up, second half: come down
        uint32_t elapsed = now - jumpStartTime;
        float t = (float)elapsed / (float)JUMP_DURATION_MS;  // 0.0 to 1.0
        // Parabolic arc: peaks at t=0.5
        float arc = 4.0f * t * (1.0f - t);  // 0 -> 1 -> 0
        shakeY = -(int)(arc * JUMP_HEIGHT);  // Negative = up
    } else if (attackShakeActive) {
        // Combat shake: random +/-4px (normal) / +/-6px (strong)
        const int amp = attackShakeStrong ? 6 : 4;
        shakeY = (esp_random() % 2 == 0) ? amp : -amp;
    } else if (spinActive) {
        // Spin: rapid direction flips + cute jump arc
        uint32_t elapsed = now - spinStart;
        float t = (float)elapsed / (float)SPIN_DURATION_MS;
        float arc = 4.0f * t * (1.0f - t);
        shakeY = -(int)(arc * JUMP_HEIGHT);
        // Flip facing direction every SPIN_DURATION_MS / SPIN_FLIPS
        uint8_t flipPhase = elapsed / (SPIN_DURATION_MS / SPIN_FLIPS);
        facingRight = (flipPhase % 2 == 0);
    } else if (perkUpActive) {
        // Perk up: quick upward bounce, parabolic arc
        uint32_t elapsed = now - perkUpStart;
        float t = (float)elapsed / (float)PERK_UP_DURATION_MS;
        float arc = 4.0f * t * (1.0f - t);
        shakeY = -(int)(arc * PERK_UP_HEIGHT);
    } else if (flinchActive) {
        // Flinch: duck down first 150ms, then jitter for remaining 150ms
        uint32_t elapsed = now - flinchStart;
        if (elapsed < 150) {
            shakeY = 3;  // Duck down
        } else {
            shakeY = (esp_random() % 2 == 0) ? 2 : -2;  // Horizontal-feel jitter
        }
    } else if (pawScratchActive) {
        // Paw scratch: small X oscillation (handled below in startX)
        // No Y offset, just X jitter
    } else if (treeColliding) {
        // Tree collision: rapid Y jitter (bonking into tree)
        shakeY = ((now / 40) % 3 == 0) ? -2 : ((now / 40) % 3 == 1) ? 2 : 0;
    } else if (transitioning || grassMoving) {
        // Heavy walk bounce: 4-phase weighted pattern (heavier landing feel)
        // Phase: down(0) -> up-overshoot(-3) -> settle-low(-1) -> settle-mid(-2)
        // 80ms per phase = 320ms full cycle, slower than Sirloin's snappy bounce
        static const int bouncePattern[4] = {0, -3, -1, -2};
        int phase = (now / 80) % 4;
        shakeY = bouncePattern[phase];
    } else {
        // Idle breathing: triangle wave, 3s period, 0 to -2px (lift only)
        // Pig rests on ground at shakeY=0, breathing lifts upward
        uint32_t breathePhase = now % 3000;
        if (breathePhase < 1500) {
            shakeY = -(int)(breathePhase * 2 / 1500);       // 0 to -2 (inhale)
        } else {
            shakeY = -(int)((3000 - breathePhase) * 2 / 1500);  // -2 to 0 (exhale)
        }
    }

    // Use animated currentX position (set during transition or at rest)
    int startX = currentX;
    // Paw scratch: small X oscillation when bored
    if (pawScratchActive) {
        uint32_t elapsed = now - pawScratchStart;
        startX += ((elapsed / 100) % 2 == 0) ? 2 : -2;
    }
    // Tree collision: rapid X jitter (pig bonking into trunk)
    if (treeColliding) {
        startX += ((now / 50) % 2 == 0) ? PX : -PX;
    }
    int startY = 40 + shakeY;  // Apply shake offset (pig bottom=106 aligns with grass ground)

    int lineHeight = 22;
    const int earDropPx = 5;  // Shift ears down to sit snug against head

    // Draw wave ripples behind pig (radio activity feedback)
    drawWaveRipples(canvas, faceRight, startX, startY);

    for (uint8_t i = 0; i < lines; i++) {
        // Handle body line (i=2) for dynamic tail
        if (i == 2) {
            char bodyLine[16];
            bool tailOnLeft = false;  // Track if tail prefix added (needs X offset)
            if (grassMoving || pendingGrassStart) {
                // Treadmill mode: always show tail
                if (faceRight) {
                    strncpy(bodyLine, "z(    )", sizeof(bodyLine));  // Tail on left when facing right
                    tailOnLeft = true;
                } else {
                    strncpy(bodyLine, "(    )z", sizeof(bodyLine));  // Tail on right when facing left
                }
            } else if (transitioning) {
                // During transition: show tail on trailing side
                bool movingRight = (transitionToX > transitionFromX);
                if (movingRight) {
                    strncpy(bodyLine, "z(    )", sizeof(bodyLine));  // Tail trails on left
                    tailOnLeft = true;
                } else {
                    strncpy(bodyLine, "(    )z", sizeof(bodyLine));  // Tail trails on right
                }
            } else {
                // Stationary: static 'z' tail, burst wiggle on celebrations only
                char tail = 'z';
                if (tailWiggleActive) {
                    if ((now - tailWiggleStart) < TAIL_WIGGLE_DURATION_MS) {
                        // Fast z/~ at 120ms cycle (~4 waggles/sec)
                        tail = ((now / 120) % 2 == 0) ? 'z' : '~';
                    } else {
                        tailWiggleActive = false;
                    }
                }
                if (faceRight) {
                    snprintf(bodyLine, sizeof(bodyLine), "%c(    )", tail);
                    tailOnLeft = true;
                } else {
                    snprintf(bodyLine, sizeof(bodyLine), "(    )%c", tail);
                }
            }
            bodyLine[sizeof(bodyLine) - 1] = '\0';
            // When tail is on left (z prefix), offset X back by 1 char width (18px at size 3)
            // to keep body aligned with head
            int bodyX = tailOnLeft ? (startX - 18) : startX;
            drawFilledPigLine(canvas, bodyLine, bodyX, startY + i * lineHeight, getDrawColor(), getBGColor(), 2);
        } else if (i == 0 && (earTwitchActive || perkUpActive)) {
            // Ear twitch / perk up: briefly replace ears with ^ ^ regardless of state
            char earLine[16];
            strncpy(earLine, frame[i], sizeof(earLine) - 1);
            earLine[sizeof(earLine) - 1] = '\0';
            // Ears are typically at positions 1 and 4 in " X  X " format
            earLine[1] = '^';
            earLine[4] = '^';
            drawFilledPigLine(canvas, earLine, startX, startY + earDropPx, getDrawColor(), getBGColor(), 0);
        } else if (i == 1 && (blink || sniff)) {
            // Face line - modify eye and/or nose
            // Face format: "(X 00)" for right-facing, "(00 X)" for left-facing
            char modifiedLine[16];
            strncpy(modifiedLine, frame[i], sizeof(modifiedLine) - 1);
            modifiedLine[sizeof(modifiedLine) - 1] = '\0';

            if (blink) {
                // Replace eye character with '-' for blink
                if (faceRight) {
                    modifiedLine[1] = '-';  // Eye position in "(X 00)"
                } else {
                    modifiedLine[4] = '-';  // Eye position in "(00 X)"
                }
            }

            if (sniff) {
                // Animated sniff - cycle through nose shapes
                char n1, n2;
                switch (sniffFrame) {
                    case 0: n1 = 'o'; n2 = 'o'; break;  // oo
                    case 1: n1 = 'o'; n2 = 'O'; break;  // oO
                    case 2: n1 = 'O'; n2 = 'o'; break;  // Oo
                    default: n1 = 'o'; n2 = 'o'; break;
                }
                // Nose is at positions 3-4 for right-facing "(X 00)"
                // Nose is at positions 1-2 for left-facing "(00 X)"
                if (faceRight) {
                    modifiedLine[3] = n1;
                    modifiedLine[4] = n2;
                } else {
                    modifiedLine[1] = n1;
                    modifiedLine[2] = n2;
                }
            }

            drawFilledPigLine(canvas, modifiedLine, startX, startY + i * lineHeight, getDrawColor(), getBGColor(), 1);
        } else {
            int ly = (i == 0) ? (startY + earDropPx) : (startY + i * lineHeight);
            drawFilledPigLine(canvas, frame[i], startX, ly, getDrawColor(), getBGColor(), i);
        }
    }

    // Draw sparkle particles (celebrations)
    updateAndDrawSparkles(canvas);

    // Draw grass below piglet
    drawGrass(canvas);
}

