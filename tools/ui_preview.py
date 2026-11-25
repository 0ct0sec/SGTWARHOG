#!/usr/bin/env python3
"""Convert firmware-rendered PPM previews to PNG and an offline HTML contact sheet.
Run after warhog_ui_preview OUTPUT_DIR. No image dependencies are needed.
"""
from pathlib import Path
import struct,zlib,sys,html

def convert(path):
    with path.open('rb') as f:
        assert f.readline().strip()==b'P6'
        width,height=map(int,f.readline().split())
        assert f.readline().strip()==b'255'
        pixels=f.read()
    assert len(pixels)==width*height*3
    def chunk(kind, data):
        return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data)&0xffffffff)
    raw=b''.join(b'\0'+pixels[y*width*3:(y+1)*width*3] for y in range(height))
    out=path.with_suffix('.png')
    out.write_bytes(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',width,height,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(raw,9))+chunk(b'IEND',b''))
    return out

root = Path(sys.argv[1] if len(sys.argv) > 1 else 'output/ui')
frames = {path.stem: convert(path) for path in sorted(root.glob('*.ppm'))}
daylight = {path.stem: convert(path) for path in sorted((root/'daylight').glob('*.ppm'))}
assert frames, 'run ui_preview first'

def figure(path, label):
    src = html.escape(path.relative_to(root).as_posix(), quote=True)
    if path.stem == 'porkchop-walk':
        art = (f'<div class="walk" role="img" aria-label="{label} walking animation" '
               f'style="background-image:url(&quot;{src}&quot;)"></div>')
    else:
        art = f'<img alt="{label} {html.escape(path.stem)}" src="{src}">'
    return f'<figure><figcaption>{label}</figcaption>{art}</figure>'

sections = []
first = ['survey', 'avatar', 'journal', 'settings', 'display',
         'porkchop-walk', 'porkchop-cosmetics', 'porkchop-atlas']
available = frames.keys() | daylight.keys()
for name in [entry for entry in first if entry in available] + sorted(available - set(first)):
    pair = ''.join(figure(images[name], label) for label, images in
                   [('Classic', frames), ('Daylight', daylight)] if name in images)
    layout = 'sheet' if name in ('porkchop-atlas', 'porkchop-cosmetics') else 'pair'
    sections.append(f'<section><h2>{html.escape(name.replace("-", " "))}</h2><div class="{layout}">{pair}</div></section>')

style = """
body{background:#f0f3f5;color:#172e40;font:16px system-ui,sans-serif;margin:2rem auto;padding:0 1rem;max-width:1020px}
h1{font-size:1.6rem}h2{font-size:1.1rem;text-transform:capitalize}section{margin:2rem 0}
.pair,.sheet{display:flex;gap:1rem;flex-wrap:wrap}figure{margin:0;flex:1 1 300px}
.sheet figure{flex-basis:100%}.sheet img{width:auto;max-width:100%}
figcaption{color:#364f61;margin:.4rem 0}img{display:block;width:100%;height:auto;image-rendering:pixelated}
.walk{height:96px;width:144px;background-size:1728px 96px;
image-rendering:pixelated;animation:walk .96s steps(12) infinite}@keyframes walk{to{background-position:-1728px 0}}
@media(prefers-reduced-motion:reduce){.walk{animation:none}}
"""
page = ('<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width">'
        f'<title>WARHOG display comparison</title><style>{style}</style><main><h1>WARHOG display comparison</h1>'
        '<p>Native 320 &times; 240 firmware frames with synthetic telemetry. Screen brightness depends on the device backlight.</p>'
        + ''.join(sections) + '</main></html>')
(root/'index.html').write_text(page, encoding='utf-8')
print(root/'index.html')
