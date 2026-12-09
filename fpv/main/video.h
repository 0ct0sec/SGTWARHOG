/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { fpv_width = 128, fpv_max_rows = 288 };
typedef struct {
    // PAL = 1, NTSC = 2. Zero means no fresh field sync.
    unsigned standard;
    bool line_lock; // Line sync is being followed, with or without a field.
    unsigned lines;
    const uint8_t *records; // Each line: 8 header bytes followed by 128 luminance samples.
} fpv_block_t;

// What the receiver and decoder are doing, for the console. Totals count from the last
// tune. Read without a lock from another task: good to a block.
typedef struct {
    unsigned gain;        // Forced receive gain index.
    unsigned clipped_pm;  // Sampled words at an ADC rail in the last level check, per thousand.
    unsigned peak;        // Largest |I| + |Q| in that check. Either rail is 511.
    uint32_t seen;        // Lines the decoder stepped through, blanking included.
    uint32_t synced;      // Of those, lines placed by their own sync pulse, not the flywheel.
    uint32_t lines;       // Picture lines handed to the page.
    uint32_t fields;      // Vertical syncs taken.
    uint32_t relocks;     // Times line lock was lost and looked for again.
    int tip_khz;          // Sync tip and blanking level as the decoder last fitted them, in kHz
    int blank_khz;        // from the receiver's frequency. The decoder cannot tell a frequency
                          // from one 10 MHz away, so these are good to 10 MHz.
    int mean_khz;         // Mean frequency of the samples in the last level check, from the
                          // receiver's frequency, good to 20 MHz: which side the picture is on.
    uint32_t gap_max_us;  // Longest stretch between two blocks since the last read of these figures.
    uint32_t long_gaps;   // Stretches of more than 2 ms between blocks since the receiver started.
    uint32_t work_us;     // Time spent copying and decoding blocks since the receiver started.
    uint32_t wait_us;     // Time from asking for a block to having it, the page's turns included.
    uint32_t lent_us;     // Of that, time the reader stood aside for the page, and how many
    uint32_t turns;       // times it did, since the receiver started.
    uint32_t turn_max_us; // The longest of those since the last read of these figures.
    uint32_t blind_blocks; // Blocks with a field in sync in which two or more lines had no sync
                          // pulse, since the receiver started. Their rows are placed unseen.
} fpv_stats_t;
void fpv_video_stats(fpv_stats_t *out);
// What the page reads out. Reading these disturbs none of the console's figures, so the
// page may take them as often as it likes. The line totals count from the last tune.
typedef struct {
    uint32_t synced; // Lines captured and placed by their own sync pulse.
    uint32_t flown;  // Lines captured with no pulse found, placed by the count from the lines before.
    unsigned gain;   // Forced receive gain index.
    unsigned peak;   // Largest |I| + |Q| in the last level check. Both rails together are 1022.
} fpv_signal_t;
void fpv_video_signal(fpv_signal_t *out);
// The task that draws the page. The reader runs above it and lends it up to a quarter of
// its time, between blocks and only while that task is waiting for the processor.
void fpv_video_page_task(TaskHandle_t task);

// Single capture-task ownership. Reserve decoder buffers once the panel owns its DMA memory.
bool fpv_video_reserve(void);
bool fpv_video_init(void);
void fpv_video_tune(unsigned carrier_mhz);
bool fpv_video_read(fpv_block_t *block);
void fpv_video_stop(void);

#ifdef __cplusplus
}
#endif
