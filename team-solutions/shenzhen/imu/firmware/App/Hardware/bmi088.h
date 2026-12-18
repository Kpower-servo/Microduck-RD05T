/// @file bmi088.h
/// @brief BMI088 accelerometer, gyroscope and temperature driver.

#ifndef BMI088_H
#define BMI088_H

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    BMI088_STATUS_OK = 0,
    BMI088_STATUS_INVALID_ARGUMENT,
    BMI088_STATUS_SPI,
    BMI088_STATUS_ACCEL_NOT_FOUND,
    BMI088_STATUS_GYRO_NOT_FOUND,
    BMI088_STATUS_VERIFY_FAILED
} bmi088_status_t;

/// @brief BMI088 加速度量程。
typedef enum {
    BMI088_ACCEL_RANGE_3G = 0,
    BMI088_ACCEL_RANGE_6G,
    BMI088_ACCEL_RANGE_12G,
    BMI088_ACCEL_RANGE_24G
} bmi088_accel_range_t;

/// @brief BMI088 加速度输出数据率。
typedef enum {
    BMI088_ACCEL_FREQ_12_5HZ = 0,
    BMI088_ACCEL_FREQ_25HZ,
    BMI088_ACCEL_FREQ_50HZ,
    BMI088_ACCEL_FREQ_100HZ,
    BMI088_ACCEL_FREQ_200HZ,
    BMI088_ACCEL_FREQ_400HZ,
    BMI088_ACCEL_FREQ_800HZ,
    BMI088_ACCEL_FREQ_1600HZ
} bmi088_accel_frequency_t;

typedef struct {
    float q0, q1, q2, q3;       // 四元数
    float integral_x, integral_y, integral_z;  // PI 积分项
    float kp, ki;               // 滤波增益
    float roll, pitch, yaw;     // 欧拉角（度）
    bool  initialized;
} bmi088_t;

/// @brief BMI088 初始化配置。
struct bmi088_config {
    bmi088_accel_range_t accel_range;
    bmi088_accel_frequency_t accel_frequency;
};

struct bmi088_sample {
    float acceleration[3];     ///< X, Y, Z in m/s^2.
    float angular_velocity[3]; ///< X, Y, Z in rad/s.
    float temperature;
};

/// @brief Reset, identify and configure both internal BMI088 devices.
/// @param config [in] 加速度量程和输出数据率配置；NULL 或枚举值非法时返回参数错误。
/// @return BMI088_STATUS_OK on success or a diagnostic status.
bmi088_status_t bmi088_init(const struct bmi088_config *config);

/// @brief Read acceleration, angular rate and temperature in one call.
/// @param sample [out] Destination sample; unchanged if any SPI read fails.
/// @return BMI088_STATUS_OK on success or a diagnostic status.
bmi088_status_t bmi088_read(struct bmi088_sample *sample);

/// 初始化滤波器
void mahony_init(bmi088_t *self, float kp, float ki);

// 用加速度计初始化姿态（上电静止时调用一次）
void mahony_init_attitude(bmi088_t *self, float ax, float ay, float az);

// 每次采样调用：融合加速度 + 角速度，更新四元数
// ax/ay/az: m/s²，gx/gy/gz: rad/s，dt: 秒
void mahony_update(bmi088_t *self,float ax, float ay, float az, float gx, float gy, float gz,float dt);

void mahony_get_angle(bmi088_t *self);
#endif
