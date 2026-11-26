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
    // A posed sprite scales the authored pixels about a pivot: cell/3 overall, with the height
    // and width factors in 1/256. Unposed, every call below draws exactly as the donor authored it.
    bool posed=false;
    int pivotX=0, pivotY=0, tall=768, wide=768;
    // Nearest pixel, rounded the same way on both sides of the pivot so neighbours share an edge.
    static int scaled(int value,int factor) {
        const int n=2*value*factor+768, d=1536;
        return n>=0 ? n/d : -((-n+d-1)/d);
    }
    int mapX(int x) const { return dx+scaled(x-pivotX,wide); }
    int mapY(int y) const { return dy+scaled(y-pivotY,tall); }
    void glyph(char ch,int x,int y) {
        const auto code=static_cast<unsigned char>(ch);
        for(int col=0;col<5;++col) {
            const unsigned bits=fontColumn(code,col);
            for(int row=0;row<8;++row) if(bits&(1u<<row)) fillRect(x+col*size,y+row*size,size,size,color);
        }
    }
public:
    M5Canvas(Canvas& c,int x,int y):target(c),dx(x),dy(y),color(c.palette().pig.body) {}
    // Places authored point (px,py) on screen pixel (x,y). stretch is the height in 1/256.
    void pose(int x,int y,int px,int py,int cell,int stretch) {
        posed=true; dx=x; dy=y; pivotX=px; pivotY=py;
        tall=cell*stretch; wide=cell*(256+(256-stretch)*5/8);
    }
    void setTextDatum(int) {}
    void setTextSize(int s) { size=s; }
    void setTextColor(uint16_t c) { color=c; }
    void fillRect(int x,int y,int w,int h,uint16_t c) {
        if(!posed) { target.fillRect(x+dx,y+dy,w,h,c); return; }
        const int x0=mapX(x), y0=mapY(y);
        target.fillRect(x0,y0,mapX(x+w)-x0,mapY(y+h)-y0,c);
    }
    void drawChar(char ch,int x,int y) {
        if(posed) { glyph(ch,x,y); return; }
        char s[]={ch,0}; target.text(x+dx,y+dy,s,color,size);
    }
    void drawString(const char* s,int x,int y) {
        if(posed) { for(int i=0;s[i];++i) glyph(s[i],x+i*6*size,y); return; }
        target.text(x+dx,y+dy,s,color,size);
    }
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
static uint16_t inkFor(const Palette& palette,uint8_t cosmetic,uint32_t hueMs) {
    return restyleInk(palette.pig, cosmetic, hueMs);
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
    foreground = inkFor(palette,cosmetic,renderNow);
}
// Headwear and wings in the donor's coordinates. headY moves what sits on the head.
static void accessories(M5Canvas& pen,uint8_t cosmetic,int headY,uint16_t ink) {
    if(cosmetic==4) { pen.fillRect(27,37+headY,54,6,ink); pen.fillRect(36,25+headY,36,12,ink); }
    if(cosmetic>=6) for(int i=0;i<3;++i) {
        const int sx=30+i*24,sy=31-(i==1?6:0)+headY;
        pen.fillRect(sx,sy-3,3,9,ink); pen.fillRect(sx-3,sy,9,3,ink);
    }
    if(cosmetic==7) for(int i=0;i<4;++i) {
        pen.fillRect(-9-i*3,67-i*3,3,3,ink); pen.fillRect(114+i*3,67-i*3,3,3,ink);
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
    accessories(target,cosmetic,0,c.palette().pig.body);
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
// --- posed sprite begin ---
namespace warhog::ui {
// The companion's own poses. The filled lines come from the donor's drawFilledPigLine, placed
// with its line height, ear drop and tail offset. The legs, stretch and motion are this firmware's.
void drawPigSprite(Canvas& c,const PigSprite& s,uint32_t hueMs) {
    using namespace porkchop;
    constexpr int StartY=40, LineHeight=22, EarDrop=5, CharWidth=18, BellyY=StartY+3*LineHeight+2;
    const auto& palette=c.palette();
    const uint16_t fg=inkFor(palette,s.cosmetic,hueMs), bg=palette.background;
    M5Canvas pen(c,0,0);
    pen.pose(s.x,s.y,54,BellyY+s.legs,s.cell,s.stretch);
    if(s.legs) {
        // The far pair goes down first. Opposite corners move together in a trot.
        constexpr int LegX[4]={30,72,21,81};
        const uint16_t farInk=windowShade(palette,fg,WindowFrame);
        for(int i=0;i<4;++i) {
            const bool lead=i==0||i==3;
            int reach=0, lift=0;
            switch(s.gait) {
                case 1: case 3: {
                    const bool swing=lead==(s.gait==1);
                    reach=swing?4:-5; lift=swing?2:0; break;
                }
                case 2: case 6: {
                    const bool swing=lead==(s.gait==2);
                    reach=swing?-3:0; lift=swing?3:0; break;
                }
                case 4: reach=LegX[i]<54?-5:5; break;
                case 5: reach=LegX[i]<54?4:-4; lift=3; break;
                default: break;
            }
            const int length=int(s.legs)-lift;
            if(length<=0) continue;
            const uint16_t ink=i<2&&s.gait?farInk:fg;
            // Mirror a three-pixel leg about the body's pivot at 54.
            const int hip=!s.faceRight&&s.gait?2*54-3-LegX[i]:LegX[i];
            if(!reach) {
                pen.fillRect(hip,BellyY-1,3,length+1,ink);
                continue;
            }
            if(!s.faceRight) reach=-reach;
            const int knee=(length+1)/2, hoof=std::min(2,length);
            pen.fillRect(hip,BellyY-1,3,knee+1,ink);
            pen.fillRect(hip+reach/2,BellyY+knee-1,3,length-knee+1,ink);
            pen.fillRect(hip+reach,BellyY+length-hoof,3,hoof,ink);
        }
    }
    char body[8]="(    )";
    int bodyX=0;
    if(s.tail&&s.faceRight) { std::snprintf(body,sizeof(body),"%c(    )",s.tail); bodyX=-CharWidth; }
    else if(s.tail) std::snprintf(body,sizeof(body),"(    )%c",s.tail);
    drawFilledPigLine(pen,body,bodyX,StartY+2*LineHeight,fg,bg,2);
    const int headY=StartY+LineHeight+s.headDrop;
    // A raised head would leave a slit above the body.
    if(s.headDrop<0) pen.fillRect(12,headY+LineHeight,81,-s.headDrop,fg);
    pen.setTextColor(fg);
    pen.drawChar(s.ears[0],CharWidth,StartY+EarDrop+s.headDrop-s.earLift[0]);
    pen.drawChar(s.ears[1],4*CharWidth,StartY+EarDrop+s.headDrop-s.earLift[1]);
    char face[]="(    )";
    if(s.faceRight) { face[s.eyeForward?2:1]=s.eye; face[3]=s.nose[0]; face[4]=s.nose[1]; }
    else { face[1]=s.nose[0]; face[2]=s.nose[1]; face[s.eyeForward?3:4]=s.eye; }
    drawFilledPigLine(pen,face,0,headY,fg,bg,1);
    accessories(pen,s.cosmetic,s.headDrop-s.hatLift,palette.pig.body);
}
}
// --- posed sprite end ---
