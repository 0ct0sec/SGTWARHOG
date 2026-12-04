#!/usr/bin/env python3
"""Pack the transparent urboarOS sprite strip into MSB-first firmware masks."""

import math
from pathlib import Path

from PIL import Image


UI = Path(__file__).resolve().parents[1] / "components" / "warhog_ui"
SOURCE_SIZE = 64
SIZE = 24
MIN_INK_ALPHA = 145
FRAME_COUNT = 5


def packed_frames(source):
    with Image.open(source) as image:
        strip = image.convert("RGBA")
    if strip.size != (SOURCE_SIZE * FRAME_COUNT, SOURCE_SIZE):
        raise ValueError(f"Expected {FRAME_COUNT} square {SOURCE_SIZE}px cells in one row")
    colors = [pixel for _, pixel in strip.getcolors(strip.width * strip.height)]
    ink = {pixel[:3] for pixel in colors if pixel[3] != 0}
    alpha = strip.getchannel("A")
    if len(ink) != 1 or {pixel[3] for pixel in colors} != {0, 255}:
        raise ValueError("The strip must use one solid ink and transparent cutouts")

    # All poses share most of their scanlines. Keep one copy of each packed row.
    row_indices = {}
    frames = []
    radius = 0.0
    # Distance from the pivot to the farthest edge of a pixel on either axis.
    extent = [max(SIZE // 2 - i, i + 1 - SIZE // 2) for i in range(SIZE)]
    for frame in range(FRAME_COUNT):
        left = frame * SOURCE_SIZE
        pose = alpha.crop((left, 0, left + SOURCE_SIZE, SOURCE_SIZE))
        # Threshold each pose independently. Averaged coverage keeps the snout
        # and tusk legible at the display's three-pixel block size.
        coverage = pose.resize((SIZE, SIZE), Image.Resampling.BOX)
        mask = coverage.point(lambda value: 255 if value >= MIN_INK_ALPHA else 0, "1")
        data = mask.tobytes()
        stride = SIZE // 8
        indices = []
        for y in range(SIZE):
            row = data[y * stride:(y + 1) * stride]
            indices.append(row_indices.setdefault(row, len(row_indices)))
            for x in range(SIZE):
                if mask.getpixel((x, y)):
                    radius = max(radius, math.hypot(extent[x], extent[y]))
        frames.append(indices)
    return row_indices, frames, math.ceil(radius)


def header(source):
    rows, frames, radius = packed_frames(source)
    row_lines = ["    {" + ", ".join(f"0x{byte:02x}" for byte in row) + "}," for row in rows]
    index_type = "std::uint8_t" if len(rows) <= 256 else "std::uint16_t"
    frame_lines = []
    for indices in frames:
        frame_lines.append("    {")
        for offset in range(0, len(indices), 16):
            frame_lines.append("        " + ", ".join(map(str, indices[offset:offset + 16])) + ",")
        frame_lines.append("    },")
    return (
        "// Generated from assets/urboar_logo.png by tools/pack_urboar_logo.py.\n"
        "#pragma once\n#include <cstdint>\n\n"
        "namespace warhog::ui::urboar_art {\n"
        f"inline constexpr int Size = {SIZE};\n"
        f"inline constexpr unsigned FrameCount = {FRAME_COUNT};\n"
        f"inline constexpr int InkRadius = {radius};\n"
        "inline constexpr std::uint8_t Rows[][Size / 8] = {\n"
        + "\n".join(row_lines) + "\n};\n"
        + f"inline constexpr {index_type} FrameRows[FrameCount][Size] = {{\n"
        + "\n".join(frame_lines) + "\n};\n} // namespace warhog::ui::urboar_art\n"
    )


if __name__ == "__main__":
    source = UI / "assets" / "urboar_logo.png"
    (UI / "src" / "boot" / "urboar_logo_masks.hpp").write_bytes(header(source).encode("ascii"))
