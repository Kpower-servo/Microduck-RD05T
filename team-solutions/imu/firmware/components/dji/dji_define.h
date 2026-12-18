/// @file  dji_define.h
/// @brief DJI 分帧串行协议的公开类型与常量。
#ifndef _DJI_DEFINE_H_
#define _DJI_DEFINE_H_

#include "dji_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#ifndef _ERROR_T_DEFINED
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

#define DJI_SOFT 0xCCU
#define DJI_VERSION 0x00U
#define DJI_FRAME_LENGTH_MAX 0x1FFFU

struct dji;
typedef struct dji *dji_t;

/// @brief 投递给应用层的 DJI 消息。
struct dji_message
{
    uint16_t cmd;
    uint16_t len;
    const uint8_t *data;
};

/// @brief DJI 协议运行时配置。
struct dji_config
{
    uint32_t timeout; ///< 不完整帧的接收超时时间，单位微秒；0 表示禁用尾部延时定时器。
    void (*on_send)(dji_t self, const uint8_t *data, uint32_t len); ///< 可选的同步发送钩子；data 仅在本次调用期间有效，且回调不得重入或重新初始化 self。
    void (*on_message)(dji_t self, const struct dji_message *message); ///< 可选的同步接收钩子；message/负载仅在本次调用期间有效，允许调用 dji_echo，禁止其他同实例调用。
};

/// @brief DJI 协议对象。
struct dji
{
    uint32_t timeout;
    struct
    {
        uint32_t keep;
        uint16_t cmd;
        uint16_t seq;
        bool has_request;
    };
    struct
    {
        uint32_t timeout_count; ///< 剩余的接收超时时间，单位微秒。
        uint16_t index;
    };
    struct dji_config config;
    struct
    {
        _Alignas(uint32_t) uint8_t rx_buffer[DJI_BUFFER_SIZE];
        _Alignas(uint32_t) uint8_t tx_buffer[DJI_BUFFER_SIZE];
        uint8_t message_buffer[DJI_BUFFER_SIZE];
    };
};

#endif /* _DJI_DEFINE_H_ */
