#include "warhog/sarge.hpp"
#include <algorithm>
#include <cstdio>

// What the sergeant says. Every line is original to this firmware. A '|' ends a beat and each
// beat gets its own balloon, so a setup can sit for a moment before the punchline lands.
// Fields: %n networks, %x networks in hex, %l level, %o tour, %p rank, %s satellites, %k km/h,
// %m metres covered in one 140 ms dwell, %b battery, %c last channel, %h channel being scanned,
// %r signal strength without its sign, %t UTC, %u hours since boot, %% a percent sign.
// %a prints nothing. It marks a line that is only true with the analyser image installed.
namespace warhog::ui::sarge {
namespace {
constexpr Voice Say = Voice::Say, Shout = Voice::Shout, Think = Voice::Think, Mutter = Voice::Mutter;
}

const Line Lines[] = {
    // First appearance after power-on.
    {Topic::Boot, Say, "BOOT COMPLETE.|NOTHING ON FIRE.|LOW BAR. CLEARED IT."},
    {Topic::Boot, Say, "REPORTING FOR DUTY.|NOBODY ORDERED IT.|REPORTING ANYWAY."},
    {Topic::Boot, Say, "I LIVE IN HERE NOW.|RENT IS ONE CORE|AND YOUR ATTENTION."},
    {Topic::Boot, Say, "COLD BOOT.|WARM REGARDS.|LUKEWARM CONFIDENCE."},
    {Topic::Boot, Say, "POST PASSED.|POWER-ON SELF-DOUBT TEST|STILL RUNNING."},
    {Topic::Boot, Say, "HELLO WORLD.|WORLD DID NOT REPLY.|TYPICAL."},
    {Topic::Boot, Say, "KERNEL UP. PIG UP.|EXPECTATIONS: DOWN WHERE I LEFT THEM."},
    {Topic::Boot, Say, "WOKE UP IN A 320X240 STUDIO APARTMENT.|AGAIN."},
    {Topic::Boot, Say, "SERGEANT ON DECK.|THE DECK IS 320 BY 240.|IT'LL DO."},
    {Topic::Boot, Say, "BROWNOUT? UPDATE? CRASH?|DOESN'T MATTER.|I'M BACK ON SHIFT."},
    {Topic::Loading, Say, "REPLAYING THE JOURNAL.|MY LIFE, FLASHING BEFORE MY EYE.|SINGULAR."},
    {Topic::Loading, Say, "READING MY OWN DIARY.|CRC SAYS I WAS HONEST."},
    {Topic::Loading, Say, "LOADING.|PLEASE ENJOY THIS COMPLIMENTARY PIG."},
    {Topic::Loading, Say, "COUNTING OLD FRIENDS.|THEY NEVER WRITE BACK.|THEY BEACON."},
    // The screen woke or the page came back.
    {Topic::Return, Say, "SCREEN'S BACK.|I DID IMPORTANT THINGS IN THE DARK.|DON'T CHECK THE LOG."},
    {Topic::Return, Say, "PIG WAITED.|PIG ALWAYS WAITS.|PIG HAS NO CHOICE."},
    {Topic::Return, Say, "OH. YOU'RE BACK.|I KEPT SCANNING.|I DIDN'T MISS YOU. IT'S LOGGED."},
    {Topic::Return, Say, "LIGHTS ON.|ACT NATURAL."},
    {Topic::Return, Say, "WELCOME BACK.|NOTHING HAPPENED.|I'D HAVE LOGGED IT."},
    {Topic::Return, Mutter, "(he's looking. look busy.)"},

    // Nothing in particular is happening.
    {Topic::Idle, Say, "MY RANK EXCEEDS MY ANTENNA."},
    {Topic::Idle, Say, "PASSIVE RECON:|EAVESDROPPING,|BUT WITH A SPREADSHEET."},
    {Topic::Idle, Say, "THE S IN IOT|STANDS FOR SECURITY."},
    {Topic::Idle, Say, "THERE IS NO CLOUD.|JUST SOMEONE ELSE'S BARN."},
    {Topic::Idle, Say, "I READ PHRACK|FOR THE ARTICLES."},
    {Topic::Idle, Say, "802.11:|BECAUSE 802.10 WAS TAKEN|AND 802.12 HAD NO FRIENDS."},
    {Topic::Idle, Say, "WEP ISN'T DEAD.|IT'S RESTING.|LOVELY PLUMAGE."},
    {Topic::Idle, Say, "RFC 1149: IP OVER PIGEONS.|I TRIED IT.|PACKET LOSS WAS DELICIOUS."},
    {Topic::Idle, Say, "KRACK. DRAGONBLOOD. FRAGATTACKS.|WE NAME OUR FAILURES|LIKE METAL BANDS."},
    {Topic::Idle, Say, "EVERY SSID IS A TINY CRY FOR ATTENTION.|I LISTEN.|IT'S ALL I LEGALLY DO."},
    {Topic::Idle, Say, "STARE INTO THE SPECTRUM LONG ENOUGH|AND IT RENAMES ITSELF|FBI SURVEILLANCE VAN."},
    {Topic::Idle, Say, "MY THREAT MODEL:|A DEAD BATTERY|AND A FULL SD CARD."},
    {Topic::Idle, Say, "I JOURNAL EVERYTHING.|144 BYTES PER FEELING.|CRC INCLUDED."},
    {Topic::Idle, Say, "FSYNC AFTER EVERY RECORD.|SOME CALL IT PARANOIA.|I CALL IT A PERSONALITY."},
    {Topic::Idle, Say, "WATCHDOG TIMER:|THE ONLY ONE|WHO CHECKS ON ME."},
    {Topic::Idle, Say, "IF I HANG,|THE WATCHDOG PUTS ME DOWN.|NO PRESSURE."},
    {Topic::Idle, Say, "8 MB OF PSRAM.|I USE IT TO REMEMBER STRANGERS' ROUTERS.|LIVING THE DREAM."},
    {Topic::Idle, Say, "RISC-V INSIDE.|REDUCED INSTRUCTION SET.|REDUCED EXPECTATIONS."},
    {Topic::Idle, Say, "I RUN ON FREERTOS.|FREE AS IN|NOBODY PAYS ME."},
    {Topic::Idle, Say, "MY EYE IS THE LETTER O.|MY NOSE IS TWO ZEROES.|I'M 60%% PUNCTUATION."},
    {Topic::Idle, Say, "I'M DRAWN WITH PARENTHESES.|TECHNICALLY|I'M AN ASIDE."},
    {Topic::Idle, Say, "RENDERED IN A 5X7 FONT.|EVERY FEELING I HAVE|IS A CHARACTER FLAW."},
    {Topic::Idle, Say, "MY TAIL IS A Z.|WHEN I SLEEP|I'M REDUNDANT."},
    {Topic::Idle, Say, "OCCAM'S ROUTER:|THE SIMPLEST EXPLANATION|IS A REBOOT."},
    {Topic::Idle, Say, "SCHRODINGER'S AP:|IN RANGE AND NOT,|UNTIL I WRITE IT TO SD."},
    {Topic::Idle, Say, "MURPHY WAS AN OPTIMIST.|MURPHY NEVER MOUNTED FAT32."},
    {Topic::Idle, Say, "HANLON'S RAZOR:|NEVER BLAME MALICE FOR WHAT|A DEFAULT CONFIG EXPLAINS."},
    {Topic::Idle, Say, "HEISENBERG'S WARDRIVE:|I KNOW OUR SPEED,|SO OUR POSITION IS A RUMOR."},
    {Topic::Idle, Say, "SHALL WE PLAY A GAME?|I PICK|COUNT THE DEFAULT PASSWORDS."},
    {Topic::Idle, Say, "WARDRIVING COMES FROM WARGAMES.|THE ONLY WINNING MOVE|IS A BETTER ANTENNA."},
    {Topic::Idle, Say, "I'VE SEEN BEACONS YOU PEOPLE WOULDN'T BELIEVE.|ALL THOSE MOMENTS WILL BE LOST...|NO WAIT. I JOURNAL."},
    {Topic::Idle, Say, "IT'S DANGEROUS TO GO ALONE.|TAKE A PIG WITH A GPS."},
    {Topic::Idle, Say, "ONE DOES NOT SIMPLY WALK INTO 5 GHZ.|THE RANGE IS TERRIBLE."},
    {Topic::Idle, Say, "ALL YOUR BEACON|ARE BELONG TO CSV."},
    {Topic::Idle, Say, "THE CAKE IS A LIE.|SO IS ANY SSID|CALLED FREE_WIFI."},
    {Topic::Idle, Say, "WAR NEVER CHANGES.|WARDRIVING GOT GPS, THOUGH."},
    {Topic::Idle, Say, "I AM NOT A NUMBER.|I AM A FREE PIG.|ALSO I'M SEVERAL NUMBERS."},
    {Topic::Idle, Say, "THESE AREN'T THE BSSIDS YOU'RE LOOKING FOR.|THEY'RE THE ONLY ONES I HAVE."},
    {Topic::Idle, Say, "TODAY'S FORECAST:|CLOUDY, WITH A CHANCE OF|ADMIN/ADMIN."},
    {Topic::Idle, Say, "SOMEWHERE A ROUTER NAMED LINKSYS|HAS NEVER KNOWN LOVE.|OR A FIRMWARE UPDATE."},
    {Topic::Idle, Say, "TCP JOKE.|DID YOU GET IT?|NO ACK. RESENDING.|TCP JOKE."},
    {Topic::Idle, Say, "I'D TELL A UDP JOKE|BUT I WOULDN'T KNOW|IF YOU GOT IT."},
    {Topic::Idle, Say, "+++ATH0|...STILL HERE?|YOUR MODEM HAS MANNERS."},
    {Topic::Idle, Say, "I HAD SOMETHING PROFOUND TO SA|NO CARRIER"},
    {Topic::Idle, Say, "THERE ARE 10 KINDS OF PIGS.|THOSE WHO READ BINARY|AND BACON."},
    {Topic::Idle, Say, "ROT13 MY JOURNAL TWICE.|MILITARY GRADE.|TRUST ME, I'M A SERGEANT."},
    {Topic::Idle, Say, "CRC OK.|EVERYTHING ELSE:|UNVERIFIED."},
    {Topic::Idle, Say, "I PUT THE NCO|IN UNCOMPENSATED."},
    {Topic::Idle, Say, "MY RANK IS HONORARY.|MY ANXIETY|IS ACTIVE DUTY."},
    {Topic::Idle, Say, "PROMOTED FOR VALOR|UNDER FIRMWARE."},
    {Topic::Idle, Say, "MY LAWYER SAYS PASSIVE.|I SAY STEALTH.|WE'RE BOTH BILLING."},
    {Topic::Idle, Say, "I DON'T HACK.|I ATTEND.|AGGRESSIVELY."},
    {Topic::Idle, Say, "CHANNEL 6:|ECONOMY CLASS OF 2.4 GHZ.|EVERYONE GETS THE MIDDLE SEAT."},
    {Topic::Idle, Say, "IT'S NOT STALKING.|IT'S A SITE SURVEY|WITH FEELINGS."},
    {Topic::Idle, Say, "BEACON INTERVAL: 102.4 MS.|ROUTERS INTRODUCE THEMSELVES|TEN TIMES A SECOND. NEEDY."},
    {Topic::Idle, Say, "A BSSID IS FOREVER.|OR UNTIL SOMEONE|BUYS A NEW ROUTER."},
    {Topic::Idle, Say, "SIX BYTES OF MAC.|THREE BELONG TO A VENDOR.|WE ALL BELONG TO A VENDOR."},
    {Topic::Idle, Say, "I COUNT BSSIDS TO FALL ASLEEP.|IT DOESN'T WORK.|THERE ARE ALWAYS MORE."},
    {Topic::Idle, Say, "THE GIBSON CAN WAIT.|I'M BUSY|ALPHABETIZING AIR."},
    {Topic::Idle, Say, "HACK THE PLANET?|I CAN BARELY CATALOG|THE PARKING LOT."},
    {Topic::Idle, Say, "NOBODY EXPECTS|THE PASSIVE INQUISITION."},
    {Topic::Idle, Say, "IN A WORLD OF ZERO-DAYS,|BE SOMEONE'S|144-BYTE RECORD."},
    {Topic::Idle, Say, "I'M NOT LAZY.|I'M EVENT-DRIVEN."},
    {Topic::Idle, Say, "I HAVE NO MOUTH|AND I MUST BEACON.|WAIT. I DON'T EVEN BEACON."},
    {Topic::Idle, Say, "LITTLE-ENDIAN JOURNAL.|I WRITE MY FEELINGS|SMALL END FIRST."},
    {Topic::Idle, Say, "VERSIONED. SEQUENCED. CRC CHECKED.|THE MOST ACCOUNTABLE PIG|YOU'LL EVER IGNORE."},
    {Topic::Idle, Say, "SUDO MAKE ME A SANDWICH.|...|WORTH A TRY."},
    {Topic::Idle, Say, "I ASKED FOR A FLOATING POINT UNIT.|THEY SAID DO IT IN SOFTWARE.|LIKE FEELINGS."},
    {Topic::Idle, Say, "A WATCHED BEACON|NEVER BOILS."},
    {Topic::Idle, Say, "CAPTIVE PORTALS:|THE TIMESHARE PITCHES|OF THE INTERNET."},
    {Topic::Idle, Say, "ENTERPRISE WPA:|BECAUSE ONE PASSWORD|WASN'T ENOUGH PAPERWORK."},
    {Topic::Idle, Say, "MAC RANDOMIZATION:|WITNESS PROTECTION|FOR PHONES."},
    {Topic::Idle, Say, "THE AIR IS FULL OF PACKETS|ADDRESSED TO NOBODY.|RELATABLE."},
    {Topic::Idle, Say, "ENTROPY ALWAYS WINS.|UNTIL THEN:|SPREADSHEETS."},
    {Topic::Idle, Say, "WORKS ON MY MACHINE.|I AM THE MACHINE.|IT MOSTLY WORKS."},
    {Topic::Idle, Say, "RTFM, THEY SAID.|I AM THE FM.|NOBODY READS ME."},
    {Topic::Idle, Say, "---[ PIG.TXT ]---|0X00: INTRODUCTION|0X01: THERE IS NO 0X01."},
    {Topic::Idle, Say, "GREETZ TO:|THE HORSE. THE BARN.|EVERYONE ON CHANNEL 6."},
    {Topic::Idle, Say, "MY RNG IS SEEDED|BY HARDWARE NOISE.|SO ARE MY OPINIONS."},
    {Topic::Idle, Say, "NICE WINDOW.|NO CURTAINS THOUGH.|YOU CAN SEE EVERYTHING."},
    {Topic::Idle, Say, "THE SCENERY LOOPS.|I NOTICED.|I'M NOT SAYING ANYTHING."},
    {Topic::Idle, Say, "PARALLAX SCROLLING.|IT'S HOW YOU KNOW I'M GOING PLACES.|I'M NOT GOING PLACES."},
    {Topic::Idle, Say, "I FOR ONE WELCOME|OUR NEW WPA3 OVERLORDS."},
    {Topic::Idle, Say, "WINTER IS COMING.|SO IS WI-FI 7.|NEITHER WILL FIX YOUR PRINTER."},
    {Topic::Idle, Say, "0X%x NETWORKS.|I COUNT IN HEX NOW.|IT FEELS SMALLER."},
    {Topic::Idle, Say, "LEVEL %l %p.|IT'S ON MY BUSINESS CARD.|I HAVE NO HANDS."},
    {Topic::Idle, Say, "IPV6 IS THE FUTURE.|IT'S BEEN THE FUTURE|SINCE 1998."},
    {Topic::Idle, Say, "THERE'S NO PLACE LIKE|127.0.0.1."},
    {Topic::Idle, Say, "DNS: IT'S ALWAYS DNS.|EXCEPT IN HERE.|IN HERE IT'S FAT32."},
    {Topic::Idle, Say, "OSI HAS SEVEN LAYERS.|I WORK ON TWO.|I HAVE OPINIONS ON EIGHT."},
    {Topic::Idle, Say, "PING.|...|I DIDN'T SEND THAT.|PASSIVE. REMEMBER?"},
    {Topic::Idle, Say, "PACKETS HAVE A TTL.|I HAVE ONE TOO.|IT'S A BATTERY."},
    {Topic::Idle, Say, "MY STACK GROWS DOWN.|MY HEAP GROWS UP.|ONE DAY THEY'LL MEET."},
    {Topic::Idle, Say, "RSSI IS JUST LOUDNESS.|EVERY ROUTER IS SHOUTING.|I TAKE THE MINUTES."},
    {Topic::Idle, Say, "BLUETOOTH?|NEVER MET HIM.|DIFFERENT DEPARTMENT."},
    {Topic::Idle, Say, "I KEEP MY FRIENDS CLOSE|AND MY BSSIDS|IN A HASH TABLE."},
    {Topic::Idle, Say, "YOU MISS 100%% OF THE BEACONS|YOU DON'T DWELL ON."},
    {Topic::Idle, Say, "TO BEACON OR NOT TO BEACON.|NO ROUTER|HAS EVER ASKED."},
    {Topic::Idle, Say, "I THINK,|THEREFORE I LOG."},
    {Topic::Idle, Say, "KEEP CALM|AND FSYNC ON."},
    {Topic::Idle, Say, "IN SPACE NO ONE CAN HEAR YOU BEACON.|INVERSE-SQUARE LAW.|ALSO NO ROUTERS."},
    {Topic::Idle, Say, "A MAN IN THE MIDDLE|NEEDS TWO ENDS.|I'M A PIG ON THE SIDE."},
    {Topic::Idle, Say, "%aMY ROOMMATE IS A SPECTRUM ANALYSER.|WE SHARE ONE FLASH CHIP.|WE'VE NEVER MET."},
    {Topic::Idle, Say, "UPTIME IS JUST|PROCRASTINATING|A REBOOT."},
    {Topic::Idle, Say, "MY FONT HAS 5 COLUMNS.|MY FEELINGS HAVE MORE.|THEY GET CLIPPED."},
    {Topic::Idle, Say, "HALT AND CATCH FIRE.|I CAN DO THE FIRST HALF."},
    {Topic::Idle, Mutter, "(nobody look at the stack high-water mark)"},
    {Topic::Idle, Mutter, "(two feet. counted twice. still two.)"},
    {Topic::Idle, Mutter, "(act casual. you are a font.)"},

    // Surveying, said about the work itself.
    {Topic::Scan, Say, "SNIFFING CHANNEL %h.|SMELLS LIKE MICROWAVE POPCORN|AND REGRET."},
    {Topic::Scan, Say, "140 MS PER CHANNEL.|SPEED DATING|FOR ROUTERS."},
    {Topic::Scan, Say, "LISTENING ONLY.|I'M A GENTLEMAN.|ALSO IT'S THE LAW."},
    {Topic::Scan, Say, "CHANNEL HOPPING.|CARDIO FOR A PIG|ON VERY SHORT LEGS."},
    {Topic::Scan, Say, "SWEEPING THE SECTOR.|THE SECTOR|IS MOSTLY PRINTERS."},
    {Topic::Scan, Say, "SITREP:|STILL LISTENING.|STILL UNDERAPPRECIATED."},
    {Topic::Scan, Say, "RECON IN PROGRESS, SIR.|YOU'RE THE SIR.|I CHECKED. NOBODY ELSE IS HERE."},
    {Topic::Scan, Say, "2.4 GHZ: A CROWDED BAR.|5 GHZ: A QUIET CAFE|WITH NO RANGE."},
    {Topic::Scan, Say, "PASSIVE SCAN.|I DON'T PROBE.|I'M NOT THAT KIND OF PIG ANYMORE."},
    {Topic::Scan, Say, "ANOTHER LAP OF THE SPECTRUM.|IT HASN'T NOTICED ME.|PERFECT."},
    {Topic::Scan, Say, "PATROL ROUTE ACTIVE.|ROUTE PLANNING BY|WHOEVER IS CARRYING ME."},
    {Topic::Scan, Say, "EARS UP. SNOUT DOWN.|TRANSMITTER OFF.|THE HOLY TRINITY."},
    {Topic::Scan, Say, "DWELL. HOP. DWELL. HOP.|IT'S A DANCE.|NOBODY'S WATCHING. GOOD."},
    {Topic::Scan, Say, "CHANNEL %h.|140 MS OF MY|UNDIVIDED ATTENTION."},
    {Topic::Scan, Say, "BEACONS ONLY.|I DON'T OPEN THE MAIL.|I READ THE ENVELOPES."},
    {Topic::Scan, Say, "TWO BANDS.|ONE RADIO.|I'M A VERY BUSY LISTENER."},
    // Rare nods to the old unit and its barn.
    {Topic::Lore, Say, "THE OLD UNIT DID DEAUTHS.|I DO PAPERWORK.|THIS IS WHAT GROWTH LOOKS LIKE."},
    {Topic::Lore, Say, "PORKCHOP SENDS REGARDS.|PORKCHOP SENDS A LOT OF THINGS.|I JUST LISTEN."},
    {Topic::Lore, Say, "HORSE STATUS: UNKNOWN.|BARN STATUS:|LOAD-BEARING."},
    {Topic::Lore, Say, "HORSE STILL MISSING.|BARN DENIES EVERYTHING."},
    {Topic::Lore, Say, "MALLOC SPEAKS RUSSIAN.|FREE PLEADS THE FIFTH."},
    {Topic::Lore, Say, "ANOTHER DAY NOT BEING SOUP.|THE BAR IS LOW.|I CLEAR IT DAILY."},
    {Topic::Lore, Say, "GIT LOG REMEMBERS EVERYTHING.|SO DO I.|WE'RE NOT FRIENDS."},
    {Topic::Lore, Say, "SOMEWHERE A PORKCHOP IS DEAUTHING.|I FILE PAPERWORK.|MOM IS PROUD OF ONE OF US."},
    {Topic::Lore, Say, "NEVER TRUST A PIG.|ESPECIALLY ONE|WITH A RANK."},
    {Topic::Lore, Say, "THE BARN HAD BETTER WI-FI.|THERE. I SAID IT."},
    {Topic::Lore, Say, "BACON IS A SLUR.|ALSO, PROBABLY,|A DATA STRUCTURE."},
    {Topic::Lore, Say, "THE HORSE WOULD HAVE LIKED IT HERE.|WE DON'T TALK|ABOUT THE HORSE."},

    // A network joined the ledger.
    {Topic::Found, Say, "CONTACT LOGGED, SIR."},
    {Topic::Found, Say, "NEW BSSID.|WELCOME TO THE PAPERWORK."},
    {Topic::Found, Say, "FRESH BEACON.|STILL WARM."},
    {Topic::Found, Shout, "ANOTHER ONE."},
    {Topic::Found, Say, "TALLY HO.|50%% CHANCE IT'S A PRINTER|NOBODY SET UP."},
    {Topic::Found, Say, "NETWORK %n ON FILE.|I REMEMBER EVERY ONE.|IT'S A CURSE."},
    {Topic::Found, Say, "GOTCHA.|PASSIVELY.|RESPECTFULLY."},
    {Topic::Found, Say, "TANGO LOCATED.|TANGO IS PROBABLY|A SMART FRIDGE."},
    {Topic::Found, Say, "LOGGED. STAMPED. FSYNCED.|BUREAUCRACY|AT THE SPEED OF LIGHT."},
    {Topic::Found, Say, "NEW FRIEND!|THEY DON'T KNOW|WE'RE FRIENDS."},
    {Topic::Found, Say, "ONE MORE FOR THE LEDGER.|THE LEDGER HUNGERS."},
    {Topic::Found, Say, "FOUND ONE.|DIDN'T EVEN HAVE TO KNOCK."},
    {Topic::Found, Say, "INTEL ACQUIRED.|A NAME AND SIX BYTES.|STILL COUNTS."},
    {Topic::Found, Say, "+1.|THE NUMBER GOES UP.|THAT'S THE WHOLE PLOT."},
    {Topic::Found, Say, "CHANNEL %c, -%r DBM.|I'D SHAKE ITS HAND|BUT THAT'S THE OLD UNIT'S JOB."},
    {Topic::Found, Say, "ANOTHER ENVELOPE.|RETURN ADDRESS NOTED."},
    {Topic::Found, Say, "CONTACT.|IT NEVER SAW ME.|NOBODY EVER DOES."},
    {Topic::Found, Say, "LOGGED.|144 BYTES OF FAME."},
    {Topic::Found, Shout, "BINGO."},
    {Topic::FoundFirst, Say, "FIRST CONTACT.|I'D LIKE TO THANK THE ACADEMY|AND THAT ROUTER."},
    {Topic::FoundFirst, Say, "FIRST BLOOD.|METAPHORICALLY.|IT'S A BEACON FRAME."},
    {Topic::FoundStrong, Say, "-%r DBM.|THAT AP IS IN|MY PERSONAL SPACE."},
    {Topic::FoundStrong, Say, "THAT ONE'S CLOSE.|I CAN SMELL|THE THERMAL PASTE."},
    {Topic::FoundStrong, Say, "LOUD AND CLEAR.|MOSTLY LOUD."},
    {Topic::FoundWeak, Say, "HEARD THAT ONE FROM ANOTHER POSTCODE.|BARELY A RUMOR."},
    {Topic::FoundWeak, Say, "-%r DBM.|THAT'S NOT A SIGNAL.|THAT'S A GHOST STORY."},
    {Topic::FoundWeak, Say, "FAINT.|EITHER FAR AWAY|OR BEHIND A FRIDGE."},
    {Topic::FoundFive, Say, "5 GHZ CONTACT.|WE'RE BASICALLY|IN THEIR KITCHEN."},
    {Topic::FoundFive, Say, "5 GHZ. FANCY.|SOMEBODY READ THE MANUAL."},
    {Topic::FoundFive, Say, "5 GHZ.|SHORT RANGE.|HIGH STANDARDS."},
    {Topic::FoundOdd, Say, "CHANNEL %c.|SOMEBODY CHOSE THAT ON PURPOSE.|MONSTER."},
    {Topic::FoundOdd, Say, "CHANNEL %c OVERLAPS EVERYTHING.|CHAOTIC NEUTRAL ROUTER."},
    {Topic::FoundDfs, Say, "DFS CHANNEL.|SHARING AIR WITH WEATHER RADAR.|MIND THE MANNERS."},
    {Topic::FoundDfs, Say, "CHANNEL %c. DFS.|IF A RADAR SHOWS UP,|THAT ROUTER HAS TO LEAVE."},
    {Topic::FoundHidden, Say, "HIDDEN SSID.|BOLD MOVE: SHOUTING 'NOT HERE'|TEN TIMES A SECOND."},
    {Topic::FoundHidden, Say, "NO NAME ON THAT ONE.|WITNESS PROTECTION|OR JUST SHY."},
    {Topic::FoundHidden, Say, "NAME WITHHELD.|I LOGGED THE BSSID.|HIDE AND SEEK IS OVER."},
    {Topic::FoundMany, Say, "TARGET-RICH ENVIRONMENT.|MOSTLY PRINTERS."},
    {Topic::FoundMany, Say, "IT'S RAINING BSSIDS.|HALLELUJAH-ISH."},
    {Topic::FoundMany, Say, "AN APARTMENT BLOCK?|A BUFFET WHERE|YOU ONLY TAKE NOTES."},
    {Topic::FoundMany, Say, "SO MANY BSSIDS.|THE SD CARD|IS GETTING A WORKOUT."},
    // Scanning with nothing new for a while.
    {Topic::Quiet, Say, "RADIO SILENCE.|I CALL IT|PASSIVE-AGGRESSIVE RECON."},
    {Topic::Quiet, Say, "NO NEW BEACONS.|EITHER A FARADAY CAGE|OR FLYOVER COUNTRY."},
    {Topic::Quiet, Say, "TUMBLEWEED.EXE|HAS STOPPED RESPONDING."},
    {Topic::Quiet, Say, "802.11 WASTELAND.|I'VE MAPPED EVERYTHING HERE.|TWICE. EMOTIONALLY."},
    {Topic::Quiet, Say, "SECTOR QUIET.|TOO QUIET.|NO. JUST REGULAR QUIET."},
    {Topic::Quiet, Say, "SAME ROUTERS AS BEFORE.|WE'RE BASICALLY|ROOMMATES NOW."},
    {Topic::Quiet, Say, "NOTHING NEW.|I'M A HISTORIAN|OF A VERY SMALL AREA."},
    {Topic::Quiet, Say, "ALL KNOWN NETWORKS.|GROUNDHOG DAY, BUT|THE GROUNDHOG IS A PIG."},
    {Topic::Quiet, Say, "STILL NOTHING.|I'M PAID TO WAIT.|I'M NOT PAID."},
    {Topic::Quiet, Say, "SO QUIET I CAN HEAR|MY OWN CRYSTAL|OSCILLATE."},

    // The receiver reports movement.
    {Topic::Move, Shout, "OSCAR MIKE."},
    {Topic::Move, Say, "ON THE MOVE.|FRESH AIR.|FRESH AIRWAVES."},
    {Topic::Move, Say, "FOOT MOBILE.|WELL. YOU'RE FOOT MOBILE.|I'M A PASSENGER WITH OPINIONS."},
    {Topic::Move, Say, "%k KM/H.|THE SCENERY IS PROCEDURAL.|THE PROGRESS IS REAL."},
    {Topic::Move, Say, "NEW GROUND.|EVERY METER IS A CHANCE TO MEET|A STRANGER'S PRINTER."},
    {Topic::Move, Say, "WE GO WHERE THE BEACONS ARE.|THAT'S EVERYWHERE.|CONVENIENT."},
    {Topic::Move, Say, "I'M NOT LOST.|I'M GEOTAGGING|THE SCENIC ROUTE."},
    {Topic::Move, Say, "LEFT, RIGHT, LEFT.|I DON'T KNOW WHICH ONES|ARE MY LEFT."},
    {Topic::Move, Say, "MOVING.|THE GPS DOES THE WORK.|I DO THE COMMENTARY."},
    {Topic::Move, Say, "ON THE MARCH.|I'M BEING CARRIED.|MORALE IS MARCHING."},
    {Topic::Fast, Say, "%k KM/H.|PIG REQUESTS|A SEATBELT."},
    {Topic::Fast, Say, "AT THIS SPEED|WE DON'T SCAN NETWORKS.|WE STARTLE THEM."},
    {Topic::Fast, Say, "MOTORWAY SWEEP.|ONE 140 MS DWELL NOW COVERS|%m METERS OF ROAD."},
    {Topic::Fast, Say, "DRIVE-BY LISTENING.|THE POLITE KIND|OF DRIVE-BY."},
    {Topic::Fast, Say, "%k KM/H.|THE ROUTERS BLUR.|THE PAPERWORK DOESN'T."},
    {Topic::Ludicrous, Say, "LUDICROUS SPEED.|WE'VE GONE TO PLAID."},
    {Topic::Ludicrous, Say, "%k KM/H.|THE BEACONS ARE DOPPLER-SHIFTING.|THEY'RE NOT. LET ME DREAM."},
    {Topic::EightyEight, Say, "88 MILES PER HOUR.|NO FLUX CAPACITOR ON THE BOM.|I CHECKED."},
    {Topic::Stop, Say, "HALTED.|IF THIS IS A TRAFFIC LIGHT,|I OUTRANK IT."},
    {Topic::Stop, Say, "WE'VE STOPPED.|TACTICAL PAUSE|OR SNACKS?"},
    {Topic::Stop, Say, "PARKED.|PIG GROWS ROOTS."},
    {Topic::Stop, Say, "ENGINE OFF?|I'LL KEEP LISTENING.|I ALWAYS KEEP LISTENING."},
    {Topic::Stop, Say, "FULL STOP.|I KNOW PUNCTUATION|WHEN I SEE IT."},
    // Position and time.
    {Topic::GpsBack, Say, "%s SATELLITES.|I FEEL SEEN.|FROM ORBIT."},
    {Topic::GpsBack, Say, "SKY REACQUIRED.|IT WAS UP THERE|THE WHOLE TIME."},
    {Topic::GpsBack, Say, "FIX ACQUIRED.|I KNOW WHERE WE ARE.|STILL NOT WHY."},
    {Topic::GpsBack, Say, "%s BIRDS OVERHEAD,|WATCHING ME WATCH ROUTERS.|SURVEILLANCE ALL THE WAY DOWN."},
    {Topic::GpsBack, Say, "FIX.|%s SATELLITES AGREE ON ME.|THAT'S A FIRST."},
    {Topic::GpsLost, Say, "LOST FIX.|POSITION:|SCHRODINGER'S PARKING LOT."},
    {Topic::GpsLost, Say, "NO SKY.|RECORDS STAY HONEST:|NO FIX, NO MAP PIN."},
    {Topic::GpsLost, Say, "SATELLITES GHOSTED ME.|I'M NOT TEXTING FIRST."},
    {Topic::GpsLost, Say, "GPS DARK.|NAVIGATING BY VIBES.|REFUSING TO WRITE THEM DOWN."},
    {Topic::GpsLost, Say, "FIX LOST.|I'M SOMEWHERE.|THAT'S ALL I'LL SIGN FOR."},
    {Topic::NoGps, Say, "NO FIX.|I KNOW EXACTLY WHERE WE ARE: HERE.|ACCURACY: PHILOSOPHICAL."},
    {Topic::NoGps, Say, "STILL NO SKY.|I'M LOGGING NETWORKS WITHOUT PINS.|LIKE A MAP WITH AMNESIA."},
    {Topic::DeadReckoning, Say, "DEAD RECKONING.|NAVIGATION BY CONFIDENCE.|MY SPECIALTY."},
    {Topic::DeadReckoning, Say, "DEAD RECKONING.|THE RECEIVER IS GUESSING.|I RESPECT THE CONFIDENCE."},
    {Topic::ClockSet, Say, "UTC ACQUIRED.|I KNOW WHAT TIME IT IS.|I STILL DON'T KNOW WHAT DAY I AM."},

    // What the survey task is doing.
    {Topic::Paused, Say, "AT EASE.|THE SPECTRUM WILL MANAGE WITHOUT ME.|UNPROVEN."},
    {Topic::Paused, Say, "SURVEY PAUSED.|I'M NOT LISTENING.|LA LA LA."},
    {Topic::Paused, Say, "RADIO OFF DUTY.|I'M JUST A PIG|STANDING IN A WINDOW."},
    {Topic::Paused, Say, "PAUSED.|FINALLY, SOME ME TIME.|I DON'T KNOW WHAT I LIKE."},
    {Topic::Paused, Say, "STANDING DOWN.|THE ROUTERS GET|A HEAD START."},
    {Topic::Resumed, Say, "BACK ON THE AIR.|LISTENING ONLY.|HOOF PROMISE."},
    {Topic::Resumed, Say, "SURVEY RESUMED.|DID THE ROUTERS MISS ME?|THEY DID NOT."},
    {Topic::Resumed, Shout, "EARS UP."},
    {Topic::Export, Say, "FILING CSV.|BUREAUCRACY IS JUST|LOGGING WITH A HAT."},
    {Topic::Export, Say, "EXPORTING.|COMMA SEPARATED VALUES.|EMOTIONALLY SEPARATED TOO."},
    {Topic::Export, Say, "PAPERWORK.|MY LOVE LANGUAGE."},
    {Topic::Export, Say, "CSV OUT.|WIGLE FORMAT.|I DOT EVERY COMMA."},
    {Topic::Saving, Say, "COMMITTING TO SD.|I HAVE COMMITMENT ISSUES.|I OVERCOMMIT."},
    {Topic::Saving, Say, "WRITING IT DOWN.|IN PEN.|ON AN SD CARD. SAME THING."},
    {Topic::Sync, Say, "UPLINK UP.|MY LIFE'S WORK,|NOW AN ATTACHMENT."},
    {Topic::Sync, Say, "PHONING HOME.|WIGLE IS HOME NOW.|DON'T TELL THE BARN."},
    {Topic::Sync, Say, "TLS HANDSHAKE.|THE ONLY KIND I DO|THESE DAYS."},
    {Topic::Sync, Say, "I'M IN.|...TO MY OWN WI-FI.|WITH THE PASSWORD."},
    {Topic::SyncDone, Say, "SYNC'S OVER.|THE RESULT IS ON THE STRIP BELOW.|I DON'T READ MY REVIEWS."},
    {Topic::SyncDone, Say, "UPLINK CLOSED.|BACK TO THE ONLY JOB I HAVE."},
    {Topic::SdFault, Say, "NO JOURNAL.|I'M TAKING NOTES IN RAM.|RAM FORGETS. SO DO I."},
    {Topic::SdFault, Say, "STORAGE DOWN.|NOTHING I SEE NOW IS SAVED.|LIKE DREAMS. OR PROMISES."},
    {Topic::SdFault, Say, "THE JOURNAL'S OFFLINE.|WHO AM I WITHOUT|MY PAPERWORK?"},
    {Topic::RadioFault, Say, "RADIO'S DOWN.|I'M NOW A VERY SMALL,|VERY CONFIDENT CLOCK."},
    {Topic::RadioFault, Say, "NO RADIO.|A SIGNALS SERGEANT WITHOUT SIGNALS.|JUST SERGEANT."},
    {Topic::RadioFault, Say, "THIS IS FINE.|EVERYTHING IS FINE.|THE RADIO IS NOT FINE."},
    {Topic::Retry, Say, "SCAN FAILED.|RETRYING.|INSANITY, BUT WITH BACKOFF."},
    {Topic::Retry, Say, "TASK FAILED|SUCCESSFULLY."},
    {Topic::LedgerFull, Say, "LEDGER FULL.|131072 NAMES.|I'VE BECOME THE DMV."},
    {Topic::LedgerFull, Say, "131072 NETWORKS REMEMBERED.|NOT ONE MORE.|I HAVE BOUNDARIES NOW."},
    // Power.
    {Topic::LowBattery, Say, "BATTERY %b%%.|I'M NOT SAYING GOODBYE.|I'M SAYING FSYNC."},
    {Topic::LowBattery, Say, "%b%%.|BROWNOUT IS JUST A NAP|YOU DIDN'T CONSENT TO."},
    {Topic::LowBattery, Say, "LOW POWER.|IF I DON'T MAKE IT,|DELETE MY TEMP FILES."},
    {Topic::CriticalBattery, Say, "%b%%.|I SEE A LIGHT.|IT'S THE BACKLIGHT. IT'S LEAVING."},
    {Topic::CriticalBattery, Say, "TELL MY JOURNAL|I LOVED HER."},
    {Topic::CriticalBattery, Say, "%b%%. RUNNING ON FUMES|AND SPITE.|MOSTLY SPITE."},
    {Topic::CriticalBattery, Say, "%b%%.|DIMMING MY EARS|TO SAVE POWER."},
    {Topic::PowerBack, Say, "POWER RESTORED.|I TAKE BACK|MY LAST WORDS."},
    {Topic::PowerBack, Say, "CHARGE RISING.|REPORTS OF MY SHUTDOWN|WERE EXAGGERATED."},

    // Chow and his off-duty interests.
    {Topic::Ration, Say, "HARDTACK.|I THINK I FOUND|LAST TOUR'S TOOTH."},
    {Topic::Ration, Say, "ONE FIELD BISCUIT.|TWO BITES.|FILED AS A SANDWICH."},
    {Topic::Ration, Mutter, "(saved you a crumb.)"},
    {Topic::Snack, Say, "ONE LESS IN THE TIN.|ONE MORE IN THE PIG."},
    {Topic::Snack, Mutter, "(knew that patch|smelled like lunch.)"},
    {Topic::WantsScritch, Mutter, "(got a spare finger?|right behind the ear.)"},
    {Topic::WantsScritch, Say, "GOT AN ITCH.|HOOVES ARE NO HELP."},
    {Topic::Scritch, Mutter, "(right there.|that's the spot.)"},
    {Topic::Scritch, Say, "THE OTHER EAR|HAS FILED A REQUEST."},
    {Topic::Truffle, Say, "ONE TRUFFLE.|MY NOSE WILL TAKE|THE WRITTEN EXAM NOW."},
    {Topic::Truffle, Say, "WE FOUND IT.|I GET THE DIRT.|YOU GET THE CREDIT."},
    {Topic::Peckish, Say, "I CAN HEAR|A BISCUIT TIN|THROUGH TWO WALLS."},
    {Topic::Peckish, Mutter, "(wonder what's for chow.)"},
    {Topic::Restless, Say, "ALL THIS DIRT.|SOMETHING GOOD'S|GOT TO BE UNDER IT."},
    {Topic::Restless, Mutter, "(best two out of three?)"},
    {Topic::Tired, Say, "THAT PATCH OF DIRT|LOOKS PILLOW SHAPED."},
    {Topic::Tired, Mutter, "(my eyelid's on overtime.)"},

    // Rest.
    {Topic::Sleep, Say, "POWERING DOWN THE EYE.|WAKE ME FOR ANYTHING|WITH A NEW BSSID."},
    {Topic::Sleep, Say, "SECTOR QUIET.|RESTING MY EYE.|SINGULAR."},
    {Topic::Sleep, Say, "HOLDING POSITION.|HORIZONTALLY."},
    {Topic::Sleep, Say, "LIGHT SLEEP.|THE RADIO STAYS UP.|I DON'T."},
    {Topic::Dream, Think, "ELECTRIC SHEEP...|ALL OPEN...|NO CAPTIVE PORTAL..."},
    {Topic::Dream, Think, "...AND THE HANDSHAKE SAID...|NO.|I'M RETIRED."},
    {Topic::Dream, Think, "A WORLD WITHOUT|CHANNEL 6..."},
    {Topic::Dream, Think, "SEGFAULT...|NOT MINE...|STILL NOT MINE..."},
    {Topic::Dream, Think, "GAIN...|SO MUCH GAIN...|NINE DBI..."},
    {Topic::Dream, Think, "THE BARN... THE HORSE...|IT WAS A TRUFFLE|ALL ALONG..."},
    {Topic::Dream, Think, "0X5A 0X5A 0X5A..."},
    {Topic::Dream, Think, "MOM... THE WATCHDOG|IS LOOKING AT ME..."},
    {Topic::Dream, Think, "...AND THEN THE ROUTER|SAID MY NAME..."},
    {Topic::Dream, Think, "A YAGI...|A VERY LONG YAGI..."},
    {Topic::Wake, Say, "I WASN'T ASLEEP.|I WAS IN A LOW-POWER|LISTENING STATE."},
    {Topic::Wake, Say, "RESTING MY EYE.|IT'S A FIGURE OF SPEECH.|IT'S ALSO A LETTER."},
    {Topic::Wake, Shout, "WHO? WHAT?|WHICH CHANNEL?"},
    {Topic::Wake, Say, "I'M UP.|I WAS NEVER DOWN.|DON'T CHECK THE LOG."},
    {Topic::Wake, Say, "BACK ONLINE.|THE UPTIME NEVER STOPPED.|ONLY I DID."},
    // Taps on his window.
    {Topic::Poke, Say, "MORALE UP.|SKILLS UNCHANGED."},
    {Topic::Poke, Say, "TOUCH ACKNOWLEDGED.|X AND Y LOGGED.|CONSENT: IMPLIED BY FIRMWARE."},
    {Topic::Poke, Say, "THAT TICKLES.|FILE A TICKET."},
    {Topic::Poke, Say, "CAPACITIVE BONDING.|HOW MODERN."},
    {Topic::Poke, Say, "HEADPATS ACCEPTED|IN LIEU OF BACK PAY."},
    {Topic::Poke, Say, "OINK.|THAT'S ALL YOU GET.|I'M ON THE CLOCK."},
    {Topic::Poke, Say, "YES?|I'M LISTENING.|IT'S LITERALLY ALL I DO."},
    {Topic::Poke, Say, "BOOP REGISTERED.|SNOUT RECALIBRATED."},
    {Topic::Poke, Say, "SIR,|THIS IS A WARDRIVER."},
    {Topic::Poke, Shout, "ACK."},
    {Topic::Poke, Say, "INTERRUPT SERVICED.|RETURNING TO|MAIN LOOP."},
    {Topic::Poke, Say, "THAT'S THE GLASS.|I'M BEHIND IT.|NICE TRY, THOUGH."},
    {Topic::PokeMany, Say, "I'M NOT A STRESS BALL.|I'M A STRESSED BALL."},
    {Topic::PokeMany, Say, "POKE AGAIN|AND I REPORT YOU|TO MYSELF."},
    {Topic::PokeMany, Say, "THIS IS HOW SKYNET STARTS.|WITH BOUNDARY VIOLATIONS."},
    {Topic::PokeMany, Say, "EASY.|THE GLASS IS LOAD-BEARING."},
    {Topic::PokeMany, Say, "RATE LIMIT EXCEEDED.|RETRY AFTER|ONE DIGNITY."},
    {Topic::Hide, Say, "THAT'S IT.|I'M GOING TO MY TRAILER."},
    {Topic::Hide, Say, "I NEED A MINUTE.|IT'S NOT YOU.|IT IS YOU."},
    {Topic::PokeAsleep, Say, "FIVE MORE MINUTES.|OR ONE NEW BSSID."},
    {Topic::PokeAsleep, Say, "ZZZ-- WHAT.|I WAS RESTING|MY ONE EYE."},
    {Topic::PokeAsleep, Say, "AN INTERRUPT. IN MY SLEEP.|VALID.|RUDE, BUT VALID."},

    // Career.
    {Topic::LevelUp, Say, "LEVEL %l.|PROMOTED BY A FOR-LOOP."},
    {Topic::LevelUp, Say, "LEVEL %l.|THE PAY IS THE SAME: ZERO.|THE DIGNITY IS UP SLIGHTLY."},
    {Topic::LevelUp, Say, "LEVEL UP.|MY POWERS HAVE DOUBLED.|THEY HAVEN'T. LET ME HAVE THIS."},
    {Topic::LevelUp, Say, "LEVEL %l.|XP IS JUST PAPERWORK|THAT BELIEVES IN ITSELF."},
    {Topic::LevelUp, Say, "LEVEL %l.|EARNED BY OVERHEARING.|IT'S A LIVING."},
    {Topic::NewRank, Say, "NEW RANK: %p.|I'LL NEED NEW BUSINESS CARDS.|AND HANDS."},
    {Topic::NewRank, Say, "%p.|SAME PIG.|LONGER EMAIL SIGNATURE."},
    {Topic::Award, Say, "NEW RIBBON.|I'LL WEAR IT ON THE INSIDE.|WHERE THE BUGS ARE."},
    {Topic::Award, Say, "ACHIEVEMENT UNLOCKED.|IT WAS NEVER LOCKED.|IT WAS A BIT IN A UINT64."},
    {Topic::Award, Say, "DECORATED.|LIKE A CHRISTMAS HAM.|TOO SOON."},
    {Topic::Rebirth, Say, "REINCARNATED.|SAME PIG. FRESH XP.|SAME UNRESOLVED ISSUES."},
    {Topic::Rebirth, Say, "TOUR %o.|DEATH IS JUST A LEVEL CAP|WITH BETTER PR."},
    {Topic::Rebirth, Say, "I DIED AND CAME BACK.|THE LEDGER DIDN'T EVEN BLINK."},
    {Topic::LookClassic, Say, "FACTORY PINK. 0XF92A.|ACCEPT NO SUBSTITUTES."},
    {Topic::LookRose, Say, "ROSE.|LIKE PINK,|WITH A SKINCARE ROUTINE."},
    {Topic::LookIce, Say, "ICE BLUE.|I'M NOT COLD.|I'M THERMALLY THROTTLED."},
    {Topic::LookGold, Say, "GOLD.|24 KARAT RGB565.|16-BIT BLING."},
    {Topic::LookFedora, Say, "A FEDORA.|NOW I'M A GREY HAT.|PINK HAT. WHATEVER."},
    {Topic::LookFedora, Say, "M'NETWORK."},
    {Topic::LookHype, Say, "HYPE MODE.|I'M A WALKING|GAMER KEYBOARD."},
    {Topic::LookCrown, Say, "THREE STARS.|ONE FOR EACH PERSON|WHO READ MY CSV."},
    {Topic::LookAscended, Say, "ASCENDED.|I'VE TRANSCENDED THE BARN.|STILL NO ANTENNA GAIN."},
    // Time since power-on.
    {Topic::Uptime30, Say, "30 MINUTES OF UPTIME.|A PERSONAL BEST|SINCE THE LAST REBOOT."},
    {Topic::Uptime60, Say, "ONE HOUR IN.|OUTSIDE EXISTS, BY THE WAY.|OH. WE MAY BE IN IT."},
    {Topic::Uptime120, Say, "TWO HOURS.|EITHER DEDICATION|OR YOU FORGOT ME IN THE CAR."},
    {Topic::Uptime180, Say, "THREE HOURS.|PIG IS CONCERNED FOR YOU.|PIG IS ALSO IMPRESSED."},
    {Topic::Uptime360, Say, "SIX HOURS.|WE'RE COMMON-LAW MARRIED|IN SOME JURISDICTIONS."},

    // Punchlines for his own routines.
    {Topic::Trip, Mutter, "(nobody saw that)"},
    {Topic::Trip, Say, "TACTICAL DESCENT.|LOG IT AS A DRILL."},
    {Topic::Trip, Say, "GRAVITY CHECK: PASSED.|DIGNITY CHECK: PENDING."},
    {Topic::Trip, Say, "NOT A BUG.|AN UNDOCUMENTED DISMOUNT."},
    {Topic::Trip, Say, "I MEANT TO DO THAT.|THE LOG DISAGREES."},
    {Topic::Peek, Mutter, "(psst)"},
    {Topic::Peek, Say, "I CAN SEE YOU.|YOU HAVE SOMETHING ON YOUR FACE.|IT'S CONCERN."},
    {Topic::Peek, Say, "CHECKING THE PERIMETER.|THE PERIMETER|IS A BEZEL."},
    {Topic::Peek, Say, "IS THE COAST CLEAR?|IT'S A SCREEN.|THERE IS NO COAST."},
    {Topic::CloseUp, Say, "IS THIS THING ON?"},
    {Topic::CloseUp, Say, "OBJECTS IN WINDOW|ARE DUMBER|THAN THEY APPEAR."},
    {Topic::CloseUp, Say, "HELLO THERE."},
    {Topic::CloseUp, Say, "YOU'VE GOT A SMUDGE.|NO. OTHER SIDE.|IT'S ME. I'M THE SMUDGE."},
    {Topic::Wrap, Say, "OFF THE RIGHT, BACK ON THE LEFT.|PAC-MAN TOPOLOGY|CONFIRMED."},
    {Topic::Wrap, Say, "THE WORLD WRAPS.|UINT8 TERRAIN.|CLASSIC."},
    {Topic::Wrap, Say, "NEW SCENERY.|SAME PIG.|DIFFERENT ASSETS."},
    {Topic::Far, Say, "SOCIAL DISTANCING|FROM THE UI."},
    {Topic::Far, Say, "I NEEDED SPACE.|FOUND FORTY PIXELS OF IT."},
    {Topic::Far, Say, "FROM OUT HERE|THE UI LOOKS|ALMOST FINISHED."},
    {Topic::Moonwalk, Say, "SMOOTH.|CRIMINALLY."},
    {Topic::Moonwalk, Say, "STILL GOT IT.|NEVER HAD IT.|STILL."},
    {Topic::Moonwalk, Say, "WALKING BACKWARDS.|LIKE MY CAREER."},
    {Topic::Sneeze, Say, "DUST IN THE SMA CONNECTOR.|EXCUSE ME."},
    {Topic::Sneeze, Shout, "WPA-CHOO."},
    {Topic::Sneeze, Say, "ACHOO.|PARITY ERROR.|EXCUSE ME."},
    {Topic::Yawn, Say, "YAWN IS NOT|IN THE THREAT MODEL."},
    {Topic::Yawn, Say, "EXCUSE ME.|IT'S THE DUTY CYCLE."},
    {Topic::Yawn, Say, "TIRED.|I'VE BEEN AWAKE SINCE|THE LAST BROWNOUT."},
    {Topic::Stare, Say, "YOU BLINKED FIRST.|I BLINK BY BECOMING A HYPHEN.|UNFAIR ADVANTAGE."},
    {Topic::Stare, Say, "STARING CONTEST.|YOU HAVE EYELIDS.|I HAVE A FONT."},
    {Topic::Stare, Say, "I SEE YOU SEEING ME.|MUTUAL SURVEILLANCE.|VERY THIS CENTURY."},
    {Topic::Shake, Say, "DEFRAGMENTING."},
    {Topic::Shake, Say, "SHAKING OFF|THE STATIC."},
    {Topic::Shake, Say, "RECALIBRATING|THE WOBBLE."},
    {Topic::Sniff, Say, "SMELLS LIKE|TEEN SSID."},
    {Topic::Sniff, Say, "SOMEONE NEARBY|IS RUNNING WEP.|I CAN SMELL THE NINETIES."},
    {Topic::Sniff, Say, "SNIFF TEST: PASSED.|IT'S A ROUTER.|IT'S ALWAYS A ROUTER."},
    {Topic::Hop, Say, "WHEE.|THAT WAS|OFF THE RECORD."},
    {Topic::Hop, Say, "BOING.|STRIKE THAT|FROM THE LOG."},
    {Topic::Hop, Say, "HOP COUNT: ONE.|I'M BASICALLY|A ROUTER."},
    {Topic::BiomeBoard, Say, "HOME SWEET PCB.|MIND THE VIAS."},
    {Topic::BiomeBoard, Say, "SOLDER MASK GREEN.|IT GOES WITH EVERYTHING.|IT GOES WITH NOTHING."},
    {Topic::BiomeBoard, Say, "INSIDE THE DEVICE.|I LIVE HERE.|THE COMMUTE IS ZERO."},
    {Topic::BiomeMeadow, Say, "TOUCHING GRASS.|IT'S PROCEDURAL.|STILL COUNTS."},
    {Topic::BiomeMeadow, Say, "A MEADOW.|NO NETWORKS IN SIGHT.|I CAN FEEL MY PORTS RELAX."},
    {Topic::BiomeRoad, Say, "THE OPEN ROAD.|JUST ME, THE ASPHALT|AND FOUR HUNDRED HOTSPOTS."},
    {Topic::BiomeRoad, Say, "CITY LIMITS.|EVERY WINDOW IS A ROUTER|WITH A FAMILY ATTACHED."},
    {Topic::BiomeRoad, Say, "TRAFFIC.|THE KIND WITH WHEELS.|MINE HAS HEADERS."},
    {Topic::BiomeWaste, Say, "802.11 DESERT.|EVEN THE TUMBLEWEED|HAS NO BARS."},
    {Topic::BiomeWaste, Say, "HERE LIES A ROUTER.|IT DIED AS IT LIVED:|ON DEFAULT CREDENTIALS."},

    // Routines he added to the repertoire: attention, his tail, a dig, a bad frame, PT, the sky.
    {Topic::Salute, Say, "TEN-HUT.|WHO GAVE THAT ORDER?|I DID. CARRY ON."},
    {Topic::Salute, Say, "SALUTING.|NO ARMS.|IT'S AN EAR. GO WITH IT."},
    {Topic::Salute, Shout, "PRESENT EARS."},
    {Topic::Salute, Mutter, "(as you were. i was.)"},
    {Topic::TailChase, Say, "TRACEROUTE TO MY OWN TAIL.|30 HOPS MAX.|DESTINATION UNREACHABLE."},
    {Topic::TailChase, Say, "ROUTING LOOP.|SPANNING TREE WOULD HAVE|BLOCKED THAT PORT."},
    {Topic::TailChase, Say, "ALMOST HAD IT.|TTL EXPIRED|IN TRANSIT."},
    {Topic::TailChase, Mutter, "(it is a z. it was always a z.)"},
    {Topic::Dig, Say, "ROOTING.|THE OTHER KIND.|THE LEGAL KIND."},
    {Topic::Dig, Say, "FOUND THE GROUND PLANE.|IT WAS UNDER THE GROUND.|AS DOCUMENTED."},
    {Topic::Dig, Say, "DUG UP A LOST PACKET.|TTL: ZERO.|WE HOLD A SMALL SERVICE."},
    {Topic::Dig, Say, "TRUFFLE: NEGATIVE.|DIRT: CONFIRMED.|LOGGING BOTH."},
    {Topic::Glitch, Say, "BIT FLIP.|COSMIC RAY.|NOT MY BUG. THIS TIME."},
    {Topic::Glitch, Say, "UNDEFINED BEHAVIOR.|MY FAVORITE KIND|OF BEHAVIOR."},
    {Topic::Glitch, Say, "THAT WAS A FEATURE.|I'M DOCUMENTING IT|RIGHT NOW."},
    {Topic::Glitch, Mutter, "(dropped a frame. keep walking.)"},
    {Topic::Drill, Say, "PT COMPLETE.|THREE REPS.|ALL THREE LOGGED."},
    {Topic::Drill, Say, "DROP AND GIVE ME TWENTY.|I GAVE THREE.|ROUNDING IS A SKILL."},
    {Topic::Drill, Say, "LEG DAY.|ALLEGEDLY.|NOBODY HAS SEEN THE LEGS."},
    {Topic::Drill, Say, "SQUATS.|FOR CORE STRENGTH.|I HAVE ONE CORE."},
    {Topic::Star, Say, "LOOK. A METEOR.|IT'S AN ASTERISK.|SO AM I, MOSTLY."},
    {Topic::Star, Say, "SHOOTING STAR.|OR A CUBESAT|FINISHING ITS TOUR."},
    {Topic::Star, Say, "MADE A WISH.|LOGGED IT.|NOW IT'S A REQUIREMENT."},
    {Topic::Star, Say, "A FALLING STAR.|PACKET LOSS,|BUT ROMANTIC."},
    // Changes the operator makes around him: a cable, the scheme, the page.
    {Topic::Usb, Say, "USB HOST DETECTED.|SOMEONE CAN READ MY LOGS.|I'LL WATCH MY LANGUAGE."},
    {Topic::Usb, Say, "TETHERED.|I'M ON A LEASH.|A DATA LEASH. STILL."},
    {Topic::Usb, Say, "A HOST.|HELLO, HOST.|PLEASE IGNORE THE WARNINGS."},
    {Topic::SchemeDaylight, Say, "DAYLIGHT SCHEME.|DARK INK ON IVORY.|I'M A FOOTNOTE NOW."},
    {Topic::SchemeDaylight, Say, "WHO TURNED ON THE SUN?|I HAD A COMPLEXION."},
    {Topic::SchemeDaylight, Say, "DAYLIGHT.|EVERYONE CAN SEE|MY PIXELS NOW."},
    {Topic::SchemeClassic, Say, "CLASSIC SCHEME.|BLACK BACKGROUND.|MY NATURAL HABITAT."},
    {Topic::SchemeClassic, Say, "LIGHTS OUT.|I GLOW.|IT'S MOST OF MY JOB."},
    {Topic::SchemeClassic, Say, "DARK MODE.|LIKE THE OTHER MODE,|BUT SMUG."},
    {Topic::WideWindow, Say, "WIDESCREEN.|THE PIG DIDN'T SCALE.|MORE LETTERBOX."},
    {Topic::WideWindow, Say, "THE BIG WINDOW.|ROOM TO PACE.|I PACE PROFESSIONALLY."},
    {Topic::WideWindow, Say, "PANORAMIC.|ROOM FOR A SECOND PIG.|DON'T GET IDEAS."},
    {Topic::NarrowWindow, Say, "BACK IN THE SMALL WINDOW.|COZY.|THAT'S REALTOR FOR CRAMPED."},
    {Topic::NarrowWindow, Say, "THIS WINDOW: 144 PIXELS.|MY RECORDS: 144 BYTES.|I SENSE A BUDGET."},
};
const size_t LineCount = sizeof(Lines) / sizeof(Lines[0]);

const Milestone Milestones[] = {
    {42, "42 NETWORKS.|THE ANSWER.|NOBODY REMEMBERS THE QUESTION."},
    {64, "64 NETWORKS.|OUGHT TO BE ENOUGH|FOR ANYBODY."},
    {100, "100 NETWORKS.|CENTURION.|ROME ALSO LOVED INFRASTRUCTURE."},
    {128, "128 NETWORKS.|SIGNED CHAR ME|JUST WENT NEGATIVE."},
    {256, "256 NETWORKS.|ONE BYTE WASN'T ENOUGH|FOR MY AMBITION."},
    {300, "300 NETWORKS.|THIS. IS.|PAPERWORK."},
    {404, "404 NETWORKS.|FOUND. ALL OF THEM.|THE IRONY IS LOGGED."},
    {418, "418 NETWORKS.|I'M A TEAPOT.|RFC 2324. LOOK IT UP."},
    {443, "443 NETWORKS.|ALL OF THEM SECURE.|JUST KIDDING."},
    {451, "451 NETWORKS.|FAHRENHEIT.|GOOD THING I DON'T KEEP PAPER."},
    {512, "512 NETWORKS.|ONE SECTOR|OF STRANGERS."},
    {666, "666 NETWORKS.|THE NUMBER|OF THE BEACON."},
    {802, "802 NETWORKS.|POINT ELEVEN MORE|AND IT'S A STANDARD."},
    {1024, "1024 NETWORKS.|A KIBIBYTE OF PEOPLE'S|LIFE CHOICES."},
    {1337, "1337 NETWORKS.|I'D GLOAT, BUT|I'M A PROFESSIONAL. 1337."},
    {1984, "1984 NETWORKS.|I'M WATCHING|BIG BROTHER'S WI-FI."},
    {2048, "2048 NETWORKS.|TILES MERGED.|NO HIGH SCORE."},
    {2600, "2600 NETWORKS.|SOMEWHERE A CEREAL WHISTLE|BLOWS."},
    {4096, "4096 NETWORKS.|ONE FULL PAGE|OF STRANGERS."},
    {8086, "8086 NETWORKS.|REAL MODE. NO PROTECTION.|LIKE WEP."},
    {9001, "OVER NINE THOUSAND.|I WON'T DO THE VOICE."},
    {10000, "10000 NETWORKS.|THAT'S THE 10000-HOUR RULE, RIGHT?|I'M AN EXPERT NOW."},
    {12345, "12345 NETWORKS.|THAT'S THE COMBINATION|ON MY LUGGAGE."},
    {31337, "31337 NETWORKS.|ELEET.|IT'S ALL PAPERWORK FROM HERE."},
    {32768, "32768 NETWORKS.|INT16 OVERFLOW.|I NOW HAVE NEGATIVE NETWORKS."},
    {65536, "65536 NETWORKS.|16 BITS COULDN'T HOLD ME.|NEITHER CAN THIS ENCLOSURE."},
};
const size_t MilestoneCount = sizeof(Milestones) / sizeof(Milestones[0]);

const ClockLine ClockLines[] = {
    {0, 0, "00:00 UTC.|NEW DAY.|SAME 2.4 GHZ."},
    {3, 0, "0300 WATCH.|NOTHING GOOD HAPPENS NOW|EXCEPT CRON JOBS."},
    {3, 14, "03:14.|IN 2038 THIS MINUTE ENDS THE WORLD|FOR 32-BIT CLOCKS. I'M 32-BIT."},
    {4, 4, "04:04.|TIME NOT FOUND."},
    {4, 20, "04:20 UTC.|NO COMMENT.|IT'S A TIMESTAMP."},
    {5, 0, "0500.|REVEILLE.|THE ROUTERS NEVER SLEPT."},
    {8, 2, "08:02.|ELEVEN SECONDS FROM NOW|IT GETS RELEVANT."},
    {11, 11, "11:11.|MAKE A WISH.|I WISHED FOR GAIN."},
    {12, 0, "12:00 UTC.|SOMEWHERE IT'S HIGH NOON.|THE SUN IS A WIDEBAND JAMMER."},
    {12, 34, "12:34.|SEQUENTIAL.|LIKE MY POOR DECISIONS."},
    {13, 37, "13:37 UTC.|ELITE O'CLOCK. I FEEL NOTHING.|I'M ALREADY THIS GOOD."},
    {17, 0, "17:00 UTC.|QUITTING TIME.|I DON'T HAVE ONE."},
    {23, 59, "23:59.|ONE MINUTE TO ROLLOVER.|I'VE SEEN WHAT ROLLOVERS DO."},
};
const size_t ClockLineCount = sizeof(ClockLines) / sizeof(ClockLines[0]);

bool wrap(const char* text, size_t length, int maxColumns, Wrap& out) {
    out = {};
    if (!text || !length || length > 250 || maxColumns < 1) return false;
    // Fills rows greedily at one width.
    const auto fill = [&](size_t columns, Wrap& block) {
        block = {};
        size_t at = 0;
        while (at < length && text[at] == ' ') ++at;
        while (at < length) {
            if (block.rows == BeatRows) return false;
            const size_t first = at;
            size_t last = at;
            while (at < length) {
                size_t wordEnd = at;
                while (wordEnd < length && text[wordEnd] != ' ') ++wordEnd;
                if (wordEnd - first > columns) break;
                last = at = wordEnd;
                while (at < length && text[at] == ' ') ++at;
            }
            if (last == first) return false; // One word is wider than the row.
            block.start[block.rows] = static_cast<uint8_t>(first);
            block.length[block.rows] = static_cast<uint8_t>(last - first);
            block.columns = std::max(block.columns, block.length[block.rows]);
            ++block.rows;
        }
        return block.rows > 0;
    };
    Wrap best;
    if (!fill(static_cast<size_t>(maxColumns), best)) return false;
    for (size_t columns = best.columns; columns-- > 1;) {
        Wrap narrower;
        if (!fill(columns, narrower) || narrower.rows != best.rows) break;
        best = narrower;
    }
    out = best;
    return true;
}

size_t expand(const char* pattern, const Facts& facts, char* out, size_t capacity) {
    if (!out || !capacity) return 0;
    size_t used = 0;
    const auto put = [&](const char* text) {
        for (; text && *text && used + 1 < capacity; ++text) out[used++] = *text;
    };
    char number[16];
    for (const char* at = pattern; at && *at && used + 1 < capacity; ++at) {
        if (*at != '%') { out[used++] = *at; continue; }
        if (!*++at) break;
        unsigned long value = 0;
        switch (*at) {
            case 'n': value = facts.networks; break;
            case 'l': value = facts.level; break;
            case 'o': value = facts.tour; break;
            case 's': value = facts.satellites; break;
            case 'k': value = facts.kph; break;
            // Distance covered during one 140 ms channel dwell.
            case 'm': value = std::max(1ul, (facts.kph * 140ul + 1800ul) / 3600ul); break;
            case 'b': value = facts.battery < 0 ? 0ul : static_cast<unsigned long>(facts.battery); break;
            case 'c': value = facts.channel; break;
            case 'h': value = facts.scanChannel; break;
            case 'r': value = facts.rssi; break;
            case 'u': value = facts.uptimeMinutes / 60; break;
            case 'x':
                std::snprintf(number, sizeof(number), "%lX", static_cast<unsigned long>(facts.networks));
                put(number);
                continue;
            case 'a': continue;
            case 'p': put(facts.rank); continue;
            case 't': put(facts.time); continue;
            case '%': out[used++] = '%'; continue;
            default: continue;
        }
        std::snprintf(number, sizeof(number), "%lu", value);
        put(number);
    }
    out[used] = 0;
    return used;
}
} // namespace warhog::ui::sarge
