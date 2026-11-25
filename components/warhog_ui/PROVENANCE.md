# Renderer provenance and parity

The character comes exclusively from the latest local **M5PORKCHOP** checkout,
revision `a634cc2d3c10034c9189169b89244b6031ccdd8c`. The source is
`src/piglet/avatar.cpp`, not a raster replacement or the Pancetta character.

The current Porkchop is a filled, procedural ASCII-derived pig: native 3px
font blocks; 18px character advance; 22px authored line spacing; curved pink
interiors; negative-space eye and snout; five-pixel ear drop; connection bumps;
and the directional `z` / `~` tail. Both directions and all seven expressions
are copied exactly. The native pig body spans six characters (108px) plus an
18px tail. It is translated on the 320x240 panel, never rescaled.

`donor/porkchop_renderer.inc` contains the **unchanged** `drawFilledPigLine`,
14 expression arrays, and complete `Avatar::drawFrame` function from that
revision. The authored four-phase 80ms walk, three-second breathing, blink,
sniff, tail, and reaction geometry remain in that function. A small M5Canvas
adapter maps its font and rectangle operations onto the shared RGB565 canvas.
The font is the donor's M5GFX `glcdfont.h`, with only its `PROGMEM` storage
annotation removed; its BSD notice is retained in full.

The avatar viewport uses the donor's 240px grass geometry, centered on the
wider screen, with its exact 3px grid, ambient wind and bending beneath the pig.
`donor/porkchop_grass.inc` retains that source through the grass-blade loop;
trail dust, fruit, tree simulation and combat effects are excluded. Grass seed
selection, stars, survey-driven moods, bounded tap reaction and accessory
placement are adapted for this firmware. The UI schedules deterministic idle
blinks/twitches instead of the donor's random global event scheduler. In the
Classic scheme the default pig uses the exact Porkchop P1NK foreground
`0xF92A` on black `0x0000`. Daylight uses deep berry ink on the page’s pale
blue-gray background, which also shows through the eyes and snout. Unlocked
cosmetics keep their shapes and have corresponding inks for each scheme.

The four navigation pages adapt Porkchop's monochrome pixel font, inverse
progress strip and high-contrast mode chrome for touch. Menus and additional
C5 display height are new layout, not a claim of pixel-identical whole screens.
No Pancetta character or room renderer is linked or retained.

Run `python3 tools/verify_porkchop.py /path/to/m5porkchop` to verify all pinned
source hashes and compare **1,512 Classic poses**, every RGB565 pixel, against freshly
extracted original donor function bodies. The independent reference glyph
adapter reads the original font and stamps individual pixels; the firmware
uses its rectangle/font canvas. Cases cover seven moods, both directions,
walking/idle, reduced motion, blink/sniff/twitch phases and clipping at both
screen edges. This verifies character output, not physical display or touch.
The host preview gallery shows the same poses, cosmetics and walking frames
in both schemes. Its expression atlas covers all seven moods in both directions.

The MIT license from M5PORKCHOP is retained as `donor/LICENSE-M5PORKCHOP`.
`donor/provenance.json` records source and port SHA-256 receipts. Donor excerpts
are marked `-text` in `.gitattributes` so checkout conversion preserves receipts.
