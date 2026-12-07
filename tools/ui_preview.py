#!/usr/bin/env python3
"""Convert firmware-rendered PPM previews to PNG and an offline HTML contact sheet.
Run after warhog_ui_preview OUTPUT_DIR, and after sarge_preview OUTPUT_DIR for the
companion's contact sheets and animated reels. No image dependencies are needed.
"""
import html
import os
from pathlib import Path
import struct
import sys
import tempfile
from urllib.parse import quote
import zlib

PNG_SIGNATURE = b'\x89PNG\r\n\x1a\n'


def chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


def compressed_rows(pixels, stride):
    # A zero filter byte starts each PNG scanline.
    rows = (b'\0' + pixels[start:start + stride] for start in range(0, len(pixels), stride))
    return zlib.compress(b''.join(rows), 9)


def convert(path):
    with path.open('rb') as f:
        if f.readline().strip() != b'P6':
            raise ValueError(f'{path}: expected a binary PPM frame')
        width, height = map(int, f.readline().split())
        if width <= 0 or height <= 0 or f.readline().strip() != b'255':
            raise ValueError(f'{path}: invalid dimensions or PPM colour depth')
        pixels = f.read()
    if len(pixels) != width * height * 3:
        raise ValueError(f'{path}: RGB data length does not match the frame dimensions')
    header = struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0)
    out = path.with_suffix('.png')
    out.write_bytes(PNG_SIGNATURE + chunk(b'IHDR', header) +
                    chunk(b'IDAT', compressed_rows(pixels, width * 3)) + chunk(b'IEND', b''))
    return out


def animate(path):
    """Turn a reel of palette-indexed firmware frames into an animated PNG."""
    out = path.with_suffix('.png')
    with path.open('rb') as f, tempfile.TemporaryDirectory(dir=out.parent) as temp:
        fields = f.readline().split()
        if len(fields) != 6 or fields[0] != b'WARHOGREEL':
            raise ValueError(f'{path}: invalid reel header')
        width, height, count, frame_ms, colours = map(int, fields[1:])
        if min(width, height, count) < 1 or not 1 <= colours <= 256 or not 0 <= frame_ms <= 65535:
            raise ValueError(f'{path}: invalid reel dimensions, frame count, timing or palette size')
        palette = f.read(colours * 3)
        size = width * height
        if len(palette) != colours * 3 or os.fstat(f.fileno()).st_size - f.tell() != size * count:
            raise ValueError(f'{path}: reel length does not match its header')

        # A long reel can be tens of megabytes. Publish it only after every frame is encoded.
        staged = Path(temp) / out.name
        with staged.open('wb') as png:
            header = struct.pack('>IIBBBBB', width, height, 8, 3, 0, 0, 0)
            png.write(PNG_SIGNATURE + chunk(b'IHDR', header) + chunk(b'PLTE', palette) +
                      chunk(b'acTL', struct.pack('>II', count, 0)))
            sequence = 0
            for index in range(count):
                frame = f.read(size)
                if len(frame) != size:
                    raise ValueError(f'{path}: incomplete reel frame')
                if colours < 256 and max(frame) >= colours:
                    raise ValueError(f'{path}: frame refers to a colour outside the palette')
                control = struct.pack('>IIIIIHHBB', sequence, width, height, 0, 0, frame_ms, 1000, 0, 0)
                png.write(chunk(b'fcTL', control))
                sequence += 1
                data = compressed_rows(frame, width)
                if index == 0:
                    png.write(chunk(b'IDAT', data))
                else:
                    png.write(chunk(b'fdAT', struct.pack('>I', sequence) + data))
                    sequence += 1
            png.write(chunk(b'IEND', b''))
        staged.replace(out)
    path.unlink()
    return out


def gallery_images(directory):
    images = {path.stem: convert(path) for path in sorted(directory.glob('*.ppm'))}
    for path in sorted(directory.glob('reel-*.idx')):
        animate(path)
    # Include newly converted reels and those saved by an earlier run.
    images.update((path.stem, path) for path in directory.glob('reel-*.png'))
    # Pair a boot reel only with a still from the same colour scheme.
    boot_stills = [name for name in images if name.startswith('boot-')]
    replays = {name: images.pop('reel-' + name) for name in boot_stills if 'reel-' + name in images}
    return images, replays


