# Previews and evidence

[← Field wiki](Home.md) · [Read the spectrum](Spectrum.md)

| Item | Scope |
| --- | --- |
| Target board | Waveshare ESP32-C5-Touch-LCD-2.8 or 3.5, each with its own build. A different ESP32-C5 board is not automatically interchangeable, and neither are these two. |
| Host preview | Desktop renderers exercise UI and synthetic telemetry without requiring connected RF hardware. |
| Host tests | Portable logic checks, not tests of radio behavior, GPS lock, touch alignment, or SD recovery on an actual unit. |
| Bench observation | Record the exact board, revision and setup. Do not generalize one successful run to every configuration. |

## What the 3.5 has been through

One ESP32-C5-Touch-LCD-3.5 on one bench, 2026-12-16. One pig is not a herd.

| Part | Seen on the board |
| --- | --- |
| Start-up | Ten resets out of ten, three images in flash. |
| Screen and touch | Looked at and tapped by a person: no bars, taps landing. |
| microSD | Mounts, and the journal records. |
| GPS | An LC76G over I²C reached a fix. Not driven around with. |
| Battery | Voltage read on USB and on battery. Not compared with a meter, and no runtime measured. |
| Spectrum | Sweeps with no missed bursts. Not compared with a known signal. |
| Vision | A 90° turn by hand read 90°, upright. Not walked with. |
| FPV video | A **generated** NTSC test picture on 5860 MHz, sent at low power from about a foot away: 97% sync, no lost lock in 40 seconds, and the circle is round on the glass. About 24 pictures a second, where a 2.8 on the same signal drew about 30. PAL locked too, in a rougher run. No real camera or drone yet. |
| Not tried | WiGLE upload, power loss while recording, the PowerShell build and package scripts with `ws35`. |

## Look before you flash

The repository already includes actual [renderer panels](../docs/media/four-modes.png) and the [character preview reel](../docs/media/warhog-live.gif). To build the offline gallery locally from a checkout, see [the documented host preview entry point](../MANUAL.md#draw-every-screen-on-a-pc). You do not need to deploy firmware just to evaluate typography or layout.

![Sarge's loop, rendered from synthetic preview inputs](../docs/media/warhog-live.gif)

*The sergeant can pass a visual inspection without ever leaving the laptop. The radio cannot.*

[Credits and mixed licensing](../README.md#---0x07----shoutz)
