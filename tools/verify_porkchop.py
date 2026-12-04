#!/usr/bin/env python3
"""Compare the actual latest local M5PORKCHOP source against the portable pig.

The reference compiles donor drawFrame/drawFilledPigLine and original frames,
using an independent per-pixel glyph adapter with the donor font. It does not
compile the port's copied function include as its reference. No donor writes.

The donor checkout has to be at the pinned revision. To check against a newer
checkout without touching it, extract the pinned files and pass that directory:
  git -C DONOR archive REVISION src/piglet/avatar.cpp src/piglet/avatar.h \
      src/ui/display.cpp | tar -x -C PINNED
Copy LICENSE and the font named in donor/provenance.json from the donor
working tree to the same relative paths. The pinned Windows license has CRLF.
"""
from pathlib import Path
import hashlib,json,os,subprocess,sys,tempfile
root=Path(__file__).resolve().parents[1]
component=root/'components/warhog_ui'
donor=Path(sys.argv[1]) if len(sys.argv)>1 else Path(r'C:\src\m5porkchop' if os.name=='nt' else '/mnt/c/src/m5porkchop')
manifest=json.loads((component/'donor/provenance.json').read_text())
for rel,digest in manifest['files'].items():
    assert hashlib.sha256((donor/rel).read_bytes()).hexdigest()==digest, f'Donor changed: {rel}'
for rel,digest in manifest['port_files'].items():
    assert hashlib.sha256((component/rel).read_bytes()).hexdigest()==digest, f'Port changed: {rel}'
s=(donor/'src/piglet/avatar.cpp').read_text(encoding='utf-8-sig')
def section(a,b): return s[s.index(a):s.index(b)]
raw=section('static void drawFilledPigLine(', '// Grass animation state')+section('const char* AVATAR_NEUTRAL_R[]', 'void Avatar::init()')+section('void Avatar::drawFrame(', 'void Avatar::setGrassMoving(')
assert raw==(component/'donor/porkchop_renderer.inc').read_text(), 'Copied source no longer byte-for-byte donor text'
renderer = component / 'src/companion/porkchop.cpp'
source = renderer.read_text()
# The companion's posed sprite needs the port's own adapter. The reference draws the donor path only.
posed=(source.index('// --- posed sprite begin ---'),source.index('// --- posed sprite end ---'))
source=source[:posed[0]]+source[posed[1]:]
source=source.replace('namespace warhog::ui::porkchop','namespace warhog::ui::reference')
start=source.index('class M5Canvas {')
end=source.index('static constexpr int top_left',start)
source=source[:start]+r'''
#define PROGMEM
#include "reference_font.h"
class M5Canvas {
    Canvas& target;
    int dx,dy,size=3;
    uint16_t color=Pink;
public:
    M5Canvas(Canvas& c,int x,int y):target(c),dx(x),dy(y) {}
    void setTextDatum(int) {}
    void setTextSize(int s) { size=s; }
    void setTextColor(uint16_t c) { color=c; }
    void fillRect(int x,int y,int w,int h,uint16_t c) {
        for(int py=y;py<y+h;++py) for(int px=x;px<x+w;++px) target.drawPixel(px+dx,py+dy,c);
    }
    void drawChar(char ch,int x,int y) {
        const auto c=static_cast<unsigned char>(ch);
        for(int gy=0;gy<8*size;++gy) for(int gx=0;gx<5*size;++gx)
            if(font[c*5+gx/size]&(1u<<(gy/size))) target.drawPixel(x+gx+dx,y+gy+dy,color);
    }
    void drawString(const char* s,int x,int y) { for(int i=0;s[i];++i) drawChar(s[i],x+i*6*size,y); }
};
''' +source[end:]
source=source.replace('#include "porkchop_renderer.inc"','#include "reference.inc"')
source=source.replace('using namespace porkchop;','using namespace reference;')
source=source.replace('void drawPig(Canvas&','void drawPigReference(Canvas&')
source=source.replace('void drawPorkchopGrass(Canvas&','void drawPorkchopGrassReference(Canvas&')
comparison=r'''
#include "warhog/canvas.hpp"
#include "warhog/sarge.hpp"
#include <array>
#include <cstdio>
#include <algorithm>
namespace warhog::ui { void drawPigReference(Canvas&,int,int,uint32_t,uint8_t,bool,bool,uint8_t,bool); }
int main() {
 using namespace warhog::ui;
 std::array<uint16_t,Width*Height> actual{},expected{},background{};
 for(int y=0;y<Height;++y) for(int x=0;x<Width;++x) background[y*Width+x]=static_cast<uint16_t>(((x/4)*271)^((y/4)*31));
 Canvas a(actual.data()),e(expected.data());
 unsigned cases=0;
 for(uint32_t t:{0u,80u,160u,240u,400u,1500u,2100u,5280u,9650u}) for(int x:{-20,106,270})
 for(uint8_t mood=0;mood<7;++mood) for(bool right:{false,true}) for(bool walking:{false,true}) for(bool still:{false,true}) {
    actual=background; expected=background;
    drawPig(a,x,78,t,mood,right,walking,0,still);
    drawPigReference(e,x,78,t,mood,right,walking,0,still);
    auto diff=std::mismatch(actual.begin(),actual.end(),expected.begin());
    if(diff.first!=actual.end()) {
       std::fprintf(stderr,"Donor parity failure: time=%u x=%d mood=%u right=%d walk=%d still=%d pixel=%td\n",t,x,mood,right,walking,still,diff.first-actual.begin());
       return 1;
    }
    ++cases;
 }
 std::printf("M5PORKCHOP donor parity passed: %u poses, every RGB565 pixel equal.\n",cases);
}
'''
with tempfile.TemporaryDirectory(prefix='warhog-porkchop-parity-') as tmp:
    tmp=Path(tmp)
    (tmp/'reference.inc').write_text(raw)
    (tmp/'reference_font.h').write_bytes((donor/manifest['font']).read_bytes())
    (tmp/'reference.cpp').write_text(source)
    (tmp/'compare.cpp').write_text(comparison)
    exe=tmp/('parity.exe' if os.name=='nt' else 'parity')
    subprocess.run([
        'g++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Wpedantic', '-Werror',
        '-I' + str(component / 'include'), '-I' + str(root / 'components/warhog_core/include'),
        '-I' + str(component / 'donor'), '-I' + str(tmp),
        str(component / 'src/graphics/canvas.cpp'), str(renderer),
        str(tmp / 'reference.cpp'), str(tmp / 'compare.cpp'), '-o', str(exe),
    ], check=True)
    subprocess.run([str(exe)],check=True)
