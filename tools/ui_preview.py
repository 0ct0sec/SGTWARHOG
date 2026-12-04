#!/usr/bin/env python3
"""Convert firmware-rendered PPM previews to PNG and an offline HTML contact sheet.
Run after warhog_ui_preview OUTPUT_DIR, and after sarge_preview OUTPUT_DIR for the
companion's contact sheets and animated reels. No image dependencies are needed.
"""
from pathlib import Path
import struct,zlib,sys,html

def chunk(kind, data):
    return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data)&0xffffffff)

def convert(path):
    with path.open('rb') as f:
        assert f.readline().strip()==b'P6'
        width,height=map(int,f.readline().split())
        assert f.readline().strip()==b'255'
        pixels=f.read()
    assert len(pixels)==width*height*3
    raw=b''.join(b'\0'+pixels[y*width*3:(y+1)*width*3] for y in range(height))
    out=path.with_suffix('.png')
    out.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',width,height,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(raw,9))+chunk(b'IEND',b''))
    return out

def animate(path):
    """Turn a reel of palette-indexed firmware frames into an animated PNG."""
    with path.open('rb') as f:
        magic,width,height,count,frame_ms,colours=f.readline().split()
        assert magic==b'WARHOGREEL'
        width,height,count,frame_ms,colours=map(int,(width,height,count,frame_ms,colours))
        palette=f.read(colours*3)
        frames=f.read()
    size=width*height
    assert len(palette)==colours*3 and len(frames)==size*count
    parts=[b'\x89PNG\r\n\x1a\n',chunk(b'IHDR',struct.pack('>IIBBBBB',width,height,8,3,0,0,0)),
           chunk(b'PLTE',palette),chunk(b'acTL',struct.pack('>II',count,0))]
    sequence=0
    for index in range(count):
        frame=frames[index*size:(index+1)*size]
        data=zlib.compress(b''.join(b'\0'+frame[y*width:(y+1)*width] for y in range(height)),9)
        parts.append(chunk(b'fcTL',struct.pack('>IIIIIHHBB',sequence,width,height,0,0,frame_ms,1000,0,0)))
        sequence+=1
        if index==0:
            parts.append(chunk(b'IDAT',data))
        else:
            parts.append(chunk(b'fdAT',struct.pack('>I',sequence)+data))
            sequence+=1
    parts.append(chunk(b'IEND',b''))
    out=path.with_suffix('.png')
    out.write_bytes(b''.join(parts))
    path.unlink()
    return out

root = Path(sys.argv[1] if len(sys.argv) > 1 else 'output/ui')
frames = {path.stem: convert(path) for path in sorted(root.glob('*.ppm'))}
daylight = {path.stem: convert(path) for path in sorted((root/'daylight').glob('*.ppm'))}
frames.update({path.stem: animate(path) for path in sorted(root.glob('reel-*.idx'))})
daylight.update({path.stem: animate(path) for path in sorted((root/'daylight').glob('reel-*.idx'))})
# Reels converted on an earlier run stay in the gallery.
frames.update({path.stem: path for path in sorted(root.glob('reel-*.png'))})
daylight.update({path.stem: path for path in sorted((root/'daylight').glob('reel-*.png'))})
assert frames, 'run ui_preview first'

def figure(path, label, replay=None):
    src = html.escape(path.relative_to(root).as_posix(), quote=True)
    if replay:
        animation = html.escape(replay.relative_to(root).as_posix(), quote=True)
        art = (f'<picture><source media="(prefers-reduced-motion: no-preference)" srcset="{animation}">'
               f'<img alt="{label} {html.escape(path.stem)} startup" src="{src}" loading="lazy"></picture>')
    elif path.stem == 'porkchop-walk':
        art = (f'<div class="walk" role="img" aria-label="{label} walking animation" '
               f'style="background-image:url(&quot;{src}&quot;)"></div>')
    elif path.stem.startswith('reel-'):
        art = f'<img class="reel" alt="{label} {html.escape(path.stem)}, animated" src="{src}" loading="lazy">'
    else:
        art = f'<img alt="{label} {html.escape(path.stem)}" src="{src}" loading="lazy">'
    return f'<figure><figcaption>{label}</figcaption>{art}</figure>'

