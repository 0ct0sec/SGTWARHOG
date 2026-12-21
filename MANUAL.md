```text
 ┌──────────────────────────────────────────────────────────────────────────┐
 │  FM 1-OINK                                    HQ, DEPT. OF THE PIGSTY    │
 │                                                                          │
 │            OPERATOR'S FIELD MANUAL, SGT. WARHOG, DUAL-BAND               │
 │         (Waveshare ESP32-C5-Touch-LCD-2.8, SparkFun NEO-M8U)             │
 │                                                                          │
 │                 ^   ^        DISTRIBUTION: UNLIMITED.                    │
 │              .-'-----'-.     READERSHIP: HISTORICALLY ZERO.              │
 │             |  o    00  |~   SUPERSEDES: NOTHING. NOBODY WROTE ONE.      │
 │              '-v-----v-'                                                 │
 └──────────────────────────────────────────────────────────────────────────┘
```

> **SGT. WARHOG:** `RTFM, THEY SAID. I AM THE FM. NOBODY READS ME.`

You are reading him. He has noticed. He is pretending not to be moved.

## Contents

| | Chapter | | Chapter |
| --- | --- | --- | --- |
| 0x00 | [Read this first](#---0x00----read-this-first) | 0x08 | [The MODE key](#---0x08----the-mode-key) |
| 0x01 | [Kit list and assembly](#---0x01----kit-list-and-assembly) | 0x09 | [VISION: where is it strongest](#---0x09----vision-where-is-it-strongest) |
| 0x02 | [Flashing the pig](#---0x02----flashing-the-pig) | 0x0A | [SPECTRUM: the band, live](#---0x0a----spectrum-the-band-live) |
| 0x03 | [First boot](#---0x03----first-boot) | 0x0B | [FPV VIDEO: radio-powered spying on your own drone](#---0x0b----fpv-video-radio-powered-spying-on-your-own-drone) |
| 0x04 | [RECON: the survey](#---0x04----recon-the-survey) | 0x0C | [Real-life scenarios](#---0x0c----real-life-scenarios) |
| 0x05 | [AAR LOG: paperwork and WiGLE](#---0x05----aar-log-paperwork-and-wigle) | 0x0D | [Fault codes and what they want](#---0x0d----fault-codes-and-what-they-want) |
| 0x06 | [COMMS: settings, keyboard, QR](#---0x06----comms-settings-keyboard-qr) | 0x0E | [Rules of engagement](#---0x0e----rules-of-engagement) |
| 0x07 | [WARHOG: the sergeant](#---0x07----warhog-the-sergeant) | 0x0F | [Under the hood](#---0x0f----under-the-hood) |

---

## --[ 0x00 ]-- Read this first

**What you have.** A passive dual-band Wi-Fi survey logger with a GPS, a spectrum analyser, an analog FPV video receiver and a pig. The pig is load-bearing. Remove him and the firmware still works, but it stops being funny, and then what's the point of any of us.

**How this manual talks.**

- `MONOSPACE CAPITALS` are words on the screen: buttons, captions, notices.
- **Bold** is a button you tap or a thing you must not skip.
- `> SGT. WARHOG:` is the sergeant talking. His lines are colour commentary. The facts are in the captions and in this manual, never in his balloon. He knows. He's fine with it. He's mostly fine with it.

**The three golden rules.**

1. The microSD card goes in **before** power-on and comes out **after** power-off. The slot is not hot-swap. Treat it like a cake in the oven: open the door early and everybody gets a worse cake.
2. Set your **`country`** before your first drive. The default is `PL`. Radio law follows borders. The pig doesn't, but his channel list should.
3. **Nothing in this firmware transmits at anyone.** It listens. The only time it talks is to sync time and upload to WiGLE over Wi-Fi you saved yourself.

---

## --[ 0x01 ]-- Kit list and assembly

### The bill of materials

| # | Part | Notes | Where |
| --- | --- | --- | --- |
| 1 | **Waveshare ESP32-C5-Touch-LCD-2.8** | ESP32-C5 with 8 MB PSRAM and 32 MB flash, 2.4/5 GHz Wi-Fi 6, 240×320 IPS touch, microSD, IMU, RTC, charger. Comes with or without a battery: get the one with. | [product](https://www.waveshare.com/esp32-c5-touch-lcd-2.8.htm) · [docs](https://docs.waveshare.com/ESP32-C5-Touch-LCD-2.8) |
| *or* | **Waveshare ESP32-C5-Touch-LCD-3.5** | The bigger one. Different GPS, same pig. Items 2 to 5 are for the 2.8: see [the 3.5-inch board](#the-35-inch-board). | [product](https://www.waveshare.com/esp32-c5-touch-lcd-3.5.htm) · [docs](https://docs.waveshare.com/ESP32-C5-Touch-LCD-3.5) |
| 2 | **SparkFun GPS Dead Reckoning Breakout, NEO-M8U** (GPS-16329) | GNSS plus an IMU that keeps guessing your position through tunnels. That's "untethered dead reckoning", or as your uncle calls it, "driving". | [product](https://www.sparkfun.com/products/16329) · [hookup guide](https://learn.sparkfun.com/tutorials/sparkfun-gps-dead-reckoning-neo-m8u-hookup-guide) |
| 3 | **GNSS antenna** with SMA plug | The breakout has a U.FL socket and no antenna. Without one, it's a very confident paperweight. | [SparkFun GPS-00177](https://www.sparkfun.com/products/177) |
| 4 | **U.FL to SMA pigtail** | Joins 2 and 3. Mate U.FL straight down, gently. U.FL is rated for a heroic thirty or so matings. Don't use them all on day one. | [SparkFun WRL-09145](https://www.sparkfun.com/products/9145) |
| 5 | **Qwiic cable, 100 mm** | GPS to the board's I²C socket. | [SparkFun PRT-17259](https://www.sparkfun.com/products/17259) |
| 6 | **microSD**, FAT32 | Waveshare specifies up to 64 GB. Use a real brand. The one from the petrol station is a lottery ticket that stores files. | the drawer |
| 7 | **3.7 V LiPo**, single cell, MX1.25 2-pin | Only if your kit came without one. The author's cases fit a 42 × 27 × 6 mm cell. **Check polarity first.** Reversed LiPos don't explode often. Once is plenty. | anywhere careful |
| 8 | **USB-C cable** | Power, flashing and the console. Must carry data. Half the cables in your drawer are charge-only liars. | the other drawer |
| opt | **Analog 5.8 GHz FPV transmitter** | Something for FPV VIDEO to watch: a whoop such as the [BetaFPV Air65](https://betafpv.com/products/air65-brushless-whoop-quadcopter), any analog quad, or a bench VTX with a camera. | hobby shop |
| opt | **[WiGLE](https://wigle.net) account** | Free. Your API name and token live on the account page. Not your website password. Never your website password. | wigle.net |

### Wiring the GPS

The board has **two** small four-pin sockets that look alike and are not alike. One is I²C. One is UART. They are like identical twins where one of them is a lawyer: you need to know which one you're talking to.

**I²C / DDC (the default).** Use the board's **I2C** socket (SH1.0, GPIO0/GPIO1) and the M8U's Qwiic socket. The firmware talks to the receiver at address `0x42`.

| Board I2C socket | NEO-M8U Qwiic |
| --- | --- |
| 3V3 | 3V3 |
| GND | GND |
| SDA (GPIO0) | SDA |
| SCL (GPIO1) | SCL |

> **WARNING.** A cable that fits is not a cable that's right. Read the signal labels on **both** boards before you apply power. Colours on a cable are a mood, not a contract.

**UART (if you insist).** Use the board's **UART** socket and add `"gps_transport": "uart"` to `warhog.json`.

| Board UART socket | NEO-M8U |
| --- | --- |
| GND | GND |
| GPIO12 / RX | TX |
| GPIO11 / TX | RX (so the pig can ask for NAV-PVT and fusion status) |
| 3V3 | 3.3 V supply input, after checking the breakout's schematic |

The receiver's factory UART speed is 9600 8N1. Don't feed 5 V to anything here. The C5 is a 3.3 V chip with a 3.3 V attitude.

**Not supported:** USB GPS dongles. The C5's USB-C port does power, flashing and the console, and cannot host a USB device. It is a port of strong boundaries.

### The 3.5-inch board

Everything in this manual is written for the 2.8 and holds for the **ESP32-C5-Touch-LCD-3.5**, except what's in this table. Same pages, same buttons, same pig, drawn larger.

| | On the 3.5 |
| --- | --- |
| **Screen** | 320×480. Every page is the 2.8's page stretched to fill the glass, so Sarge is a little wider. He's calling it muscle. The FPV picture stays 4:3. |
| **GPS** | A Quectel **LC76G** over I²C, and only that. The NEO-M8U isn't supported here, and neither is UART: the header's UART pins don't reach the chip as the board ships. `gps_transport` and `gps_baud` are ignored. |
| **GPS fix box** | Reads `NMEA` with a fix and `FUSION UNKNOWN` under it. That's normal here, not a fault. The LC76G has no motion sensors, so there's no `FUSED`, no `DR`, and no guessing through [The Tunnel](#scenario-7-the-tunnel). |
| **Flash** | The same 32 MB, with every image [where it sits on the 2.8](#what-ends-up-where). |
| **Battery** | The voltage comes from the board's own power chip. The readout works the same way. |

| Board header | LC76G |
| --- | --- |
| 3V3 | 3V3 |
| GND | GND |
| SDA (GPIO27) | SDA |
| SCL (GPIO26) | SCL |

> **WARNING.** A 2.8 firmware on a 3.5, or the other way round, won't work. The pins are different and the pig can't tell. Read the box.

### A case

The author's enclosures are still in the workshop being argued with. Until they're out, the board's own standoffs, a ziplock bag, or a 3D-printed box of your own design all work. Leave the touch glass, the microSD slot, USB-C and the GPS antenna clear. Keep metal away from the antennas. Tape is not a case, but it's not *not* a case.

---

## --[ 0x02 ]-- Flashing the pig

### From source (Windows, PowerShell)

You need [Git](https://git-scm.com/) and Python. Then:

```powershell
git clone --depth 1 --branch v5.5.5 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git .tools/esp-idf
& .\.tools\esp-idf\install.ps1 esp32c5
& .\tools\build.ps1
```

That builds all three images (Recon, Spectrum, FPV Video) and a `merged-binary.bin`. Now find your board's port in Device Manager under **Ports (COM & LPT)**. Unplug it, see which COM vanishes, plug it back. That's the one. Congratulations, you've performed differential diagnosis.

```powershell
& .\tools\build.ps1 -Flash -Port COM5
```

The script refuses to flash without an explicit port, because guessing ports is how people flash their 3D printer with a pig.

### From source (Linux, macOS, an already-installed IDF)

Activate ESP-IDF **v5.5.5** for target `esp32c5` and run `idf.py build` from the repository root. The Spectrum image pins this exact IDF version on purpose. It talks to radio internals that change between releases, and it would rather refuse to build than lie to you.

### For the 3.5-inch board

On Windows, add `-Board ws35` to either `build.ps1` line. Anywhere else, name the board and give it its own build folder:

```sh
idf.py -B build/ws35 -DSDKCONFIG=build/ws35/sdkconfig -DWARHOG_BOARD=ws35 build
```

Name no board and you get the 2.8. A build folder belongs to the board it was made for. `build.ps1` has just the one, so delete `build` and `sdkconfig` before you switch. Forget, and the build stops and says so, which beats finding out from a dark screen.

### From a release package

A release zip holds the images, a `manifest.json` with SHA-256 sums and a `FLASH.txt` that holds the exact `esptool` line. Close every serial monitor, put your real port in place of `PORT`, run it from the extracted folder:

```sh
python -m esptool --chip esp32c5 --port PORT --no-stub write_flash --flash_mode dio --flash_freq 80m --flash_size 32MB <offsets and files from FLASH.txt>
```

The 3.5's package is called `sgtwarhog-ws35-…`. Its line is the same and its images aren't, so check the name before you flash.

### What ends up where

| Offset | Image | Job |
| --- | --- | --- |
| `0x2000` | bootloader | Wakes up first, takes no credit. |
| `0x8000` | partition table | The seating chart. |
| `0x10000` | **Recon** (factory) | Wardrive, the sergeant, logs, settings, WiGLE. |
| `0x810000` | boot selection | Remembers which image runs next. |
| `0x820000` | **Spectrum** (`ota_0`) | Spectrum analyser and Vision. |
| `0xC20000` | **FPV Video** (`ota_1`) | The analog video viewer. |

Switching modes restarts the unit into another image. That's why some mode changes ask first: the survey stops while another image has the radio. One radio, three jobs, zero multitasking. Like a dad at a barbecue.

---

## --[ 0x03 ]-- First boot

<p align="center"><img src="docs/media/boot-wardrive.gif" alt="The urboarOS boot screen: a boar chews its tail while wardrive init types in and log lines appear over a progress meter" width="480"></p>

Every image boots through **urboarOS**: the boar chews its tail, `wardrive init` types itself in and the startup log scrolls past. The last line stays up for 320 ms when everything's fine and 1.6 seconds when it isn't, so a warning gets a moment to be read. With **Reduced motion** on, the boar stands still and the command appears at once.

| Boot fault | |
| :---: | --- |
| ![A wardrive boot showing a WARN tag and journal offline](docs/media/boot-fault.png) | `WARN` and `FAIL` lines are real. `journal offline` means no usable SD journal: power down, check the card, see [0x0D](#---0x0d----fault-codes-and-what-they-want). |

### The configuration file (optional, but do the `country` bit)

Copy [`config/warhog.example.json`](config/warhog.example.json) to the **root of the SD card** as `warhog.json`, edit, reboot. Everything except hardware settings can also be done on the touchscreen.

| Setting | Meaning |
| --- | --- |
| `country` | Two-letter operating country. Default `PL`. **Set it.** |
| `gps_transport` | `ddc` (default, I²C at `0x42`) or `uart` (RX GPIO12, TX GPIO11). |
| `gps_baud` | UART receive speed: 9600 (default), 19200, 38400, 57600 or 115200. |
| `wifi_networks`, `active_wifi` | Up to five `{ssid, password, hidden}` profiles, and the zero-based index used for time sync and uploads. An empty password means open Wi-Fi. |
| `wigle_api_name`, `wigle_api_token` | Your WiGLE **API** credentials from the account page. |
| `auto_sync` | Sync by itself when the chosen SSID is in range. Retries at most every five minutes and waits while you're editing. |
| `donate` | WiGLE's commercial-use donation flag. Default `false`. |
| `brightness` | 5–100 %, default 75. |
| `daylight` | `true` for the light scheme. |
| `screen_timeout_seconds` | 1–3600, or 0 for always on. Default 60. |
| `reduced_motion` | Parks the sergeant in one still pose. No routines, no scenery scroll, no balloon. |

> **NOTE.** Credentials are stored in plain text on the SD card, because the alternative was a key you would also store in plain text on the SD card. They never go to the logs. Don't lend your card to people you wouldn't lend your Wi-Fi password to.

### The tour

Four tabs along the bottom, the **MODE** key in the top-right corner, and nothing hidden behind a long-press.

| Tab | It's for |
| --- | --- |
| `RECON` | The survey: networks on file, bands, last reception, GPS fix, scan channel. |
| `WARHOG` | The sergeant: care, service record, cosmetics, rebirth. |
| `AAR LOG` | After-action report: the journal, CSV export, WiGLE upload receipts. |
| `COMMS` | Wi-Fi, WiGLE, GPS status and all the settings. |

The screen sleeps after **60 seconds** without a touch. Surveying, GPS and logging carry on in the dark. The first tap only wakes the screen, so you can't wake the pig straight onto a button you didn't mean. Somebody thought about that. It was the pig. He's proud of it.

---

## --[ 0x04 ]-- RECON: the survey

| Recon | Dead reckoning |
| :---: | :---: |
| ![The Recon page: 1921 networks on file, a split by band, the last network heard, a FUSED GPS fix with 14 satellites and the scan on channel 44](docs/media/recon.png) | ![Recon with a DR fix: the position comes from dead reckoning alone](docs/media/recon-dead-reckoning.png) |

Power on and the survey starts. It hops every permitted 2.4 and 5 GHz channel for your `country`, listening about 140 ms on each, and writes every reception to the SD journal.

> **SGT. WARHOG:** `140 MS PER CHANNEL. SPEED DATING FOR ROUTERS.`

**Reading the page.**

- `NETWORKS ON FILE` is the size of the lifetime ledger, with the 2.4/5 GHz split under it.
- `LAST RX` is the last network heard: its name, channel and level. A name is data the router chose. It is not narration. If a router calls itself `PIG_IS_A_COP`, that's the router's opinion.
- `SD LOG` says whether the journal is recording.
- **PAUSE** stops scanning. **RESUME** starts it again. The pig doesn't sulk. Visibly.

**The GPS fix box.**

| Reads | Means |
| --- | --- |
| `FUSED` | The M8U is using satellites and its own motion sensors together. Best case. |
| `DR` | Dead reckoning alone: no satellites, the receiver is estimating from motion. Tunnels, car parks, your aunt's cellar. |
| `GNSS` | Satellites only. |
| `NMEA` | There's a position, but the fallback message doesn't say how it was made. |
| `NO GEOTAG` | Reported accuracy is worse than 100 m. The fix stays on screen, and the pig refuses to stamp it on evidence. He has standards. Some. |

The line under the fix shows the receiver's fusion or calibration state. `IMU CALIBRATED` is the one you want. Calibration takes a drive. See [The Tunnel](#scenario-7-the-tunnel).

A network gets journalled when it's new, when the pig has a fix and UTC he didn't have before, when your listening position moved at least 25 m, or when its radio details changed. That way old regulars get updated without the card filling with the same router saying hello ten thousand times.

**Battery.** The top bar shows voltage, an estimated charge and, once the drain has settled, a rough time left. `USB` means a computer is talking to it over USB. `V HELD` means a reading failed and the last good one is shown for up to 30 seconds. **Tap the battery readout** for the battery log: it can learn your pack's real runtime. See [The Battery Ritual](#scenario-9-the-battery-ritual).

| Battery log | Daylight scheme |
| :---: | :---: |
| ![The battery log page with a runtime profile and the CSV folder](docs/media/battery-log.png) | ![The Recon page in the Daylight scheme: deep teal on ivory](docs/media/recon-daylight.png) |

---

## --[ 0x05 ]-- AAR LOG: paperwork and WiGLE

![The AAR LOG page: observations and mapped networks, and upload file counts for ready, processing, processed and review](docs/media/aar-log.png)

The journal is `/warhog/journal.bin`, and it's the source of truth. Every 144-byte record carries a version, a sequence number and a CRC. If the power goes mid-write, the torn last record gets trimmed at the next boot. If a complete record is corrupt, writing stops and the original is kept untouched for you to rescue. The sergeant calls this "fsync after every record". Some call it paranoia. He calls it a personality.

**Export.** Tap **EXPORT CSV**. The pig writes WiGLE-format `survey-FIRST-LAST.csv` batches to `/warhog` and tells you how many it saved, or that the files are already current, or that nothing in the journal qualifies. To qualify, a reception needs a fresh fix, good to 100 m, and valid UTC. The location is the one from the moment of capture. A later fix never rewrites earlier evidence. No fake tracks, no interpolation, no vibes.

**Upload.** With a saved Wi-Fi network and a WiGLE API key, **SYNC WIGLE** uploads the ready files and the survey resumes afterwards. The counters:

| Counter | Means |
| --- | --- |
| `READY` | Distinct CSVs waiting to go. Identical files share one upload even when their names differ. |
| `PROCESSING` | WiGLE accepted them and is chewing. |
| `PROCESSED` | WiGLE's done (status `D`). They're on the map now. You're a cartographer. Put it on your CV. |
| `REVIEW` | Sending was interrupted, or the receipt is missing or rejected. The pig won't guess. Compare those against your WiGLE upload history. |

`CHECKING SAVED CSV FILES` after boot means the pig is re-verifying old exports against the journal, one file per scan, while surveying carries on. On a big card this takes several minutes. Let him. He's counting.

**Backing up.** Copy the journal, the CSVs, the `.receipt` files and the `.sent` markers **together**. With a marker or receipt the pig can rebuild a lost CSV from its original journal range. Without them he only has his word, and his word is drawn in punctuation.

**Full diagnostic export** (every observation, including the ones WiGLE won't take) runs on a PC from the host build:

```sh
./build-host/components/warhog_core/journal_export --input journal.bin --output records.csv --format diagnostic
```

---

## --[ 0x06 ]-- COMMS: settings, keyboard, QR

| COMMS | Local settings |
| :---: | :---: |
| ![The COMMS page showing saved Wi-Fi, a saved WiGLE key and a FUSED GPS with 14 satellites](docs/media/comms.png) | ![The local settings editor with Wi-Fi profiles, WiGLE account, auto sync, reduced motion and display](docs/media/local-settings.png) |

**First time:** **ADD WI-FI** (on AAR LOG or COMMS) opens the network form. Type the name and password, then **Keep Edits → Back → Save Changes**. With a network saved, **SYNC TIME** gets UTC over Wi-Fi. Add a WiGLE key and the button becomes **SYNC WIGLE**.

**EDIT SETTINGS** opens the editor. Up to five Wi-Fi profiles. **Use for sync** picks which one uploads. An `UNSAVED` tag follows a changed draft around like a guilty conscience, and leaving it asks **Discard** or **Keep editing**. Surveying keeps going while you edit.

| Keyboard | Share a network |
| :---: | :---: |
| ![The touchscreen keyboard typing the SSID COFFEE_AND_POOR_DECISIONS](docs/media/keyboard.png) | ![A Wi-Fi QR code on screen](docs/media/wifi-qr.png) |

**The keyboard** has lowercase, uppercase and symbol pages. Passwords and tokens stay masked until you tap **Show**. **OK** keeps the field, **Cancel** throws it out. It types printable ASCII. If your SSID is in emoji, the pig will keep your bytes intact for connecting and show you a `?`, which is honestly the correct reaction.

**Share QR** on a saved profile shows a code your friend's phone camera can join. It contains the password. It vanishes on a tap. Use it to get your guests onto your Wi-Fi without reading `Tr0ub4dor&3` out loud across a dinner table.

**Display.** Two schemes: **Classic** (the pig in P1NK `0xF92A` on black, coral buttons, dark teal panels) and **Daylight** (deep teal on ivory, the pig in berry ink, for people who go outside). Brightness steps by 5 %. Sleep after **30 sec**, **1 min**, **5 min** or **Always on**.

![The display settings page: Classic and Daylight, brightness, and the sleep timer](docs/media/display.png)

---

## --[ 0x07 ]-- WARHOG: the sergeant

| His page | His day |
| :---: | :---: |
| ![The WARHOG page: Sarge in his window, rank SIGNAL SGT, level 42](docs/media/warhog.png) | ![Sarge going about his day in his window](docs/media/warhog-live.gif) |

Sgt. Warhog lives in a window on **RECON** and **WARHOG**. A fan spins inside the circuit board, a windmill turns in the meadow, a cable car crosses town and a pumpjack works the wastes. He patrols, sniffs, peeks round the frame, wanders off toward the horizon, comes up to the glass and now and then falls over. A new network startles him, more so when it's close. When the GPS says you're moving, he sets off at your pace. Leave him four minutes and he dozes.

**Tap his window** to poke him. Tap beside him to turn him round. He tolerates about six. After that he files a complaint, internally.

> **SGT. WARHOG:** `MY EYE IS THE LETTER O. MY NOSE IS TWO ZEROES. I'M 60% PUNCTUATION.`

### Care: chow, spirit, energy

Open **WARHOG → CARE**.

| Field care | Truffle hunt |
| :---: | :---: |
| ![Field care: chow, spirit and energy meters with feed, play and nap](docs/media/field-care.png) | ![A truffle hunt: empty patch, Sarge sniffs to the right](docs/media/truffle-hunt.png) |

| Action | What happens |
| --- | --- |
| **Feed** | A field ration. Chow fills. |
| **Play** | A truffle hunt in three patches. A miss gets you a clue about which way. Costs one energy to save a find, and needs two to start. A saved find fills spirit and goes in the tin if there's room. |
| **Practice** | When spirit is full and he has two energy, **Play** becomes free practice. Take your time. No energy, no bond, no judgement. |
| **Nap** | Refills energy. The most relatable button on the device. |
| **Scratch his ear** | Tap his picture on the care screen. He leans in. Low spirit comes up to three bars, even at zero energy. |

His needs only drain while his window is on screen: chow every eight minutes, spirit every twelve, energy every sixteen. Close the window, let the screen sleep or power down and his clock stops. **There's no neglect penalty.** You can go on holiday. He'll be exactly as hungry as when you left, which is the best thing anybody's ever said about a pet.

**Tin.** Holds three truffles. **Give Snack** restores up to two chow and one energy. Care stays in the device flash and works without an SD card.

**Bond and tricks.** Feeding, playing or napping when that need is at two bars or lower earns a bond point.

| Bond | Rank | Trick |
| --- | --- | --- |
| 3 | Mess Mate | Salutes with an ear |
| 10 | Bunk Mate | Chases his tail. The tail wins. |
| 25 | Old Guard | The moonwalk |

| Bond tricks | The moonwalk, at 25 bond |
| :---: | :---: |
| ![The bond tricks page: salute and spin learned, moonwalk at 25 bond](docs/media/bond-tricks.png) | ![Sarge moonwalking across his window](docs/media/sarge-moonwalk.gif) |

### Progress, ranks, rebirth

New networks earn XP: **10** each, **+5** on 5 GHz, **+2** for a hidden name, **+3** for WPA3. Rescanning the same router, rebooting, changing pages and poking the pig earn nothing. He checked. Level *L* needs `25 × (L−1) × L` XP, so level 100 is about **25,000 new networks**. Consider your bus pass an investment.

| Levels | Rank | Levels | Rank |
| --- | --- | --- | --- |
| 1–10 | BOOT PIG | 51–60 | FIELD SCRIBE |
| 11–20 | PACKET PRIVATE | 61–70 | SPECTRUM NCO |
| 21–30 | RF SCOUT | 71–80 | WIRELESS WARRANT |
| 31–40 | BSSID CLERK | 81–90 | WARHOG ACTUAL |
| 41–50 | SIGNAL SGT | 91–100 | BRASS LIABILITY |

**Service record.** **WARHOG → RECORD** lists 13 awards: first contact, ten, a hundred, a thousand and five thousand networks, 5 GHz scout, dual band, map detail, fused fix, hidden SSID, WPA3 spotter, level 100 and re-enlisted. Tap one to see what earns it.

| Service record | Re-enlist |
| :---: | :---: |
| ![The service record listing awards](docs/media/service-record.png) | ![Re-enlist: return to level 1, keep networks, achievements, looks, bond, tricks and truffles](docs/media/re-enlist.png) |

**Looks.** Rose, Ice and Gold unlock at levels 10, 25 and 50. At 100, **REBIRTH** resets the level to 1 and keeps the network ledger, the awards, the looks, the bond, the tricks and the truffles. Each new life unlocks one more: Fedora, Hype, Star Crown, Ascended. Spiritual growth, with a CRC.

![Eight looks: Classic, Rose, Ice, Gold, Fedora, Hype, Star Crown and Ascended](docs/media/sarge-looks.png)

The lifetime identity memory holds **131,072** networks. Past that, capture and export carry on and new identities just stop earning XP. If you get there, the pig would like a word, and also a nap.

---

## --[ 0x08 ]-- The MODE key

| The mode sheet | Asked before leaving Wardrive |
| :---: | :---: |
| ![The mode sheet with WARDRIVE, VISION, SPECTRUM and FPV VIDEO](docs/media/mode-sheet.png) | ![OPEN SPECTRUM? WARDRIVE STOPS, with KEEP SCANNING and OPEN SPECTRUM](docs/media/ask-spectrum.png) |

**MODE** in the top-right corner opens the same sheet on every page: **WARDRIVE**, **VISION**, **SPECTRUM**, **FPV VIDEO**. Under each name a line says what tapping it will do from where you are, and what it costs: `SWEEP THE BAND / WARDRIVE STOPS`. **CLOSE** puts you back.

If leaving would end something, a question sheet asks first. The filled answer on the left keeps everything as it was (**KEEP SCANNING**). The outlined one on the right does the thing (**OPEN SPECTRUM**). When there's nothing to lose, like a paused survey, it doesn't ask. Like a good waiter.

---

## --[ 0x09 ]-- VISION: where is it strongest

| Targets | RAD, turning | THRU, upright |
| :---: | :---: | :---: |
| ![The Vision target list](docs/media/vision-targets.png) | ![The RAD fan with a lock cross at the strongest heading](docs/media/vision-rad.png) | ![The THRU field of yaw and incline](docs/media/vision-thru.png) |

Vision plots **one** network's signal as you move and tells you which way it gets stronger.

**Pick a target.** **MODE → VISION** lists up to 48 networks heard in the last two minutes, strongest first, four to a page. Rows don't jump about under your finger: a newly heard network slots in by level and the rest stay put. Pick one, answer **Open Vision**, and the unit restarts into the Spectrum image and opens the plot on that network's channel a few seconds later. Nothing is logged while Vision is open.

**Zero the gyro.** The first time after switching on, **rest the unit flat, screen up, for about a second.** The zero holds across restarts until the unit goes off.

**Two readings, one plot.** Vision measures the network's own beacons in dBm (about ten a second when every one is heard) and the raw power of everything on its channel in dBFS. One is drawn as the heat map. The other keeps an open box marked `RX` or `IQ`. **PLOT RAW I/Q** and **PLOT NETWORK** swap them.

**Method 1: the walking bearing.** Hold still for two seconds. Walk a few metres straight ahead with the panel facing the way you're walking. Then sidestep a few metres, panel still facing the same way. Hold still for a second between legs, and keep each leg under eight seconds. `WALK AZ` gives the relative heading where reception gets stronger. Repeat part of the path higher or lower and `ELEV` gives a signed angle.

**Method 2: the turn (RAD).** Hold it flat and turn steadily on the spot. RAD is a 140° forward fan where stronger readings plot closer. Once you've covered at least 210° and the level varies enough, a boxed cross marks the heading the signal is strongest toward, fitted to every reading of the turn. The caption gives the spread, and says which way to turn when the cross is off the plot.

**Method 3: the field (THRU).** Hold it upright. THRU paints what every 5° patch of yaw and incline measured over the last two minutes and leaves gaps where you haven't looked. **Tap to Hold** freezes the view, **Tap for Auto** lets tilt drive it again.

> **IMPORTANT.** Vision marks the **strongest heading**, not the router's location. Walls, cars, metal shelves and your own body bounce and block 5 GHz with great enthusiasm. A reflection off a fridge can win. Walk, re-check, triangulate. You're doing radio detective work, not pointing a laser.

**TARGETS** in the plot rail rescans nearby access points so you can switch networks without a reboot. **WARDRIVE** on the mode sheet goes back to the survey.

---

## --[ 0x0A ]-- SPECTRUM: the band, live

<p align="center"><img src="docs/media/boot-spectrum.gif" alt="The Spectrum image booting: spectrum init and the receiver starting" width="480"></p>

**MODE → SPECTRUM** restarts into the raw I/Q instrument. The C5's Wi-Fi radio gets taken off Wi-Fi duty and made to sample the air in bursts. It works. Nobody at the factory told it that it could. Nobody told it that it couldn't either.

| Whole-band sweep | Live trace and waterfall |
| :---: | :---: |
| ![A 2.4 GHz sweep with peaks](docs/media/spectrum-sweep.png) | ![A live trace at 2412 MHz with a waterfall under it](docs/media/spectrum-trace.png) |

1. Tap **SWEEP** and pick **2.4 GHz** or **5 GHz**. The panorama fills pass by pass.
2. **Tap a peak** to open its live trace and waterfall.
3. **TUNE** opens the receiver setup. Each button shows a setting and cycles it on a tap.
4. **WARDRIVE** on the mode sheet restarts into the survey, back in the same running or paused state.

| Isometric history | Triggered capture |
| :---: | :---: |
| ![The isometric view of the latest 24 bursts](docs/media/spectrum-isometric.png) | ![A frozen trace after a trigger hit, with CLIP](docs/media/spectrum-triggered.png) |

| Control | Meaning |
| --- | --- |
| Centre / step | 2400–2483 or 5150–5895 MHz in steps of 1, 5, 20 or 100 MHz. |
| Span | 4, 8, 10, 20, 40 or 80 MHz sampled. Strong signals just outside can alias in. Radio is like that. |
| IF BW | Automatic, or about 11, 20, 40 or 48 MHz. |
| FFT | 256, 512 or 1024 points per burst. |
| Gain | Hardware AGC, or a fixed gain index with **−** and **+**. `CLIP` marks a burst that hit full scale. |
| Marker | Tap the trace for the frequency and level of the strongest bin in that column, against the burst's median. **AUTO PK** goes back to the interpolated peak. |
| History | **FREEZE**, then **OLDER** / **NEWER** step one burst at a time. Tap a waterfall row to jump to it. **LATEST** goes back to the newest. The waterfall holds 32 bursts and the isometric view the latest 24. |
| Trigger | **TUNE → TRIGGER** picks −60 to −10 dBFS. **ARM** freezes on the first burst whose peak reaches it. An armed capture keeps waiting while the screen sleeps. |
| **MAX HOLD** | Draws the highest level seen in each column. |
| **ISO** | The isometric history: the latest 24 bursts as ridges. |

![The receiver setup page: centre frequency, band, step, span, IF bandwidth, FFT size, gain and trigger](docs/media/spectrum-tune.png)

> **Know what you're measuring.** Levels are **dBFS**, relative to the converter's full scale, not calibrated dBm at the antenna. At the default 20 MS/s and 512 points a burst lasts 25.6 µs, and at the nominal capture interval the instrument actually samples well under a thousandth of the time. A clean waterfall can miss short transmissions. It's a very good dog that only checks the door now and then.

---

## --[ 0x0B ]-- FPV VIDEO: radio-powered spying on your own drone

| Channel table | FIND in progress |
| :---: | :---: |
| ![The FPV channel table: bands R, F, A, B, E with eight channels each](docs/media/fpv-bands.png) | ![FIND searching, pass 1 of 39 channels](docs/media/fpv-find.png) |

**MODE → FPV VIDEO** restarts into the viewer. It shows a live **grayscale** picture from an analog 5.8 GHz video transmitter, PAL or NTSC, decoded by the C5's own Wi-Fi radio. No extra receiver module. That's not what the radio was designed for, and it does it anyway, which is the spirit of this whole project.

1. Until there's a picture, the page is a table of the **40 channels**: one row each for bands **R** (RaceBand), **F**, **A**, **B** and **E**, every frequency in its cell. The viewer opens on **F4, 5800 MHz**.
2. **Know the channel?** Tap its cell. **CH −** / **CH +** step through the band.
3. **Don't know it?** Tap **FIND**. It listens to every frequency in rising order, settles on a transmitter's own channel in about six seconds with one in range, and leaves a bar under every channel it heard video on. **STOP** ends the search where it is.
4. With a picture up, **BANDS** lays the table over it and back. **Tap the picture** to hide the header and rail for full screen. Tap again to bring them back.
5. **MODE** goes back to **WARDRIVE**, **VISION** or **SPECTRUM**. Nothing is asked, because leaving the viewer ends nothing.

| Video heard | The picture |
| :---: | :---: |
| ![The channel table with E3 5665 MHz marked as heard](docs/media/fpv-heard.png) | ![A received test picture with SYNC 99% and PAL](docs/media/fpv-picture.png) |

**Reading the header.** `SYNC` is the share of video lines in the last second that the receiver placed by their own sync pulse. Higher is a cleaner lock. `PAL` or `NTSC` appears once a field is in sync. On the status row, `LEVEL` is the strongest sample of the last level check, in dB below full scale, and `GAIN` is the receive gain it was taken at. A carrier raises `LEVEL` whether or not there's a picture on it, and a strong one pulls `GAIN` down. **Read them together.** Getting closer to a transmitter shows up there first, before the picture gets better.

The picture updates as lines arrive, so different parts of a moving image can be from slightly different moments. It's grayscale. It's grainy. It's enough to find a drone in a hedge, which is all anybody has ever wanted from anything.

---

## --[ 0x0C ]-- Real-life scenarios

Twelve field-tested situations. Field-tested in the sense that they happened, or will.

### Scenario 1: The Commute

**07:42, a tram.** Everyone around you is staring at a phone to avoid eye contact. You're staring at a pink pig to avoid eye contact. Same activity. Only one of you is producing a scientifically useful dataset.

1. Power on before you leave the house. The survey's already running by the time you've found your keys.
2. Pocket it, screen asleep. Logging carries on in the dark. Sarge is doing important things. Don't check the log.
3. At work, glance at **RECON**. The number went up. You did nothing. That's the dream.
4. Home, on your own Wi-Fi: **AAR LOG → EXPORT CSV → SYNC WIGLE**.

> **SGT. WARHOG:** `FOOT MOBILE.`

**Outcome:** you've added to the world's largest map of routers named after people's dogs. Somewhere a researcher is grateful. Somewhere a router called `BARKLEY_5G` is now famous.

### Scenario 2: The Hotel Wi-Fi That Exists Only in the Brochure

The brochure said "high-speed Wi-Fi in all rooms". Your room's Wi-Fi has one bar and the emotional availability of a parking meter.

1. **MODE → VISION**, pick `HOTEL_GUEST`, **Open Vision**.
2. Rest the unit flat for a second to zero the gyro. Look natural. You won't.
3. Stand in the middle of the room and turn slowly on the spot. Past 210°, RAD puts a cross on the strongest heading. It points at the door.
4. In the corridor, do a walking bearing: still, walk, sidestep. `WALK AZ` says "that way". That way is the ice machine.

**Outcome:** the access point is in the ceiling directly above the ice machine. You now work from the ice machine. Your colleagues think you've got a drinking problem. You've got a signal problem, which is worse, and harder to explain to HR.

### Scenario 3: The Microwave Incident

Every day at 12:30 the office Wi-Fi dies for exactly three minutes. IT says it's "the cloud". It is not the cloud. The cloud doesn't eat fish.

1. **MODE → SPECTRUM → SWEEP → 2.4 GHz** at 12:25. Look at the nice quiet band. Remember it. It's about to be taken from you.
2. 12:30: a fat hump climbs up around 2450 MHz and smothers the channels nearby. Microwave ovens heat food at almost exactly the frequency your Wi-Fi uses. That's not a coincidence, that's a sad story about spectrum allocation.
3. Tap the hump for a live trace and waterfall. **TUNE → TRIGGER −30**, back, **ARM**. Tomorrow it freezes on the very first burst.

**Outcome:** you have proof. Timestamped, frozen, `CLIP`-tagged proof. You won't use it. Dave from accounting is bigger than you. But you *know*, and knowing is half the battle. The other half is moving your desk.

### Scenario 4: The Whoop in the Hedge

You flew a 65 mm drone into a hedge roughly the size of Luxembourg. The quad is fine. The battery is fine. The video transmitter is still on, bravely broadcasting a high-definition picture of one leaf.

1. **MODE → FPV VIDEO → FIND.** About six seconds later it's settled on your quad's channel.
2. Look at the picture. Leaf. Now walk.
3. Watch **LEVEL** and **GAIN** together: closer means `LEVEL` up, and once the carrier is strong, `GAIN` comes down. The picture changes from "leaf" to "different leaf" to "a snail, judging you" to "your own shoe".
4. Your own shoe. Look down.

**Outcome:** the most expensive game of hot-and-cold ever played, won. The snail is unharmed. The snail has seen things.

### Scenario 5: Race Day Channel Chaos

Six pilots, five channels, and one guy who "didn't change anything".

1. **FIND** before your heat. It settles on one transmitter and leaves a bar under every channel where it heard video.
2. Tap another barred cell to see that feed. Repeat until you know who's sitting on your channel.

**Outcome:** the guy who didn't change anything is on your channel. He has always been on your channel. He will be on your channel at his own funeral, and the eulogy will be interrupted by static.

### Scenario 6: The Family Router Summit

You're home for the holidays. Within eleven minutes someone says "the internet's broken". The router is in a closed wooden cabinet behind the TV, under a doily, next to a fish tank. You've seen less effective Faraday cages in physics labs.

1. **MODE → VISION**, pick the family network.
2. Stand in the living room and turn on the spot. RAD's cross points at the cabinet. Dad says the cabinet is "just wood". Mention the fish tank. Dad goes quiet.
3. Hold it upright for THRU and sweep the room. The field paints a sad little patch of signal and a lot of nothing.

**Outcome:** Dad moves the router. Dad takes credit for moving the router. Next year Dad will tell this story with himself as the engineer. That's the circle of life, and you're at peace with it.

### Scenario 7: The Tunnel

You want to see dead reckoning do its thing. You need a car, a tunnel and a passenger who's willing to watch a pig for you.

1. **First, calibrate.** Mount the unit so it can't slide. Park with the engine on for at least three minutes, until there's a good fix. Then drive: about ten turns of at least 90° each way at 12 km/h or more, a straight 100 m at 40 km/h or more, a few 30-second stops, some 50 km/h road. Wait for `IMU CALIBRATED`.
2. Into the tunnel. The passenger watches **RECON**: `FUSED` on the way in, `DR` inside, `FUSED` again when the sky comes back.
3. Drivers: **eyes on the road.** The pig is not worth it. The pig would agree, if asked. Don't ask the pig while driving.

**Outcome:** the pig knows where you are in a concrete tube with no sky, by counting wheel bumps with feelings. If DR accuracy gets worse than 100 m, it shows `NO GEOTAG` and stops stamping evidence. Honest, which is more than you can say for most satnavs.

### Scenario 8: The Sergeant Is Hungry in a Meeting

The quarterly review. Slide 43 of 112. The pig's chow is at one bar and he's looking at you.

1. Lower the unit below the table. **WARHOG → CARE → FEED.**
2. His spirit's low too. Tap his picture to scratch his ear. He leans in. The only being in the room who's happy right now.
3. Close his window. His clock stops. He'll wait.

**Outcome:** a fed pig, a calm you and a manager who thinks you're taking notes. You're the most emotionally regulated person in that meeting, and it's because of a 320×240 pig.

### Scenario 9: The Battery Ritual

To learn how long your battery lasts, you have to let it die. That's also how most people learn about their car.

1. Charge to full. Unplug **every** cable.
2. Start your usual mode on battery. Tap the battery readout and check it says `RECORDING TO SD`.
3. Use it like you normally would, normal brightness and normal timeout, until it switches itself off. It will. It's the only thing in your life with a guaranteed ending.
4. On the next powered boot, go back to the same mode, tap the battery readout, **REVIEW RUN → USE RUN**.

**Outcome:** the pig now uses your pack's own voltage-to-runtime curve for that mode. Ten-second CSV readings sit in `/battery/` on the card for anyone who likes graphs. You like graphs. You read this far.

### Scenario 10: "What Is That?"

The café. A stranger points at the pig. You have four seconds before it gets weird.

| Say | Effect |
| --- | --- |
| "It's a Tamagotchi that does paperwork." | Polite nod. Conversation over. Clean exit. |
| "It maps Wi-Fi for a public research database." | Respect. A follow-up question. Danger. |
| "It's a passive dual-band IEEE 802.11 beacon survey logger with GNSS-fused provenance and a WiGLE v1.6 CSV export pipeline." | They leave. You keep the table. |
| "His name is Sergeant Warhog and he outranks you." | Best answer. Weakest reasoning. |

### Scenario 11: The Hidden Network Hunt

A **HIDDEN SSID** award goes to the first network you log that doesn't broadcast a name. Hidden networks are like people who say "I'm not on social media": they're definitely there, they're just being weird about it. The router still shouts, it just shouts nothing, which the pig logs as `<hidden>` and +2 XP. The hide-and-seek strategy of a toddler behind a curtain, with the feet sticking out.

### Scenario 12: Level 100

You logged roughly twenty-five thousand new networks. You have commuted, holidayed, been stuck in traffic and walked the dog the long way round on purpose. **WARHOG → REBIRTH → REINCARNATE.**

**Outcome:** back to level 1. You keep every network, every award, every look, the bond, the tricks and the tin. You unlock a new look. You realise the journey was the paperwork all along.

> **SGT. WARHOG:** `WAR NEVER CHANGES. WARDRIVING GOT GPS, THOUGH.`

---

## --[ 0x0D ]-- Fault codes and what they want

| When the card gives up | |
| :---: | --- |
| ![Recon with STORAGE DOWN in Sarge's balloon and JOURNAL WRITE FAILED under the counters](docs/media/recon-sd-error.png) | Faults show up in plain words above the buttons, and the sergeant takes it personally in his balloon. The caption is the fact. The balloon is the feelings. |

| You see | It means | You do |
| --- | --- | --- |
| `STORAGE DOWN` in his window, `JOURNAL WRITE FAILED` | The SD journal can't be written. The survey is still listening. Nothing new is being saved. | Power off. Check the card is in and FAT32. Copy everything off before you try any repair. |
| `NO SD CARD` | It's not there. | Power off, insert, power on. In that order. |
| `journal offline` at boot | No usable journal. | As above. A complete corrupt record stops writing and keeps the original for you to rescue. |
| `CHECKING SAVED CSV FILES` | Re-checking old exports after power-up, one per scan. | Wait. Survey carries on. |
| `REVIEW` count on AAR LOG | An upload's outcome is uncertain. | Compare those files against your WiGLE upload history. The pig won't guess. Don't make him. |
| `NO GEOTAG` | Fix accuracy worse than 100 m. | Nothing. It's protecting the evidence. Get some sky. |
| `V HELD` / `NO SAMPLE` | A battery reading failed. Last good value held for 30 s, then cleared. | Usually transient. If it sticks, check the cell's plug. |
| `CLOCK UNSAVED` | His care clock didn't save. | He tries again on the next active minute or when you leave his window. |
| `RESTART TO RECOVER CARE RECORD` | The care record couldn't be read. | Restart, then check his meters and tin before repeating an action. |
| `RADIO FAULT` / `SURVEY STOPPED` | The survey radio didn't start. | Restart. If it keeps happening, reflash. |
| `SPECTRUM BOOT FAILED` in FPV | The image you asked for didn't start. | The viewer keeps running. Reflash all images. |
| `RX STOPPED` in Spectrum | The receiver couldn't start or tune. | Change the centre frequency to retry. |
| `CLIP` | That burst hit full scale. | Lower the gain or step back from the transmitter. |
| `RADIO CAPTURE TIMED OUT` in FPV | The video receiver stopped delivering. | **MODE** still works. Restart the viewer. |
| `NOT INSTALLED ON THIS UNIT` on the mode sheet | That image isn't on the flash. | Flash the full build, all six regions. |
| He's asleep | Nobody's tapped him for four minutes. | Tap. Or don't. It's his day off. |

---

## --[ 0x0E ]-- Rules of engagement

**What WARHOG does.** It listens to beacons, the packets access points broadcast into the street many times a second precisely so that devices can find them. It writes down what it hears, where and when. That's wardriving, and in most places it's as legal as reading the names on doorbells from the pavement.

**What WARHOG does not do, and won't.** Deauthenticate anyone, capture handshakes, guess or crack passwords, join networks you don't own, or transmit at anybody. None of it's in this firmware. Pull requests that add it will get a firm, pig-shaped no.

**Your side of the deal.**

- Set your **`country`**, so the survey listens only on channels your country allows.
- WiGLE uploads are public research data. Read [WiGLE's terms](https://wigle.net) before you upload.
- **FPV VIDEO is for your own transmitter**, your race, your club, your lost quad. Watching other people's video feeds without permission isn't reconnaissance. It's being a creep with a soldering iron. Local laws on receiving radio signals differ. Know yours.
- **Vision and Spectrum** are for understanding your own airspace: your router, your microwave, your interference. A "strongest heading" is a radio fact, not a licence to go knocking on doors.
- Never drive and operate. The pig will wait. The pig has nowhere to be.

> **SGT. WARHOG:** `PASSIVE RECON: EAVESDROPPING, BUT WITH A SPREADSHEET.`

---

## --[ 0x0F ]-- Under the hood

For people who read datasheets for fun and source code in bed.

### Source map

| Path | What lives there |
| --- | --- |
| [`main/recon`](main/recon) | Recon image: display, GPS and survey tasks, the runtime that starts them, the settings exchange between tasks. |
| [`main/sync`](main/sync) | Wi-Fi, NTP and the WiGLE client that reconciles receipts and uploads CSV batches. |
| [`analyser/main`](analyser/main) | Spectrum and Vision image: startup, burst acquisition, Vision capture, target discovery and the C5 I/Q receiver. |
| [`fpv/main`](fpv/main) | FPV Video image: 5.8 GHz grayscale PAL/NTSC line recovery and the channel search. Everything in this folder is GPL-3.0-or-later; the rest of the repo is MIT. |
| [`components/warhog_core`](components/warhog_core) | Portable logic: navigation, progression, the journal codec, CSV formatting, signal processing, battery profiles, care rules, config validation. |
| [`components/warhog_store`](components/warhog_store) | SD journal replay and durable append, CSV batch recovery, upload receipts. |
| [`components/warhog_device`](components/warhog_device) | Shared device services: config persistence, battery monitor, pose sampling, screen input, the handoff across restarts. |
| [`components/warhog_board`](components/warhog_board) | Drivers: display, touch, SD, IMU, battery gauge, GNSS over DDC or UART. |
| [`components/warhog_ui`](components/warhog_ui) | The renderer: framebuffer drawing, every page, the sergeant, the instruments, the boot screens. The host previews use the same code. |
| [`tests`](tests) | Host test suites and the SDK fakes they run against. |
| [`tools`](tools) | Build and package scripts, preview renderers, the journal exporter, the Vision model, donor checks, and the generator for this manual's pictures. |

### Host build and tests

Any Linux or WSL with g++ and CMake:

```sh
cmake -S . -B build-host -DWARHOG_HOST=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-host -j
ctest --test-dir build-host --output-on-failure
```

### Draw every screen on a PC

The preview tools run the firmware's renderer with synthetic telemetry and write each page, in both schemes, plus the sergeant's reels:

```sh
./build-host/components/warhog_ui/warhog_ui_preview output/ui
./build-host/components/warhog_ui/spectrum_preview output/ui
./build-host/components/warhog_ui/sarge_preview output/ui
python3 tools/ui_preview.py output/ui          # offline HTML gallery
python3 tools/manual_media.py output/ui docs/media   # the pictures in this manual
```

Open `output/ui/index.html` to compare Classic and Daylight side by side. Every picture in this manual came out of that pipeline. That's why the pixels are honest.

### The fine print

- The firmware needs **ESP-IDF v5.5.5** exactly. The Spectrum receiver checks the version and refuses any other, because it relies on radio internals that move between releases.
- The panel is an ST7789 at 240×320 native, drawn in RGB565. Touch is a CST3530 on I²C, sharing the bus with the board's CH32V003 I/O expander and the GPS. On the 3.5 the panel is an ST7796 at 320×480 and touch is an FT6336. The renderer still draws 320×240, and the board layer scales it.
- Battery voltage comes from the expander's ADC through a 200k/100k divider, or from the AXP2101 power chip on the 3.5. There's no current sensor, so it can't measure watts. The time-left estimate is an educated guess that gets less guessy after [The Battery Ritual](#scenario-9-the-battery-ritual).
- The USB console reports the reset reason, the GPS transport and a health line every 30 seconds: uptime, GPS byte and message counts, heap headroom and task stack. No coordinates, no credentials.
- Things only real hardware can prove: panel and touch alignment, SD behaviour through power loss, RF coverage on both bands, GPS wiring and fusion calibration, endurance, and an upload with your own WiGLE key. No preview renderer proves any of those. The pig is honest about this. It's one of his few virtues.

### Credits

[THIRD_PARTY.md](THIRD_PARTY.md) lists every donor, licence and pinned revision: M5PORKCHOP (MIT) for the pig, the font and the palette, HamletPancettaPIG for persistence, the keyboard and the Geiger fan, FPV_Intercept / ESPsoup (GPL-3.0) for the video receiver, Project Nayuki's QR generator (MIT), cJSON (MIT) for host tests, and Waveshare and Espressif (Apache-2.0) for the board drivers. The 3.5-inch board also owes ESP32-C5-BSP (MIT) for the pins, start-up, touch and GPS wake-up, WardriveESP (MIT) for the SD card retry, the battery read, the screen table's layout, freeing a stuck I2C line and the GPS read, and XPowersLib (MIT) for the battery registers.

SGT. WARHOG itself is MIT ([LICENSE](LICENSE)). The FPV Video image under `fpv/` is GPL-3.0-or-later, and [fpv/NOTICE.md](fpv/NOTICE.md) lists exactly which files that covers.

```text
 ──[ EOF ]─────────────────────────────────────────────────────────────────
   greetz: everybody who named a router FBI_SURVEILLANCE_VAN_3,
           every snail in every hedge, and Dave. especially Dave.
 ──────────────────────────────────────────────────────────────────────────
```