root = Path(sys.argv[1] if len(sys.argv) > 1 else 'output/ui')
frames, classic_replays = gallery_images(root)
daylight, daylight_replays = gallery_images(root / 'daylight')
if not (frames or daylight):
    sys.exit(f'{root}: no preview frames found; run a host preview first')

def figure(path, label, title, replay=None):
    src = quote(path.relative_to(root).as_posix())
    description = html.escape(f'{title}, {label}')
    # Reserve the actual frame or contact-sheet size while a lazy image is off screen.
    # This keeps fragment links on their target as the surrounding screenshots load.
    with path.open('rb') as image:
        image.seek(16)
        width, height = struct.unpack('>II', image.read(8))
    img = (f'<img alt="{description}" src="{src}" width="{width}" height="{height}" '
           'loading="lazy">')
    if replay:
        animation = quote(replay.relative_to(root).as_posix())
        art = (f'<picture><source media="(prefers-reduced-motion: no-preference)" srcset="{animation}">'
               f'{img}</picture>')
    elif path.stem == 'porkchop-walk':
        art = (f'<div class="walk" role="img" aria-label="{description}" '
               f'style="background-image:url(&quot;{src}&quot;)"></div>')
    elif path.stem.startswith('reel-'):
        art = (f'<div class="reel">{img}</div><a class="play-reel" href="{src}" '
               f'aria-label="Open animated reel, {description}">Open animated reel</a>')
    else:
        art = img
    return f'<figure><figcaption>{label}</figcaption>{art}</figure>'

