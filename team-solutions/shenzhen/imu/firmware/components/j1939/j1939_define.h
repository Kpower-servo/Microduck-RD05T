/// @file  j1939_define.h
/// @brief J1939-21 公开常量、值类型、配置结构与对象布局。
#ifndef _J1939_DEFINE_H_
#define _J1939_DEFINE_H_

#include "j1939_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

#define J1939_CAN_DATA_SIZE 8U
#define J1939_TP_PACKET_DATA_SIZE 7U
#define J1939_TP_MAX_PACKET_COUNT 255U
#define J1939_TP_MAX_MESSAGE_SIZE (J1939_TP_PACKET_DATA_SIZE * J1939_TP_MAX_PACKET_COUNT)
#define J1939_TP_DEFAULT_BLOCK_SIZE 16U
#define J1939_CAN_EXT_ID_MASK 0x1FFFFFFFUL
#define J1939_GLOBAL_ADDRESS 0xFFU
#define J1939_NULL_ADDRESS 0xFEU
#define J1939_PGN_MASK 0x03FFFFUL
#define J1939_PGN_REQUEST 0x00EA00UL
#define J1939_PGN_TP_DT 0x00EB00UL
#define J1939_PGN_TP_CM 0x00EC00UL

/// @brief 本 J1939-21 模块使用的经典 CAN 帧。
struct j1939_frame
{
    uint32_t id;
    uint8_t ide;
    uint8_t rtr;
    uint8_t dlc;
    _Alignas(uint32_t) uint8_t data[J1939_CAN_DATA_SIZE];
};

/// @brief 完整接收到的 J1939 PGN 消息。
struct j1939_message
{
    uint32_t pgn;
    uint8_t priority;
    uint8_t source_address;
    uint8_t destination_address;
    uint16_t length;
    const uint8_t *data;
};

struct j1939;
typedef struct j1939 *j1939_t;

/// @brief J1939-21 协议配置。
struct j1939_config
{
    uint8_t addr; ///< 本地源地址，0x00..0xFD。
    /// 每提交一帧 CAN 帧都会调用的必需同步钩子。
    /// 位于栈上的帧在函数返回前保持有效。该钩子可以启动一次独立的发送，
    /// 或在返回 0 之前注入一个与之对应的 CTS/EOM_ACK。
    /// 它不得调用定时器步进、重新初始化或删除同一实例。返回非零值表示
    /// 该帧未被接受，此时回调不得为该帧注入任何协议效果。
    /// @param frame [in] 位于栈上的 CAN 帧，仅在本次调用期间有效。
    /// @return 帧被接受发送时返回 0；被本地 CAN 层拒绝时返回一个 errno 值。
    error_t (*on_send)(const struct j1939_frame *frame);
    /// 针对一条完整接收消息的可选同步钩子。
    /// 消息数据在函数返回前保持有效；发送成功时绝不会调用本钩子。
    /// 该钩子可以启动一次发送，但不得调用定时器步进、重新初始化或删除 self。
    /// @param self [in,out] 完成本次接收操作的协议对象。
    /// @param message [in] 完整消息，仅在本次调用期间有效。
    void (*on_message)(j1939_t self, const struct j1939_message *message);
    /// 异步协议失败之后调用的可选同步钩子。
    /// 会话所有权会先行释放。该钩子可以启动一次发送，但不得调用定时器
    /// 步进、重新初始化或删除 self。
    /// @param self [in,out] 释放了失败会话的协议对象。
    /// @param error [in] 以 errno 值形式报告的失败原因。
    /// @param pgn [in] 与失败会话关联的规范化 PGN。
    void (*on_error)(j1939_t self, error_t error, uint32_t pgn);
};

/// @brief J1939-21 协议对象。
struct j1939
{
    struct j1939_config config;
    struct
    {
        uint8_t owner;
        bool broadcast;
        bool waiting_cts;
        uint32_t pgn;
        uint8_t priority;
        uint8_t source_address;
        uint8_t destination_address;
        uint16_t length;
        uint8_t packet_count;
        uint16_t next_sequence;
        uint8_t block_size;
        uint8_t block_remaining;
        uint16_t offset;
        uint8_t retry_count;
        uint32_t timeout;
        uint32_t gap;
        uint8_t data[J1939_TP_BUFFER_SIZE];
    } pool[J1939_BUFFER_POOL_SIZE];
};

#endif /* _J1939_DEFINE_H_ */
