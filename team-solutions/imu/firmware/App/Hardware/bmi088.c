/// @file bmi088.c
/// @brief BMI088 SPI register driver for PB405.01.

#include "bmi088.h"
#include <math.h>
#include <stddef.h>
#include "spi1.h"
#include "systick.h"

#define BMI088_READ_BIT UINT8_C(0x80)

#define BMI088_ACCEL_CHIP_ID_REG  UINT8_C(0x00)
#define BMI088_ACCEL_DATA_REG     UINT8_C(0x12)
#define BMI088_ACCEL_TEMP_REG     UINT8_C(0x22)
#define BMI088_ACCEL_CONF_REG     UINT8_C(0x40)
#define BMI088_ACCEL_RANGE_REG    UINT8_C(0x41)
#define BMI088_ACCEL_PWR_CONF_REG UINT8_C(0x7C)
#define BMI088_ACCEL_PWR_CTRL_REG UINT8_C(0x7D)
#define BMI088_ACCEL_RESET_REG    UINT8_C(0x7E)

#define BMI088_GYRO_CHIP_ID_REG UINT8_C(0x00)
#define BMI088_GYRO_DATA_REG    UINT8_C(0x02)
#define BMI088_GYRO_RANGE_REG   UINT8_C(0x0F)
#define BMI088_GYRO_BW_REG      UINT8_C(0x10)
#define BMI088_GYRO_LPM1_REG    UINT8_C(0x11)
#define BMI088_GYRO_RESET_REG   UINT8_C(0x14)

#define BMI088_ACCEL_CHIP_ID UINT8_C(0x1E)
#define BMI088_GYRO_CHIP_ID  UINT8_C(0x0F)
#define BMI088_SOFT_RESET    UINT8_C(0xB6)

#define BMI088_ACCEL_BWP_NORMAL       UINT8_C(0x0B)
#define BMI088_ACCEL_ACTIVE            UINT8_C(0x00)
#define BMI088_ACCEL_ENABLE            UINT8_C(0x04)
#define BMI088_GYRO_NORMAL             UINT8_C(0x00)
#define BMI088_GYRO_1000HZ_116HZ       UINT8_C(0x02)
#define BMI088_GYRO_RANGE_2000DPS      UINT8_C(0x00)

#define BMI088_GYRO_SCALE_RAD_S (2000.0f * 0.017453292519943295f / 32768.0f)
#define RAD_TO_DEG  (57.29577951308232f)
static float g_accel_scale_mps2 = 6.0f * 9.80665f / 32768.0f;

