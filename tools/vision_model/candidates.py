"""Ways of turning one sweep's readings into a bearing, for study.py to score.

Each takes the readings of the window as arrays and returns an Estimate. They are written
for comparison, not for the board: the one that wins is written again in bearing.py as the
firmware will run it, reading by reading in fixed memory, and held to its version here.
"""
from __future__ import annotations

from dataclasses import dataclass

import numpy as np

BIN_DEG = 5
BINS = 360 // BIN_DEG
CENTERS = np.arange(BINS) * BIN_DEG


@dataclass
class Estimate:
    ok: bool = False            # There was enough to say anything.
    bearing: float = 0.0        # Degrees, in the IMU's frame.
    sigma: float = 180.0        # The method's own idea of its one-sigma error, degrees.
    swing: float = 0.0          # Front-to-back swing of the fitted pattern, dB.
    cells: int = 0
    coverage: float = 0.0


def bin_index(yaw: np.ndarray) -> np.ndarray:
    # Bin zero is centered on zero, as the field's cells are.
    return np.floor((np.asarray(yaw) % 360 + BIN_DEG / 2) / BIN_DEG).astype(int) % BINS


def coverage_deg(yaw: np.ndarray) -> float:
    if len(yaw) < 2:
        return 0.0
    headings = np.sort(np.asarray(yaw) % 360)
    gaps = np.diff(np.concatenate((headings, [headings[0] + 360])))
    return float(360 - gaps.max())


@dataclass
class Cells:
    count: np.ndarray       # Readings heard in each 5-degree bin of heading.
    mean_db: np.ndarray     # Their mean level in dB.
    mean_mw_db: np.ndarray  # The dB of their mean power.
    peak_db: np.ndarray
    missed: np.ndarray      # Beacons that were due there and not heard.


def cells_of(yaw, level, missed_yaw=()) -> Cells:
    index = bin_index(yaw)
    level = np.asarray(level, dtype=float)
    count = np.bincount(index, minlength=BINS).astype(float)
    total = np.bincount(index, weights=level, minlength=BINS)
    power = np.bincount(index, weights=10 ** (level / 10), minlength=BINS)
    peak = np.full(BINS, -127.0)
    np.maximum.at(peak, index, level)
    missed = np.bincount(bin_index(missed_yaw), minlength=BINS).astype(float) if len(missed_yaw) else np.zeros(BINS)
    with np.errstate(divide="ignore", invalid="ignore"):
        mean_db = np.where(count > 0, total / np.maximum(count, 1), np.nan)
        mean_mw_db = np.where(count > 0, 10 * np.log10(power / np.maximum(count, 1)), np.nan)
    return Cells(count, mean_db, mean_mw_db, peak, missed)


def design(order: int, deg=CENTERS) -> np.ndarray:
    psi = np.deg2rad(deg)
    columns = [np.ones_like(psi)]
    for m in range(1, order + 1):
        columns += [np.cos(m * psi), np.sin(m * psi)]
    return np.stack(columns, axis=1)


def fit_harmonics(values: np.ndarray, weights: np.ndarray, order: int = 1, expectile: float = 0.5,
                  rounds: int = 1, ridge: float = 1e-6):
    """Weighted least squares of the level on the harmonics of the heading. With expectile
    above a half, readings under the curve count for less: the curve follows the upper
    side of the fading, where a deep fade pulls a plain mean down."""
    use = weights > 0
    x = design(order)[use]
    y = values[use]
    w = weights[use].astype(float)
    if use.sum() < 2 * order + 2:
        return None
    asym = np.ones_like(w)
    beta = None
    for _ in range(max(1, rounds)):
        ww = w * asym
        a = x.T @ (ww[:, None] * x) + ridge * np.eye(x.shape[1])
        beta = np.linalg.solve(a, x.T @ (ww * y))
        residual = y - x @ beta
        asym = np.where(residual >= 0, expectile, 1 - expectile) * 2
    ww = w * asym
    a = x.T @ (ww[:, None] * x) + ridge * np.eye(x.shape[1])
    dof = max(1.0, use.sum() - x.shape[1])
    s2 = float(np.sum(ww * residual ** 2) / dof)
    cov = s2 * np.linalg.inv(a)
    return beta, cov, s2


def bearing_of(beta, cov, order: int):
    a1, b1 = beta[1], beta[2]
    amplitude = float(np.hypot(a1, b1))
    if order == 1:
        bearing = float(np.rad2deg(np.arctan2(b1, a1)) % 360)
    else:
        grid = np.arange(0, 360, 1.0)
        curve = design(order, grid) @ beta
        bearing = float(grid[int(np.argmax(curve))])
    # The spread of the first harmonic across its own direction, as an angle.
    unit = np.array([-b1, a1]) / max(amplitude, 1e-9)
    across = float(unit @ cov[1:3, 1:3] @ unit)
    sigma = float(np.rad2deg(np.sqrt(max(across, 0.0)) / max(amplitude, 1e-9)))
    return bearing, min(sigma, 180.0), 2 * amplitude


def harmonic(yaw, level, missed_yaw=(), order=1, stat="mean_db", expectile=0.5, rounds=1, saturate=2.0,
             censor_db=None) -> Estimate:
    """Fit the harmonics of the heading to one value per 5-degree bin. A bin's weight grows
    with its readings and levels off at `saturate` of them: more beacons at one heading
    average the report's noise, and the fading at that heading not at all.
    With censor_db, a beacon that was due and not heard counts as a reading at that level."""
    out = Estimate()
    if len(yaw) < 6:
        return out
    if censor_db is not None and len(missed_yaw):
        yaw = np.concatenate((yaw, missed_yaw))
        level = np.concatenate((level, np.full(len(missed_yaw), float(censor_db))))
    cells = cells_of(yaw, level)
    values = getattr(cells, stat)
    weights = np.minimum(cells.count, saturate) / saturate
    out.cells = int((cells.count > 0).sum())
    out.coverage = coverage_deg(yaw)
    fitted = fit_harmonics(np.nan_to_num(values), weights, order, expectile, rounds)
    if fitted is None:
        return out
    beta, cov, _ = fitted
    out.bearing, out.sigma, out.swing = bearing_of(beta, cov, order)
    out.ok = True
    return out


def peak_cell(yaw, level, missed_yaw=()) -> Estimate:
    """The heading of the strongest single reading: what a peak hold amounts to."""
    out = Estimate()
    if len(yaw) < 6:
        return out
    best = int(np.argmax(level))
    out.ok = True
    out.bearing = float(yaw[best] % 360)
    out.coverage = coverage_deg(yaw)
    return out


def kernel(yaw, level, missed_yaw=(), width_deg=40.0, stat="mean_db") -> Estimate:
    """Smooth the bins round the circle and take the top of the smooth curve."""
    out = Estimate()
    if len(yaw) < 6:
        return out
    cells = cells_of(yaw, level)
    use = cells.count > 0
    values = np.nan_to_num(getattr(cells, stat))
    kappa = 1 / np.deg2rad(width_deg) ** 2
    grid = np.arange(0, 360, 1.0)
    apart = np.deg2rad(grid[:, None] - CENTERS[None, :])
    k = np.exp(kappa * (np.cos(apart) - 1)) * use[None, :]
    mass = k.sum(axis=1)
    curve = np.where(mass > 0.5, (k @ values) / np.maximum(mass, 1e-9), -1e9)
    out.ok = True
    out.bearing = float(grid[int(np.argmax(curve))])
    out.coverage = coverage_deg(yaw)
    out.cells = int(use.sum())
    return out
