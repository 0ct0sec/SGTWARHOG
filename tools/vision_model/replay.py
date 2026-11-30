"""Read a sweep made with the unit back into the model.

    python -m tools.vision_model.replay CONSOLE.log [--truth DEGREES] [--every SECONDS]

With a computer on its USB port, the Spectrum image's Vision prints every reading it takes
as a line tagged "trace": a beacon (b), a probe response (p), a beacon due and not heard
(m) and a raw burst (r), each with its time, its level and the heading and incline it was
placed at. This reads a capture of the console, gives the network's readings to the
Python reference of the fit as the firmware gave them to its own, and prints what the
reference makes of the sweep as it goes.

It also prints the firmware's own word, from its "Vision network bearing" lines, beside
the reference's at that moment, so a capture shows whether the two agree on the board.

--truth is the heading the access point really lay at, on the unit's own scale of
relative yaw, where that is known: the error of each lock is then printed too. The yaw
starts at zero wherever the unit pointed when its reference began.
"""
from __future__ import annotations

import argparse
import re
import sys

from .bearing import BearingFit

TRACE = re.compile(r"trace: ([bpmr]) (\d+) (-?\d+) (-?\d+) (-?\d+)(?: (\d+) (\d+))?")
FIRMWARE = re.compile(r"\((\d+)\) spectrum: Vision network bearing fit=(\d) lock=(\d) deg=(\d+) spread=(\d+) arc=(\d+) bins=(\d+)")
FLOOR = re.compile(r"noise_floor=(-?\d+) dBm")


def readings(path):
    """Every traced reading in the capture, in the order it was printed, and the firmware's
    own bearing lines as (console ms, fit, lock, deg, spread, arc, bins)."""
    traced, firmware, floors = [], [], []
    for line in open(path, encoding="utf-8", errors="replace"):
        hit = TRACE.search(line)
        if hit:
            kind, ms, level, yaw10, incline = hit.group(1), int(hit.group(2)), int(hit.group(3)), int(hit.group(4)), int(hit.group(5))
            traced.append((kind, ms, level, None if yaw10 < 0 else yaw10 / 10.0, incline))
            continue
        hit = FIRMWARE.search(line)
        if hit:
            firmware.append(tuple(int(x) for x in hit.groups()) + (len(traced),))
            continue
        hit = FLOOR.search(line)
        if hit:
            floors.append((len(traced), int(hit.group(1))))
    return traced, firmware, floors


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("log")
    parser.add_argument("--truth", type=float)
    parser.add_argument("--every", type=float, default=2.0)
    args = parser.parse_args(argv)
    traced, firmware, floors = readings(args.log)
    network = [r for r in traced if r[0] in "bpm"]
    kinds = {kind: sum(1 for r in traced if r[0] == kind) for kind in "bpmr"}
    posed = sum(1 for r in network if r[3] is not None)
    print("%d beacons, %d responses, %d missed, %d raw bursts. %d of the network's %d readings have a pose." % (
        kinds["b"], kinds["p"], kinds["m"], kinds["r"], posed, len(network)))
    if not network:
        print("No trace lines. The unit prints them in Vision, with a network picked and a computer on its USB port.")
        return 1
    fit = BearingFit()
    last = None
    next_look = network[0][1] + int(args.every * 1000)
    shown = 0
    marks = {index: row for *row, index in firmware}
    floor_at = dict(floors)

    def say(ms, note=""):
        report = fit.report(ms)
        line = "%8.1f s  " % (ms / 1000)
        if not report.valid:
            line += "no fit yet: %d headings over %d degrees" % (report.bins, report.arc)
        else:
            line += "%s %5.1f deg, spread %4.1f, swing %4.1f dB, %2d headings over %3d degrees" % (
                "LOCK" if report.locked else "fit ", report.bearing, report.sigma, report.swing, report.bins, report.arc)
            if args.truth is not None and report.locked:
                line += ", %+.0f from the truth" % ((report.bearing - args.truth + 180) % 360 - 180)
        print(line + note)

    for count, (kind, ms, level, yaw, incline) in enumerate(traced, 1):
        if count - 1 in floor_at and -105 <= floor_at[count - 1] <= -80:
            fit.missed_dbm = floor_at[count - 1] + 2.0   # As BeaconTracker::setNoiseFloor counts it.
        if kind in "bpm" and yaw is not None:
            if kind == "m":
                fit.miss(ms, yaw)
            # The sweep takes each reading once and in order, as the field does.
            elif last is None or ms > last:
                fit.observe(float(level), ms, yaw, float(incline))
                last = ms
        if kind in "bpm" and ms >= next_look:
            say(ms)
            next_look = ms + int(args.every * 1000)
            shown += 1
        if count in marks:
            _, valid, lock, deg, spread, arc, bins = marks[count]
            say(ms, "   | firmware: fit=%d lock=%d deg=%d spread=%d arc=%d bins=%d" % (valid, lock, deg, spread, arc, bins))
    if not shown:
        say(network[-1][1])
    return 0


if __name__ == "__main__":
    sys.exit(main())
