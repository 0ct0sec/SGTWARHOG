# SGT. WARHOG

Porkchop, promoted to road duty. A touch companion and automatic dual-band Wi-Fi survey logger for **Waveshare ESP32-C5-Touch-LCD-2.8**.

[Daily use](#daily-use) · [Configuration](#one-time-configuration) · [Looking after Sarge](#looking-after-sarge) · [Enclosures](#enclosures) · [Build and previews](#build)

## Daily use

1. Prepare a FAT32 microSD. If you operate outside Poland, set `country` in `warhog.json` before first boot. Insert the card before powering on. The firmware creates `/warhog` and recovers its journal.
2. Connect the NEO-M8U by DDC/I²C, or select UART in the configuration for UART wiring. [Exact wiring and connector details](docs/HARDWARE.md#gps-wiring).
3. Power on. Wardrive starts the passive 2.4/5 GHz survey automatically. No start ceremony, daily limit, session countdown or level gate.
4. Open **RECON** to see discoveries as they come in. New networks feed progression. A location fix is optional for discovery. WiGLE CSV requires fresh usable coordinates and valid UTC from GPS or NTP.
5. Tap **AAR LOG → Export CSV** to write eligible observations to `/warhog`. The result shows how many CSVs were saved, when existing files are current, or when the journal has no eligible rows. **Sync WiGLE** sends ready files over saved Wi-Fi. Survey resumes after synchronization.

The four tabs are **RECON** for the survey, **WARHOG** for the companion, **AAR LOG** for the after-action report log and **COMMS** for connection settings. Tap **MODE** in the upper-right corner to open [Vision](#vision), [Spectrum](#spectrum) or [FPV Video](#fpv-video). **CLOSE** returns to the current page.

On **RECON → GPS FIX**, `FUSED` means the M8U is using satellites and dead reckoning together. `DR` means the current position comes from dead reckoning alone. `GNSS` identifies a satellite-only fix reported by NAV-PVT. `NMEA` means there is a position, but the fallback message leaves the contribution from the inertial sensors unspecified. The line below shows the receiver's fusion or sensor calibration status. A drive can show `FUSED` while the sensors are still calibrating. If accuracy drops past 100 m, the fix stays visible with `NO GEOTAG` and WARHOG skips tagging observations with it. [M8U setup and calibration](docs/HARDWARE.md#m8u-dead-reckoning)

### Battery

Wardrive and Spectrum show battery-terminal voltage and an estimated charge level in the top bar. A sustained decline can also give a rough time remaining at the recent rate of use. Sampling continues while the screen sleeps. If a read fails, `V HELD` marks the last measured voltage and charge estimate for up to 30 seconds. After that, the numbers clear until a fresh reading arrives. `USB` identifies an active USB data connection, and the onboard charge LED shows charger status. Measuring watts into or out of the cell requires a current sensor. [Battery sensing](docs/HARDWARE.md#battery-level).

**To calibrate time left for your pack**, fully charge the device and disconnect all power cables. Start the chosen mode on battery, or unplug from a computer while already in that mode. Tap the battery readout to check for **Recording to SD**. Use that mode with your usual brightness and screen timeout until the device shuts itself off. On the next powered boot, return to the same mode, tap the battery readout, and choose **Review Run → Use Run**. If that mode already has a profile, the review shows its runtime beside the new run and the choices are **Keep Profile** and **Replace**. The firmware then uses your pack’s measured voltage-to-runtime curve for that mode. The ten-second CSV readings are in the card’s `/battery/` folder. [Discharge logs and calibration](docs/HARDWARE.md#discharge-logs-and-calibration)

### Display and sleep

The default **Classic** interface keeps the M5PORKCHOP pig in its original **P1NK `0xF92A` on black**, with coral controls and dark teal panels. **Daylight** uses deep teal on ivory, with the pig in berry ink. Both schemes use the donor pixel font and expressions. On the 320×240 display, the filled tab shows the current page. RECON puts the saved total, the split between bands, and the latest reception beside the companion. Faults and notices appear above the action buttons.

For artwork, color values, screen layouts and interaction patterns, see the illustrated [UI/UX design and brand guidelines](docs/DESIGN_GUIDELINES.md).

By default the screen sleeps after **60 seconds** without touch. Surveying, GPS and SD logging continue. Tap anywhere to wake at the configured brightness. That first tap only wakes the screen, so you can tap over a button or an open keyboard without activating it.

Open **COMMS → Edit Settings → Display** to preview either scheme, adjust brightness in five-percentage-point steps, or choose when the screen sleeps. The choices are **30 sec**, **1 min**, **5 min**, and **Always on**. Choose **Back / Keep Edits → Save Changes** to apply the timeout immediately and keep the settings after reboot. Discarding the draft restores the saved display settings.

### Vision

**Mode key → VISION** lists up to 48 networks the survey has heard in the last two minutes, strongest first and four to a page. The selected network stays in the list between receptions, even beyond two minutes. The list is put in order when it opens and each time you turn a page. Between those a network heard for the first time takes its place by level and nothing else moves, so a row stays where your finger expects it. A network you have picked keeps a mark on its row, and when that row is on another page a line under the list says which page it is on.

Pick a Wi-Fi access point and Recon asks **Open Vision?** first, because Wardrive stops there: **Keep scanning** returns to the list, and **Open Vision** restarts the unit into the Spectrum image, which opens Pancetta’s signal plots on that network’s channel a few seconds later. Nothing is logged while the plot is open.

Vision measures two things in the same sweep: the network’s own beacons in dBm, about ten a second when every one is heard, and the raw power of everything on its channel in dBFS. The first time after switching the unit on, rest the panel flat, screen up, for about one second to zero the gyro. That zero then holds through a sweep and across the restarts into Spectrum and back. Vision asks for it again only after the unit has been off.

For a walking bearing, hold still for about two seconds, walk a few metres straight ahead with the panel facing your direction of travel, then sidestep a few metres with the panel facing the same way. Vision compares levels along both legs. **WALK AZ** gives the relative heading along which reception strengthens. To measure elevation, repeat part of the path with the receiver higher or lower. **ELEV** shows a signed angle when the height measurements support it. Hold still for about a second between legs, before eight seconds of continuous motion, so the IMU can reset its velocity estimate.

You can also turn steadily on the spot. Flat opens **RAD**, a 140° forward fan where stronger readings plot closer. Once you have covered at least 210° and the level varies enough to give a steady fit, a boxed cross marks the heading the level is strongest toward, fitted to every reading of the turn, and a tag at the top of the fan reads out its angle and level. The caption gives the fit’s spread, and says which way to turn when the cross is off the plot. It marks where reception is strongest, which reflections can put away from the access point.

Upright opens **THRU**, which lays out what each 5° patch of yaw and incline measured over the last two minutes and leaves unsampled areas empty. A patient sweep fills the frame. Both color the readings from the Spectrum level key, in chunky blocks, with the key in the caption row. The selected tab shows **Tap to Hold** while tilt controls the view. Once held, it shows **Tap for Auto**. Walking or turning with the plot open keeps the screen awake. Once it rests, the screen sleeps on its usual timer and the sweep starts again after you wake it.

One reading is drawn as heat, returns and lock, the network’s first. **PLOT RAW I/Q** and **PLOT NETWORK** switch between the two. The other reading keeps its lock on the plot as an open box tagged **RX** or **IQ**, and the panel beside the plot reads both levels. To switch networks, tap **TARGETS** in the plot rail. Vision pauses the plot and listens for nearby access points on the permitted 2.4 and 5 GHz channels. Pick a row to start a fresh plot on that network’s channel without rebooting, or tap **PLOT** to start a fresh sweep at the previous tuning. **WARDRIVE** on the mode sheet restarts the survey firmware. Where the Spectrum image cannot take a pick, as on channel 14 or while an export runs, Recon plots the network itself from the survey’s own listens. From that local plot, **TARGETS → PLOT** starts a fresh sweep on the same network without selecting its row again. [Sensors and measurement limits](docs/HARDWARE.md#vision-orientation)

### Spectrum

**Mode key → SPECTRUM** opens the raw-I/Q instrument. With a survey running it asks **Open Spectrum?** first, because Wardrive stops while the instrument has the radio. **Keep scanning** changes nothing, and a paused survey opens the instrument at once. Tap **SWEEP**, choose **2.4 GHz** or **5 GHz**, then tap a peak in the whole-band plot to open its live trace and waterfall. **SWEEP** takes you back to the overview. The instrument takes exclusive control of the C5 radio in a second bootable image. **WARDRIVE** on the mode sheet there restarts the unit into Recon, which restores the survey's running or paused state and starts the GPS reader again.

Choose **TUNE → TRIGGER**, then **ARM** to freeze on a burst that reaches the selected level in dBFS. Tap a frozen waterfall row, or step with **OLDER** and **NEWER**, to inspect a burst's frequency bins and compare their levels with that burst's median. While inspecting an older automatic peak, **LATEST** returns to the newest burst and keeps the trace frozen. Both images are included in the standard build. [Controls and measurement limits](docs/SPECTRUM_ANALYSER.md)

### FPV Video

Open **MODE → FPV VIDEO** for a live grayscale preview from a 5.8 GHz analog racing-drone transmitter. WARHOG uses its onboard ESP32-C5 radio and draws the recovered PAL or NTSC picture on the touchscreen. Opening FPV pauses an active survey. Until a picture arrives the page is a table of the 40 channels: tap one to tune, or tap **FIND** to search them all and mark where it heard video. The header shows the battery and how much of the picture’s line sync the receiver finds, and **MODE** leads back to Wardrive, Vision or Spectrum. The preview updates as video lines arrive, so different parts of a moving image can show different moments. [Controls, receiver design and bench checks](docs/FPV.md)

### Startup

Wardrive and Spectrum open with **urboarOS** in the panel’s pixel font. Under it, `wardrive init` or `spectrum init` types in while the hardware starts. The lower panel shows recent startup messages above a continuous progress meter. The final message appears immediately and stays on screen for 320 ms when ready, or 1.6 seconds for a warning or failure.

Beside the wordmark, the boar chews its tail and turns in chunky 3×3 pixels. With Reduced motion, the boar stays upright, the complete command appears at once and new log lines settle into place immediately. The [transparent sprite strip](components/warhog_ui/assets/urboar_logo.png) contains five 64×64 source poses. After editing it, run `python tools/pack_urboar_logo.py` with Pillow installed to regenerate the 24×24 firmware masks.

## One-time configuration

On a new device, **Add Wi-Fi** in **AAR LOG** or **COMMS** opens the first network form. Enter a name and password, then tap **Keep Edits → Back → Save Changes**. With a saved network, **Sync Time** can obtain UTC over Wi-Fi. **COMMS** shows the name of the network chosen for sync under its Wi-Fi status. The button changes to **Sync WiGLE** when the device also has a saved API key and a writable journal.

Open **COMMS → Edit Settings** to enter Wi-Fi and WiGLE credentials with Pancetta's touchscreen keyboard. It has lowercase, uppercase and symbol pages; passwords and API tokens are masked until **Show** is tapped. **OK** keeps a field edit, **Cancel** discards it. Add up to five Wi-Fi profiles. **Keep edits** updates the draft; choose **Use for sync** explicitly to change the upload network. Then **Back → Save changes** persists the configuration on SD. An **UNSAVED** indicator marks changed drafts; closing one requires **Discard** or **Keep editing**. The Motion card takes effect after a successful save. Surveying continues while editing; automatic sync waits until the editor closes.

Each saved Wi-Fi profile has a **Share QR** button. Scan it with the iPhone Camera/Code Scanner or a compatible Android scanner to join that network. The code shares its password, uses black modules on white with a four-module quiet zone, and disappears on tap. New or changed credentials must be saved before sharing. Open networks and WPA/WPA2/WPA3 Personal passphrases are supported; enterprise login, WEP profiles and raw 64-character PSKs are not offered by the editor. Actual phone/panel acceptance is still required; see [QR validation and format](components/warhog_ui/QR_PROVENANCE.md).

For GPS, operating country and other hardware settings, copy [config/warhog.example.json](config/warhog.example.json) to the SD root as **`warhog.json`**, edit it, then reboot. A missing configuration or omitted `gps_transport` field defaults to DDC/I²C GPS and local logging; an explicit saved `"gps_transport": "uart"` remains UART. Default country is `PL`; set your operating country before use. Legacy `wifi_ssid` / `wifi_password` files import as one profile.

| Setting | Meaning |
| --- | --- |
| `gps_transport` | Default `ddc` at address `0x42` on SDA0/SCL1; select `uart` for RX GPIO12/TX GPIO11 |
| `gps_baud` | UART receive baud; default 9600; also 19200, 38400, 57600, 115200 |
| `wifi_networks`, `active_wifi` | Up to five `{ssid, password, hidden}` profiles and the zero-based index used for upload/time sync; empty password means open Wi-Fi |
| `wigle_api_name`, `wigle_api_token` | WiGLE API credentials from your account, not your website password |
| `auto_sync` | Opt in to sync when the selected SSID is observed; a selected hidden network gets a bounded connection attempt instead. Retries at most every five minutes; waits while editing |
| `donate` | WiGLE commercial-use donation flag; defaults false |
| `brightness` | Backlight drive from 5–100 percent, default 75. Adjustable on the Display screen. |
| `daylight` | Set to `true` for the light display scheme. Defaults to `false` (Classic). |
| `screen_timeout_seconds` | Seconds of inactivity before sleep. Set to 1–3600, or 0 for always on. Default 60. The Display screen shows a custom SD value until you select a preset. |
| `reduced_motion` | Parks the sergeant in one still pose: no routines, no scrolling scenery and no balloon |

Credentials are plaintext on your removable SD card, including configuration recovery files. They are not printed to logs. The example has no credentials and the local config path is ignored by Git. HTTPS uses the ESP-IDF CA bundle with clock validation. Failed saves retain the editor draft and leave the active settings unchanged. Non-ASCII imported SSIDs retain their UTF-8 bytes for connection and sharing; the small panel font displays unsupported characters as `?`, and the keyboard enters printable ASCII.

**The I²C socket is not a UART socket.** Use the separate UART header for UART GPS; use the M8U DDC interface for the I²C route. Check the connector signal order. USB-C supports power, flashing and serial/JTAG; this C5 cannot directly host a USB GPS.

## Looking after Sarge

Open **WARHOG → CARE**. Sarge arrives with two bars of chow, three of spirit and four of energy. **Feed** him his first ration and watch his chow rise to five. Feeding, playing or napping earns one bond point when the corresponding need is at two bars or lower. Topping up sooner still works.

| Action | What happens |
| --- | --- |
| **Feed** | Sarge eats a field ration and fills his chow. |
| **Play** | Hunt for a truffle in three patches. A miss gives a directional clue. Sarge needs two energy to start. His meters pause until you leave the hunt. Saving a find fills his spirit, costs one energy and adds a truffle to his tin if there’s room. You can retry a failed save or back out for free. |
| **Practice** | When spirit is full and Sarge has at least two energy, **Play** becomes **Practice**. Take as long as you like to follow his clues. Practice rounds are free and leave the tin and bond as they were. |
| **Nap** | Sarge beds down and refills his energy. |
| **Scratch his ear** | Tap Sarge’s picture on the Field Care screen. He leans into your hand. If his spirit is below three bars, it rises to three, even at zero energy. Once he’s comfortable, you can still scratch his ear just for the reaction. |

His care clock starts with the first saved action. Outside a truffle hunt, chow drops one bar every eight minutes his window is visible, spirit every twelve and energy every sixteen. Close his window, let the screen sleep or power down and the clock pauses. Empty meters recover with the usual care actions.

Open **WARHOG → CARE → TIN** to see how many truffles Sarge has saved. The tin holds three. Tap **Give Snack** to spend one and restore up to two bars of chow and one of energy. Sarge earns one bond if his chow was at two bars or lower. He keeps the truffle for later when both meters are full.

Open **WARHOG → CARE → TRICKS** to see what Sarge has learned. At **3 bond** he becomes a **Mess Mate** and salutes on request. At **10** a **Bunk Mate** will spin after his tail. At **25** the **Old Guard** knows the moonwalk. Tap any learned trick to see it again for free. With **Reduced motion**, a caption describes his response.

Sarge keeps his tin, bond and tricks through reboots and reincarnation. An older care save starts with an empty tin and keeps its meters and earned tricks. Care uses device flash and works without an SD card. If `CLOCK UNSAVED` appears, Sarge will try to save his clock again on the next active minute or when you leave his window. If Field Care says `RESTART TO RECOVER CARE RECORD`, restart the unit and check his meters and tin before repeating the action. Survey XP still comes from discoveries.

### In his window

Sgt. Warhog lives in a window of his own on **RECON** and **WARHOG**. A fan spins inside the board, a windmill turns in the meadow, a cable car crosses town and a pumpjack works the wastes. He leaves split hoofprints as he waddles past and comments on the survey in a comic balloon. His rank exceeds his antenna. [Voice and UI contract](docs/UI_VOICE.md)

The sergeant keeps himself busy in his window. He patrols, sniffs, peeks around the frame, wanders off toward the horizon, comes up to the glass and now and then falls over. He salutes with an ear, chases his tail, digs, does his squats and sometimes drops a frame. A new network startles him, more so when it is close, a level sends him spinning, and when the GPS reports movement he sets off at your pace through changing country. Left alone for four minutes he dozes off until the next network or tap. Tap his window to poke him, and tap beside him to turn him round. He tolerates about six.

He talks in a balloon, a beat at a time, about once or twice a minute. He recognizes old regulars on the air. When a familiar network earns another journal entry, he can tell you why. Maybe this time he had both a fix and UTC, maybe his listening position moved at least 25 metres, or maybe the network's radio details changed. He remembers the fix he had at the time and picks from lines he hasn't used recently.

Return to his window within 30 seconds of an **AAR LOG → Export CSV** result and he can tell you how it went, including an empty journal or CSVs that were already current. He also has a word for a file WiGLE is still processing, the battery's voltage log, and how the gauge worked out time left. The captions and notices carry the readings and results. None of this limits scanning or rewards, there is no offline neglect penalty, and **Reduced motion** parks him in one still pose and keeps him quiet.

## Progress and reincarnation

- Levels **1–100**: cumulative XP threshold `25 × (level−1) × level`.
- First-seen BSSIDs earn XP. Repeated scans, rebooting, changing screens and tapping the pig do not farm it. Mapping and discovery milestones unlock persistent achievements.
- Open **WARHOG → Record** and tap an award to see its unlock condition and whether you have earned it. The 13 persistent achievements cover discovery, both bands, mapping, fused fixes, security types, reaching 100 and rebirth.
- Rose, Ice and Gold unlock at levels 10, 25 and 50. At level 100, confirmed reincarnation returns the current level to 1 while retaining the network ledger, achievements and cosmetics. Successive lives unlock Fedora, Hype, Star Crown and Ascended.
- Exact lifetime identity memory holds 131,072 BSSIDs. After it fills, capture/export continues and new identities earn no further XP; the screen makes this visible. Existing identities still update. There is no timed eligibility restriction.

## Records and recovery

`/warhog/journal.bin` is authoritative. Every 144-byte event is versioned, sequenced and CRC checked. Only durable records change progression. An incomplete final write is trimmed on boot; a complete corrupt frame stops writes and preserves the original journal. SD failure is shown in the UI. The board is not hot-swap mounted: insert/remove cards with power off.

Exports are deterministic `survey-FIRST-LAST.csv` batches. Their first line names the unit `device=warhog`; files written before 2026-12-08 say `device=SGT-WARHOG` and stay valid. They contain WiGLE v1.6 fields, 2.4/5 GHz channel/frequency, escaped SSID/security text and capture-time location. A later GPS fix never rewrites earlier evidence. GNSS, fused and receiver-reported dead reckoning retain provenance in the journal; freshness is capped at 2.5 seconds and accuracy at 100 metres. The application does not invent a dead-reckoning track. Single-channel scans use the fix at the beginning of a 140ms dwell.

In **AAR LOG**, the two large counters show observations and mapped networks. Under **UPLOAD FILES**, **READY** counts distinct CSVs eligible to send. Files with identical contents share one upload even when their filenames differ. **PROCESSING** counts accepted files, **REVIEW** counts sending, unknown or rejected receipts, and **PROCESSED** counts WiGLE status `D`. Unreadable inventories show `--`. If an upload is interrupted or its receipt goes missing, the device holds it for review. Check those files against your WiGLE transaction history.

Export and receipt failures remain visible without disabling a healthy journal. Proven journal corruption or a failed durable append still stops capture persistence. Recovered journal work is exported shortly after startup, even if the next survey only sees unchanged networks. The survey is already running by then: WARHOG first checks the saved CSVs one file at a time between scans, and **AAR LOG** shows `CHECKING SAVED CSV FILES` with `--` file counts until that finishes. Export, save and sync reserve their action immediately; page navigation remains available while duplicate work is blocked. Sync shows connection, UTC, receipt and file progress, then restores the previous survey/pause state.

Keep the journal, CSVs, `.receipt` files and `.sent` markers together when backing up the SD card. A surviving marker or receipt lets WARHOG restore a missing CSV from its original journal range and put later observations in a separate file. Each power-up checks existing CSVs against the journal before its first export or synchronization. A file that passes is trusted until the next power-up, because nothing else writes the card while it is mounted. Preserve originals before repairing an SD card. Available space ultimately bounds capture duration.

For a full diagnostic CSV, including observations ineligible for WiGLE, use the host tool:

```sh
./build-host/components/warhog_core/journal_export --input /path/to/journal.bin --output records.csv --format diagnostic
# --format wigle exports only eligible location records.
```

## Enclosures

The 18.40 mm thick [battery enclosure](docs/ENCLOSURE_COMPACT.md) places the 42 × 27 × 6 mm cell and SparkFun NEO-M8U next to each other beneath the display. It includes the STEP assembly, two printable halves, fit coupons and an Ender-3 V3 KE / Creality Hyper PLA slicing workflow. Earlier designs include the [stacked battery case](docs/ENCLOSURE_BATTERY.md) and [USB-only case](docs/ENCLOSURE.md).

The gamepad enclosure adds a rounded control deck for the Adafruit Mini I²C Gamepad. Its removable bezel exposes the cable between the controller and the GPS board. [Gamepad print files and assembly guide](docs/ENCLOSURE_GAMEPAD.md)

## Build

Use **ESP-IDF v5.5.5**, target `esp32c5`. This project has no managed component dependencies.

```powershell
git clone --depth 1 --branch v5.5.5 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git .tools/esp-idf
& .\.tools\esp-idf\install.ps1 esp32c5
& .\tools\build.ps1
# Only after confirming the attached board and port:
& .\tools\build.ps1 -Flash -Port COM9
```

`COM9` above is an example, not an identified board. Alternatively activate your existing IDF 5.5.5 installation and run `idf.py build`. Build artifacts live under `build/`; `merged-binary.bin` is generated by the script. Console output uses USB Serial/JTAG.

Host verification (Linux/WSL):

```sh
cmake -S . -B build-host -DWARHOG_HOST=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build-host -j4
ctest --test-dir build-host --output-on-failure
./build-host/components/warhog_ui/warhog_ui_preview output/ui
./build-host/components/warhog_ui/spectrum_preview output/ui
./build-host/components/warhog_ui/sarge_preview output/ui
python3 tools/ui_preview.py output/ui
python3 tools/verify_porkchop.py /path/to/m5porkchop
```

Open `output/ui/index.html` to compare Classic and Daylight. Use the section index to jump to a screen group, or copy a preview title’s link to return to that comparison. The first section replays Wardrive and Spectrum startup with simulated milestone times. A browser set to reduced motion shows the upright, still boot screens and lets you open companion reels on demand. The gallery also includes both boot fault examples, the mode sheet, the question sheets, the Vision plots, the instrument screens, and the sergeant’s reels, expressions and eight cosmetic looks. The previews use synthetic telemetry, and the routines in the reels and sheets were requested for the preview.

`verify_porkchop.py` needs the donor checkout at the pinned revision. Its header says how to check against a newer checkout. [Renderer provenance](components/warhog_ui/PROVENANCE.md)

## Delivery boundary

This repository provides the implementation, host verification and C5 build. Panel/touch orientation, SD concurrency and power-loss behavior, both RF bands, GPS wiring/fusion calibration, endurance and a credentialed WiGLE upload require physical acceptance. No generated preview establishes those results. See [architecture](docs/ARCHITECTURE.md), [hardware](docs/HARDWARE.md), and [validation](docs/VALIDATION.md).
