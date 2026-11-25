#include "warhog/ui.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// M5PORKCHOP's latest authored character and animations, without hardware state.
// The donor function bodies are included unchanged. See PROVENANCE.md / MIT.
namespace warhog::ui::porkchop {
class M5Canvas {
    Canvas& target;
    int dx, dy, size=3;
    uint16_t color;
public:
    M5Canvas(Canvas& c,int x,int y):target(c),dx(x),dy(y),color(c.palette().pig.body) {}
    void setTextDatum(int) {}
    void setTextSize(int s) { size=s; }
    void setTextColor(uint16_t c) { color=c; }
    void fillRect(int x,int y,int w,int h,uint16_t c) { target.fillRect(x+dx,y+dy,w,h,c); }
    void drawChar(char ch,int x,int y) { char s[]={ch,0}; target.text(x+dx,y+dy,s,color,size); }
    void drawString(const char* s,int x,int y) { target.text(x+dx,y+dy,s,color,size); }
};
static constexpr int top_left=0, PX=3;
static uint32_t renderNow=0;
static uint32_t millis() { return renderNow; }
static uint32_t esp_random() { return renderNow*1664525u+1013904223u; }
static uint16_t foreground=Pink;
static uint16_t background=Black;
static uint16_t getDrawColor() { return foreground; }
static uint16_t getBGColor() { return background; }
static bool jumpActive=false,attackHopActive=false,attackShakeActive=false,attackShakeStrong=false;
static bool facingRight=true,grassMoving=false,grassDirection=false,pendingGrassStart=false;
static bool transitioning=false,spinActive=false,perkUpActive=false,flinchActive=false,pawScratchActive=false;
static bool earTwitchActive=false,tailWiggleActive=false,treeColliding=false,wasTreeColliding=false;
static uint32_t jumpStartTime=0,attackHopStartTime=0,attackShakeRefreshTime=0,spinStart=0;
static uint32_t perkUpStart=0,flinchStart=0,pawScratchStart=0,tailWiggleStart=0;
static uint8_t attackHopIndex=0,attackHopTotal=0,sniffFrame=0;
static int16_t attackHopOriginX=0,attackHopTargets[5]{},treeScrollOffset=0,treeCollisionShake=0;
static int currentX=0,transitionToX=0,transitionFromX=0;
static constexpr int JUMP_DURATION_MS=400,JUMP_HEIGHT=8,ATTACK_HOP_MS=250,ATTACK_HOP_HEIGHT=10;
static constexpr int SPIN_DURATION_MS=600,SPIN_FLIPS=4,PERK_UP_DURATION_MS=200,PERK_UP_HEIGHT=3,TAIL_WIGGLE_DURATION_MS=800;
enum class TreePhase { HIDDEN,ALIVE,GROWING };
static TreePhase treePhase=TreePhase::HIDDEN;
static struct { int16_t baseX=0; uint8_t crownRadius=0; } treeTrunk;
namespace SFX { enum { OINK_GRUNT }; static void play(int) {} }
namespace Display {
static bool isShaking() { return false; }
static float getShakeDecay() { return 0; }
static uint8_t getShakeIntensity() { return 0; }
}
struct GrassBlade { uint8_t height; int8_t lean; uint8_t width; };
static constexpr int GRASS_BLADE_COUNT=30,GRASS_STRIDE=8;
static GrassBlade grassBlades[GRASS_BLADE_COUNT]{};
static int16_t grassOffset=0;
static bool scene=false;
struct Avatar {
    static void updateStars() {}
    static void drawStars(M5Canvas&) {}
    static void drawTree(M5Canvas&) {}
    static void drawWaveRipples(M5Canvas&,bool,int,int) {}
    static void updateAndDrawSparkles(M5Canvas&) {}
    static void updateGrass() {}
    static void drawGrass(M5Canvas&);
    static void drawFrame(M5Canvas&,const char**,uint8_t,bool,bool,bool);
};
#include "donor/porkchop_renderer.inc"
// Grass is the unchanged donor geometry/ambient wind/bending portion. Dust and
// fruit simulation are deliberately outside this survey companion's state.
#define drawGrass drawGrassNative
struct GrassRenderer { static void drawGrassNative(M5Canvas&); static void updateGrass() {} };
#define Avatar GrassRenderer
#include "donor/porkchop_grass.inc"
#undef Avatar
#undef drawGrass
void Avatar::drawGrass(M5Canvas& c) { if (scene) GrassRenderer::drawGrassNative(c); }
static const char** frameFor(uint8_t mood,bool right) {
    const char** r[]={AVATAR_NEUTRAL_R,AVATAR_HAPPY_R,AVATAR_EXCITED_R,AVATAR_HUNTING_R,AVATAR_SLEEPY_R,AVATAR_SAD_R,AVATAR_ANGRY_R};
    const char** l[]={AVATAR_NEUTRAL_L,AVATAR_HAPPY_L,AVATAR_EXCITED_L,AVATAR_HUNTING_L,AVATAR_SLEEPY_L,AVATAR_SAD_L,AVATAR_ANGRY_L};
    const unsigned index=mood<7?static_cast<unsigned>(mood):6u; return right?r[index]:l[index];
}
static void prepare(const Palette& palette,uint32_t now,bool right,bool walking,bool reducedMotion,uint8_t cosmetic) {
    renderNow=reducedMotion?0:now;
    facingRight=right;
    grassMoving=walking&&!reducedMotion;
    grassDirection=!right;
    currentX=0;
    earTwitchActive=!reducedMotion&&(now%9700u)>=9620u;
    sniffFrame=static_cast<uint8_t>((renderNow/100u)%3u);
    background = palette.background;
    const auto& pig = palette.pig;
    switch (cosmetic) {
        case 1: foreground = pig.rose; break;
        case 2: foreground = pig.ice; break;
        case 3: foreground = pig.gold; break;
        case 5: {
            const uint16_t hues[] = {pig.body, pig.rose, pig.gold, pig.green, pig.ice, pig.violet};
            foreground = hues[(renderNow / 360u) % 6u];
            break;
        }
        default: foreground = pig.body; break;
    }
}
}
namespace warhog::ui {
void drawPig(Canvas& c,int x,int y,uint32_t now,uint8_t mood,bool right,bool walking,uint8_t cosmetic,bool reducedMotion) {
    using namespace porkchop;
    prepare(c.palette(),now,right,walking,reducedMotion,cosmetic);
    scene=false;
    M5Canvas target(c,x,y-40);
    const bool blink=!reducedMotion&&mood!=4&&(now%5300u)>=5267u;
    const bool sniff=!reducedMotion&&walking&&(now%4000u)<600u;
    Avatar::drawFrame(target,frameFor(mood,right),3,blink,right,sniff);
    const auto ink = c.palette().pig.body;
    if(cosmetic==4) { c.fillRect(x+27,y-3,54,6,ink); c.fillRect(x+36,y-15,36,12,ink); }
    if(cosmetic>=6) for(int i=0;i<3;++i) {
        const int sx=x+30+i*24,sy=y-9-(i==1?6:0);
        c.fillRect(sx,sy-3,3,9,ink); c.fillRect(sx-3,sy,9,3,ink);
    }
    if(cosmetic==7) { c.drawLine(x-9,y+30,x-18,y+18,ink); c.drawLine(x+114,y+30,x+123,y+18,ink); }
}
void drawPorkchopGrass(Canvas& c,uint32_t now,bool walking,bool reducedMotion) {
    using namespace porkchop;
    prepare(c.palette(),now,true,walking,reducedMotion,0);
    currentX=66;
    for(int i=0;i<GRASS_BLADE_COUNT;++i) grassBlades[i]={static_cast<uint8_t>(6+(i*7)%15),static_cast<int8_t>((i*5)%7-3),2};
    grassOffset=walking&&!reducedMotion?-static_cast<int16_t>((now/50u)%8u):0;
    M5Canvas target(c,40,38);
    GrassRenderer::drawGrassNative(target);
}
}
