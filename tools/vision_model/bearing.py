"""The bearing as the firmware finds it: signal::BearingFit, reading by reading in fixed
memory. This file is the reference. components/warhog_core/src/signal/bearing_fit.cpp is written
from it, and check_bearing.py holds the two to each other on the model's sweeps.

One number is kept for each five degrees of heading: the mean level read there on the last
visit. The level round the circle is then fitted with its first harmonic,

    level(heading) = mean + a cos(heading) + b sin(heading),

and the bearing is the heading at which that curve is highest. Every reading of the sweep
bears on the answer, where a peak hold lets the one strongest reading decide, and the fit
leans on the whole shape: the fall toward the operator's own shadow says as much as the
rise toward the access point.

How far to trust it comes from the fit itself. Each thirty-degree sector is left out in
turn and the bearing found again without it. The spread of those answers is the spread a
missing or misleading sector could cause, and a floor is added for what no sweep can show:
the lean of the unit's own pattern, and scattered power that does not arrive from where
the access point is.
"""
from __future__ import annotations

import math
from dataclasses import dataclass

BIN_DEG = 5
BINS = 360 // BIN_DEG
SECTOR_BINS = 6
SECTORS = BINS // SECTOR_BINS


@dataclass(frozen=True)
class Tuning:
    # A heading read again after this long starts a new mean: what it read before is history.
    visit_ms: int = 10000
    # A bin counts in full for this long after it was last read, then fades to nothing.
    full_ms: int = 15000
    gone_ms: int = 30000
    # Readings at one heading share its fading, so a bin's weight stops growing here.
    saturate: int = 2
    # A reading this far under its bin's mean, or a bin this many spreads under the curve,
    # is taken as that far under and no further: a glitch or a deep fade.
    reading_clip_db: float = 8.0
    bin_clip_spreads: float = 2.5
    # A beacon that was due and not heard counts as a reading at this level, while the
    # sweep's mean stands within missed_within_db of it. Zero ignores missed beacons.
    missed_dbm: float = -95.0
    missed_within_db: float = 14.0
    # What no sweep can show, added to the fit's own spread. It is a floor and not the
    # lock's error: with the pattern the first turn of the unit showed, two of the model's
    # locks in three lay within eighteen degrees in sight of the access point.
    floor_deg: float = 10.0
    # A fit needs this much to be made at all.
    fit_bins: int = 6
    fit_arc_deg: int = 90
    # A lock needs the arc, the bins, the swing and the spread.
    lock_arc_deg: int = 210
    lock_bins: int = 12
    lock_swing_db: float = 2.0
    lock_sigma_deg: float = 17.0
    # A lock once given is kept until the spread passes this.
    hold_sigma_deg: float = 21.5


@dataclass
class Fit:
    valid: bool = False     # Enough of the circle to fit at all.
    locked: bool = False
    bearing: float = 0.0    # Degrees, [0, 360).
    sigma: float = 180.0    # One-sigma spread of the bearing, degrees.
    mean: float = -127.0    # The level round the whole circle, dB.
    swing: float = 0.0      # Top of the fitted curve over its bottom, dB.
    incline: float = 0.0    # Incline of the readings nearest the bearing, degrees.
    bins: int = 0
    arc: int = 0            # Degrees of heading covered, less the widest gap.

    @property
    def peak(self) -> float:
        return self.mean + self.swing / 2


def bin_of(yaw_deg: float) -> int:
    # Bin zero is centered on zero, as the field's cells are.
    return int(math.floor((yaw_deg % 360.0 + BIN_DEG / 2) / BIN_DEG)) % BINS


COS = [math.cos(math.radians(i * BIN_DEG)) for i in range(BINS)]
SIN = [math.sin(math.radians(i * BIN_DEG)) for i in range(BINS)]


