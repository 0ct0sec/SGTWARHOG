"""Score ways of finding the bearing on simulated sweeps.

    python -m tools.vision_model.study [--trials N] [--scenes NAME,...] [--motions NAME,...]
                                       [--variants] [--times 10,20,30,60]

For each scene and motion it draws N sweeps and asks every method for a bearing at each
time. It prints how often the method answered, the median and the 90th-percentile error
of its answers, and how many were more than 30 degrees out.
"""
from __future__ import annotations

import argparse
import sys

import numpy as np

from . import candidates as c
from .bearing import BearingFit, Tuning
from .schedule import BeaconClock
from .scene import MOTIONS, SCENES, angle_error, simulate, variants
from .shipped import ShippedSweep

WINDOW_MS = 30000

METHODS = {
    "peak reading": lambda y, l, m: c.peak_cell(y, l, m),
    "fit 1 harmonic": lambda y, l, m: c.harmonic(y, l, m, order=1),
    "fit 1h, power mean": lambda y, l, m: c.harmonic(y, l, m, order=1, stat="mean_mw_db"),
    "fit 1h, upper side": lambda y, l, m: c.harmonic(y, l, m, order=1, expectile=0.7, rounds=4),
    "fit 2 harmonics": lambda y, l, m: c.harmonic(y, l, m, order=2),
    "smooth 40 deg": lambda y, l, m: c.kernel(y, l, m, width_deg=40),
    "fit 1h + missed": lambda y, l, m: c.harmonic(y, l, m, order=1, censor_db=-96),
}


# What the fit is fed. The firmware's fit takes beacons, responses and missed beacons. The
# others show what each part is worth, and what a raw burst aimed into each beacon would add.
FEEDS = {
    "fit, beacons only": dict(responses=False, missed=False, iq=False),
    "fit + responses": dict(responses=True, missed=False, iq=False),
    "fit + resp + missed": dict(responses=True, missed=True, iq=False),
    "fit + all + I/Q": dict(responses=True, missed=True, iq=True),
}
# A missed beacon is counted as the firmware can count it: by the access point's schedule,
# once the instrument's loop has come round after the guard, and only while the pose
# history still reaches back to when it was due. BOARD: the loop took about 96 ms a pass
# with the unit at rest and 112 ms while it was turned, so now and then two beacons are
# taken in one pass. A loop that comes round faster than the beacons never shows that.
LOOP_MS = 110
POSE_HISTORY_MS = 480


def late_us(count, rng):
    """How far into its slot each beacon was stamped. BOARD: 392 us at the least on a busy
    2.4 GHz channel, 785 at the median, 2.8 ms at the 90th in a hundred."""
    return (392 + rng.exponential(400, count) + np.where(rng.random(count) < 0.1, rng.exponential(1500, count), 0)).astype(int)