available = frames.keys() | daylight.keys()
groups = {
    'urboarOS startup': ['boot-wardrive', 'boot-spectrum', 'boot-wardrive-fault', 'boot-spectrum-fault', 'urboar-chew'],
    'Main screens': ['survey', 'avatar', 'journal', 'settings'],
    'Battery': ['battery-log', 'battery-held', 'battery-review', 'battery-sd-error'],
    'Survey and journal': ['first-boot', 'survey-quiet', 'survey-dr', 'survey-notice', 'survey-working', 'paused', 'syncing',
                           'survey-unchanged', 'survey-ascended',
                           'survey-sd-error', 'survey-radio-error', 'survey-retrying',
                           'journal-notice', 'journal-loading', 'journal-exporting', 'journal-radio-offline',
                           'journal-max-counters', 'journal-unavailable-counts', 'journal-no-sd'],
    'Vision': ['vision-targets', 'vision-targets-page-two', 'vision-targets-return', 'vision-targets-empty', 'vision-targets-opening',
               'vision-rad', 'vision-rad-faint', 'vision-rad-old-lock',
               'vision-rad-no-pose', 'vision-thru', 'vision-thru-held', 'vision-thru-out-of-view',
               'vision-iq-waiting', 'vision-iq-rad', 'vision-iq-thru',
               'vision-both-waiting', 'vision-both-rad', 'vision-both-raw-rad', 'vision-both-thru', 'vision-both-lost'],
    # The one way between Wardrive, Vision and Spectrum, from a key in the same corner.
    'Modes': ['modes', 'modes-closed', 'modes-targets', 'modes-vision', 'modes-spectrum'],
    # What the operator is asked before something ends: the same sheet over four pages.
    'Questions': ['ask-spectrum', 'ask-spectrum-held', 'ask-vision', 'config-discard', 'wifi-forget'],
    # Rendered by sarge_preview into the same directory. Each routine was requested for its sheet.
    'Sarge in motion': ['reel-recon', 'reel-warhog'],
    'Sarge, frame by frame': ['sarge-enter', 'sarge-stroll', 'sarge-find', 'sarge-find-near', 'sarge-find-faint',
                              'sarge-poke', 'sarge-poke-beside', 'sarge-peek',
                              'sarge-close-up', 'sarge-trip', 'sarge-far', 'sarge-wrap', 'sarge-moonwalk',
                              'sarge-salute', 'sarge-tail-chase', 'sarge-dig', 'sarge-glitch', 'sarge-listen',
                              'sarge-drill', 'sarge-stargaze', 'sarge-weary',
                              'sarge-cheer', 'sarge-walk', 'sarge-gallop', 'sarge-doze', 'sarge-dream',
                              'sarge-talk', 'sarge-talk-wide', 'sarge-beats', 'sarge-shout', 'sarge-looks',
                              'sarge-country-board', 'sarge-country-meadow', 'sarge-country-road',
                              'sarge-country-waste'],
    'Companion': ['field-care', 'field-care-hunt', 'field-care-hunt-full-tin', 'field-care-hunt-clue', 'field-care-hunt-retry',
                  'field-care-learned', 'field-care-tricks',
                  'field-care-practice-ready', 'field-care-practice', 'field-care-tin', 'field-care-snack',
                  'field-care-low-energy', 'field-care-save-failed', 'field-care-scritch',
                  'field-care-unavailable', 'field-care-recovery',
                  'achievements', 'achievements-page-two', 'award-earned', 'award-locked',
                  'rebirth', 'avatar-resting', 'avatar-reduced-motion', 'avatar-sd-unavailable', 'avatar-no-sd',
                  'porkchop-walk', 'porkchop-cosmetics', 'porkchop-atlas'],
    'Settings': ['comms-add-wifi', 'comms-time-sync', 'comms-config-error', 'config-editor', 'display',
                 'display-minimum', 'display-maximum', 'wigle-edit',
                 'settings-sync-error', 'config-dirty', 'config-saving', 'config-save-failure'],
    'Wi-Fi profiles': ['wifi-profiles', 'wifi-empty', 'wifi-full', 'wifi-kept', 'wifi-add', 'wifi-add-invalid',
                       'wifi-edit', 'wifi-qr'],
    'Keyboard': ['keyboard-ssid', 'keyboard-upper', 'keyboard-symbols', 'keyboard-password-masked',
                 'keyboard-password-shown', 'keyboard-api-name-symbols', 'keyboard-api-token', 'keyboard-full'],
    # Rendered by spectrum_preview into the same directory.
    'Spectrum': ['spectrum-waiting', 'spectrum-trace', 'spectrum-live-marker', 'spectrum-sweep-partial',
                 'spectrum-sweep-paused', 'spectrum-sweep-24g', 'spectrum-sweep-5g',
                 'spectrum-isometric', 'spectrum-frozen', 'spectrum-history-marker', 'spectrum-history-peak',
                 'spectrum-armed', 'spectrum-retrying', 'spectrum-triggered', 'spectrum-status',
                 'spectrum-controls', 'spectrum-controls-fixed', 'spectrum-controls-status'],
}
groups['Additional frames'] = sorted(available.difference(*groups.values()))
page_titles = {'survey': 'Recon', 'avatar': 'Warhog', 'journal': 'AAR log', 'settings': 'Comms',
               'survey-dr': 'Recon with dead reckoning',
               'battery-held': 'Last battery reading after a missed sample',
               'vision-targets-return': 'Return to the plot from another target page',
               'urboar-chew': 'Five chewing poses', 'boot-wardrive': 'Wardrive', 'boot-spectrum': 'Spectrum',
               'boot-wardrive-fault': 'Journal offline', 'boot-spectrum-fault': 'Receiver initialization failed'}

def comparison(name):
    title = page_titles.get(name, name.replace('-', ' '))
    schemes = [('Classic', frames, classic_replays), ('Daylight', daylight, daylight_replays)]
    pair = ''.join(figure(images[name], label, title, replays.get(name))
                   for label, images, replays in schemes if name in images)
    layout = 'sheet' if name in ('porkchop-atlas', 'porkchop-cosmetics') or name.startswith('sarge-') else 'pair'
    # Keep IDs whitespace-free, then encode their literal percent signs in fragment links.
    anchor = 'frame-' + quote(name, safe='')
    return (f'<article id="{anchor}"><h3><a href="#{quote(anchor)}">{html.escape(title)}</a></h3>'
            f'<div class="{layout}">{pair}</div></article>')

