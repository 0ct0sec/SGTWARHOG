"""What Vision is given to work with: one access point, a room, an operator turning on the
spot with the unit held out in front, and the board's measurement chain.

Nothing here is the firmware. It produces the readings the firmware would be handed, with
the truth beside them, so that an estimator can be scored before it goes on the board.

The channel is a set of plane waves. One is the direct path. The rest are scattered: part
of their power arrives in a cluster around the direct path and part from anywhere. Every
wave is weighted by the gain the held unit has toward it, which is the operator's body
shadow and the unit's own pattern, and its phase follows the antenna as the turn carries
it round on the end of the arm. So the level moves with the heading for two reasons: the
pattern, which is what points at the access point, and the fading, which is what hides it.
A frame's level is the power over its occupied band, which averages some of the fading.

Numbers that came off the board are marked BOARD with where they were measured. The rest
are assumptions, named as such, and study.py runs the comparison across a range of them.
"""
from __future__ import annotations

from dataclasses import dataclass, field, replace

import numpy as np

LIGHT = 299792458.0


@dataclass(frozen=True)
class Scene:
    mhz: float = 2442.0
    # Mean level with the unit facing the access point, dBm.
    level_dbm: float = -65.0
    # Direct path over all scattered power, dB. About 6 in sight of the access point,
    # 0 through a doorway, -6 and below through walls.
    k_db: float = 6.0
    # Share of the scattered power that arrives around the direct path, and how widely.
    cluster: float = 0.5
    cluster_deg: float = 35.0
    paths: int = 24
    # RMS delay spread. Sets how much of the fading a 20 MHz frame averages away.
    delay_ns: float = 35.0
    occupied_mhz: float = 16.6
    # The operator's body behind the unit: depth of the shadow straight behind, and the
    # angle from straight behind at which half of it (in dB) is left. "cardioid" spreads
    # the same depth round the whole circle instead.
    # BOARD (output/precision-1130/turn-1.log): on the one turn captured from the unit so
    # far, held flat and turned at 30 to 40 degrees a second past a network at -59 dBm on
    # channel 36, the fitted curve swung 4.1 to 5.6 dB from bottom to top. A shadow of 6 dB
    # gives fits that swing 6.0 dB in sight here and 4.9 through a doorway. The first
    # studies assumed 14 dB, which swings 11 and flattered every figure. One turn past one
    # network is thin ground, and variants() still runs from 4 to 14.
    pattern: str = "notch"
    body_db: float = 6.0
    body_half_deg: float = 50.0
    # The unit's own pattern: harmonics 1 to 4 with this spread in dB, falling as 1/m.
    # One draw per unit (see unit_seed), since a unit keeps its pattern.
    antenna_db: float = 1.5
    unit_seed: int = 1
    arm_m: float = 0.35
    # The level a still unit reports for a still access point. BOARD, 1,861 beacons of a
    # network at about -75 dBm on channel 7 with the unit lying on the desk
    # (output/precision-1130/probe-ch7.log): the report moved 1.05 dB from one beacon to the
    # next, and under that the level wandered, 1.7 dB rms across one second, 2.2 across
    # ten and 3.2 across a minute. Two wanders fit that: a quick one and a slow one.
    rssi_sigma_db: float = 1.05
    wander_fast_db: float = 0.6
    wander_fast_s: float = 1.0
    wander_slow_db: float = 2.1
    wander_slow_s: float = 28.0
    # BOARD, same capture: 3 beacons of 1,861 were reported about 20 dB under the rest.
    outlier_share: float = 0.0016
    outlier_db: float = 20.0
    # Probe responses the access point sends to passing phones. BOARD, same capture: 5.4 a
    # second, at the beacons' rate and within 0.1 dB of the beacons' level.
    responses_per_s: float = 3.0
    # A raw burst that lands inside a decoded beacon reads its level through the gain
    # table. BOARD, same capture: 0.49 dB from one beacon to the next, wander included.
    iq_sigma_db: float = 0.45
    iq_hit_share: float = 0.9
    # Level at which half the beacons decode, and the width of that edge.
    sensitivity_dbm: float = -93.0
    sensitivity_width_db: float = 0.8
    # Beacons lost whatever the level. BOARD, same capture: 97.0 to 99.0 percent were
    # heard, with raw bursts or without, and as many of those a burst was aimed into.
    loss: float = 0.025
    beacon_ms: float = 102.4
    # Residual gyro drift once the resting offset is taken out, degrees a second (1 sigma).
    drift_dps: float = 0.05


@dataclass(frozen=True)
class Motion:
    """How the operator turns. Rates in degrees a second."""
    kind: str = "turn"      # turn: one way round. scan: back and forth. steps: turn and pause.
    rate: float = 24.0
    span: float = 200.0     # scan: the arc swept. steps: unused.
    step_deg: float = 30.0
    pause_s: float = 1.2
    wobble_deg: float = 1.5
    incline_deg: float = 25.0
    seconds: float = 60.0


