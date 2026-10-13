# Host test JSON parser

These unmodified cJSON files come from the ESP-IDF 5.5.4 `components/json/cJSON` submodule used by the firmware. The adjacent MIT license applies. They let host tests execute the same response parser contract without requiring an ESP-IDF installation. Firmware links ESP-IDF's `json` component instead of this test copy.

Upstream: https://github.com/DaveGamble/cJSON

Version 1.7.19, commit `c859b25da02955fef659d658b8f324b5cde87be3`.
