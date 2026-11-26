# Renderer provenance and parity

The character comes exclusively from the latest local **M5PORKCHOP** checkout,
revision `a634cc2d3c10034c9189169b89244b6031ccdd8c`. The source is
`src/piglet/avatar.cpp`, not a raster replacement or the Pancetta character.

The current Porkchop is a filled, procedural ASCII-derived pig: native 3px
font blocks; 18px character advance; 22px authored line spacing; curved pink
interiors; negative-space eye and snout; five-pixel ear drop; connection bumps;
and the directional `z` / `~` tail. Both directions and all seven expressions
are copied exactly. The native pig body spans six characters (108px) plus an
18px tail. `drawPig` draws it at that size, translated and never rescaled.
The pages draw him through `drawPigSprite` at whole-block sizes: two pixels
to the donor's three in his usual plane, one at the horizon, and three or more
when he comes up to the glass.

`donor/porkchop_renderer.inc` contains the **unchanged** `drawFilledPigLine`,
14 expression arrays, and complete `Avatar::drawFrame` function from that
revision. The authored four-phase 80ms walk, three-second breathing, blink,
sniff, tail, and reaction geometry remain in that function. A small M5Canvas
adapter maps its font and rectangle operations onto the shared RGB565 canvas.
`drawPig` still runs that function, and it is what the parity check compares.

The companion's window does not run `drawFrame`. `drawPigSprite` composes the
same three lines itself with the donor's `drawFilledPigLine`. It retains the
donor's line height and ear drop and draws the tail three authored blocks closer
to the rump in either direction. At walking distance this moves the tail six
screen pixels. The ears, head and body can move independently. Authored pixels scale
about the feet by cell/3, with a stretch factor in height and part of it given
back in width. Edges are rounded by one rule, so neighbouring blocks keep a
shared edge at every size. Unposed, the adapter draws exactly as before.
The font is the donor's M5GFX `glcdfont.h`, with only its `PROGMEM` storage
annotation removed; its BSD notice is retained in full.

`donor/porkchop_grass.inc` retains the donor's 240px grass geometry through
the grass-blade loop, with its 3px grid, ambient wind and bending beneath the
pig; trail dust, fruit, tree simulation and combat effects are excluded. It is
compiled and `drawPorkchopGrass` can draw it, but no page shows it.

Everything else in the companion's window is this firmware's own: the four
kinds of scenery and their pixel art, his legs, his weight and bounce, his
routines, the characters that fly off him, the balloon and every line in it.
Moods come from the survey. Blinks, twitches and the choice of routine come
from a generator seeded at boot, not from the donor's global event scheduler.
Accessory placement is this firmware's too, and the ASCENDED wings are drawn
as blocks so that they hold together at every size. In the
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

The donor checkout has moved on from the pinned revision, so the tool stops at
its hash check when pointed at the live checkout. Its header shows how to
extract the pinned files into a scratch directory without touching the donor.
The poses were last compared that way on 2026-11-26.

The host suite `sarge_contracts` ties the posed sprite to that verified path.
At the donor's size and at rest, the comparison accounts for the companion's
inward tail offset and checks every pixel across seven expressions, both
directions, eight looks and both schemes. Other sizes, the stretch and the legs
have no donor counterpart to compare against.

The MIT license from M5PORKCHOP is retained as `donor/LICENSE-M5PORKCHOP`.
`donor/provenance.json` records source and port SHA-256 receipts. Donor excerpts
are marked `-text` in `.gitattributes` so checkout conversion preserves receipts.
