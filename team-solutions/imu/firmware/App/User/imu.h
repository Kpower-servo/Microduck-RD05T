/// @file imu.h
/// @brief Task-driven BMI088 acquisition and last successful sample.

#ifndef IMU_H
#define IMU_H

#include <stdbool.h>
#include <stdint.h>
#include "bmi088.h"

struct imu_state {
    bmi088_status_t status;        ///< Latest initialization/read result.
    struct bmi088_sample sample;   ///< Last successful sample, retained on error.
    uint32_t sample_count;         ///< Successful reads, wraps modulo 2^32.
    uint32_t sample_time_us;       ///< Scheduler time of the last successful read.
    float roll_deg;                ///< Mahony roll in degrees, refreshed by every successful sample.
    float pitch_deg;               ///< Mahony pitch in degrees.
    float yaw_deg;                 ///< Mahony yaw in degrees; relative to the attitude at power-on.
    float quaternion_x;            ///< Mahony quaternion vector X, canonicalized so W is non-negative.
    float quaternion_y;            ///< Mahony quaternion vector Y.
    float quaternion_z;            ///< Mahony quaternion vector Z.
    float gyro_bias_rad_s[3];      ///< Startup zero-rate calibration applied to the filter, rad/s.
    uint32_t calibration_samples;  ///< Progress of the calibration window in samples.
    uint32_t calibration_attempts; ///< Windows discarded because the board was moving.
    bool calibrated;               ///< True once a still calibration window has been applied.
    bool valid;                    ///< At least one successful read has completed.
};

/// @brief Initialize BMI088 with the board defaults and register its task.
/// @details The default accelerometer configuration is ±6 g at 800 Hz.
void imu_init(void);

#endif
