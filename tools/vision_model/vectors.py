"""Write tests/bearing_fit_vectors.inc: sweeps from the model, and what the Python
reference reports of them, for tests/bearing_fit_tests.cpp to hold the firmware's
BearingFit to.

    python -m tools.vision_model.vectors > tests/bearing_fit_vectors.inc

Run it again whenever bearing.py changes. The sweeps are seeded, so the file changes only
when the reference does.
"""
from __future__ import annotations

import sys
from dataclasses import replace

import numpy as np

from .bearing import BearingFit
from .scene import MOTIONS, SCENES, simulate

SWEEPS = [
    # Faint, through walls, turned in steps: beacons go missing facing away.
    ("walls 2.4", "steps", 36.0, 21),
    # In sight, scanned across less arc than a lock needs.
    ("sight 5", "scan", 16.0, 22),
    # In sight, one steady turn.
    ("sight 2.4", "turn", 24.0, 23),
]


def main() -> int:
    out = ["// Written by tools/vision_model/vectors.py from tools/vision_model/bearing.py. Do not edit.",
           "// kind O: a reading. M: a beacon due and not heard. Q: what report() says then. R: a new sweep.",
           "struct FitStep { char kind; uint32_t ms; float yaw, incline, level; };",
           "struct FitLook { bool valid, locked; float deg, sigma, mean, swing, incline; unsigned bins, arc; };",
           "static const FitStep fitSteps[] = {"]
    looks = []
    for scene_name, motion_name, seconds, seed in SWEEPS:
        trace = simulate(SCENES[scene_name], replace(MOTIONS[motion_name], seconds=seconds), np.random.default_rng(seed))
        fit = BearingFit()
        out.append("    {'R', 0, 0, 0, 0}, // %s, %s" % (scene_name, motion_name))
        look = 2000
        for i in range(len(trace.ms)):
            ms = int(trace.ms[i])
            while look <= ms:
                out.append("    {'Q', %d, 0, 0, 0}," % look)
                looks.append(fit.report(look))
                look += 2000
            yaw = float("%.2f" % (trace.yaw[i] % 360))
            incline = float("%.1f" % trace.incline[i])
            if trace.heard[i]:
                fit.observe(float(trace.rssi[i]), ms, yaw, incline)
                out.append("    {'O', %d, %.2ff, %.1ff, %d}," % (ms, yaw, incline, int(trace.rssi[i])))
            elif trace.beacon[i]:
                fit.miss(ms, yaw)
                out.append("    {'M', %d, %.2ff, 0, 0}," % (ms, yaw))
    out.append("};")
    out.append("static const FitLook fitLooks[] = {")
    for f in looks:
        out.append("    {%s, %s, %.4ff, %.4ff, %.4ff, %.4ff, %.0f, %d, %d}," % (
            "true" if f.valid else "false", "true" if f.locked else "false", f.bearing, f.sigma, f.mean, f.swing,
            f.incline, f.bins, f.arc))
    out.append("};")
    sys.stdout.write("\n".join(out) + "\n")
    print("%d steps, %d looks, %d with a fit, %d locked" % (
        len(out) - 9 - len(looks), len(looks), sum(f.valid for f in looks), sum(f.locked for f in looks)), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