sections, links = [], []
for title, names in groups.items():
    content = ''.join(comparison(name) for name in names if name in available)
    if content:
        anchor = title.lower().replace(' ', '-')
        sections.append(f'<section id="{anchor}"><header><h2>{title}</h2>'
                        f'<a class="back" href="#sections">All sections</a></header>{content}</section>')
        links.append(f'<li><a href="#{anchor}">{title}</a></li>')

style = """
*{box-sizing:border-box}
body{background:#faf8ef;color:#102c31;font:1rem/1.5 system-ui,sans-serif;margin:2rem auto;padding:0 1rem;max-width:82rem}
h1,h2,h3,p{margin:0}h1{font-size:1.8rem;line-height:1.2}h2{font-size:1.3rem}h3{font-size:1rem;text-transform:capitalize}
.intro p{max-width:73ch;margin:.65rem 0 1.5rem;color:#314c4a}
a{color:#104c4a;text-underline-offset:.2em}a:focus-visible{outline:2px solid #942452;outline-offset:3px}
.skip{position:absolute;left:1rem;top:.5rem;transform:translateY(-200%);background:#faf8ef;padding:.4rem;z-index:2}
.skip:focus{transform:none}
nav{padding:.75rem 1rem;background:#efeee1;border:1px solid #aeb9af;border-radius:.3rem;scroll-margin-top:.5rem}
nav h2{font-size:1rem}nav ul{display:flex;flex-wrap:wrap;gap:.125rem 1rem;list-style:none;padding:0;margin:.35rem 0 0}
nav a,.back{display:inline-block;padding:.25rem 0}main{min-width:0}section{margin-bottom:2.5rem}
section header{display:flex;align-items:center;justify-content:space-between;gap:1rem;border-bottom:1px solid #899b92;
    background:#faf8ef;padding:.55rem 0}section header h2{min-width:0}
.back{flex:none;font-size:.875rem}article{margin:1.3rem 0 2rem}h3 a{color:inherit;text-decoration:none}
h3 a:hover,h3 a:focus-visible{text-decoration:underline}article:target h3 a{color:#942452;text-decoration:underline}
.pair,.sheet{display:flex;gap:.75rem 1.25rem;flex-wrap:wrap}figure{margin:0;max-width:100%}
.sheet figure{flex-basis:100%}
figcaption{color:#314c4a;font-size:.9rem;margin:.25rem 0}img{display:block;max-width:100%;height:auto;image-rendering:pixelated}
.reel img{width:640px}.play-reel{display:none}
.walk{height:96px;width:144px;background-size:1728px 96px;
image-rendering:pixelated;animation:walk .96s steps(12) infinite}@keyframes walk{to{background-position:-1728px 0}}
@media(min-width:62rem){.gallery{display:grid;grid-template-columns:13rem minmax(0,1fr);gap:2rem}
    nav{align-self:start;position:sticky;top:.75rem;max-height:calc(100vh - 1.5rem);overflow:auto}
    nav ul{display:block}nav a{display:block}.back{display:none}}
@media(max-width:61.999rem){nav{margin-bottom:1rem}
    section header{position:sticky;top:0;z-index:1}article{scroll-margin-top:4.5rem}}
@media(prefers-reduced-motion:reduce){.walk{animation:none}.reel{display:none}.play-reel{display:inline-block}}
"""
page = ('<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width">'
        f'<title>SGT. WARHOG display comparison</title><style>{style}</style><a class="skip" href="#previews">Skip to previews</a>'
        '<header class="intro"><h1>SGT. WARHOG display comparison</h1>'
        '<p>Native 320 &times; 240 firmware frames with synthetic telemetry. Screen brightness depends on the device backlight. '
        'The companion is in motion, so what he is doing in a page frame is incidental. The reels and frame-by-frame sheets '
        'show routines that were requested for the preview.</p></header><div class="gallery">'
        + '<nav id="sections" aria-labelledby="sections-heading"><h2 id="sections-heading">Sections</h2><ul>'
        + ''.join(links) + '</ul></nav><main id="previews">' + ''.join(sections) + '</main></div></html>')
(root/'index.html').write_text(page, encoding='utf-8')
print(root/'index.html')
