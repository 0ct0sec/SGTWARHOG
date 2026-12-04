"""The lock as the board ran it at d3e8655: signal::DirectionSweep in
components/warhog_core/src/signal/signal_plot.cpp, line for line, less the field of cells.

It is the baseline every candidate is scored against. check_shipped.py holds it to the
C++ on random traces, so a number quoted for "the firmware" is the firmware's.
"""
from __future__ import annotations

from dataclasses import dataclass

SECTORS = 12
CAPACITY = 256
WINDOW_MS = 30000
POSE_FRESH_MS = 150


@dataclass
class Lock:
    locked: bool = False
    sector: int = -1
    yaw: float = 0.0        # Heading of the strongest reading of the locked sector.
    level: int = -127
    samples: int = 0
    occupied: int = 0
    coverage: int = 0


def wrapped(deg: float) -> float:
    yaw = deg % 360.0
    return yaw if yaw < 360.0 else 0.0


class ShippedSweep:
    def __init__(self):
        self.ring = []          # (ms, yaw, pitch, level), in the slots the firmware uses.
        self.next = 0
        self.qualified = -1
        self.qualified_peak_ms = 0

    def observe(self, level: int, ms: int, yaw: float, pitch: float, spacing_ms: int = 120) -> None:
        yaw = wrapped(yaw)
        if self.ring:
            previous = self.ring[(self.next - 1) % CAPACITY][0]
            if ms <= previous or ms - previous < spacing_ms:
                return
        sample = (ms, yaw, pitch, level)
        if len(self.ring) < CAPACITY:
            self.ring.append(sample)
        else:
            self.ring[self.next] = sample
        self.next = (self.next + 1) % CAPACITY
        best, sectors, _ = self._summarize(ms)
        self.qualified = best
        if best >= 0:
            self.qualified_peak_ms = ms - sectors[best]["age"]

    def _summarize(self, now: int):
        sectors = [dict(count=0, peak=-127, yaw=0.0, pitch=0.0, age=0, total=0) for _ in range(SECTORS)]
        stats = Lock()
        headings = []
        live = []
        for ms, yaw, pitch, level in self.ring:
            if not (now >= ms and now - ms <= WINDOW_MS):
                continue
            live.append((yaw, level))
            headings.append(yaw)
            sector = sectors[int(yaw / 30.0)]
            age = now - ms
            sector["total"] += level
            if not sector["count"]:
                stats.occupied += 1
            if not sector["count"] or level > sector["peak"] or (level == sector["peak"] and age < sector["age"]):
                sector.update(peak=level, yaw=yaw, pitch=pitch, age=age)
            sector["count"] += 1
        stats.samples = len(headings)
        if stats.samples < 2:
            return -1, sectors, stats
        headings.sort()
        widest = (360.0 - headings[-1]) + headings[0]
        for a, b in zip(headings, headings[1:]):
            widest = max(widest, b - a)
        stats.coverage = int(min(max(360.0 - widest, 0.0), 360.0))
        if stats.samples < 6 or stats.occupied < 4 or stats.coverage < 90:
            return -1, sectors, stats
        best = -1
        for i, sector in enumerate(sectors):
            if not sector["count"]:
                continue
            if best < 0 or sector["peak"] > sectors[best]["peak"] or (
                    sector["peak"] == sectors[best]["peak"] and
                    sector["total"] * sectors[best]["count"] > sectors[best]["total"] * sector["count"]):
                best = i
        peak = sectors[best]["peak"]
        supported = 0
        for yaw, level in live:
            if level < peak - 3:
                continue
            apart = abs(best - int(yaw / 30.0))
            apart = min(apart, SECTORS - apart)
            if apart <= 1:
                supported += 1
            elif level > peak - 3 or apart == SECTORS // 2:
                return -1, sectors, stats
        return (best if supported >= 2 else -1), sectors, stats

    def project(self, now: int) -> Lock:
        best, sectors, stats = self._summarize(now)
        if best >= 0 and best == self.qualified and now - sectors[best]["age"] == self.qualified_peak_ms:
            stats.locked = True
            stats.sector = best
            stats.yaw = sectors[best]["yaw"]
            stats.level = sectors[best]["peak"]
        return stats
