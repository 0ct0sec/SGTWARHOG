/* SPDX-License-Identifier: GPL-3.0-or-later
 * Finite capture adapted from the ESPsoup / FPV_Intercept C5 receiver.
 * See ../NOTICE.md for revision, authors and modifications.
 */
#include "video.h"
#include "c5_receiver.h"
#include "carrier.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "soc/soc.h"
#include <stdlib.h>
#include <string.h>

#define VF_DUMP_ATTR IRAM_ATTR
#define VFP_ATTR IRAM_ATTR
#include "vendor/demod_dsp.h"

#if CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ != 240 || CONFIG_PM_ENABLE
#error "FPV gap timing depends on the fixed 240 MHz CPU clock."
#endif

// The private ABI is qualified by the shared c5_receiver.cmake archive checks.
extern void phy_change_channel(int mhz, int, int, int);
extern void phy_stop_tx_tone(unsigned);
extern void phy_pbus_workmode(void);
extern void phy_pbus_xpd_tx_off(void);
extern void phy_pbus_xpd_rx_on(unsigned);
extern void phy_set_rxclk_en(unsigned);
extern void force_rx_gain(unsigned, unsigned, unsigned);

enum {
    words = 8192, bins_per_block = words / 4, max_lines = 12, max_runs = 384,
    sram_owner = 0x60095004, dump_ctrl = 0x600a9004, dump_mode = 0x600a9008,
    dump_pack = 0x600a9018, dump_done = 1u << 18, dump_enable = 1u << 31,
};
// c5_receiver reserves the entire 128 KiB modem bank from the IDF heap.
static const void *const modem_buffer = (const void *)0x40820000u;
static uint32_t *capture;
static uint8_t *table, *records;
static int16_t *bins;
static vf_run_t *runs;
static vf_t video;
static uint32_t saved_owner, start_cycle, previous_cycle;
static int64_t start_us, next_gain_check;
static unsigned gain, gain_ceiling, last_clipped_pm, last_peak;
static int last_mean_khz;
static uint32_t work_us, wait_us, gap_max_us, long_gaps, blind_blocks;
// The modem takes most of a millisecond over a block, the decoder less. The reader sleeps
// through the difference so the page can draw, and is woken a little before the block is due.
enum { wake_early_us = 120, shortest_sleep_us = 100 };
static esp_timer_handle_t wake_timer;
static TaskHandle_t reader;
static uint32_t capture_us; // Shortest time seen from a block's trigger to its completion.

// A locked picture's decoding takes as long as the modem takes to fill the next block, so
// the reader would never sleep. It owes the page a share of its time instead, and pays
// between blocks, when the page is waiting for the processor: it steps below the page
// until the page has nothing more to do or the turn is spent. A turn costs the picture
// a few lines after one block and never a run of fields, and a page that is idle or
// waiting for the panel costs it nothing.
enum { page_share_pm = 250, owed_limit_us = 1500, longest_turn_us = 600 };
// A reader that never sleeps leaves the idle task nothing, and the task watchdog reports
// that with a dump that stops everything for milliseconds. This often, when the page is
// not waiting either, the reader sleeps the shortest time it can.
enum { idle_period_us = 500000 };
static TaskHandle_t page;
static esp_timer_handle_t turn_timer;
static UBaseType_t reader_priority;
static int64_t last_read_us, last_idle_us;
static int32_t owed_us;
static uint32_t lent_us, turns, turn_max_us;

void fpv_video_page_task(TaskHandle_t task) { page = task; }

static void wake_reader(void *unused) {
    (void)unused;
    if (reader) xTaskNotifyGive(reader);
}

static void end_turn(void *unused) {
    (void)unused;
    if (reader) vTaskPrioritySet(reader, reader_priority);
}

