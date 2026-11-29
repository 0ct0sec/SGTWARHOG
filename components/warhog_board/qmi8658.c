#include "qmi8658.h"

#include <math.h>
#include <string.h>

/* Waveshare ESP32-C5-Touch-LCD-2.8 uses the QMI8658 at 0x6b. QST's
 * QMI8658C register map, tables 24–27, defines ODR, status and data order. */
enum {
    QMI_ADDRESS = 0x6b, WHO_AM_I = 0x00, CTRL1 = 0x02, CTRL2 = 0x03,
    CTRL3 = 0x04, CTRL7 = 0x08, STATUS0 = 0x2e, TIMESTAMP_L = 0x30,
    TIMEOUT_MS = 20, SETTLE_MS = 210, MAX_GAP_MS = 250, RETRY_MS = 1000
};

typedef struct { float x, y, z; } vector_t;

static i2c_master_dev_handle_t device;
static bool running, needs_stop;
static uint64_t started_ms, failed_ms, last_conversion_ms;
static bool have_counter;
static uint32_t last_counter;
static esp_err_t last_error;
// A bias proven while flat can be reused for stillness checks in any posture
// within this boot. The relative turn and gravity estimate reset on every gap.
static vector_t previous_bias;
static struct {
    bool sampled;
    unsigned bias_samples;
    uint64_t last_ms, still_since_ms;
    vector_t up, bias;
    warhog_pose_t value;
} tracking;