@dataclass
class Trace:
    """Readings as the firmware is handed them, and the truth they were drawn from."""
    ms: np.ndarray          # When each frame was due: every beacon, heard or not, and every response.
    beacon: np.ndarray      # True for a beacon, false for a probe response.
    heard: np.ndarray       # Whether the MAC decoded it.
    rssi: np.ndarray        # Reported level, integer dBm. Meaningless where not heard.
    iq: np.ndarray          # Level by a raw burst inside the frame, dBm. NaN where none landed.
    yaw: np.ndarray         # Heading the IMU reports at that time, degrees, unwrapped.
    incline: np.ndarray
    true_dbm: np.ndarray    # Level before the report's noise and rounding.
    bearing: np.ndarray     # Where the access point truly is, in the IMU's frame, at each time.
    scene: Scene = field(default_factory=Scene)
    motion: Motion = field(default_factory=Motion)

    def bearing_at(self, ms: float) -> float:
        return float(np.interp(ms, self.ms, self.bearing))


def unit_pattern_db(scene: Scene, off_deg: np.ndarray) -> np.ndarray:
    """Gain of the held unit toward a wave arriving off_deg from where it points, dB."""
    off = np.deg2rad(off_deg)
    if scene.pattern == "cardioid":
        body = -scene.body_db * (1 - np.cos(off)) / 2
    else:
        behind = np.abs(np.rad2deg(np.arctan2(np.sin(off - np.pi), np.cos(off - np.pi))))
        width = 2 * scene.body_half_deg
        body = np.where(behind < width, -scene.body_db * 0.5 * (1 + np.cos(np.pi * behind / width)), 0.0)
    unit = np.random.default_rng(scene.unit_seed)
    ripple = np.zeros_like(off)
    for m in range(1, 5):
        ripple = ripple + unit.normal(0, scene.antenna_db / m) * np.cos(m * off + unit.uniform(0, 2 * np.pi))
    return body + ripple


def pattern_peak_deg(scene: Scene) -> float:
    """Where the held unit's pattern is strongest, off its nose. The bias of any method
    that follows the level, which a calibration of the unit could take out."""
    off = np.arange(-180, 180, 0.25)
    smooth = unit_pattern_db(scene, off)
    # The first harmonic's phase: where the pattern leans as a whole.
    phase = np.angle(np.sum(smooth * np.exp(1j * np.deg2rad(off))))
    return float(np.rad2deg(phase))


def heading(motion: Motion, t: np.ndarray, rng: np.random.Generator) -> np.ndarray:
    """True heading against time in seconds, degrees, unwrapped, from a random start."""
    start = rng.uniform(0, 360)
    if motion.kind == "turn":
        base = motion.rate * t
    elif motion.kind == "scan":
        period = 2 * motion.span / motion.rate
        phase = (t / period) % 1.0
        base = motion.span * (1 - np.abs(2 * phase - 1)) - motion.span / 2
    elif motion.kind == "steps":
        move = motion.step_deg / motion.rate
        cycle = move + motion.pause_s
        whole, part = np.divmod(t, cycle)
        base = motion.step_deg * (whole + np.minimum(part / move, 1.0))
    elif motion.kind == "still":
        base = np.zeros_like(t)
    else:
        raise ValueError(motion.kind)
    wobble = np.zeros_like(t)
    for _ in range(3):
        wobble = wobble + motion.wobble_deg / 1.7 * np.sin(2 * np.pi * t / rng.uniform(0.7, 2.2) + rng.uniform(0, 6.28))
    return start + base + wobble


def wander(t: np.ndarray, sigma: float, seconds: float, rng: np.random.Generator) -> np.ndarray:
    """A level that drifts about zero with this spread and this memory, at the times t."""
    out = np.empty(len(t))
    out[0] = rng.normal(0, sigma)
    keep = np.exp(-np.diff(t) / seconds)
    kicks = rng.normal(0, 1, len(t) - 1) * sigma * np.sqrt(1 - keep ** 2)
    for i in range(1, len(t)):
        out[i] = out[i - 1] * keep[i - 1] + kicks[i - 1]
    return out


