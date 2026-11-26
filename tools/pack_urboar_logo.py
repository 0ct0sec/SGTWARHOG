#!/usr/bin/env python3
"""Pack the transparent urboarOS sprite strip into MSB-first firmware masks."""

from pathlib import Path

from PIL import Image


UI = Path(__file__).resolve().parents[1] / "components" / "warhog_ui"
SIZE = 64
FRAME_COUNT = 5


def packed_frames(source):
    with Image.open(source) as image:
        strip = image.convert("RGBA")
    if strip.size != (SIZE * FRAME_COUNT, SIZE):
        raise ValueError(f"Expected {FRAME_COUNT} square {SIZE}px cells in one row")
    colors = [pixel for _, pixel in strip.getcolors(strip.width * strip.height)]
    ink = {pixel[:3] for pixel in colors if pixel[3] != 0}
    alpha = strip.getchannel("A")
    if len(ink) != 1 or {pixel[3] for pixel in colors} != {0, 255}:
        raise ValueError("The strip must use one solid ink and transparent cutouts")

    frames = []
    for frame in range(FRAME_COUNT):
        left = frame * SIZE
        mask = alpha.crop((left, 0, left + SIZE, SIZE)).convert("1")
        data = mask.tobytes()
        stride = SIZE // 8
        rows = []
        for offset in range(0, len(data), stride):
            values = ", ".join(f"0x{byte:02x}" for byte in data[offset:offset + stride])
            rows.append("        {" + values + "},")
        frames.append("    {\n" + "\n".join(rows) + "\n    },")
    return "\n".join(frames)


if __name__ == "__main__":
    frames = packed_frames(UI / "assets" / "urboar_logo.png")
    (UI / "urboar_logo_masks.hpp").write_text(
        "// Generated from assets/urboar_logo.png by tools/pack_urboar_logo.py.\n"
        "#pragma once\n#include <cstdint>\n\n"
        "namespace warhog::ui::urboar_art {\n"
        f"inline constexpr int Size = {SIZE};\n"
        f"inline constexpr unsigned FrameCount = {FRAME_COUNT};\n"
        "inline constexpr std::uint8_t Frames[FrameCount][Size][Size / 8] = {\n"
        + frames + "\n};\n} // namespace warhog::ui::urboar_art\n",
        encoding="ascii",
    )
