/// @file imu.c
/// @brief BMI088 acquisition on the shared task scheduler.

#include "imu.h"
#include "bsp.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define IMU_ATTITUDE_REPORT 1
#define IMU_GYRO_DEADZONE_RAD_S 0.02f
#define IMU_RAD_TO_DEG 57.29577951308232f
#define IMU_GYRO_DEG_PER_LSB 0.0175f
#define IMU_CAL_SAMPLES     1024U
#define IMU_CAL_RATE2_LIMIT 0.0025f
#define IMU_ATTITUDE_MAX_STEP_US 20000U

static struct imu_state g_imu;
static bmi088_t g_mahony;
static float g_cal_sum_x;
static float g_cal_sum_y;
static float g_cal_sum_z;

static const struct bmi088_config g_bmi088_config = {
    .accel_range = BMI088_ACCEL_RANGE_6G,
    .accel_frequency = BMI088_ACCEL_FREQ_800HZ};

/// @brief Convert a physical value into a rounded, saturated int16 register.
/// @param value [in] Value in SI units.
/// @param unit_per_lsb [in] Physical size of the host's least significant bit.
/// @return Value in the host's fixed-point format.
static int16_t scale_to_i16(float value, float unit_per_lsb)
{
    const float scaled = value / unit_per_lsb;
    const float rounded = (scaled >= 0.0f) ? (scaled + 0.5f) : (scaled - 0.5f);

    if (rounded >= 32767.0f) {
        return INT16_MAX;
    }
    if (rounded <= -32768.0f) {
        return INT16_MIN;
    }
    return (int16_t)rounded;
}

/// @brief Convert an IEEE-754 binary32 value to binary16 using round-to-nearest-even.
/// @param value [in] Value to encode; NaNs and infinities retain their special form.
/// @return IEEE-754 binary16 bit pattern.
static uint16_t float_to_binary16(float value)
{
    uint32_t bits;
    uint32_t mantissa;
    uint32_t sign;
    int32_t exponent;

    (void)memcpy(&bits, &value, sizeof(bits));
    sign = (bits >> 16U) & UINT32_C(0x8000);
    exponent = (int32_t)((bits >> 23U) & UINT32_C(0xFF)) - 127;
    mantissa = bits & UINT32_C(0x007FFFFF);

    if (exponent == 128) {
        if (mantissa == 0U) {
            return (uint16_t)(sign | UINT32_C(0x7C00));
        }
        return (uint16_t)(sign | UINT32_C(0x7C00) |
                          (mantissa >> 13U) | UINT32_C(0x0200));
    }
    if (exponent > 15) {
        return (uint16_t)(sign | UINT32_C(0x7C00));
    }
    if (exponent < -25) {
        return (uint16_t)sign;
    }
    if (exponent < -14) {
        const uint32_t shift = (uint32_t)(-exponent - 1);
        const uint32_t significand = mantissa | UINT32_C(0x00800000);
        const uint32_t shifted = significand >> shift;
        const uint32_t remainder = significand & ((UINT32_C(1) << shift) - 1U);
        const uint32_t halfway = UINT32_C(1) << (shift - 1U);
        const uint32_t rounded = shifted +
            ((remainder > halfway) ||
             ((remainder == halfway) && ((shifted & 1U) != 0U)));
        return (uint16_t)(sign | rounded);
    }

    {
        uint32_t rounded = sign | ((uint32_t)(exponent + 15) << 10U) |
                           (mantissa >> 13U);
        const uint32_t remainder = mantissa & UINT32_C(0x1FFF);

        if ((remainder > UINT32_C(0x1000)) ||
            ((remainder == UINT32_C(0x1000)) && ((rounded & 1U) != 0U))) {
            rounded++;
        }
        return (uint16_t)rounded;
    }
}

static float _imu_gyro_deadzone(float rate)
{
    return ((rate > IMU_GYRO_DEADZONE_RAD_S) || (rate < -IMU_GYRO_DEADZONE_RAD_S)) ? rate : 0.0f;
}

