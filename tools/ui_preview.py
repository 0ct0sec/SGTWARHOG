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

dir=Path(sys.argv[1] if len(sys.argv)>1 else 'output/ui')
files=[convert(path) for path in sorted(dir.glob('*.ppm'))]
assert files, 'run ui_preview first'
body=''.join(f'<figure><figcaption>{html.escape(p.stem)}</figcaption><img src="{p.name}"></figure>' for p in files if p.stem!='porkchop-walk')
(dir/'index.html').write_text('''<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width"><title>SGT.WARHOG native UI evidence</title><style>body{background:#10070b;color:#ff2552;font:14px monospace;margin:32px}h1{font-size:22px}main{display:flex;gap:24px;flex-wrap:wrap}figure{margin:0}figcaption{padding:8px 0;text-transform:uppercase}img{image-rendering:pixelated;border:1px solid #81203a;max-width:100%;width:640px}#walk{height:192px;width:288px;background-image:url(porkchop-walk.png);background-size:3456px 192px;image-rendering:pixelated;animation:walk 0.96s steps(12) infinite}@keyframes walk{to{background-position:-3456px 0}}@media(prefers-reduced-motion:reduce){#walk{animation:none}}</style><h1>SGT.WARHOG / native 320 x 240</h1><p>Frames rendered by the compiled firmware C++ renderer. Demo telemetry is synthetic. This is host visual evidence, not panel or touch acceptance.</p><div id="walk" role="img" aria-label="Exact M5PORKCHOP walk renderer, twelve frames"></div><main>'''+body+'</main></html>',encoding='utf-8')
print(dir/'index.html')
