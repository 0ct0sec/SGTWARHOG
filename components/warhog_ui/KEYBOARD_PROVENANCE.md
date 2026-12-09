# Pancetta keyboard

The portable keyboard in `src/settings/keyboard.cpp` adapts the author's own HamletPancettaPIG
`src/ui/soft_keyboard.cpp` and `src/ui/soft_keyboard.h`, inspected read-only at
donor revision `a54bb739f0009c50fbddff870dbc602f542763c9` on 2026-10-13.

It retains Pancetta's 320x240 layout, lower/upper/symbol pages, complete printable
ASCII rows, centered character rows, and PAGE / BKSP / SPACE / OK / CANCEL row.
The donor uses M5Canvas, direct touch polling, CardKB, and a caller-owned buffer.
This adaptation uses WARHOG's P1NK Canvas and release-only touch dispatcher,
isolates edits in a draft until acceptance, counts byte limits explicitly,
deletes complete UTF-8 code points, and masks secrets until SHOW is selected.
Every new edit resets both the page and secret visibility. Cancel discards the
draft. Unsupported imported Unicode displays as one `?` per code point while
preserving its bytes for saving or deletion; the keyboard itself enters ASCII.

Host tests cover drawing and hit geometry, all printable ASCII, byte bounds,
UTF-8 deletion, cancellation, page reset, and default secret masking. These
checks do not establish physical touch or panel acceptance.
