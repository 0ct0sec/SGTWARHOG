#include "qmi8658.h"
#include "board_config.h"

#include <math.h>
#include <string.h>

/* Both Waveshare boards use the QMI8658 at 0x6b. QST's
 * QMI8658C register map, tables 24–27, defines ODR, status and data order. */
enum {
    QMI_ADDRESS = 0x6b, WHO_AM_I = 0x00, CTRL1 = 0x02, CTRL2 = 0x03,
    CTRL3 = 0x04, CTRL7 = 0x08, STATUS0 = 0x2e, TIMESTAMP_L = 0x30,
    TIMEOUT_MS = 20, SETTLE_MS = 210, WALK_GAP_MS = 100, MAX_GAP_MS = 250,
    BRIDGE_MS = 750, RETRY_MS = 1000
};

typedef struct { float x, y, z; } vector_t;

typedef struct {
    bool anchored, moving;
    uint64_t departure_ms, quiet_ms;
    unsigned quiet_count;
    vector_t quiet_first, quiet_mean;
    /* A fixed horizontal axis and gravity, expressed in the rotating sensor frame. */
    vector_t axis, up;
    float gravity_g, departure_yaw, cosine, sine;
    uint32_t reference;
    /* Components along axis, its clockwise perpendicular, and up. */
    vector_t velocity, position;
} walk_t;

static i2c_master_dev_handle_t device;
static bool running, needs_stop;
static uint64_t started_ms, failed_ms, last_conversion_ms;
static bool have_counter;
static uint32_t last_counter;
static esp_err_t last_error;
/* The resting gyro offset is measured once, flat and still. It then holds for the
 * session: every later reference starts at once from it, in any posture and in motion,
 * and each rest on a surface refines it. The owner may carry it across a restart. */
static vector_t previous_bias;
static bool have_bias;
static uint32_t references; /* Yaw zeros taken since boot. Never reset. */
static uint32_t walk_references;
static struct {
    bool sampled;
    unsigned bias_samples;
    uint64_t last_ms, still_since_ms;
    vector_t up, bias, rate, rest_up, rest_mean;
    walk_t walk;
    warhog_pose_t value;
} tracking;