// Let the page run for at most `limit_us`. Returns how long the reader stood aside.
static int32_t give_turn(int32_t limit_us) {
    const int64_t began = esp_timer_get_time();
    reader = xTaskGetCurrentTaskHandle();
    reader_priority = uxTaskPriorityGet(NULL);
    if (esp_timer_start_once(turn_timer, (uint64_t)limit_us) != ESP_OK) return 0;
    // Just above idle: this returns when the page blocks, or once the timer has put the
    // reader back over it. The timer stays set until the reader is back on top, so a page
    // that wakes in between still has only the rest of its turn.
    vTaskPrioritySet(NULL, tskIDLE_PRIORITY + 1);
    vTaskPrioritySet(NULL, reader_priority);
    (void)esp_timer_stop(turn_timer);
    ++turns;
    return (int32_t)(esp_timer_get_time() - began);
}
static bool running, have_previous, gate_checked;

static void* working_buffer(size_t size) {
    // Keep room for the screen task, Wi-Fi driver and system callbacks. The
    // modem never writes these buffers directly, so external RAM is usable.
    const uint32_t fast = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    if (heap_caps_get_free_size(fast) >= size + 12 * 1024) {
        void* p = heap_caps_malloc(size, fast);
        if (p) return p;
    }
    return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

bool fpv_video_reserve(void) {
    capture = working_buffer(words * sizeof(*capture));
    table = working_buffer(sizeof(vf_atan_tab));
    records = working_buffer(max_lines * (VF_REC + fpv_width));
    bins = working_buffer((bins_per_block + 2) * sizeof(*bins));   // The decoder pads two past the block.
    runs = heap_caps_malloc(max_runs * sizeof(*runs), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!capture || !table || !records || !bins || !runs) {
        free(capture);
        free(table);
        free(records);
        free(bins);
        free(runs);
        return false;
    }
    memcpy(table, vf_atan_tab, sizeof(vf_atan_tab));
    ESP_LOGI("fpv", "Capture block in %s", esp_ptr_external_ram(capture) ? "PSRAM" : "internal RAM");
    return true;
}

static void release_bank(void) {
    REG_CLR_BIT(dump_ctrl, dump_enable);
    REG_WRITE(dump_ctrl, 0);
    REG_WRITE(sram_owner, saved_owner);
    __asm__ volatile ("fence rw,rw" ::: "memory");
    (void)REG_READ(sram_owner);
    running = false;
}

void fpv_video_stop(void) {
    if (running) release_bank();
}

static void start_block(void);

bool fpv_video_init(void) {
    const esp_timer_create_args_t wake = {.callback = wake_reader, .name = "fpv_block"};
    const esp_timer_create_args_t turn = {.callback = end_turn, .name = "fpv_turn"};
    // A start_block that has found its way back into flash would bring the bands back.
    return esp_ptr_in_iram((const void *)start_block) && c5_receiver_init() &&
           esp_register_shutdown_handler(fpv_video_stop) == ESP_OK &&
           esp_timer_create(&wake, &wake_timer) == ESP_OK && esp_timer_create(&turn, &turn_timer) == ESP_OK;
}

// The decoder looks for each line's sync pulse within 0.6 us of where the lines before
// put it, across the gap between blocks too, so it must know when a block's capture began
// to a fraction of that. The time is taken a few instructions before the trigger. Run from
// flash, a cache line boundary lay between the two, and whenever that line had been
// evicted the processor waited 2 to 3 us for it after the time was taken: one block in
// twelve. The decoder then found no sync pulse in the whole block and placed its rows
// blind, a band of five or six shifted sideways. From RAM the trigger follows the time by
// 114 cycles every time. Nothing this function calls or reads is in flash.
static void IRAM_ATTR __attribute__((noinline)) start_block(void) {
    saved_owner = REG_READ(sram_owner);
    REG_WRITE(dump_ctrl, 0);
    REG_WRITE(dump_mode, (REG_READ(dump_mode) & ~0x00e00000u) | (2u << 21));
    REG_WRITE(0x600a9c04, 0xffffffffu);
    REG_SET_BIT(0x600a0800, 4);
    REG_WRITE(dump_ctrl, words);
    REG_WRITE(dump_pack, (REG_READ(dump_pack) & ~0xffffffu) | 24u | (25u << 6) | (26u << 12) | (27u << 18) | (1u << 24));
    REG_WRITE(sram_owner, (saved_owner & ~0x10f00u) | 0x200u);
    __asm__ volatile ("fence rw,rw" ::: "memory");
    (void)REG_READ(sram_owner);
    // Source 15. Accessing this gate costs nearly a millisecond on the C5.
    if (!gate_checked) {
        if (REG_READ(0x600a20b4) & 1u) REG_CLR_BIT(0x600a20b4, 1u);
        gate_checked = true;
    }
    REG_WRITE(dump_mode, (REG_READ(dump_mode) & ~0x001e0000u) | (15u << 17));
    unsigned irq = portSET_INTERRUPT_MASK_FROM_ISR();
    start_us = esp_timer_get_time();
    start_cycle = esp_cpu_get_cycle_count();
    REG_SET_BIT(dump_ctrl, dump_enable);
    REG_SET_BIT(dump_ctrl, 1u << 19);
    REG_CLR_BIT(dump_ctrl, 1u << 19);
    running = true;
    portCLEAR_INTERRUPT_MASK_FROM_ISR(irq);
}

void fpv_video_tune(unsigned carrier_mhz) {
    fpv_video_stop();
    // The donor's 5 GHz path first selects a baseband profile, then sets the
    // exact analog LO. Keep bright video within the discriminator's passband.
    (void)esp_wifi_set_channel(140, WIFI_SECOND_CHAN_NONE);
    phy_change_channel((int)carrier_mhz + 1, 1, 0, 0);
    phy_stop_tx_tone(1);
    phy_pbus_workmode();
    phy_pbus_xpd_tx_off();
    phy_pbus_xpd_rx_on(1);
    phy_set_rxclk_en(1);
    const unsigned maximum = c5_receiver_gain_max();
    gain_ceiling = maximum < 50 ? maximum : 50;
    gain = gain_ceiling;
    next_gain_check = 0;
    force_rx_gain(1, gain, 0);
    video = (vf_t){.fin = 20000000, .D = 2, .px = fpv_width, .sel = VF_SEL_NOVBI,
                   .dump_hot = 1, .tab = table, .bins = bins, .runs = runs, .maxruns = max_runs};
    vf_init(&video);
    have_previous = false;
    start_block();
}

// A nearby VTX can saturate both ADC rails at the starting gain. Back off within a
// few blocks while it clips, so a search hears its channel in time, and restore
// sensitivity more slowly if it fades.
static void check_gain(int64_t now) {
    if (now < next_gain_check) return;
    unsigned clipped = 0, peak = 0;
    // The same words, each with the one after it, say where the signal is over the whole
    // 20 MHz of the capture. The decoder alone cannot: it folds every 10 MHz together.
    fpv_turn_t turn = {0, 0};
    for (unsigned j = 0; j + 1 < words; j += 31) {
        const uint32_t word = capture[j];
        fpv_turn_add(&turn, word, capture[j + 1]);
        const int i = (int32_t)(word << 22) >> 22;
        const int q = (int32_t)(word << 12) >> 22;
        unsigned amplitude = (unsigned)(abs(i) + abs(q));
        if (amplitude > peak) peak = amplitude;
        if (i <= -511 || i >= 510 || q <= -511 || q >= 510) ++clipped;
    }
    last_clipped_pm = clipped * 1000u / ((words + 30u) / 31u);
    last_peak = peak;
    last_mean_khz = fpv_turn_khz(turn);
    unsigned adjusted = gain;
    if (clipped >= 3 && gain > 6)
        adjusted = gain > 10 ? gain - 4 : 6;
    else if (peak < 64 && gain < gain_ceiling)
        adjusted = gain_ceiling - gain > 2 ? gain + 2 : gain_ceiling;
    next_gain_check = now + (clipped >= 3 ? 2000 : 150000);
    if (adjusted != gain) {
        gain = adjusted;
        force_rx_gain(1, gain, 0);
    }
}

void fpv_video_stats(fpv_stats_t *out) {
    const uint32_t longest = gap_max_us;
    gap_max_us = 0;
    *out = (fpv_stats_t){.gain = gain, .clipped_pm = last_clipped_pm, .peak = last_peak,
                         .seen = video.lines, .synced = video.l_sync, .lines = video.l_out,
                         .fields = video.vsyncs, .work_us = work_us, .wait_us = wait_us,
                         .tip_khz = (int)(-(int64_t)video.pol * video.tip16 * 625 / 512),
                         .blank_khz = (int)(-(int64_t)video.pol * video.blank16 * 625 / 512),
                         .mean_khz = last_mean_khz,
                         .gap_max_us = longest, .long_gaps = long_gaps,
                         .relocks = video.relocks, .lent_us = lent_us, .turns = turns,
                         .turn_max_us = turn_max_us, .blind_blocks = blind_blocks};
    turn_max_us = 0;
}

void fpv_video_signal(fpv_signal_t *out) {
    *out = (fpv_signal_t){.synced = video.l_sync, .flown = video.l_fly, .gain = gain, .peak = last_peak};
}

bool fpv_video_read(fpv_block_t *block) {
    const int64_t entered = esp_timer_get_time();
    const int64_t deadline = entered + 100000;
    if (last_read_us) owed_us += (int32_t)((entered - last_read_us) * page_share_pm / 1000);
    last_read_us = entered;
    if (owed_us > owed_limit_us) owed_us = owed_limit_us;
    // Time the reader has no use for is the page's first, and counts against the debt.
    int64_t sleep_us = capture_us ? start_us + capture_us - wake_early_us - entered : 0;
    const bool page_waits = page && eTaskGetState(page) == eReady;
    if (sleep_us < shortest_sleep_us && !page_waits && entered - last_idle_us >= idle_period_us)
        sleep_us = shortest_sleep_us;
    if (sleep_us >= shortest_sleep_us) {
        reader = xTaskGetCurrentTaskHandle();
        (void)ulTaskNotifyTake(pdTRUE, 0);
        if (esp_timer_start_once(wake_timer, (uint64_t)sleep_us) == ESP_OK &&
            !ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(4)))
            (void)esp_timer_stop(wake_timer);
        owed_us -= (int32_t)(esp_timer_get_time() - entered);
        if (owed_us < 0) owed_us = 0;
        // With the page not waiting, that sleep was the idle task's.
        if (!page_waits) last_idle_us = entered;
    }
    if (owed_us >= shortest_sleep_us && page && eTaskGetState(page) == eReady) {
        const int32_t lent = give_turn(owed_us < longest_turn_us ? owed_us : longest_turn_us);
        lent_us += (uint32_t)lent;
        if ((uint32_t)lent > turn_max_us) turn_max_us = (uint32_t)lent;
        owed_us = lent < owed_us ? owed_us - lent : 0;
    }
    while (!(REG_READ(dump_ctrl) & dump_done)) {
        if (esp_timer_get_time() >= deadline) {
            fpv_video_stop();
            return false;
        }
    }
    const int64_t finished = esp_timer_get_time();
    wait_us += (uint32_t)(finished - entered);
    const int64_t took = finished - start_us;
    if (took > 0 && took < 5000 && (!capture_us || took < capture_us)) capture_us = (uint32_t)took;
    const uint32_t cycle = start_cycle;
    const int64_t timestamp = start_us;
    release_bank();
    memcpy(capture, modem_buffer, words * sizeof(*capture));
    check_gain(timestamp);
    start_block();  // Acquire the next block while the CPU decodes this one.
    const unsigned elapsed_samples = have_previous ? ((cycle - previous_cycle) + 6u) / 12u : words;
    const unsigned gap = elapsed_samples > words ? elapsed_samples - words : 0;
    if (gap / 20 > gap_max_us) gap_max_us = gap / 20;
    if (gap > 40000) ++long_gaps;
    previous_cycle = cycle;
    have_previous = true;
    const uint32_t unsynced = video.l_fly;
    block->lines = vf_block(&video, capture, words, gap, timestamp, records, max_lines);
    block->records = records;
    block->standard = video.locked && video.vlocked && video.since_vs < 1250 ? (unsigned)video.std : 0;
    if (block->standard && video.l_fly - unsynced >= 2) ++blind_blocks;
    block->line_lock = video.locked != 0;
    work_us += (uint32_t)(esp_timer_get_time() - finished);
    return true;
}
