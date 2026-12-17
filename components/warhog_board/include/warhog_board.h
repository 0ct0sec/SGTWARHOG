#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "warhog_battery.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WARHOG_SCREEN_WIDTH 320
#define WARHOG_SCREEN_HEIGHT 240
#define WARHOG_SD_MOUNT_POINT "/sdcard"
#define WARHOG_GPS_DEFAULT_BAUD 9600
#define WARHOG_GPS_DDC_CHUNK 128

/* Reads return bytes, 0 for idle/busy, or a negative value. STREAM_LOST means
 * UART input was discarded after an overflow/line error; the installed driver
 * remains usable. ERROR requires transport reinitialization. Both negatives
 * require the caller to discard parser state before accepting more bytes. */
#define WARHOG_GPS_READ_ERROR (-1)
#define WARHOG_GPS_STREAM_LOST (-2)

typedef struct {
    uint8_t contacts; /* Coordinates are valid for a single active contact. */
    uint16_t x;
    uint16_t y;
} warhog_touch_t;

/* Initialize once before starting application tasks. SD failure is nonfatal.
 * The boot-time SD probe precedes LCD traffic on the shared SPI bus. */
esp_err_t warhog_board_init(void);

/* Sample the battery connector through the CH32 ADC. Outputs are updated only
 * on success. Percent is a voltage-based estimate for a 4.2 V LiPo, in 5%
 * steps. The ADC provides neither presence nor charger status. */
esp_err_t warhog_board_read_battery(uint16_t *millivolts, uint8_t *percent);
esp_err_t warhog_board_read_battery_mv(uint16_t *millivolts);

/* The display task owns both calls. Sample every 10 seconds using monotonic
 * time, including while the screen is asleep. A momentary bus error retains
 * the last voltage/level for less than 30 seconds and withdraws the forecast.
 * Reset trend history after a known power-source change. */
/* False means this poll produced no fresh voltage, even if the display still
 * has a recent level. Only successful polls belong in a discharge log. */
bool warhog_board_sample_battery(uint64_t now_ms, warhog_battery_status_t *status);
void warhog_board_reset_battery_trend(void);
void warhog_board_reset_battery(void);

/* Present a complete landscape, native-endian RGB565 frame. Synchronous: the
 * source pixels may be reused on return. This function serializes callers. */
esp_err_t warhog_board_present(const uint16_t *rgb565);
/* Send rows `first_row` up to `end_row` of a frame in landscape row order straight
 * from their source, for a picture that changes throughout. `source` fills one row of
 * WARHOG_SCREEN_WIDTH pixels in the panel's byte order, RGB565 with the high byte
 * first, and is asked for each row once, in order. Nothing is rotated, compared or
 * kept: the controller takes rows in this order for the duration, rows outside the
 * range stay as the panel has them, and the next warhog_board_present sends a
 * complete frame. A panel larger than the frame is sent whole blocks of rows, so
 * `source` may be asked for up to two rows on either side of the range. */
typedef void (*warhog_row_source_t)(void *context, unsigned row, uint16_t *panel_pixels);
esp_err_t warhog_board_present_live(warhog_row_source_t source, void *context,
                                    unsigned first_row, unsigned end_row);
/* A 4:3 picture with every row of the panel stands in the middle of it. It takes
 * `frame_width` columns of a frame, and on the panel itself it is `width` by `height`
 * pixels. A 4:3 panel has the frame's size for all three. */
typedef struct {
    uint16_t frame_width, width, height;
} warhog_picture_t;
warhog_picture_t warhog_board_picture(void);
/* Send such a picture pixel for pixel, rows counted on the panel. `source` fills `width`
 * pixels a row and is asked for each row once, in order, while the rows before it are
 * still being sent. What stands beside the picture stays as the panel has it. */
esp_err_t warhog_board_present_picture(warhog_row_source_t source, void *context,
                                       unsigned first_row, unsigned end_row);
esp_err_t warhog_board_touch_read(warhog_touch_t *sample);

typedef struct {
    bool valid;
    uint32_t reference; /* Nonzero while valid. Yaw from two references cannot be compared. */
    uint64_t sample_ms; /* Time of the last fresh sensor conversion read by the host. */
    float yaw_deg;      /* Clockwise turn around gravity since this reference began, [0, 360). */
    float incline_deg;  /* Screen plane relative to horizontal, [0, 90]. */
    uint32_t walk_reference; /* Zero until a still start and forward departure align the walk. */
    float forward_m, right_m, up_m; /* Receiver displacement in the yaw reference, in metres. */
} warhog_pose_t;

/* One task owns these four calls. Poll at 25 Hz or faster. The gyro's resting offset is
 * measured once, flat and still for a second: until then ESP_OK comes with valid=false.
 * After that a reference starts on the first reading, in any posture, and a unit at rest
 * on a surface re-measures the offset as it goes. Data missing for up to 750 ms is
 * bridged within the reference. A longer gap, a saturated gyro, a stop or a hard I/O
 * error ends the reference, and the next reading begins a new one. A hard error also
 * starts a one-second retry interval. Stop on exit or sleep. Repeat stop after an error
 * to finish powering down. */
esp_err_t warhog_board_sample_pose(uint64_t now_ms, warhog_pose_t *pose);
esp_err_t warhog_board_stop_pose(void);
/* The resting offset in degrees per second, false until one is known. An offset
 * measured before a restart of the same power session may be handed back in, which
 * spares the flat second. A measured offset is never replaced by one handed in. */
bool warhog_board_pose_bias(float degrees_per_second[3]);
void warhog_board_set_pose_bias(const float degrees_per_second[3]);
/* Zero turns off the backlight and puts the ST7789 in sleep mode. Touch and
 * display RAM remain accessible. Present the wake frame before restoring a
 * nonzero brightness. Retry or reverse a failed change with this same API. */
esp_err_t warhog_board_set_brightness(uint8_t percent);

/* Returns the boot-time mount result; never formats the card. Insert FAT32
 * media before boot. Runtime removal/insertion requires reboot. */
esp_err_t warhog_board_sd_mount(void);
bool warhog_board_sd_ready(void);

/* UART1 is routed to the board UART header: IO11 TX, IO12 RX, 3.3 V logic.
 * RX is pulled high when unplugged. Console must use USB Serial/JTAG.
 * The GPS task owns UART configuration, reads and writes after startup.
 * A baud change discards input and requires a parser reset by the caller. */
esp_err_t warhog_board_gps_uart_init(uint32_t baud);
esp_err_t warhog_board_gps_uart_set_baud(uint32_t baud);
int warhog_board_gps_uart_read(uint8_t *data, size_t capacity, uint32_t timeout_ms);
esp_err_t warhog_board_gps_uart_write(const uint8_t *data, size_t size);

/* u-blox DDC stream over the board I2C header, GPIO0 SDA / GPIO1 SCL.
 * 0x42 is the default M8U address. Writes go directly to the receiver stream.
 * The connector must be wired by signal; it is not a UART socket. */
esp_err_t warhog_board_gps_ddc_init(uint8_t address);
int warhog_board_gps_ddc_read(uint8_t *data, size_t capacity);
esp_err_t warhog_board_gps_ddc_write(const uint8_t *data, size_t size);
/* The 3.5-inch board reads an LC76G through the DDC calls above, whatever address is
 * given. Its UART header does not reach the chip, and the receiver takes no u-blox
 * messages, so writes are refused. */
bool warhog_board_gps_is_lc76g(void);

#ifdef __cplusplus
}
#endif
