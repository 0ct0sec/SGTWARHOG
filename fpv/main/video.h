#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { fpv_width = 128, fpv_max_rows = 288 };
typedef struct {
    // PAL = 1, NTSC = 2. Zero means no fresh field sync.
    unsigned standard;
    unsigned lines;
    const uint8_t *records; // Each line: 8 header bytes followed by 128 luminance samples.
} fpv_block_t;

// Single capture-task ownership. Reserve decoder buffers once the panel owns its DMA memory.
bool fpv_video_reserve(void);
bool fpv_video_init(void);
void fpv_video_tune(unsigned carrier_mhz);
bool fpv_video_read(fpv_block_t *block);
void fpv_video_stop(void);

#ifdef __cplusplus
}
#endif
