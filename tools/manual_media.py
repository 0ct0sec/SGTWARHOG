"""Turn firmware-rendered previews into the stills and GIFs that MANUAL.md shows.

Every picture in docs/media is drawn by the firmware's own renderer on a host build,
then scaled 2x with nearest-neighbour so the pixels stay honest. Regenerate with:

    cmake -S . -B build-host -DWARHOG_HOST=ON -DCMAKE_BUILD_TYPE=Release
    cmake --build build-host -j
    ./build-host/components/warhog_ui/warhog_ui_preview output/ui
    ./build-host/components/warhog_ui/spectrum_preview output/ui
    ./build-host/components/warhog_ui/sarge_preview output/ui
    python3 tools/manual_media.py output/ui docs/media

Needs Pillow. The previews use synthetic telemetry: no real network was harmed.
"""
import sys
from pathlib import Path
from PIL import Image

src = Path(sys.argv[1])
dst = Path(sys.argv[2])
dst.mkdir(parents=True, exist_ok=True)
SCALE = 2

STILLS = {
    # name in the render folder -> file in docs/media
    "survey": "recon",
    "survey-dr": "recon-dead-reckoning",
    "modes": "mode-sheet",
    "ask-spectrum": "ask-spectrum",
    "avatar": "warhog",
    "journal": "aar-log",
    "settings": "comms",
    "config-editor": "local-settings",
    "keyboard-ssid": "keyboard",
    "wifi-qr": "wifi-qr",
    "display": "display",
    "battery-log": "battery-log",
    "achievements-page-two": "service-record",
    "field-care": "field-care",
    "field-care-hunt-clue": "truffle-hunt",
    "field-care-tricks": "bond-tricks",
    "rebirth": "re-enlist",
    "vision-targets": "vision-targets",
    "vision-both-rad": "vision-rad",
    "vision-both-thru": "vision-thru",
    "spectrum-sweep-24g": "spectrum-sweep",
    "spectrum-trace": "spectrum-trace",
    "spectrum-isometric": "spectrum-isometric",
    "spectrum-triggered": "spectrum-triggered",
    "spectrum-controls": "spectrum-tune",
    "fpv-bands": "fpv-bands",
    "fpv-searching": "fpv-find",
    "fpv-heard": "fpv-heard",
    "fpv-picture": "fpv-picture",
    "boot-wardrive-fault": "boot-fault",
    "survey-sd-error": "recon-sd-error",
}
DAYLIGHT = {"survey": "recon-daylight"}

REELS = {
    # reel -> (file, first frame, last frame, step)
    "reel-boot-wardrive": ("boot-wardrive", 0, 59, 1),
    "reel-boot-spectrum": ("boot-spectrum", 0, 39, 1),
    "reel-recon": ("recon-live", 0, 600, 2),
    "reel-warhog": ("warhog-live", 0, 600, 2),
}


def upscale(im, factor=SCALE):
    return im.resize((im.width * factor, im.height * factor), Image.NEAREST)


def save_png(im, path):
    im = upscale(im.convert("RGB")).quantize(colors=256, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
    im.save(path, optimize=True)


def read_reel(path):
    with path.open("rb") as f:
        fields = f.readline().split()
        width, height, count, frame_ms, colours = map(int, fields[1:])
        palette = list(f.read(colours * 3))
        frames = [f.read(width * height) for _ in range(count)]
    return width, height, frame_ms, palette, frames


def save_gif(frames, palette, width, height, duration, path):
    images = []
    for data in frames:
        im = Image.frombytes("P", (width, height), data)
        im.putpalette(palette + [0] * (768 - len(palette)))
        images.append(upscale(im))
    images[0].save(path, save_all=True, append_images=images[1:], duration=duration, loop=0,
                   optimize=False, disposal=1)


def sheet_frames(path, cols, rows):
    """Cut a firmware contact sheet back into its frames."""
    im = Image.open(path).convert("RGB")
    w, h = im.width // cols, im.height // rows
    return [im.crop((c * w, r * h, (c + 1) * w, (r + 1) * h)) for r in range(rows) for c in range(cols)]


for name, out in STILLS.items():
    save_png(Image.open(src / f"{name}.ppm"), dst / f"{out}.png")
for name, out in DAYLIGHT.items():
    save_png(Image.open(src / "daylight" / f"{name}.ppm"), dst / f"{out}.png")
save_png(Image.open(src / "sarge-looks.ppm"), dst / "sarge-looks.png")

for reel, (out, first, last, step) in REELS.items():
    width, height, frame_ms, palette, frames = read_reel(src / f"{reel}.idx")
    picked = frames[first:last:step]
    hold = [frames[last - 1]] * (12 if "boot" in reel else 0)
    save_gif(picked + hold, palette, width, height, frame_ms * step, dst / f"{out}.gif")

moon = sheet_frames(src / "sarge-moonwalk.ppm", 3, 6)
moon_p = [upscale(f).quantize(colors=32, dither=Image.Dither.NONE) for f in moon]
moon_p[0].save(dst / "sarge-moonwalk.gif", save_all=True, append_images=moon_p[1:], duration=120, loop=0)

hero_names = ["survey", "vision-both-rad", "spectrum-isometric", "fpv-picture"]
gap, pad = 16, 16
hero = Image.new("RGB", (pad * 2 + 4 * 320 + 3 * gap, pad * 2 + 240), (10, 18, 20))
for i, name in enumerate(hero_names):
    hero.paste(Image.open(src / f"{name}.ppm").convert("RGB"), (pad + i * (320 + gap), pad))
hero.quantize(colors=256, dither=Image.Dither.NONE).save(dst / "four-modes.png", optimize=True)

for p in sorted(dst.iterdir()):
    print(f"{p.stat().st_size / 1024:8.1f} KB  {p.name}")
print(f"{sum(p.stat().st_size for p in dst.iterdir()) / 1024 / 1024:.2f} MB total")