static float dot(vector_t a, vector_t b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static vector_t scale(vector_t a, float k) { return (vector_t){a.x*k, a.y*k, a.z*k}; }
static vector_t add(vector_t a, vector_t b) { return (vector_t){a.x+b.x, a.y+b.y, a.z+b.z}; }
static vector_t cross(vector_t a, vector_t b)
{
    return (vector_t){a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}

static vector_t normalized(vector_t a) { return scale(a, 1.0f / sqrtf(dot(a, a))); }

static vector_t rotated(vector_t v, vector_t axis, float c, float s)
{
    return add(add(scale(v, c), scale(cross(axis, v), s)), scale(axis, dot(axis, v) * (1.0f - c)));
}

static void reset_walk(void)
{
    tracking.walk = (walk_t){0};
    tracking.value.walk_reference = 0;
    tracking.value.forward_m = tracking.value.right_m = tracking.value.up_m = 0;
}

/* Observe a quiet interval separately from the attitude filter. Its gravity estimate
 * follows accelerometer tilt during use, which would absorb horizontal acceleration.
 * The walk instead measures gravity at rest and transports it with the gyro in motion. */
static bool walk_at_rest(walk_t *w, vector_t accel, float norm, float rate, uint64_t ms)
{
    vector_t linear = add(accel, scale(w->up, -w->gravity_g));
    /* A constant walking velocity also reads one steady g. Accept a zero-
     * velocity update only after the integrated speed has fallen near rest. */
    if (rate > 3.0f || norm < 0.9f || norm > 1.1f ||
        (w->moving && (dot(linear, linear) > 0.06f * 0.06f ||
                       dot(w->velocity, w->velocity) > 0.35f * 0.35f))) {
        w->quiet_count = 0;
        return false;
    }
    vector_t change = add(accel, scale(w->quiet_first, -1));
    if (!w->quiet_count || dot(change, change) > 0.025f * 0.025f) {
        w->quiet_count = 1;
        w->quiet_ms = ms;
        w->quiet_first = w->quiet_mean = accel;
        return false;
    }
    /* Average a bounded number even if the device remains on the table for days. */
    if (w->quiet_count < 128) ++w->quiet_count;
    w->quiet_mean = add(w->quiet_mean, scale(add(accel, scale(w->quiet_mean, -1)), 1.0f / w->quiet_count));
    return ms - w->quiet_ms >= 600;
}

static void anchor_walk(walk_t *w)
{
    w->gravity_g = sqrtf(dot(w->quiet_mean, w->quiet_mean));
    w->up = scale(w->quiet_mean, 1.0f / w->gravity_g);
    if (!w->anchored)
        w->axis = fabsf(w->up.x) < 0.7f ? (vector_t){1,0,0} : (vector_t){0,1,0};
    w->axis = normalized(add(w->axis, scale(w->up, -dot(w->axis, w->up))));
    w->velocity = (vector_t){0};
    w->moving = false;
    w->anchored = true;
    /* A short movement that ended before alignment is not the next forward departure. */
    if (!w->reference) w->position = (vector_t){0};
}

static void update_walk(vector_t accel, float norm, float rate, uint64_t ms, float dt)
{
    walk_t *w = &tracking.walk;
    /* Even when yaw bridges missing data, translation has lost the acceleration there. */
    if (dt > WALK_GAP_MS * 0.001f || fabsf(accel.x) >= 3.99f || fabsf(accel.y) >= 3.99f ||
        fabsf(accel.z) >= 3.99f) {
        reset_walk();
        return;
    }
    if (walk_at_rest(w, accel, norm, rate, ms)) {
        anchor_walk(w);
        return;
    }
    if (!w->anchored) return;
    vector_t linear = add(accel, scale(w->up, -w->gravity_g));
    if (!w->moving) {
        /* Bias, hand tremor and a pure rotation must not start a drifting velocity. */
        if (dot(linear, linear) < 0.08f * 0.08f) return;
        w->moving = true;
        w->departure_ms = ms;
        w->departure_yaw = tracking.value.yaw_deg / 57.2957795f;
    }
    const vector_t right = cross(w->axis, w->up);
    vector_t a = scale((vector_t){dot(linear, w->axis), dot(linear, right), dot(linear, w->up)}, 9.80665f);
    vector_t dv = scale(a, dt);
    w->position = add(w->position, scale(add(w->velocity, scale(dv, 0.5f)), dt));
    w->velocity = add(w->velocity, dv);
    if (ms - w->departure_ms > 8000 || dot(w->velocity, w->velocity) > 4.0f * 4.0f) {
        reset_walk();
        return;
    }
    if (!w->reference) {
        if (hypotf(w->position.x, w->position.y) < 0.35f) return;
        /* With no compass, the user's first straight departure sets forward at the
         * displayed yaw when that leg began. Further motion can be in any direction. */
        float offset = w->departure_yaw - atan2f(w->position.y, w->position.x);
        w->cosine = cosf(offset);
        w->sine = sinf(offset);
        if (!++walk_references) ++walk_references;
        w->reference = walk_references;
    }
    tracking.value.walk_reference = w->reference;
    tracking.value.forward_m = w->cosine * w->position.x - w->sine * w->position.y;
    tracking.value.right_m = w->sine * w->position.x + w->cosine * w->position.y;
    tracking.value.up_m = w->position.z;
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

/* A new yaw zero in the current posture. Readings taken against an earlier one cannot
 * be placed against this one, so each zero carries its own number. */
static void begin_reference(vector_t up)
{
    tracking.up = up;
    tracking.rate = (vector_t){0};
    tracking.bias_samples = 0;
    tracking.value.valid = true;
    tracking.value.yaw_deg = 0;
    if (!++references) ++references; /* Zero means no reference. */
    tracking.value.reference = references;
}

/* A unit left on a surface re-measures its offset while it is being used. The raw rate
 * must sit within 2 degrees/s of the offset in use, and within half a degree/s about
 * gravity, where a slow pan cannot be told from an offset. Gravity itself must hold to a
 * quarter of a degree, which a slow tilt does not. A hand-held unit is never this steady
 * and keeps the offset it has. */
static void refine_bias_at_rest(vector_t up, bool level, vector_t raw, uint64_t now_ms)
{
    vector_t excess = add(raw, scale(tracking.bias, -1));
    if (!level || dot(excess, excess) > 2.0f*2.0f || fabsf(dot(excess, up)) > 0.5f) {
        tracking.bias_samples = 0;
        return;
    }
    vector_t deviation = add(raw, scale(tracking.rest_mean, -1));
    if (!tracking.bias_samples || dot(up, tracking.rest_up) < 0.99999f ||
        dot(deviation, deviation) > 0.8f*0.8f) {
        tracking.rest_up = up;
        tracking.still_since_ms = now_ms;
        tracking.bias_samples = 1;
        tracking.rest_mean = raw;
        return;
    }
    ++tracking.bias_samples;
    tracking.rest_mean = add(tracking.rest_mean, scale(deviation, 1.0f / tracking.bias_samples));
    if (tracking.bias_samples < 16 || now_ms - tracking.still_since_ms < 800) return;
    tracking.bias = previous_bias = tracking.rest_mean;
    tracking.bias_samples = 0;
}

static void update_pose(vector_t accel, vector_t gyro, uint64_t now_ms, float dt)
{
    const float degrees_per_rad = 57.2957795f;
    float accel_norm = sqrtf(dot(accel, accel));
    const bool level = accel_norm >= 0.85f && accel_norm <= 1.15f;
    if (!tracking.value.valid) {
        if (!level) {
            tracking.bias_samples = 0;
            return;
        }
        vector_t up = scale(accel, 1.0f / accel_norm);
        if (have_bias) {
            tracking.bias = previous_bias;
            begin_reference(up);
        } else {
            /* The first offset comes only from a continuous still interval at
             * approximately 1 g. An interrupted interval starts over. Gravity
             * constrains changing tilt. Rotation around gravity leaves it unchanged,
             * so bound that component separately. A flat start permits large
             * transverse sensor offsets without learning a pan. */
            if (dot(gyro, gyro) > 16.0f*16.0f || fabsf(dot(gyro, up)) > 3.0f) {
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
            have_bias = true;
            begin_reference(tracking.up);
        }
    } else {
        const vector_t raw = gyro;
        gyro = add(gyro, scale(tracking.bias, -1));
        /* Between samples at the polling interval the newest rate stands for the whole
         * step. Across a longer gap in the data the turn is taken as the mean of the
         * rates at its two ends, which keeps the reference through a missed stretch. */
        const vector_t step = dt * 1000.0f > MAX_GAP_MS ? scale(add(gyro, tracking.rate), 0.5f) : gyro;
        tracking.rate = gyro;
        const float vertical_rate = dot(step, tracking.up);
        /* A clockwise turn is negative in the right-handed sensor frame.
         * Project onto gravity so flat and upright holds use the same sign. */
        float yaw = fmodf(tracking.value.yaw_deg - vertical_rate * dt, 360.0f);
        if (yaw < 0) yaw += 360;
        /* A tiny negative angle can round to exactly 360 after adding one turn. */
        tracking.value.yaw_deg = yaw < 360 ? yaw : 0;
        /* Rotate the previous vertical into the new sensor frame. Gravity
         * slowly corrects that estimate when measured acceleration is near 1 g. */
        float rate = sqrtf(dot(step, step));
        if (rate > 0.001f) {
            vector_t axis = scale(step, 1.0f / rate);
            float angle = -rate * dt / degrees_per_rad;
            float c = cosf(angle), s = sinf(angle);
            tracking.up = rotated(tracking.up, axis, c, s);
            if (tracking.walk.anchored) {
                tracking.walk.up = rotated(tracking.walk.up, axis, c, s);
                tracking.walk.axis = rotated(tracking.walk.axis, axis, c, s);
            }
        }
        if (level) {
            float weight = dt / (0.4f + dt);
            tracking.up = add(scale(tracking.up, 1.0f-weight), scale(accel, weight/accel_norm));
        }
        tracking.up = scale(tracking.up, 1.0f / sqrtf(dot(tracking.up, tracking.up)));
        update_walk(accel, accel_norm, rate, now_ms, dt);
        refine_bias_at_rest(level ? scale(accel, 1.0f / accel_norm) : tracking.up, level, raw, now_ms);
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
            .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = QMI_ADDRESS, .scl_speed_hz = BOARD_I2C_HZ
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
        {CTRL2, 0x17}, {CTRL3, 0x77}, /* ±4 g, ±2048 degrees/s, matched ODR code 7 */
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
    if (tracking.sampled) {
        if (now_ms < tracking.last_ms || now_ms - tracking.last_ms > BRIDGE_MS)
            memset(&tracking, 0, sizeof(tracking));
        else if (now_ms - tracking.last_ms > WALK_GAP_MS)
            reset_walk(); /* A busy bus or stalled conversion can only hold yaw from here. */
    }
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
        /* The widest range, 16 counts to the degree/s. A brisk turn of the wrist passes
         * 512 degrees/s, and a clipped rate is a turn of unknown size: it ends the reference. */
        vector_t gyro = read_axes(frame + 11, 1.0f/16);
        if (fabsf(gyro.x) >= 2047 || fabsf(gyro.y) >= 2047 || fabsf(gyro.z) >= 2047) {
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

bool qmi8658_bias(float degrees_per_second[3])
{
    if (!have_bias) return false;
    degrees_per_second[0] = previous_bias.x;
    degrees_per_second[1] = previous_bias.y;
    degrees_per_second[2] = previous_bias.z;
    return true;
}

void qmi8658_set_bias(const float degrees_per_second[3])
{
    /* An offset measured here outranks one handed in. The part's zero-rate offset is
     * specified well inside this bound, so anything beyond it is not an offset. */
    if (have_bias) return;
    for (unsigned i = 0; i < 3; ++i)
        if (!isfinite(degrees_per_second[i]) || fabsf(degrees_per_second[i]) > 32.0f) return;
    previous_bias = (vector_t){degrees_per_second[0], degrees_per_second[1], degrees_per_second[2]};
    have_bias = true;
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
