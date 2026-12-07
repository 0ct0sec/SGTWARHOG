# Source acknowledgements

- M5PORKCHOP is the avatar, font and P1NK UI reference. Its MIT license is retained in `components/warhog_ui/donor/LICENSE-M5PORKCHOP`. Exact file hashes and adaptations are recorded beside the UI component.
- HamletPancettaPIG provides locally inspected persistence, upload, progression and lifecycle experience. Source reuse is explicitly authorized by the owner for this project; that authorization does not supply a license for unrelated third-party files.
- The touchscreen keyboard adapts HamletPancettaPIG's actual layout, symbol pages and editing behavior; [keyboard provenance](components/warhog_ui/KEYBOARD_PROVENANCE.md) records its donor revision and changes.
- Vision's RAD and THRU views follow HamletPancettaPIG's signal plots: the dotted Geiger fan with its outward pulse and square-root signal depth, and the tilt thresholds that switch between the two views. The donor's `src/ui/geiger_scan_view.cpp`, `src/ui/geiger_scan_math.h`, `src/modes/spectrum_thru_math.h` and `src/util/rf_pose_math.h` were read at revision `74f92d5153dbc2a28f2f7df4f781127c5ba99ac3` on 2026-11-29. The comments in `components/warhog_ui/src/instruments/signal_views.cpp` mark what each part takes from it.
- Wi-Fi QR rendering uses Project Nayuki's MIT-licensed QR Code generator. Its pinned source and retained license are under `components/warhog_ui/donor/qr/`; [QR provenance](components/warhog_ui/QR_PROVENANCE.md) records the payload and verification contract.
- Waveshare's ESP32-C5-Touch-LCD-2.8 BSP and Espressif drivers inform `warhog_board`. Its retained Apache-2.0 notice/license and pinned source links are in that component and `docs/HARDWARE.md`.
- The classic bitmap font retains Adafruit Industries' BSD license in its header.
- The standalone FPV Video image uses the FPV_Intercept / ESPsoup grayscale receiver. Its [source notice](fpv/NOTICE.md) records the source revision, modifications and [GNU GPL version 3 license](fpv/LICENSE).
- Host-only WiGLE parsing tests vendor cJSON, with its MIT license in `tests/vendor/cjson/LICENSE`.
- ESP-IDF is a separately installed build dependency, with its own bundled component notices.

No firmware functionality from the donors that sends deauthentication, captures authentication exchanges, or attempts password recovery is included. Survey collection uses passive beacon scanning.