static bool _imu_calibration_step(const struct bmi088_sample *sample)
{
    const float gx = sample->angular_velocity[0];
    const float gy = sample->angular_velocity[1];
    const float gz = sample->angular_velocity[2];
    const float rate2 = (gx * gx) + (gy * gy) + (gz * gz);

    if (g_imu.calibrated) {
        return true;
    }
    if (rate2 > IMU_CAL_RATE2_LIMIT) {
        g_imu.calibration_attempts++;
        g_imu.calibration_samples = 0U;
        g_cal_sum_x = g_cal_sum_y = g_cal_sum_z = 0.0f;
        return false;
    }

    g_cal_sum_x += gx;
    g_cal_sum_y += gy;
    g_cal_sum_z += gz;
    g_imu.calibration_samples++;
    if (g_imu.calibration_samples < IMU_CAL_SAMPLES) {
        return false;
    }

    {
        const float inv = 1.0f / (float)IMU_CAL_SAMPLES;

        g_imu.gyro_bias_rad_s[0] = g_cal_sum_x * inv;
        g_imu.gyro_bias_rad_s[1] = g_cal_sum_y * inv;
        g_imu.gyro_bias_rad_s[2] = g_cal_sum_z * inv;
    }
    g_imu.calibrated = true;

#if IMU_ATTITUDE_REPORT
    (void)printf("imu cal b=%ld %ld %ld urad/s n=%lu attempts=%lu\n",
                 (long)(g_imu.gyro_bias_rad_s[0] * 1.0e6f),
                 (long)(g_imu.gyro_bias_rad_s[1] * 1.0e6f),
                 (long)(g_imu.gyro_bias_rad_s[2] * 1.0e6f),
                 (unsigned long)IMU_CAL_SAMPLES,
                 (unsigned long)g_imu.calibration_attempts);
#endif
    return true;
}

#if IMU_ATTITUDE_REPORT
static void _imu_attitude_report(void)
{
    const float *accel = g_imu.sample.acceleration;
    const float gravity =
        sqrtf((accel[0] * accel[0]) + (accel[1] * accel[1]) + (accel[2] * accel[2]));

    (void)printf("att r=%ld p=%ld y=%ld cdeg g=%ld mm/s2\n",
                 (long)(g_imu.roll_deg * 100.0f),
                 (long)(g_imu.pitch_deg * 100.0f),
                 (long)(g_imu.yaw_deg * 100.0f),
                 (long)(gravity * 1000.0f));
}
#endif

static void imu_on_step(uint32_t elapsed_us)
{
    struct bmi088_sample sample;
    g_imu.status = bmi088_read(&sample);
    if (g_imu.status == BMI088_STATUS_OK) {
        g_imu.sample = sample;
        g_imu.sample_count++;
        g_imu.sample_time_us = g_task_handler.total_us;
        g_imu.valid = true;
        if (_imu_calibration_step(&sample) && (elapsed_us <= IMU_ATTITUDE_MAX_STEP_US)) {
            const float gx = _imu_gyro_deadzone(
                sample.angular_velocity[0] - g_imu.gyro_bias_rad_s[0]);
            const float gy = _imu_gyro_deadzone(
                sample.angular_velocity[1] - g_imu.gyro_bias_rad_s[1]);
            const float gz = _imu_gyro_deadzone(
                sample.angular_velocity[2] - g_imu.gyro_bias_rad_s[2]);

            mahony_update(&g_mahony, sample.acceleration[0], sample.acceleration[1],
                          sample.acceleration[2], gx, gy, gz,
                          (float)elapsed_us * 1.0e-6f);
            mahony_get_angle(&g_mahony);
            g_imu.roll_deg = g_mahony.roll;
            g_imu.pitch_deg = g_mahony.pitch;
            g_imu.yaw_deg = g_mahony.yaw;
            {
                const float quaternion_sign = (g_mahony.q0 < 0.0f) ? -1.0f : 1.0f;
                g_imu.quaternion_x = quaternion_sign * g_mahony.q1;
                g_imu.quaternion_y = quaternion_sign * g_mahony.q2;
                g_imu.quaternion_z = quaternion_sign * g_mahony.q3;
            }
            g_table.gyroX = scale_to_i16(sample.angular_velocity[0] * IMU_RAD_TO_DEG,IMU_GYRO_DEG_PER_LSB);
            g_table.gyroY = scale_to_i16(sample.angular_velocity[1] * IMU_RAD_TO_DEG,IMU_GYRO_DEG_PER_LSB);
            g_table.gyroZ = scale_to_i16(sample.angular_velocity[2] * IMU_RAD_TO_DEG,IMU_GYRO_DEG_PER_LSB);
            g_table.quaternionX = float_to_binary16(g_imu.quaternion_x);
            g_table.quaternionY = float_to_binary16(g_imu.quaternion_y);
            g_table.quaternionZ = float_to_binary16(g_imu.quaternion_z);
#if IMU_ATTITUDE_REPORT
            if ((g_imu.sample_count % 500U) == 0U) {
                _imu_attitude_report();
            }
#endif
        }
    }
}

void imu_init(void)
{
    g_imu = (struct imu_state){0};
    g_cal_sum_x = g_cal_sum_y = g_cal_sum_z = 0.0f;
    g_imu.status = bmi088_init(&g_bmi088_config);
    mahony_init(&g_mahony, 1.0f, 0.005f);
    task_cycle_register(&g_task_handler, imu_on_step, 1000U);
}