def run(trace, times_s, methods=METHODS, feeds=FEEDS, tuning=Tuning()):
    """One sweep. Returns {method: [(time, answered, error, sigma, coverage), ...]}.
    A fit answers when it locks. Its unlocked bearings are scored under "<name>, any"."""
    out = {name: [] for name in methods}
    out["shipped lock"] = []
    sweep = ShippedSweep()
    fits = {name: BearingFit(tuning) for name in feeds}
    for name in feeds:
        out[name] = []
        out[name + ", any"] = []
    clock = BeaconClock()
    period = int(trace.scene.beacon_ms * 1000)
    slot = np.cumsum(trace.beacon) - 1
    late = late_us(len(trace.ms), np.random.default_rng(int(trace.ms[-1])))
    fed = 0
    loop = 0
    for at in times_s:
        now = int(at * 1000)
        while loop <= now:
            while fed < len(trace.ms) and trace.ms[fed] <= loop:
                ms, yaw = int(trace.ms[fed]), float(trace.yaw[fed])
                if trace.heard[fed] and trace.beacon[fed]:
                    sweep.observe(int(trace.rssi[fed]), ms, yaw, float(trace.incline[fed]))
                    clock.heard(ms * 1000 + int(late[fed]), int(slot[fed]), period, int(late[fed]))
                for name, feed in feeds.items():
                    if trace.heard[fed] and (trace.beacon[fed] or feed["responses"]):
                        level = float(trace.iq[fed]) if feed["iq"] and trace.iq[fed] == trace.iq[fed] else float(trace.rssi[fed])
                        fits[name].observe(level, ms, yaw)
                fed += 1
            while True:
                due = clock.missed(loop * 1000)
                if due is None:
                    break
                due_ms = due / 1000
                if loop - due_ms > POSE_HISTORY_MS:
                    continue
                for name, feed in feeds.items():
                    if feed["missed"]:
                        fits[name].miss(int(due_ms), float(np.interp(due_ms, trace.ms, trace.yaw)))
            loop += LOOP_MS
        for name in feeds:
            fit = fits[name].look(now)
            error = angle_error(fit.bearing, trace.bearing_at(now)) if fit.valid else 0.0
            out[name].append((at, fit.locked, error, fit.sigma, fit.arc))
            out[name + ", any"].append((at, fit.valid, error, fit.sigma, fit.arc))
        truth = trace.bearing_at(now)
        lock = sweep.project(now)
        out["shipped lock"].append((at, lock.locked, angle_error(lock.yaw, truth) if lock.locked else 0.0, 0.0,
                                    lock.coverage))
        window = (trace.ms <= now) & (trace.ms > now - WINDOW_MS) & trace.beacon
        heard = window & trace.heard
        missed = window & ~trace.heard
        yaw, level = trace.yaw[heard], trace.rssi[heard].astype(float)
        for name, method in methods.items():
            e = method(yaw, level, trace.yaw[missed])
            out[name].append((at, e.ok, angle_error(e.bearing, truth) if e.ok else 0.0, e.sigma, e.coverage))
    return out


def summarize(rows):
    """rows: [(answered, error)] -> answered share, median, p90, share beyond 30 degrees."""
    answered = [abs(error) for ok, error in rows if ok]
    if not rows:
        return 0.0, float("nan"), float("nan"), float("nan")
    if not answered:
        return 0.0, float("nan"), float("nan"), float("nan")
    a = np.array(answered)
    return len(a) / len(rows), float(np.median(a)), float(np.percentile(a, 90)), float(np.mean(a > 30))


def study(scene, motion, trials, times_s, seed=1, methods=METHODS, feeds=FEEDS, tuning=Tuning()):
    rng = np.random.default_rng(seed)
    table = {}
    for _ in range(trials):
        result = run(simulate(scene, motion, rng), times_s, methods, feeds, tuning)
        for name, rows in result.items():
            for at, ok, error, sigma, coverage in rows:
                table.setdefault((name, at), []).append((ok, error))
    return table


def print_table(title, table, times_s, names):
    print(title)
    print("  %-20s" % "method" + "".join("  |  %3ds: ans  med  p90 >30" % t for t in times_s))
    for name in names:
        line = "  %-20s" % name
        for at in times_s:
            share, median, p90, wild = summarize(table[(name, at)])
            if share:
                line += "  |       %3.0f%% %4.0f %4.0f %3.0f%%" % (100 * share, median, p90, 100 * wild)
            else:
                line += "  |         0%    -    -    -"
        print(line)
    print()


def main(argv=None):
    parser = argparse.ArgumentParser()
    parser.add_argument("--trials", type=int, default=200)
    parser.add_argument("--scenes", default=",".join(SCENES))
    parser.add_argument("--motions", default="turn,scan")
    parser.add_argument("--times", default="10,20,30,60")
    parser.add_argument("--variants", action="store_true")
    parser.add_argument("--seed", type=int, default=1)
    args = parser.parse_args(argv)
    times_s = [float(t) for t in args.times.split(",")]
    names = ["shipped lock"] + list(METHODS) + [n + tail for n in FEEDS for tail in ("", ", any")]
    for scene_name in args.scenes.split(","):
        for motion_name in args.motions.split(","):
            motion = MOTIONS[motion_name]
            cases = variants(SCENES[scene_name]) if args.variants else [("as assumed", SCENES[scene_name])]
            for label, scene in cases:
                table = study(scene, motion, args.trials, times_s, args.seed)
                print_table("%s / %s / %s  (%d sweeps)" % (scene_name, motion_name, label, args.trials),
                            table, times_s, names)
    return 0


if __name__ == "__main__":
    sys.exit(main())