available = frames.keys() | daylight.keys()
groups = {
    'urboarOS startup': ['boot-wardrive', 'boot-spectrum', 'boot-wardrive-fault', 'boot-spectrum-fault', 'urboar-chew'],
    'Main screens': ['survey', 'avatar', 'journal', 'settings'],
    'Battery': ['battery-log', 'battery-review'],
    'Survey and journal': ['first-boot', 'survey-quiet', 'survey-notice', 'survey-working', 'paused', 'syncing',
                           'survey-unchanged', 'survey-ascended',
                           'survey-sd-error', 'survey-radio-error', 'survey-retrying',
                           'journal-notice', 'journal-loading', 'journal-exporting',
                           'journal-max-counters', 'journal-unavailable-counts', 'journal-no-sd'],
    'Vision': ['vision-targets', 'vision-targets-empty', 'vision-rad', 'vision-rad-old-lock',
               'vision-rad-no-pose', 'vision-thru', 'vision-thru-out-of-view',
               'vision-iq-waiting', 'vision-iq-rad', 'vision-iq-thru'],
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
    'Companion': ['field-care', 'field-care-hunt', 'field-care-hunt-clue', 'field-care-hunt-retry',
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
                 'keyboard-password-shown', 'keyboard-api-token', 'keyboard-full'],
    # Rendered by spectrum_preview into the same directory.
    'Spectrum': ['spectrum-waiting', 'spectrum-trace', 'spectrum-live-marker', 'spectrum-sweep-partial',
                 'spectrum-sweep-paused', 'spectrum-sweep-24g', 'spectrum-sweep-5g',
                 'spectrum-isometric', 'spectrum-frozen', 'spectrum-history-marker',
                 'spectrum-armed', 'spectrum-retrying', 'spectrum-triggered', 'spectrum-status',
                 'spectrum-controls', 'spectrum-controls-fixed', 'spectrum-controls-status'],
}
boot_replays = {name[5:]: name for name in available if name.startswith('reel-boot-') and name[5:] in available}
groups['Additional frames'] = sorted(available.difference(boot_replays.values(), *groups.values()))
page_titles = {'survey': 'Recon', 'avatar': 'Warhog', 'journal': 'AAR log', 'settings': 'Comms',
               'urboar-chew': 'Five chewing poses', 'boot-wardrive': 'Wardrive', 'boot-spectrum': 'Spectrum',
               'boot-wardrive-fault': 'Journal offline', 'boot-spectrum-fault': 'Receiver initialization failed'}

def comparison(name):
    pair = ''.join(figure(images[name], label, images.get(boot_replays.get(name))) for label, images in
                   [('Classic', frames), ('Daylight', daylight)] if name in images)
    layout = 'sheet' if name in ('porkchop-atlas', 'porkchop-cosmetics') or name.startswith('sarge-') else 'pair'
    title = page_titles.get(name, name.replace('-', ' '))
    return f'<article><h3>{html.escape(title)}</h3><div class="{layout}">{pair}</div></article>'

sections, links = [], []
for title, names in groups.items():
    content = ''.join(comparison(name) for name in names if name in available)
    if content:
        anchor = title.lower().replace(' ', '-')
        sections.append(f'<section id="{anchor}"><h2>{title}</h2>{content}</section>')
        links.append(f'<a href="#{anchor}">{title}</a>')

style = """
body{background:#f0f3f5;color:#172e40;font:16px system-ui,sans-serif;margin:2rem auto;padding:0 1rem;max-width:66rem}
h1{font-size:1.6rem}h2{font-size:1.4rem}h3{font-size:1rem;text-transform:capitalize;margin-bottom:0}
nav,.pair,.sheet{display:flex;gap:1rem;flex-wrap:wrap}nav a{color:#164a6d}
section{border-top:1px solid #b6c3ca;margin:2rem 0}article{margin:1.25rem 0}figure{margin:0;max-width:100%}
.sheet figure{flex-basis:100%}
figcaption{color:#364f61;margin:.4rem 0}img{display:block;max-width:100%;height:auto;image-rendering:pixelated}
.reel{width:640px;max-width:100%}
.walk{height:96px;width:144px;background-size:1728px 96px;
image-rendering:pixelated;animation:walk .96s steps(12) infinite}@keyframes walk{to{background-position:-1728px 0}}
@media(prefers-reduced-motion:reduce){.walk{animation:none}}
"""
page = ('<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width">'
        f'<title>WARHOG display comparison</title><style>{style}</style><main><h1>WARHOG display comparison</h1>'
        '<p>Native 320 &times; 240 firmware frames with synthetic telemetry. Screen brightness depends on the device backlight. '
        'The companion is in motion, so what he is doing in a page frame is incidental. The reels and frame-by-frame sheets '
        'show routines that were requested for the preview.</p>'
        + '<nav aria-label="Preview sections">' + ''.join(links) + '</nav>'
        + ''.join(sections) + '</main></html>')
(root/'index.html').write_text(page, encoding='utf-8')
print(root/'index.html')
