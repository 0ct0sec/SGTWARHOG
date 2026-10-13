# Source acknowledgements

- M5PORKCHOP is the avatar, font and P1NK UI reference. Its MIT license is retained in `components/warhog_ui/donor/LICENSE-M5PORKCHOP`. Exact file hashes and adaptations are recorded beside the UI component.
- HamletPancettaPIG provides locally inspected persistence, upload, progression and lifecycle experience. Source reuse is explicitly authorized by the owner for this project; that authorization does not supply a license for unrelated third-party files.
- Waveshare's ESP32-C5-Touch-LCD-2.8 BSP and Espressif drivers inform `warhog_board`. Its retained Apache-2.0 notice/license and pinned source links are in that component and `docs/HARDWARE.md`.
- The classic bitmap font retains Adafruit Industries' BSD license in its header.
- Host-only WiGLE parsing tests vendor cJSON, with its MIT license in `tests/vendor/cjson/LICENSE`.
- ESP-IDF is a separately installed build dependency, with its own bundled component notices.

No firmware functionality from the donors that sends deauthentication, captures authentication exchanges, or attempts password recovery is included. Survey collection uses passive beacon scanning.