static float dot(vector_t a, vector_t b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static vector_t scale(vector_t a, float k) { return (vector_t){a.x*k, a.y*k, a.z*k}; }
static vector_t add(vector_t a, vector_t b) { return (vector_t){a.x+b.x, a.y+b.y, a.z+b.z}; }
static vector_t cross(vector_t a, vector_t b)
{
    return (vector_t){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}

static vector_t read_axes(const uint8_t *p, float units_per_count)
{
    vector_t raw = {
        (int16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8),
        (int16_t)((uint16_t)p[2] | (uint16_t)p[3] << 8),
        (int16_t)((uint16_t)p[4] | (uint16_t)p[5] << 8)
    };
    return scale(raw, units_per_count);
}

static void update_pose(vector_t accel, vector_t gyro, uint64_t now_ms, float dt)
{
    const float degrees_per_rad = 57.2957795f;
    float accel_norm = sqrtf(dot(accel, accel));
    if (!tracking.value.valid) {
        /* Bias comes only from a continuous still interval at approximately
         * 1 g. An interrupted interval starts over in the new orientation. */
        if (accel_norm < 0.85f || accel_norm > 1.15f) {
            tracking.bias_samples = 0;
            return;
        }
        vector_t up = scale(accel, 1.0f / accel_norm);
        vector_t corrected = add(gyro, scale(previous_bias, -1));
        // Gravity constrains changing tilt. Rotation around gravity leaves
        // it unchanged, so bound that component separately. A flat start
        // permits large transverse sensor offsets without learning a pan.
        if (dot(corrected, corrected) > 16.0f*16.0f || fabsf(dot(corrected, up)) > 3.0f) {
            tracking.bias_samples = 0;
            return;
        }
        vector_t deviation = add(gyro, scale(tracking.bias, -1));
        if (!tracking.bias_samples || dot(up, tracking.up) < 0.9997f ||
            dot(deviation, deviation) > 0.8f*0.8f) {
            tracking.up = up;
            tracking.still_since_ms = now_ms;
            tracking.bias_samples = 1;
            tracking.bias = gyro;
            return;
        }
        ++tracking.bias_samples;
        tracking.bias = add(tracking.bias, scale(deviation, 1.0f / tracking.bias_samples));
        if (tracking.bias_samples < 16 || now_ms - tracking.still_since_ms < 800) return;
        previous_bias = tracking.bias;
        tracking.value.valid = true;
    } else {
        gyro = add(gyro, scale(tracking.bias, -1));
        const float vertical_rate = dot(gyro, tracking.up);
        /* A clockwise turn is negative in the right-handed sensor frame.
         * Project onto gravity so flat and upright holds use the same sign. */
        float yaw = tracking.value.yaw_deg - vertical_rate * dt;
        tracking.value.yaw_deg = yaw >= 360 ? yaw - 360 : yaw < 0 ? yaw + 360 : yaw;
        /* Rotate the previous vertical into the new sensor frame. Gravity
         * slowly corrects that estimate when measured acceleration is near 1 g. */
        float rate = sqrtf(dot(gyro, gyro));
        if (rate > 0.001f) {
            vector_t axis = scale(gyro, 1.0f / rate);
            float angle = -rate * dt / degrees_per_rad;
            float c = cosf(angle), s = sinf(angle);
            tracking.up = add(add(scale(tracking.up, c), scale(cross(axis, tracking.up), s)),
                              scale(axis, dot(axis, tracking.up) * (1.0f - c)));
        }
        if (accel_norm >= 0.85f && accel_norm <= 1.15f) {
            float weight = dt / (0.4f + dt);
            tracking.up = add(scale(tracking.up, 1.0f-weight), scale(accel, weight/accel_norm));
        }
        tracking.up = scale(tracking.up, 1.0f / sqrtf(dot(tracking.up, tracking.up)));
    }
    tracking.value.incline_deg = atan2f(hypotf(tracking.up.x, tracking.up.y), fabsf(tracking.up.z))
                                 * degrees_per_rad;
}

static esp_err_t write_reg(uint8_t reg, uint8_t value)
{
    const uint8_t command[] = {reg, value};
    return i2c_master_transmit(device, command, sizeof(command), TIMEOUT_MS);
}

static esp_err_t read_regs(uint8_t reg, uint8_t *out, size_t count)
{
    return i2c_master_transmit_receive(device, &reg, 1, out, count, TIMEOUT_MS);
}

static esp_err_t configure(i2c_master_bus_handle_t bus)
{
    if (!device) {
        const i2c_device_config_t config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = QMI_ADDRESS, .scl_speed_hz = 400000
        };
        esp_err_t err = i2c_master_bus_add_device(bus, &config, &device);
        if (err != ESP_OK) return err;
    }
    uint8_t id;
    esp_err_t err = read_regs(WHO_AM_I, &id, 1);
    if (err != ESP_OK) return err;
    if (id != 0x05) return ESP_ERR_INVALID_RESPONSE;
    needs_stop = true;
    const uint8_t setup[][2] = {
        {CTRL7, 0x00}, {CTRL1, 0x40}, /* sensors off, little endian, address auto-increment */
        {CTRL2, 0x17}, {CTRL3, 0x57}, /* ±4 g, ±512 degrees/s, matched ODR code 7 */
        {CTRL7, 0x03}                /* accelerometer and gyro enabled */
    };
    for (size_t i = 0; i < sizeof(setup)/sizeof(setup[0]); ++i) {
        err = write_reg(setup[i][0], setup[i][1]);
        if (err != ESP_OK) return err;
    }
    return ESP_OK;
}

static esp_err_t read_sample(uint8_t frame[17], bool *fresh)
{
    uint8_t status;
    esp_err_t err = read_regs(STATUS0, &status, 1);
    if (err != ESP_OK || (status & 3) != 3) return err;
    /* Counter, temperature, accel XYZ, gyro XYZ. Discard a burst spanning
     * an ODR boundary instead of combining measurements from two samples. */
    err = read_regs(TIMESTAMP_L, frame, 17);
    if (err != ESP_OK) return err;
    uint8_t end[3];
    err = read_regs(TIMESTAMP_L, end, sizeof(end));
    *fresh = err == ESP_OK && memcmp(frame, end, sizeof(end)) == 0;
    return err;
}

esp_err_t qmi8658_sample(i2c_master_bus_handle_t bus, SemaphoreHandle_t mutex,
                         uint64_t now_ms, warhog_pose_t *pose)
{
    if (tracking.sampled && (now_ms < tracking.last_ms || now_ms - tracking.last_ms > MAX_GAP_MS))
        memset(&tracking, 0, sizeof(tracking));
    if (last_error != ESP_OK && now_ms >= failed_ms && now_ms - failed_ms < RETRY_MS) return last_error;
    *pose = tracking.value;
    /* DDC and touch use the same bus. A busy mutex is a missed poll. */
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(TIMEOUT_MS)) != pdTRUE) return ESP_OK;
    esp_err_t err = ESP_OK;
    bool fresh = false;
    uint8_t frame[17];
    if (!running) {
        err = configure(bus);
        running = err == ESP_OK;
        started_ms = last_conversion_ms = now_ms;
        have_counter = false;
    } else if (now_ms < started_ms) {
        started_ms = last_conversion_ms = now_ms;
        have_counter = false;
    } else if (now_ms - started_ms >= SETTLE_MS) {
        err = read_sample(frame, &fresh);
    }
    xSemaphoreGive(mutex);
    if (fresh) {
        const uint32_t counter = (uint32_t)frame[0] | (uint32_t)frame[1] << 8 | (uint32_t)frame[2] << 16;
        fresh = !have_counter || counter != last_counter;
        have_counter = true;
        last_counter = counter;
        if (fresh) last_conversion_ms = now_ms;
    }
    if (err == ESP_OK && now_ms >= last_conversion_ms && now_ms - last_conversion_ms > RETRY_MS)
        err = ESP_ERR_TIMEOUT;
    last_error = err;
    if (err != ESP_OK) {
        running = false;
        failed_ms = now_ms;
        memset(&tracking, 0, sizeof(tracking));
        *pose = tracking.value;
        return err;
    }
    if (fresh) {
        float dt = tracking.sampled ? (now_ms - tracking.last_ms) * 0.001f : 0;
        vector_t gyro = read_axes(frame + 11, 1.0f/64);
        if (fabsf(gyro.x) >= 511 || fabsf(gyro.y) >= 511 || fabsf(gyro.z) >= 511) {
            memset(&tracking, 0, sizeof(tracking));
        } else {
            update_pose(read_axes(frame + 5, 1.0f/8192), gyro, now_ms, dt);
        }
        tracking.last_ms = now_ms;
        tracking.sampled = true;
        tracking.value.sample_ms = now_ms;
    }
    *pose = tracking.value;
    return ESP_OK;
}

esp_err_t qmi8658_stop(SemaphoreHandle_t mutex)
{
    memset(&tracking, 0, sizeof(tracking));
    running = false;
    last_error = ESP_OK;
    if (!needs_stop) return ESP_OK;
    if (xSemaphoreTake(mutex, pdMS_TO_TICKS(TIMEOUT_MS)) != pdTRUE) return ESP_ERR_TIMEOUT;
    esp_err_t err = write_reg(CTRL7, 0);
    xSemaphoreGive(mutex);
    if (err == ESP_OK) needs_stop = false;
    return err;
}