/// @brief Decode one signed little-endian sensor value.
/// @param data [in] Two readable bytes.
/// @return Signed 16-bit value.
static int16_t _bmi088_decode_i16(const uint8_t *data)
{
    return (int16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
}

/// @brief Read registers, discarding the accelerometer's extra dummy byte.
/// @param device [in] Accelerometer or gyroscope chip select.
/// @param reg [in] First register address.
/// @param data [out] Destination with room for len bytes.
/// @param len [in] Number of bytes to read.
/// @return true on success; false on SPI timeout. Both chip selects are released.
static bool _bmi088_read(spi1_device_t device, uint8_t reg, uint8_t *data, size_t len)
{
    uint8_t command = reg | BMI088_READ_BIT;
    bool ok;

    spi1_select(device);
    ok = spi1_transfer(&command, NULL, 1U);
    if (ok && device == SPI1_DEVICE_ACCEL) {
        ok = spi1_transfer(NULL, NULL, 1U);
    }
    if (ok) {
        ok = spi1_transfer(NULL, data, len);
    }
    spi1_deselect();
    return ok;
}

/// @brief Write one sensor register and release chip select.
/// @param device [in] Accelerometer or gyroscope chip select.
/// @param reg [in] Register address.
/// @param value [in] Register value.
/// @return true on success, false on SPI timeout.
static bool _bmi088_write(spi1_device_t device, uint8_t reg, uint8_t value)
{
    const uint8_t packet[2] = { (uint8_t)(reg & (uint8_t)~BMI088_READ_BIT), value };
    bool ok;

    spi1_select(device);
    ok = spi1_transfer(packet, NULL, sizeof(packet));
    spi1_deselect();
    return ok;
}

/// @brief Read back a configuration register and check its value.
/// @param device [in] Accelerometer or gyroscope chip select.
/// @param reg [in] Configuration register address.
/// @param expected [in] Previously written value.
/// @return OK, SPI timeout, or configuration verification failure.
static bmi088_status_t _bmi088_verify(spi1_device_t device, uint8_t reg, uint8_t expected)
{
    uint8_t actual;

    if (!_bmi088_read(device, reg, &actual, 1U)) {
        return BMI088_STATUS_SPI;
    }
    return (actual == expected) ? BMI088_STATUS_OK : BMI088_STATUS_VERIFY_FAILED;
}

/// @brief Convert the configured accelerometer range to register and scale values.
/// @param range [in] Requested full-scale range.
/// @param register_value [out] BMI088 ACC_RANGE register value.
/// @param scale_mps2 [out] Conversion scale from raw LSB to m/s^2.
/// @return true when the range is supported.
static bool _bmi088_accel_range_config(bmi088_accel_range_t range,
                                        uint8_t *register_value,
                                        float *scale_mps2)
{
    static const float ranges_g[] = {3.0f, 6.0f, 12.0f, 24.0f};

    if ((unsigned)range >= (sizeof(ranges_g) / sizeof(ranges_g[0])))
    {
        return false;
    }
    *register_value = (uint8_t)range;
    *scale_mps2 = ranges_g[range] * 9.80665f / 32768.0f;
    return true;
}

/// @brief Convert the configured accelerometer data rate to ACC_CONF.
/// @param frequency [in] Requested output data rate.
/// @param register_value [out] BMI088 ACC_CONF register value.
/// @return true when the frequency is supported.
static bool _bmi088_accel_frequency_config(
    bmi088_accel_frequency_t frequency, uint8_t *register_value)
{
    static const uint8_t odr_codes[] = {
        UINT8_C(0x05), UINT8_C(0x06), UINT8_C(0x07), UINT8_C(0x08),
        UINT8_C(0x09), UINT8_C(0x0A), UINT8_C(0x0B), UINT8_C(0x0C)};

    if ((unsigned)frequency >= (sizeof(odr_codes) / sizeof(odr_codes[0])))
    {
        return false;
    }
    *register_value = (uint8_t)((odr_codes[frequency] << 4U) |
                                BMI088_ACCEL_BWP_NORMAL);
    return true;
}

bmi088_status_t bmi088_init(const struct bmi088_config *config)
{
    bmi088_status_t status;
    uint8_t chip_id;
    uint8_t accel_conf;
    uint8_t accel_range;
    float accel_scale_mps2;

    if (config == NULL ||
        !_bmi088_accel_range_config(config->accel_range, &accel_range,
                                    &accel_scale_mps2) ||
        !_bmi088_accel_frequency_config(config->accel_frequency, &accel_conf))
    {
        return BMI088_STATUS_INVALID_ARGUMENT;
    }

    spi1_deselect();
    systick_delay_ms(10U);

    /* The first accelerometer access switches its interface from I2C to SPI. */
    if (!_bmi088_read(SPI1_DEVICE_ACCEL, BMI088_ACCEL_CHIP_ID_REG, &chip_id, 1U) ||
        !_bmi088_read(SPI1_DEVICE_ACCEL, BMI088_ACCEL_CHIP_ID_REG, &chip_id, 1U)) {
        return BMI088_STATUS_SPI;
    }
    if (chip_id != BMI088_ACCEL_CHIP_ID) {
        return BMI088_STATUS_ACCEL_NOT_FOUND;
    }

    if (!_bmi088_write(SPI1_DEVICE_ACCEL, BMI088_ACCEL_RESET_REG, BMI088_SOFT_RESET)) {
        return BMI088_STATUS_SPI;
    }
    systick_delay_ms(2U);
    if (!_bmi088_read(SPI1_DEVICE_ACCEL, BMI088_ACCEL_CHIP_ID_REG, &chip_id, 1U) ||
        !_bmi088_read(SPI1_DEVICE_ACCEL, BMI088_ACCEL_CHIP_ID_REG, &chip_id, 1U)) {
        return BMI088_STATUS_SPI;
    }
    if (chip_id != BMI088_ACCEL_CHIP_ID) {
        return BMI088_STATUS_ACCEL_NOT_FOUND;
    }

    if (!_bmi088_write(SPI1_DEVICE_ACCEL, BMI088_ACCEL_PWR_CONF_REG, BMI088_ACCEL_ACTIVE)) {
        return BMI088_STATUS_SPI;
    }
    systick_delay_ms(5U);
    if (!_bmi088_write(SPI1_DEVICE_ACCEL, BMI088_ACCEL_PWR_CTRL_REG, BMI088_ACCEL_ENABLE)) {
        return BMI088_STATUS_SPI;
    }
    systick_delay_ms(5U);
    if (!_bmi088_write(SPI1_DEVICE_ACCEL, BMI088_ACCEL_CONF_REG, accel_conf) ||
        !_bmi088_write(SPI1_DEVICE_ACCEL, BMI088_ACCEL_RANGE_REG, accel_range)) {
        return BMI088_STATUS_SPI;
    }

    status = _bmi088_verify(SPI1_DEVICE_ACCEL, BMI088_ACCEL_CONF_REG, accel_conf);
    if (status != BMI088_STATUS_OK) {
        return status;
    }
    status = _bmi088_verify(SPI1_DEVICE_ACCEL, BMI088_ACCEL_RANGE_REG, accel_range);
    if (status != BMI088_STATUS_OK) {
        return status;
    }

    if (!_bmi088_read(SPI1_DEVICE_GYRO, BMI088_GYRO_CHIP_ID_REG, &chip_id, 1U)) {
        return BMI088_STATUS_SPI;
    }
    if (chip_id != BMI088_GYRO_CHIP_ID) {
        return BMI088_STATUS_GYRO_NOT_FOUND;
    }

    if (!_bmi088_write(SPI1_DEVICE_GYRO, BMI088_GYRO_RESET_REG, BMI088_SOFT_RESET)) {
        return BMI088_STATUS_SPI;
    }
    systick_delay_ms(30U);
    if (!_bmi088_read(SPI1_DEVICE_GYRO, BMI088_GYRO_CHIP_ID_REG, &chip_id, 1U)) {
        return BMI088_STATUS_SPI;
    }
    if (chip_id != BMI088_GYRO_CHIP_ID) {
        return BMI088_STATUS_GYRO_NOT_FOUND;
    }

    if (!_bmi088_write(SPI1_DEVICE_GYRO, BMI088_GYRO_LPM1_REG, BMI088_GYRO_NORMAL)) {
        return BMI088_STATUS_SPI;
    }
    systick_delay_ms(30U);
    if (!_bmi088_write(SPI1_DEVICE_GYRO, BMI088_GYRO_BW_REG, BMI088_GYRO_1000HZ_116HZ) ||
        !_bmi088_write(SPI1_DEVICE_GYRO, BMI088_GYRO_RANGE_REG, BMI088_GYRO_RANGE_2000DPS)) {
        return BMI088_STATUS_SPI;
    }

    status = _bmi088_verify(SPI1_DEVICE_GYRO, BMI088_GYRO_BW_REG, BMI088_GYRO_1000HZ_116HZ);
    if (status != BMI088_STATUS_OK) {
        return status;
    }
    status = _bmi088_verify(SPI1_DEVICE_GYRO, BMI088_GYRO_RANGE_REG, BMI088_GYRO_RANGE_2000DPS);
    if (status == BMI088_STATUS_OK)
    {
        g_accel_scale_mps2 = accel_scale_mps2;
    }
    return status;
}

bmi088_status_t bmi088_read(struct bmi088_sample *sample)
{
    uint8_t accel[6];
    uint8_t gyro[6];
    uint8_t temperature[2];
    int16_t temperature_raw;

    if (sample == NULL)
    {
        return BMI088_STATUS_INVALID_ARGUMENT;
    }

    if (!_bmi088_read(SPI1_DEVICE_ACCEL, BMI088_ACCEL_DATA_REG, accel, sizeof(accel)) ||
        !_bmi088_read(SPI1_DEVICE_GYRO, BMI088_GYRO_DATA_REG, gyro, sizeof(gyro)) ||
        !_bmi088_read(SPI1_DEVICE_ACCEL, BMI088_ACCEL_TEMP_REG, temperature, sizeof(temperature))) {
        return BMI088_STATUS_SPI;
    }

    for (uint32_t i = 0U; i < 3U; ++i) {
        sample->acceleration[i] = (float)_bmi088_decode_i16(&accel[i * 2U]) * g_accel_scale_mps2;
        sample->angular_velocity[i] = (float)_bmi088_decode_i16(&gyro[i * 2U]) * BMI088_GYRO_SCALE_RAD_S;
    }

    temperature_raw = (int16_t)(((uint16_t)temperature[0] << 3) |
                                ((uint16_t)temperature[1] >> 5));
    if (temperature_raw > 1023) {
        temperature_raw = (int16_t)(temperature_raw - 2048);
    }
    sample->temperature = ((float)temperature_raw * 0.125f) + 23.0f;
    return BMI088_STATUS_OK;
}

void mahony_init(bmi088_t *self, float kp, float ki)
{
    self->q0 = 1.0f; self->q1 = 0.0f; self->q2 = 0.0f; self->q3 = 0.0f;
    self->integral_x = self->integral_y = self->integral_z = 0.0f;
    self->kp = kp;
    self->ki = ki;
    self->roll = self->pitch = self->yaw = 0.0f;
    self->initialized = false;
}

void mahony_init_attitude(bmi088_t *self, float ax, float ay, float az)
{
    float norm = sqrtf(ax*ax + ay*ay + az*az);
    if (norm < 1e-6f) return;
    ax /= norm; ay /= norm; az /= norm;

    float roll  = atan2f(ay, az);
    float pitch = atan2f(-ax, sqrtf(ay*ay + az*az));
    float yaw   = 0.0f;

    float cr = cosf(roll  * 0.5f);
    float sr = sinf(roll  * 0.5f);
    float cp = cosf(pitch * 0.5f);
    float sp = sinf(pitch * 0.5f);
    float cy = cosf(yaw   * 0.5f);
    float sy = sinf(yaw   * 0.5f);

    self->q0 = cr*cp*cy + sr*sp*sy;
    self->q1 = sr*cp*cy - cr*sp*sy;
    self->q2 = cr*sp*cy + sr*cp*sy;
    self->q3 = cr*cp*sy - sr*sp*cy;

    self->initialized = true;
}

void mahony_update(bmi088_t *self,float ax, float ay, float az,float gx, float gy, float gz,float dt)
{
    if (!self->initialized) {
        mahony_init_attitude(self, ax, ay, az);
        return;
    }

    float norm = sqrtf(ax*ax + ay*ay + az*az);
    if (norm < 1e-6f) return;
    ax /= norm; ay /= norm; az /= norm;

    float q0 = self->q0, q1 = self->q1, q2 = self->q2, q3 = self->q3;
    float vx = 2.0f*(q1*q3 - q0*q2);
    float vy = 2.0f*(q0*q1 + q2*q3);
    float vz = q0*q0 - q1*q1 - q2*q2 + q3*q3;

    float ex = ay*vz - az*vy;
    float ey = az*vx - ax*vz;
    float ez = ax*vy - ay*vx;

    if (self->ki > 0.0f) {
        self->integral_x += ex * dt;
        self->integral_y += ey * dt;
        self->integral_z += ez * dt;
        gx += self->kp*ex + self->ki*self->integral_x;
        gy += self->kp*ey + self->ki*self->integral_y;
        gz += self->kp*ez + self->ki*self->integral_z;
    } else {
        gx += self->kp*ex;
        gy += self->kp*ey;
        gz += self->kp*ez;
    }

    self->q0 += (-q1*gx - q2*gy - q3*gz) * 0.5f * dt;
    self->q1 += ( q0*gx + q2*gz - q3*gy) * 0.5f * dt;
    self->q2 += ( q0*gy - q1*gz + q3*gx) * 0.5f * dt;
    self->q3 += ( q0*gz + q1*gy - q2*gx) * 0.5f * dt;

    norm = sqrtf(self->q0*self->q0 + self->q1*self->q1 + self->q2*self->q2 + self->q3*self->q3);
    if (norm < 1e-6f) {
        self->q0 = 1.0f; self->q1 = self->q2 = self->q3 = 0.0f;
        return;
    }
    self->q0 /= norm; self->q1 /= norm; self->q2 /= norm; self->q3 /= norm;
}

void mahony_get_angle(bmi088_t *self)
{
    float q0 = self->q0, q1 = self->q1, q2 = self->q2, q3 = self->q3;

    // roll (X)
    self->roll = atan2f(2.0f*(q0*q1 + q2*q3),
                     1.0f - 2.0f*(q1*q1 + q2*q2)) * RAD_TO_DEG;

    // pitch (Y)，钳位防 NaN
    float sinp = 2.0f*(q0*q2 - q3*q1);
    if (sinp >  1.0f) sinp =  1.0f;
    if (sinp < -1.0f) sinp = -1.0f;
    self->pitch = asinf(sinp) * RAD_TO_DEG;

    // yaw (Z)
    self->yaw = atan2f(2.0f*(q0*q3 + q1*q2),
                    1.0f - 2.0f*(q2*q2 + q3*q3)) * RAD_TO_DEG;
}