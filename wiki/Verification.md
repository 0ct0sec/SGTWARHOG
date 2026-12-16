# Previews and evidence

[← Field wiki](Home.md) · [Read the spectrum](Spectrum.md)

| Item | Scope |
| --- | --- |
| Target board | Waveshare ESP32-C5-Touch-LCD-2.8. A different ESP32-C5 board is not automatically interchangeable. |
| Host preview | Desktop renderers exercise UI and synthetic telemetry without requiring connected RF hardware. |
| Host tests | Portable logic checks, not tests of radio behavior, GPS lock, touch alignment, or SD recovery on an actual unit. |
| Bench observation | Record the exact board, revision and setup. Do not generalize one successful run to every configuration. |

## Look before you flash

The repository already includes actual [renderer panels](../docs/media/four-modes.png) and the [character preview reel](../docs/media/warhog-live.gif). To build the offline gallery locally from a checkout, see [the documented host preview entry point](../MANUAL.md#draw-every-screen-on-a-pc). You do not need to deploy firmware just to evaluate typography or layout.

![Sarge's loop, rendered from synthetic preview inputs](../docs/media/warhog-live.gif)

*The sergeant can pass a visual inspection without ever leaving the laptop. The radio cannot.*

[Credits and mixed licensing](../README.md#---0x07----shoutz)