def simulate(scene: Scene, motion: Motion, rng: np.random.Generator) -> Trace:
    beacons = int(motion.seconds * 1000 / scene.beacon_ms)
    due = rng.uniform(0, scene.beacon_ms / 1000) + np.arange(beacons) * scene.beacon_ms / 1000
    responses = np.sort(rng.uniform(0, motion.seconds, rng.poisson(scene.responses_per_s * motion.seconds)))
    t = np.concatenate((due, responses))
    order = np.argsort(t, kind="stable")
    t = t[order]
    beacon = (np.arange(len(order)) < beacons)[order]
    n = len(t)
    psi = heading(motion, t, rng)
    incline = motion.incline_deg + 3 * np.sin(2 * np.pi * t / rng.uniform(2, 5) + rng.uniform(0, 6.28))

    azimuth0 = rng.uniform(0, 360)
    k = 10 ** (scene.k_db / 10)
    count = scene.paths
    clustered = rng.random(count) < scene.cluster
    azimuth = np.where(clustered, azimuth0 + rng.normal(0, scene.cluster_deg, count), rng.uniform(0, 360, count))
    power = rng.exponential(1.0, count)
    power = power / power.sum() / (k + 1)
    delay = rng.exponential(scene.delay_ns * 1e-9, count)
    azimuth = np.concatenate(([azimuth0], azimuth))
    amplitude = np.sqrt(np.concatenate(([k / (k + 1)], power)))
    delay = np.concatenate(([0.0], delay))
    phase0 = rng.uniform(0, 2 * np.pi, count + 1)

    off = azimuth[None, :] - psi[:, None]
    gain = 10 ** (unit_pattern_db(scene, off) / 20)
    wavelength = LIGHT / (scene.mhz * 1e6)
    # The antenna rides the arm, so a wave's phase follows the heading.
    travel = 2 * np.pi / wavelength * scene.arm_m * np.cos(np.deg2rad(off))
    tones = np.linspace(-0.5, 0.5, 8) * scene.occupied_mhz * 1e6
    spin = phase0[None, :, None] + travel[:, :, None] - 2 * np.pi * delay[None, :, None] * tones[None, None, :]
    field_ = np.sum((amplitude[None, :] * gain)[:, :, None] * np.exp(1j * spin), axis=1)
    true_dbm = scene.level_dbm + 10 * np.log10(np.mean(np.abs(field_) ** 2, axis=1) + 1e-30)
    # What the room does to the level while nothing turns.
    true_dbm = true_dbm + wander(t, scene.wander_fast_db, scene.wander_fast_s, rng)         + wander(t, scene.wander_slow_db, scene.wander_slow_s, rng)

    edge = 1 / (1 + np.exp(-(true_dbm - scene.sensitivity_dbm) / scene.sensitivity_width_db))
    heard = rng.random(n) < edge * (1 - scene.loss)
    glitch = np.where(rng.random(n) < scene.outlier_share, scene.outlier_db, 0.0)
    rssi = np.clip(np.rint(true_dbm + rng.normal(0, scene.rssi_sigma_db, n) - glitch), -100, 0).astype(int)
    iq = np.where(heard & beacon & (rng.random(n) < scene.iq_hit_share), true_dbm + rng.normal(0, scene.iq_sigma_db, n), np.nan)

    drift = rng.normal(0, scene.drift_dps) * t
    return Trace(ms=t * 1000, beacon=beacon, heard=heard, rssi=rssi, iq=iq, yaw=psi + drift, incline=incline, true_dbm=true_dbm,
                 bearing=azimuth0 + drift, scene=scene, motion=motion)


def angle_error(estimate_deg: float, truth_deg: float) -> float:
    """Signed difference in (-180, 180]."""
    return float((estimate_deg - truth_deg + 180) % 360 - 180)


SCENES = {
    # In sight of the access point across a room.
    "sight 2.4": Scene(mhz=2442, level_dbm=-60, k_db=6),
    "sight 5": Scene(mhz=5220, level_dbm=-62, k_db=6),
    # Through a doorway: as much scattered as direct.
    "doorway 2.4": Scene(mhz=2442, level_dbm=-72, k_db=0),
    "doorway 5": Scene(mhz=5220, level_dbm=-75, k_db=0),
    # Through walls: mostly scattered, and faint enough to lose beacons facing away.
    "walls 2.4": Scene(mhz=2442, level_dbm=-84, k_db=-6, cluster=0.6),
    "walls 5": Scene(mhz=5220, level_dbm=-86, k_db=-6, cluster=0.6),
}

MOTIONS = {
    "turn": Motion(kind="turn", rate=24),
    "fast turn": Motion(kind="turn", rate=60),
    "scan": Motion(kind="scan", rate=40, span=200),
    "steps": Motion(kind="steps", rate=60, step_deg=30, pause_s=1.2),
}


def variants(scene: Scene):
    """The same scene under the assumptions that are least sure: the shape and depth of the
    body's shadow, the unit's own pattern and the length of the arm."""
    yield "as assumed", scene
    yield "shallower shadow", replace(scene, body_db=4)
    yield "deep shadow", replace(scene, body_db=14)
    yield "cardioid", replace(scene, pattern="cardioid")
    yield "lumpy unit", replace(scene, antenna_db=3.0, unit_seed=7)
    yield "close to chest", replace(scene, arm_m=0.18, body_half_deg=70, body_db=9)
