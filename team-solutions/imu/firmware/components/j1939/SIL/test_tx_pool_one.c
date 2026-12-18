/// @file  test_tx_pool_one.c
/// @brief 单槽位 TP 池下的 J1939 TX 回调与资源测试。

#include <errno.h>
#include <stdint.h>
#include <stdio.h>

#include "compat.h"
#include "j1939.h"

#define CHECK(condition, message)                                       \
    do                                                                  \
    {                                                                   \
        if (!(condition))                                               \
        {                                                               \
            (void)printf("FAIL: %s (line %d)\n", (message), __LINE__); \
            return 1;                                                   \
        }                                                               \
    } while (0)

enum
{
    TEST_J1939_BUFFER_IDLE = 0U,
    TEST_J1939_BUFFER_RX,
    TEST_J1939_BUFFER_TX,
    TEST_J1939_BUFFER_DELIVERING
};

static struct j1939 _object;
static const uint8_t _payload[9] = {
    0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U, 8U};
static uint32_t _send_count;
static uint32_t _message_count;
static uint32_t _error_count;
static error_t _last_error;
static struct j1939_frame _last_sent_frame;

/// @brief 统计一帧同步提交的 CAN 帧。
/// @param frame [in] 帧仅在本次回调期间被借用。
/// @return 返回 0 表示接受所提交的帧。
static error_t _on_send(const struct j1939_frame *frame)
{
    _last_sent_frame = *frame;
    _send_count++;
    return 0;
}

/// @brief 在仅做 TX 的测试中统计意外触发的消息回调。
/// @param self [in,out] 投递该消息的协议对象。
/// @param message [in] 消息仅在本次回调期间被借用。
static void _on_message(j1939_t self,
                        const struct j1939_message *message)
{
    (void)self;
    (void)message;
    _message_count++;
}

/// @brief 捕获一次异步 TX 协议失败。
/// @param self [in,out] 报告该失败的协议对象。
/// @param error [in] 异步 errno 值。
/// @param pgn [in] 与该失败关联的规范化 PGN。
static void _on_error(j1939_t self, error_t error, uint32_t pgn)
{
    (void)self;
    (void)pgn;
    _error_count++;
    _last_error = error;
}

/// @brief 验证单槽位下的 TX 成功、同步失败与超时钩子。
/// @return 全部断言通过时返回 0，否则返回 1。
int main(void)
{
    struct j1939_config config = {
        .addr = 0x80U,
        .on_send = _on_send,
        .on_message = _on_message,
        .on_error = _on_error,
    };
    const uint8_t direct_data = 0x5AU;

    CHECK(J1939_BUFFER_POOL_SIZE == 1U,
          "test must be built with one TP pool slot");
    CHECK(j1939_init(&_object, &config) == 0, "initialize object");

    CHECK(j1939_send(&_object, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                     &direct_data, sizeof(direct_data)) == 0,
          "submit direct TX");
    CHECK(_send_count == 1U && _message_count == 0U &&
              _error_count == 0U,
          "successful direct TX only invokes on_send");

    CHECK(j1939_send(&_object, 6U, 0x00FE00UL, J1939_GLOBAL_ADDRESS,
                     _payload, sizeof(_payload)) == 0,
          "start BAM");
    CHECK(j1939_send(&_object, 6U, 0x00EF00UL, 0x42U,
                     _payload, sizeof(_payload)) == ENOSPC,
          "second TP reports synchronous pool exhaustion");
    CHECK(_message_count == 0U && _error_count == 0U,
          "synchronous pool exhaustion has no callback");
    CHECK(j1939_on_step(&_object, 50000U) == 0,
          "send first BAM DT");
    CHECK(j1939_on_step(&_object, 50000U) == 0,
          "send final BAM DT");
    CHECK(_send_count == 4U && _message_count == 0U &&
              _error_count == 0U &&
              _object.pool[0].owner == TEST_J1939_BUFFER_IDLE,
          "successful BAM silently releases the slot");

    CHECK(j1939_send(&_object, 6U, 0x00EF00UL, 0x42U,
                     _payload, sizeof(_payload)) == 0,
          "start directed TX");
    CHECK(j1939_on_step(&_object, 1250000U) == 0,
          "expire directed TX");
    CHECK(_send_count == 6U && _message_count == 0U &&
              _error_count == 1U && _last_error == ETIMEDOUT &&
              _object.pool[0].owner == TEST_J1939_BUFFER_IDLE,
          "asynchronous timeout invokes only on_error");

#if J1939_TP_BUFFER_SIZE == 9U
    {
        struct j1939_frame frame = {
            .id = 0x1CEC8042UL,
            .ide = 1U,
            .rtr = 0U,
            .dlc = J1939_CAN_DATA_SIZE,
            .data = {0x10U, 0x09U, 0x00U, 0x02U,
                     0x10U, 0x00U, 0xEFU, 0x00U},
        };

        _send_count = 0U;
        _error_count = 0U;
        _last_error = 0;
        CHECK(j1939_init(&_object, &config) == 0,
              "reinitialize small-buffer object");
        CHECK(j1939_on_recv(&_object, &frame) == 0 &&
                  _send_count == 1U &&
                  _object.pool[0].owner == TEST_J1939_BUFFER_RX,
              "small buffer accepts an exact-capacity RTS");

        frame.data[1] = 0x0AU;
        CHECK(j1939_on_recv(&_object, &frame) == 0 &&
                  _send_count == 2U && _error_count == 2U &&
                  _last_error == ENOSPC &&
                  _object.pool[0].owner == TEST_J1939_BUFFER_IDLE &&
                  _last_sent_frame.data[0] == 0xFFU &&
                  _last_sent_frame.data[1] == 0x02U,
              "oversized valid RTS replaces the old session and uses reason 2");

        frame.id = 0x1CECFF42UL;
        frame.data[0] = 0x20U;
        frame.data[1] = 0x09U;
        frame.data[4] = 0xFFU;
        _send_count = 0U;
        _error_count = 0U;
        _last_error = 0;
        CHECK(j1939_init(&_object, &config) == 0,
              "reset small-buffer BAM object");
        CHECK(j1939_on_recv(&_object, &frame) == 0 &&
                  _object.pool[0].owner == TEST_J1939_BUFFER_RX,
              "small buffer accepts an exact-capacity BAM");

        frame.data[1] = 0x0AU;
        CHECK(j1939_on_recv(&_object, &frame) == 0 &&
                  _send_count == 0U && _error_count == 2U &&
                  _last_error == ENOSPC &&
                  _object.pool[0].owner == TEST_J1939_BUFFER_IDLE,
              "oversized valid BAM replaces the old session without abort");
    }
#endif

    (void)printf("PASS: tx_pool_one\n");
    return 0;
}