def solve3(m, v):
    """Solve a symmetric 3x3 system given as (m00, m01, m02, m11, m12, m22). None where
    the readings do not span enough of the circle to tell the three apart."""
    m00, m01, m02, m11, m12, m22 = m
    c00 = m11 * m22 - m12 * m12
    c01 = m02 * m12 - m01 * m22
    c02 = m01 * m12 - m02 * m11
    det = m00 * c00 + m01 * c01 + m02 * c02
    if det <= 1e-6 * m00 * m00 * m00:
        return None
    c11 = m00 * m22 - m02 * m02
    c12 = m01 * m02 - m00 * m12
    c22 = m00 * m11 - m01 * m01
    return ((c00 * v[0] + c01 * v[1] + c02 * v[2]) / det,
            (c01 * v[0] + c11 * v[1] + c12 * v[2]) / det,
            (c02 * v[0] + c12 * v[1] + c22 * v[2]) / det)


class BearingFit:
    def __init__(self, tuning: Tuning = Tuning()):
        self.tuning = tuning
        # The level a missed beacon is counted at follows the receiver's noise floor, which
        # differs between the bands. A reset keeps it.
        self.missed_dbm = tuning.missed_dbm
        self.reset()

    def reset(self) -> None:
        self.total = [0.0] * BINS       # Sum of the levels of this visit.
        self.count = [0] * BINS
        self.missed = [0] * BINS
        self.incline = [0.0] * BINS
        self.ms = [0] * BINS            # When the bin was last read, or last missed.
        self.held = False               # A lock stands.
        self.fresh = False              # A reading has come since the lock was last judged.

    def _visit(self, index: int, ms: int) -> None:
        occupied = self.count[index] or self.missed[index]
        if occupied and ms - self.ms[index] > self.tuning.visit_ms:
            self.total[index] = 0.0
            self.count[index] = self.missed[index] = 0
            occupied = False
        # A beacon found missing is dated when it was due, which can lie behind the bin's newest reading.
        if not occupied or ms > self.ms[index]:
            self.ms[index] = ms

    def observe(self, level_db: float, ms: int, yaw_deg: float, incline_deg: float = 0.0) -> None:
        """A reading at this heading. It is fitted at the next look, not here: on the board
        a fit takes some four milliseconds, and one for every reading took a sixth of the
        instrument's bursts away while the unit was turned (output/precision-1130/turn-1.log)."""
        index = bin_of(yaw_deg)
        self._visit(index, ms)
        if self.count[index]:
            level_db = max(level_db, self.total[index] / self.count[index] - self.tuning.reading_clip_db)
        if self.count[index] < 255:
            self.total[index] += level_db
            self.count[index] += 1
        # Kept to the degree, as the firmware keeps it in a byte.
        self.incline[index] = float(math.floor(min(max(incline_deg, -90.0), 90.0) + 0.5))
        self.fresh = True

    def miss(self, ms: int, yaw_deg: float) -> None:
        """A beacon was due at this heading and was not heard."""
        index = bin_of(yaw_deg)
        self._visit(index, ms)
        if self.missed[index] < 255:
            self.missed[index] += 1

    def look(self, now: int) -> Fit:
        """For studies that look at a sweep only now and then: report as if a reading had just come."""
        self.fresh = True
        return self.report(now)

    def report(self, now: int) -> Fit:
        """The fit as a page shows it. Only a reading gives a lock: a look that follows one
        may give it or keep it, and time alone can take it away and never give it back."""
        out = self.fit(now, self.held)
        if self.fresh:
            self.held = out.locked
            self.fresh = False
        else:
            out.locked = out.locked and self.held
            self.held = out.locked
        return out

    @staticmethod
    def _sums(values, weights):
        sectors = []
        for s in range(SECTORS):
            m = [0.0] * 6
            v = [0.0] * 3
            for i in range(s * SECTOR_BINS, (s + 1) * SECTOR_BINS):
                w = weights[i]
                if w <= 0:
                    continue
                c, d, y = COS[i], SIN[i], values[i]
                m[0] += w
                m[1] += w * c
                m[2] += w * d
                m[3] += w * c * c
                m[4] += w * c * d
                m[5] += w * d * d
                v[0] += w * y
                v[1] += w * y * c
                v[2] += w * y * d
            sectors.append((m, v))
        return sectors

    @staticmethod
    def _solve(sectors, without=-1):
        m = [0.0] * 6
        v = [0.0] * 3
        for s, (sm, sv) in enumerate(sectors):
            if s == without:
                continue
            for k in range(6):
                m[k] += sm[k]
            for k in range(3):
                v[k] += sv[k]
        return solve3(m, v)

    def fit(self, now: int, held: bool = False) -> Fit:
        t = self.tuning
        out = Fit()
        live = [self.count[i] + self.missed[i] > 0 and 0 <= now - self.ms[i] < t.gone_ms for i in range(BINS)]
        heard = sum(self.count[i] for i in range(BINS) if live[i])
        if not heard:
            return out
        # Levels are taken about the plain mean of what was heard, which keeps the sums small.
        center = sum(self.total[i] for i in range(BINS) if live[i]) / heard
        # Missed beacons bear on the fit only for a network heard near the level at which
        # beacons stop decoding. A strong network loses a beacon to a collision, not to its level.
        use_missed = self.missed_dbm < 0 and center - self.missed_dbm <= t.missed_within_db
        values = [0.0] * BINS
        weights = [0.0] * BINS
        first = last = -1
        widest = 0
        for i in range(BINS):
            if not live[i]:
                continue
            lost = self.missed[i] if use_missed else 0
            readings = self.count[i] + lost
            if not readings:
                continue
            age = now - self.ms[i]
            fade = 1.0 if age <= t.full_ms else (t.gone_ms - age) / (t.gone_ms - t.full_ms)
            # A beacon that went missing was no stronger than the ones heard at its heading.
            level = min(self.missed_dbm, self.total[i] / self.count[i]) if self.count[i] else self.missed_dbm
            values[i] = (self.total[i] + lost * level) / readings - center
            weights[i] = min(readings, t.saturate) / t.saturate * fade
            out.bins += 1
            if first < 0:
                first = i
            else:
                widest = max(widest, i - last)
            last = i
        if out.bins >= 2:
            widest = max(widest, first + BINS - last)
            out.arc = 360 - widest * BIN_DEG
        if out.bins < t.fit_bins or out.arc < t.fit_arc_deg:
            return out
        beta = self._solve(self._sums(values, weights))
        if beta is None:
            return out
        # Once more, with the bins that lie far under the curve drawn up to it.
        total = spread = 0.0
        for i in range(BINS):
            if weights[i] > 0:
                r = values[i] - (beta[0] + beta[1] * COS[i] + beta[2] * SIN[i])
                total += weights[i]
                spread += weights[i] * r * r
        limit = t.bin_clip_spreads * math.sqrt(spread / total)
        clipped = False
        for i in range(BINS):
            if weights[i] > 0:
                r = values[i] - (beta[0] + beta[1] * COS[i] + beta[2] * SIN[i])
                if r < -limit:
                    values[i] -= r + limit
                    clipped = True
        sectors = self._sums(values, weights)
        if clipped:
            again = self._solve(sectors)
            if again is not None:
                beta = again
        out.valid = True
        out.mean = center + beta[0]
        out.swing = 2 * math.hypot(beta[1], beta[2])
        out.bearing = math.degrees(math.atan2(beta[2], beta[1])) % 360.0
        # The incline of the readings nearest the bearing.
        at = bin_of(out.bearing)
        for step in range(BINS // 2 + 1):
            if weights[(at + step) % BINS] > 0:
                out.incline = self.incline[(at + step) % BINS]
                break
            if weights[(at - step) % BINS] > 0:
                out.incline = self.incline[(at - step) % BINS]
                break
        # Leave each occupied sector out in turn.
        turns = []
        for s, (sm, _) in enumerate(sectors):
            if sm[0] <= 0:
                continue
            without = self._solve(sectors, s)
            if without is None:
                turns = None
                break
            turn = math.degrees(math.atan2(without[2], without[1])) - out.bearing
            turns.append((turn + 180.0) % 360.0 - 180.0)
        if turns and len(turns) >= 3:
            n = len(turns)
            mean = sum(turns) / n
            jack = math.sqrt((n - 1) / n * sum((x - mean) ** 2 for x in turns))
            out.sigma = min(180.0, math.hypot(jack, t.floor_deg))
        out.locked = (out.arc >= t.lock_arc_deg and out.bins >= t.lock_bins and out.swing >= t.lock_swing_db and
                      out.sigma <= (t.hold_sigma_deg if held else t.lock_sigma_deg))
        return out
