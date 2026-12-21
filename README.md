# ![SGT. WARHOG](docs/media/cover.svg)

<div align="center">

**Spectrum and analog FPV for 2.8″ and 3.5″ Waveshare ESP32-C5 touchscreens.**

[Quickstart](#---0x03----sixty-second-quickstart) · [Parts](#---0x02----the-shopping-list) · [Manual](MANUAL.md) · [Wiki](wiki/Home.md) · [Tests](#---0x06----for-people-who-read-source-in-bed) · **[☕ Buy me a coffee](https://buymeacoffee.com/0ct0)**

</div>

| [Recon](MANUAL.md#---0x04----recon-the-survey) · Survey log | [Vision](MANUAL.md#---0x09----vision-where-is-it-strongest) · Signal strength |
| :---: | :---: |
| ![Recon screen with the sergeant and a survey in progress](docs/media/recon.png) | ![Colour fan plotting signal strength by angle](docs/media/vision-rad.png) |
| **[Spectrum](wiki/Spectrum.md) · Isometric history** | **[FPV video](MANUAL.md#---0x0b----fpv-video-radio-powered-spying-on-your-own-drone) · Test picture** |
| ![Successive traces receding behind the latest spectrum reading](docs/media/spectrum-isometric.png) | ![Grayscale test bars on the video screen](docs/media/fpv-picture.png) |

*The firmware drew these [host previews](wiki/Verification.md) from synthetic inputs.*
[See all four together](docs/media/four-modes.png) · [Real-life scenarios](MANUAL.md#---0x0c----real-life-scenarios)

## --[ 0x00 ]-- What is this

On the way to buy milk you walk past three hundred Wi-Fi networks and you don't say hello to a single one. Rude.

**SGT. WARHOG** says hello. Then he writes it down. With a timestamp, GPS coordinates, a CRC, a sequence number and a strong sense of personal achievement. He is a self-important signals sergeant drawn mostly out of punctuation, he lives in a 2.8-inch touchscreen (or a 3.5-inch one, if he's been at the truffles), and his rank exceeds his antenna.

Under the paperwork he is firmware for the [Waveshare ESP32-C5-Touch-LCD-2.8](https://www.waveshare.com/esp32-c5-touch-lcd-2.8.htm), a board with a dual-band Wi-Fi 6 radio and no idea what it's about to be asked to do. Its bigger sibling, the [ESP32-C5-Touch-LCD-3.5](https://www.waveshare.com/esp32-c5-touch-lcd-3.5.htm), runs him too: [same pig, bigger window](MANUAL.md#the-35-inch-board). He descends from the [M5PORKCHOP](https://github.com/0ct0sec/M5PORKCHOP) pig, who was promoted, issued a GPS and sent on road duty.

> **SGT. WARHOG:** `I DON'T HACK. I ATTEND. AGGRESSIVELY.`

## --[ 0x01 ]-- Four jobs, one pig

Four views on one touchscreen. One sergeant on full truffle pay.

| Mode | What it does | What it's actually for |
| --- | --- | --- |
| **WARDRIVE** | Passive 2.4 and 5 GHz survey, a crash-proof journal on microSD, WiGLE CSV export and upload. | Turning your commute into paperwork. |
| **VISION** | Plots one network's signal as you walk or turn, and marks the heading it gets stronger toward. | Ending the "where even IS the router" argument at family dinners. |
| **SPECTRUM** | Raw I/Q burst analyser: whole-band sweep, live trace, waterfall, isometric history, single-shot trigger. | Catching the office microwave in the act. |
| **FPV VIDEO** | Grayscale PAL/NTSC picture from analog 5.8 GHz drone transmitters, decoded by the C5's own Wi-Fi radio. | Finding your crashed tiny whoop in a hedge by being shown the hedge. |

Plus a companion with needs, moods, a truffle tin, a tail he chases at 10 bond and a moonwalk he learns at 25. He has no offline neglect penalty. Unlike your houseplants, he cannot die of you.

| Recon, live | The sergeant, live |
| :---: | :---: |
| ![The Recon page with the network counter climbing and Sarge walking in his window](docs/media/recon-live.gif) | ![The WARHOG page with Sarge going about his day](docs/media/warhog-live.gif) |

The [desktop preview](MANUAL.md#draw-every-screen-on-a-pc) runs without a board. That includes the [moonwalk](docs/media/sarge-moonwalk.gif).

## --[ 0x02 ]-- The shopping list

| Part | Why | Where |
| --- | --- | --- |
| Waveshare **ESP32-C5-Touch-LCD-2.8** | The brain, the screen, the radio, the charger. Buy the kit that ships with a battery unless you enjoy shopping for MX1.25 plugs. | [Waveshare](https://www.waveshare.com/esp32-c5-touch-lcd-2.8.htm) · [docs](https://docs.waveshare.com/ESP32-C5-Touch-LCD-2.8) |
| *or* Waveshare **ESP32-C5-Touch-LCD-3.5** | The same jobs on more glass. It takes a different GPS and its own build: read [the 3.5-inch board](MANUAL.md#the-35-inch-board) before you buy. | [Waveshare](https://www.waveshare.com/esp32-c5-touch-lcd-3.5.htm) · [docs](https://docs.waveshare.com/ESP32-C5-Touch-LCD-3.5) |
| SparkFun **GPS Dead Reckoning Breakout NEO-M8U** (GPS-16329) | Knows where you are, and keeps guessing confidently in tunnels. | [SparkFun](https://www.sparkfun.com/products/16329) · [hookup guide](https://learn.sparkfun.com/tutorials/sparkfun-gps-dead-reckoning-neo-m8u-hookup-guide) |
| GPS antenna + U.FL to SMA pigtail | The M8U needs an external antenna. It is not optional. Neither is gravity. | [antenna](https://www.sparkfun.com/products/177) · [pigtail](https://www.sparkfun.com/products/9145) |
| Qwiic cable, 100 mm | GPS to the board's I²C socket. **Check the pin order against both silkscreens.** The colours are a suggestion. | [SparkFun](https://www.sparkfun.com/products/17259) |
| microSD, FAT32, up to 64 GB | Where the journal, the CSVs and the receipts live. | The drawer. You already own nine. |
| 3.7 V single-cell LiPo, MX1.25 plug | Optional if it came in the kit. Check polarity before you plug it in, not after. | Anywhere, carefully |
| An analog 5.8 GHz FPV quad | Optional. Something for FPV VIDEO to look at. A whoop such as the [BetaFPV Air65](https://betafpv.com/products/air65-brushless-whoop-quadcopter) works. | Your local hobby shop's bad-decisions aisle |
| A [WiGLE](https://wigle.net) account | Optional. Where your paperwork goes to become a map. | Free |

Total damage: roughly one nice dinner for two. Wiring, cases and the rest are in [the manual, chapter 0x01](MANUAL.md#---0x01----kit-list-and-assembly).

## --[ 0x03 ]-- Sixty-second quickstart

1. **Wire the GPS** to the board's I²C socket: 3V3, GND, SDA, SCL, matched by label, not by colour. Screw on the antenna.
2. **Format a microSD as FAT32** and put it in *before* power-on. The slot is not hot-swap. Neither is the pig.
3. **Build and flash** with [ESP-IDF v5.5.5](https://github.com/espressif/esp-idf/releases/tag/v5.5.5):

```powershell
git clone --depth 1 --branch v5.5.5 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git .tools/esp-idf
& .\.tools\esp-idf\install.ps1 esp32c5
& .\tools\build.ps1
& .\tools\build.ps1 -Flash -Port COM5   # your port, not mine. Check Device Manager.
```

   Got the 3.5? Add `-Board ws35` to both `build.ps1` lines. The two firmwares don't swap.

4. **Power on.** The survey starts by itself. No start ceremony, no daily limit, no level gate.
5. **Outside Poland?** Copy [`config/warhog.example.json`](config/warhog.example.json) to the SD card as `warhog.json` and set your `country` before you drive anywhere. The pig defaults to Polish radio law, which is lovely but probably not yours.

<p align="center"><img src="docs/media/boot-wardrive.gif" alt="urboarOS boot screen: the boar chews its tail while wardrive init types in and the startup log fills" width="480"></p>

## --[ 0x04 ]-- The manual

> **SGT. WARHOG:** `RTFM, THEY SAID. I AM THE FM. NOBODY READS ME.`

Be the exception. **[MANUAL.md](MANUAL.md)** is FM 1-OINK, the complete field manual: assembly, flashing, every page and every button, every fault message and what it wants from you, the sergeant's care and feeding, Vision bearings, spectrum triggers, FPV channel hunting and twelve real-life scenarios, including the hotel Wi-Fi that exists only in the brochure and Dave from accounting's lunchtime microwave.

## --[ 0x05 ]-- Rules of engagement

WARHOG **listens**. Routers shout their names into the street on purpose, many times a second, and the pig writes down what they shouted. It does not deauthenticate anyone, capture handshakes, guess passwords or join networks that aren't yours. None of that is in this firmware, and it isn't coming.

FPV VIDEO is for your own quad, your race and your lost-drone search party. Don't use it to watch other people's video. That's not recon, that's being weird with extra steps. Radio laws differ by country: set your `country`, know your local rules, and read [chapter 0x0E](MANUAL.md#---0x0e----rules-of-engagement) before you get creative.

## --[ 0x06 ]-- For people who read source in bed

Three ESP-IDF images share one board: **Recon** (`main/`), **Spectrum and Vision** (`analyser/`) and **FPV Video** (`fpv/`). Portable logic lives in `components/`, and the host test suite runs it on a PC:

```sh
cmake -S . -B build-host -DWARHOG_HOST=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-host -j
ctest --test-dir build-host --output-on-failure
```

The source map, flash layout, preview renderers and the host tools are in [chapter 0x0F](MANUAL.md#---0x0f----under-the-hood).

## Support the night shift

If Sarge made a bench session more useful or less boring, [buy 0ct0 a coffee](https://buymeacoffee.com/0ct0). Support is optional. It does not unlock features, change the licences, or buy the pig a second antenna.

## --[ 0x07 ]-- Shoutz

To **M5PORKCHOP** for the pig, the font and the P1NK, to **HamletPancettaPIG** for the persistence, the keyboard and the Geiger fan, to the **FPV_Intercept / ESPsoup** receiver behind FPV VIDEO, to **ESPARGOS/esp-sdr** for showing the C5 could sample I/Q at all, to Project Nayuki for QR codes, to Waveshare and Espressif for the board and the drivers, and to everyone who ever named their router `FBI_SURVEILLANCE_VAN_3`. You make the paperwork worth it.

**Licence:** MIT ([LICENSE](LICENSE)) for the pig, the paperwork and everything else, except FPV VIDEO. Everything under `fpv/` is GPL-3.0-or-later ([fpv/LICENSE](fpv/LICENSE)), because the receiver it adapts is, and [fpv/NOTICE.md](fpv/NOTICE.md) says exactly what that covers. Borrowed code keeps its own licence, and [THIRD_PARTY.md](THIRD_PARTY.md) has the receipts. Sarge has read every one of them. He did not enjoy it.
