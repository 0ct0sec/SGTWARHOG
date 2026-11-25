#include "warhog/ui.hpp"
#include "../components/warhog_ui/ui_theme.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>

using namespace warhog::ui;
using Frame = std::array<uint16_t, Width * Height + 2>;
static void sameRegion(const Frame& a, const Frame& b, int x, int y, int w, int h) {
    for (int py=y; py<y+h; ++py) for (int px=x; px<x+w; ++px)
        assert(a[1+py*Width+px] == b[1+py*Width+px]);
}
static void expectText(const Frame& actual, int x, int y, int width, const char* text,
                       uint16_t foreground, uint16_t background = Black, int scale = 1) {
    Frame expected{};
    Canvas canvas(expected.data()+1);
    canvas.fillRect(x,y,width,8*scale,background);
    canvas.text(x,y,text,foreground,scale);
    sameRegion(actual,expected,x,y,width,8*scale);
}
int main() {
    Frame target{}; target.front()=target.back()=0xBEEF;
    Canvas c(target.data()+1);
    for (int x : {-80,-4,0,80,248,310,400}) for (int y : {-60,0,100,232,260})
        for (int mood=0;mood<7;++mood) for (bool right : {false,true})
            drawPig(c,x,y,5280,mood,right,true,4);
    assert(target.front()==0xBEEF && target.back()==0xBEEF);

    Ui ui; Model m;
    m.timeValid=m.timeFromGps=true;
    std::strcpy(m.time,"23:59");
    for (Page page : {Page::Survey, Page::Avatar, Page::Journal, Page::Settings}) {
        ui.setPage(page);
        auto checkBattery = [&](int8_t percent, const char* label, int filled) {
            m.batteryPercent=percent;
            ui.render(c,m,0);
            expectText(target,152,5,36,label,Black,Pink);
            for (int x=0; x<14; ++x)
                assert(c.readPixel(130+x,8)==(x<filled ? Black : Pink));
            expectText(target,234,5,78,"23:59 GPS UTC",Black,Pink);
        };
        checkBattery(-1,"--",0);
        checkBattery(0,"~0%",0);
        checkBattery(50,"~50%",7);
        checkBattery(100,"~100%",14);
        checkBattery(101,"--",0);
    }
    m=Model{};
    ui.setPage(Page::Survey);
    assert(!actionAvailable(Action::PauseResume,m));
    assert(!actionAvailable(Action::Sync,m));
    assert(actionAvailable(Action::Configure,m)); // can prepare a draft during boot
    assert(ui.touch(275,180,m)==Action::None);
    m.ownerReady=m.radioReady=m.storageReady=m.wifiConfigured=true;
    m.scanning=true; m.activity=Activity::Surveying;
    assert(ui.touch(275,180,m)==Action::PauseResume);
    assert(ui.touch(231,180,m)==Action::None);
    assert(ui.touch(312,180,m)==Action::None);
    assert(ui.touch(275,163,m)==Action::None);
    assert(ui.touch(275,196,m)==Action::None);
    for (int i=0;i<4;++i) { ui.touch(i*80+40,220,m); assert(ui.page()==static_cast<Page>(i)); }
    ui.setPage(Page::Journal);
    assert(ui.touch(40,180,m)==Action::Export);
    assert(ui.touch(240,180,m)==Action::Sync);
    assert(ui.touch(160,180,m)==Action::None);
    m.storageReady=false;
    assert(ui.touch(40,180,m)==Action::None);
    assert(ui.touch(240,180,m)==Action::Sync); // WiFi/NTP remains useful without SD
    m.wifiConfigured=false;
    assert(ui.touch(240,180,m)==Action::None);
    m.wifiConfigured=m.storageReady=true;

    // Reservation closes the interval before the owner starts blocking work.
    m.commandPending=true;
    for (Action a : {Action::PauseResume,Action::Export,Action::Sync,Action::Configure,
                     Action::NextCosmetic,Action::Reincarnate}) assert(!actionAvailable(a,m));
    ui.touch(100,220,m); assert(ui.page()==Page::Avatar); // navigation still works
    m.commandPending=false;
    for (Activity activity : {Activity::Exporting,Activity::Saving,Activity::Synchronizing}) {
        m.activity=activity;
        assert(!actionAvailable(Action::PauseResume,m));
        assert(!actionAvailable(Action::Configure,m));
        assert(!actionAvailable(Action::Sync,m));
    }
    m.activity=Activity::RadioError; m.radioReady=false;
    assert(!actionAvailable(Action::PauseResume,m));
    assert(!actionAvailable(Action::Sync,m));
    assert(actionAvailable(Action::Export,m)); // healthy SD usable independently
    m.radioReady=true; m.activity=Activity::Surveying;

    ui.setPage(Page::Avatar);
    assert(ui.touch(150,180,m)==Action::None);
    m.unlockedCosmetics=3;
    assert(ui.touch(150,180,m)==Action::NextCosmetic);
    assert(ui.touch(270,180,m)==Action::None); // level gate
    m.level=100;
    ui.render(c,m,2100);
    const auto avatarPage=target;
    auto checkModalFooter = [&] {
        ui.render(c,m,2100);
        constexpr int firstFooterPixel=1+204*Width;
        assert(!std::equal(target.begin()+firstFooterPixel,target.end()-1,
                           avatarPage.begin()+firstFooterPixel));
    };
    assert(ui.touch(270,180,m)==Action::None); // arms confirmation only
    checkModalFooter();
    assert(ui.touch(160,180,m)==Action::None); // gutter
    ui.touch(20,220,m); assert(ui.page()==Page::Avatar); // modal consumes nav
    m.commandPending=true;
    assert(ui.touch(240,180,m)==Action::None); // execution-time state is rechecked
    m.commandPending=false; m.storageReady=false;
    assert(ui.touch(240,180,m)==Action::None);
    m.storageReady=true; m.level=1;
    assert(ui.touch(240,180,m)==Action::None);
    ui.touch(40,180,m); // cancel remains enabled
    m.level=100; ui.touch(270,180,m);
    assert(ui.touch(240,180,m)==Action::Reincarnate);
    assert(ui.touch(212,180,m)==Action::None); // avatar action gutter after modal closes
    ui.touch(40,180,m); // record modal
    checkModalFooter();
    ui.touch(20,220,m); assert(ui.page()==Page::Avatar); // dismissal never clicks through
    ui.touch(20,220,m); assert(ui.page()==Page::Survey);

    m.reducedMotion=true;
    for (Page page : {Page::Survey,Page::Avatar,Page::Journal,Page::Settings}) {
        ui.setPage(page);
        for (uint8_t look : {0,1,5,7}) {
            m.selectedCosmetic=look; ui.render(c,m,2100); const auto frame=target;
            ui.render(c,m,7000); assert(target==frame);
        }
    }
    // Accessories cannot overwrite page chrome, saved totals or controls.
    ui.setPage(Page::Survey); m.networks24=UINT32_MAX; m.networks5=UINT32_MAX;
    m.selectedCosmetic=0; ui.render(c,m,2100); const auto plain=target;
    for (uint8_t look : {4,6,7}) {
        m.selectedCosmetic=look; ui.render(c,m,2100);
        sameRegion(target,plain,0,0,320,46);
        sameRegion(target,plain,0,54,166,67); // includes both complete ten-digit band values
        sameRegion(target,plain,0,139,320,101);
    }
    // SSIDs, metadata and operation messages have separate, bounded regions.
    ui.render(c,m,2100); const auto noRx=target;
    std::strcpy(m.lastSsid,"STALE NETWORK"); m.lastChannel=177; m.lastRssi=-127;
    ui.render(c,m,2100); assert(target==noRx);
    m.lastSeen=m.lastSaved=true;
    std::strcpy(m.lastSsid,"SHORT"); ui.render(c,m,2100); const auto shortSsid=target;
    std::strcpy(m.lastSsid,"ABCDEFGHIJKLMNOPQRSTUVWXYZ012345"); ui.render(c,m,2100);
    expectText(target,8,139,192,m.lastSsid,Pink);
    sameRegion(target,shortSsid,212,139,108,8);
    sameRegion(target,shortSsid,0,151,320,89);
    m.noticeVisible=true; m.status[0]=0; ui.render(c,m,2100); const auto blank=target;
    std::memset(m.status,'M',sizeof(m.status)-1); m.status[sizeof(m.status)-1]=0;
    ui.render(c,m,2100); assert(target!=blank);
    sameRegion(target,blank,0,0,320,151); sameRegion(target,blank,0,159,320,81);
    m.activity=Activity::Synchronizing; m.uploadBusy=true;
    std::strcpy(m.uploadStatus,"CONNECTING SAVED WIFI"); ui.render(c,m,2100); const auto sync=target;
    std::strcpy(m.status,"STALE SCAN ERROR"); ui.render(c,m,2100); assert(target==sync);
    std::strcpy(m.uploadStatus,"CHECKING RECEIPT 2"); ui.render(c,m,2100); assert(target!=sync);
    m.uploadBusy=false; m.activity=Activity::Surveying; m.noticeVisible=false;

    // A timed-out notice cannot turn a held or failing survey into 'recording'.
    auto expectStatus = [&](Activity activity, const char* text) {
        m.activity=activity; m.ledgerFull=false;
        ui.render(c,m,2100);
        expectText(target,8,151,304,text,theme::Soft);
    };
    expectStatus(Activity::Retrying,"SCAN FAILED / RETRYING");
    expectStatus(Activity::Exporting,"EXPORTING CSV / SURVEY HELD");
    expectStatus(Activity::Saving,"SAVING CHANGES / SURVEY HELD");
    expectStatus(Activity::Paused,"SURVEY PAUSED BY YOU");
    m.ownerReady=false;
    expectStatus(Activity::RadioError,"RADIO / SURVEY OWNER UNAVAILABLE");
    m.ownerReady=true; m.activity=Activity::Surveying;

    // Unavailable receipt inventory is distinct from an honest zero.
    ui.setPage(Page::Journal); m.receiptCountsValid=false;
    ui.render(c,m,2100); const auto unknown=target;
    for (int x : {14,91,168,245})
        expectText(target,x,126,61,"--",theme::Soft,theme::Panel,2);
    m.receiptCountsValid=true; ui.render(c,m,2100); assert(target!=unknown);
    m.observations=m.geotagged=m.queuedFiles=UINT32_MAX;
    m.processingFiles=4000000001u; m.reviewFiles=4000000002u; m.uploadedFiles=4000000003u;
    ui.render(c,m,2100); assert(target.front()==0xBEEF && target.back()==0xBEEF);
    expectText(target,14,133,61,"4294967295",Pink,theme::Panel);
    expectText(target,91,133,61,"4000000001",Pink,theme::Panel);
    expectText(target,168,133,61,"4000000002",Pink,theme::Panel);
    expectText(target,245,133,61,"4000000003",Pink,theme::Panel);
    ui.setPage(Page::Avatar); ui.render(c,m,1000);
    assert(ui.touch(80,100,m)==Action::None); // visual-only companionship
    ui.render(c,m,1400);
    m.storageReady=false; std::strcpy(m.storageStatus,"JOURNAL WRITE FAILED");
    ui.render(c,m,2100);
    expectText(target,8,151,304,"JOURNAL WRITE FAILED",theme::Soft);
    assert(ui.touch(-1,240,m)==Action::None);
    std::cout << "UI contracts: operation admission, modal isolation, independent health, bounded rendering, reduced motion\n";
}
