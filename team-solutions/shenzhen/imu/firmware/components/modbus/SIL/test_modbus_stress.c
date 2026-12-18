/// @file  test_modbus_stress.c
/// @brief 确定性的十亿级输入 Modbus RTU 与 TCP 压力门禁。
/// @details SIL_REPORT.md 中记录的默认种子：
///          RTU  种子 = 1381258545 (injected=750M, detected=750M, missed=0)
///          TCP  种子 = 1413697585 (injected=500M, detected=500M, missed=0)
///          MODBUS_STRESS_ITERATIONS 固定为 1000000000ULL，更低的
///          值会在编译期被拒绝。

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "compat.h"
#include "base.h"
#include "modbus.h"
#include "modbus_rtu.h"
#include "modbus_tcp.h"

#ifndef MODBUS_STRESS_ITERATIONS
#define MODBUS_STRESS_ITERATIONS 1000000000ULL
#endif

#if MODBUS_STRESS_ITERATIONS < 1000000000ULL
#error "MODBUS_STRESS_ITERATIONS must be at least 1,000,000,000"
#endif

#define STRESS_BUFFER_SIZE                                                    \
    ((MODBUS_RTU_BUFFER_SIZE > MODBUS_TCP_BUFFER_SIZE)                        \
         ? MODBUS_RTU_BUFFER_SIZE                                             \
         : MODBUS_TCP_BUFFER_SIZE)

/// @brief 以可复现的变异上下文让一次压力测试迭代失败。
#define STRESS_CHECK(cond, module, baseline, operation, position, op_len,      \
                     injected_value, invariant, actual)                       \
    do                                                                        \
    {                                                                         \
        if (!(cond))                                                          \
        {                                                                     \
            printf("\n  FAIL seed=%" PRIu32 " iteration=%" PRIu64           \
                   " module=%s baseline=%s operation=%s position=%" PRIu32   \
                   " length=%" PRIu32 " injected=0x%08" PRIX32              \
                   " invariant=%s "                                          \
                   "actual=%s line=%d\n",                                   \
                   seed, iteration, (module), (baseline), (operation),        \
                   (uint32_t)(position), (uint32_t)(op_len),                  \
                   (uint32_t)(injected_value), (invariant), (actual),         \
                   __LINE__);                                                 \
            return false;                                                     \
        }                                                                     \
    } while (0)

struct stress_mutation
{
    const char *operation;
    uint32_t position;
    uint32_t length;
    uint8_t injected_byte;
    uint32_t injected_value;
};

static struct
{
    uint8_t tx[STRESS_BUFFER_SIZE];
    uint32_t tx_length;
    uint32_t tx_count;
    bool tx_overflow;
    uint32_t read_count;
    uint32_t write_count;
    struct modbus_message last_read;
    struct modbus_message last_write;
    uint32_t completion_count;
    error_t completion_error;
    bool completion_had_active_request;
    uint32_t disconnect_count;
    error_t disconnect_error;
    bool disconnect_observed_stopped;
} g_observation;

/// @brief 推进确定性的 xorshift32 压力测试生成器。
/// @param state [in,out] 非零的伪随机生成器状态。
/// @return 下一个确定性的 32 位值。
static uint32_t _stress_random(uint32_t *state)
{
    *state ^= *state << 13U;
    *state ^= *state >> 17U;
    *state ^= *state << 5U;
    return *state;
}

/// @brief 复位全部外部可观测的压力测试回调结果。
static void _stress_reset_observation(void)
{
    (void)memset(&g_observation, 0, sizeof(g_observation));
    g_observation.completion_error = ENODEV;
    g_observation.completion_had_active_request = true;
    g_observation.disconnect_error = ENODEV;
}

/// @brief 捕获一次同步的压力测试发送。
/// @param data [in] 调用期内的帧字节。
/// @param len [in] 帧长度，单位字节。
static void _stress_on_send(const void *data, uint32_t len)
{
    g_observation.tx_count++;
    g_observation.tx_length = len;
    g_observation.tx_overflow = len > sizeof(g_observation.tx);
    if (!g_observation.tx_overflow)
    {
        (void)memcpy(g_observation.tx, data, len);
    }
}

/// @brief 为每次压力测试读操作提供确定性值。
/// @param message [in,out] 接收数值的调用期读消息。
/// @return 记录该次读操作后返回 0。
static modbus_exception_t _stress_on_read(struct modbus_message *message)
{
    g_observation.read_count++;
    message->data = (uint16_t)(message->addr ^ 0x5A5AU);
    g_observation.last_read = *message;
    return 0;
}

/// @brief 记录压力测试中的每一次写，且不产生外部副作用。
/// @param message [in] 调用期写消息。
/// @return 记录该次写操作后返回 0。
static modbus_exception_t _stress_on_write(const struct modbus_message *message)
{
    g_observation.write_count++;
    g_observation.last_write = *message;
    g_observation.completion_error = 0;
    return 0;
}

/// @brief 记录一次 RTU 主站完成。
/// @param self [in] 其请求已完成的主站。
/// @param error [in] 终态事务结果。
static void _stress_on_rtu_completion(modbus_rtu_master_t self, error_t error)
{
    g_observation.completion_count++;
    g_observation.completion_error = error;
    g_observation.completion_had_active_request = self->has_execute;
    g_observation.tx_length = self->length;
}

/// @brief 记录一次 TCP 主站完成。
/// @param self [in] 其请求已完成的主站。
/// @param error [in] 终态事务结果。
static void _stress_on_tcp_completion(modbus_tcp_master_t self, error_t error)
{
    g_observation.completion_count++;
    g_observation.completion_error = error;
    g_observation.completion_had_active_request = self->has_execute;
    g_observation.tx_length = self->rx_length;
}

/// @brief 记录一次 TCP 主站的致命停止通知。
/// @param self [in] 已置于停止状态的主站。
/// @param error [in] 致命的流错误。
static void _stress_on_master_disconnect(modbus_tcp_master_t self,
                                         error_t error)
{
    g_observation.disconnect_count++;
    g_observation.disconnect_error = error;
    g_observation.disconnect_observed_stopped = self->stopped;
    g_observation.tx_length = self->rx_length;
}

/// @brief 记录一次 TCP 从站的致命停止通知。
/// @param self [in] 已置于停止状态的从站。
/// @param error [in] 致命的流错误。
static void _stress_on_slave_disconnect(modbus_tcp_slave_t self,
                                        error_t error)
{
    g_observation.disconnect_count++;
    g_observation.disconnect_error = error;
    g_observation.disconnect_observed_stopped = self->stopped;
    g_observation.tx_length = self->rx_length;
}

/// @brief 构建一个合法的 FC03 RTU 请求。
/// @param frame [out] 八字节的请求存储空间。
/// @return 精确的请求长度，单位字节。
static uint32_t _stress_build_rtu_request(uint8_t frame[8])
{
    struct modbus_rtu_read_request_wire *request =
        (struct modbus_rtu_read_request_wire *)(void *)frame;

    *request = (struct modbus_rtu_read_request_wire){
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .addr = CPU_TO_BE16(0U),
        .len = CPU_TO_BE16(1U),
        .crc = 0U,
    };
    request->crc = CPU_TO_LE16(modbus_crc(frame, 6U));
    return sizeof(*request);
}

/// @brief 构建一个合法的 FC03 RTU 响应。
/// @param frame [out] 七字节的响应存储空间。
/// @return 精确的响应长度，单位字节。
static uint32_t _stress_build_rtu_response(uint8_t frame[7])
{
    struct modbus_rtu_read_registers_wire *response =
        (struct modbus_rtu_read_registers_wire *)(void *)frame;
    struct modbus_rtu_crc_wire *crc;

    response->id = 1U;
    response->cmd = MODBUS_READ_REGS;
    response->cnt = 2U;
    response->data[0] = CPU_TO_BE16(0x5A5AU);
    crc = (struct modbus_rtu_crc_wire *)(void *)&frame[5];
    crc->crc = CPU_TO_LE16(modbus_crc(frame, 5U));
    return 7U;
}

/// @brief 构建一个合法的 FC03 TCP 请求 ADU。
/// @param frame [out] 十二字节的请求存储空间。
/// @param transaction_id [in] 事务标识符。
/// @return 精确的请求长度，单位字节。
static uint32_t _stress_build_tcp_request(uint8_t frame[12],
                                          uint16_t transaction_id)
{
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)frame;
    struct modbus_tcp_read_request_wire *request =
        (struct modbus_tcp_read_request_wire *)(void *)
            &frame[MODBUS_TCP_MBAP_SIZE];

    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(transaction_id),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16(6U),
        .unit_id = 1U,
    };
    *request = (struct modbus_tcp_read_request_wire){
        .function = MODBUS_READ_REGS,
        .address = CPU_TO_BE16(0U),
        .quantity = CPU_TO_BE16(1U),
    };
    return sizeof(*header) + sizeof(*request);
}

/// @brief 构建一个合法的 FC03 TCP 响应 ADU。
/// @param frame [out] 十一字节的响应存储空间。
/// @param transaction_id [in] 事务标识符。
/// @return 精确的响应长度，单位字节。
static uint32_t _stress_build_tcp_response(uint8_t frame[11],
                                           uint16_t transaction_id)
{
    struct modbus_tcp_mbap_wire *header =
        (struct modbus_tcp_mbap_wire *)(void *)frame;
    struct modbus_tcp_read_registers_response_wire *response =
        (struct modbus_tcp_read_registers_response_wire *)(void *)
            &frame[MODBUS_TCP_MBAP_SIZE];

    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(transaction_id),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16(5U),
        .unit_id = 1U,
    };
    response->function = MODBUS_READ_REGS;
    response->byte_count = 2U;
    response->data[0] = CPU_TO_BE16(0x5A5AU);
    return 11U;
}

/// @brief 构造一个必然非法的 RTU 替换或插入变异。
/// @param output [out] 接收变异后帧的存储空间。
/// @param baseline [in] 合法的基准帧。
/// @param baseline_length [in] 基准长度，单位字节。
/// @param random_state [in,out] 确定性生成器状态。
/// @param mutation [out] 该变异的复现元数据。
/// @return 变异后帧的长度，单位字节。
static uint32_t _stress_mutate_rtu(uint8_t *output, const uint8_t *baseline,
                                   uint32_t baseline_length,
                                   uint32_t *random_state,
                                   struct stress_mutation *mutation)
{
    uint32_t random_value = _stress_random(random_state);
    uint32_t mutated_length;

    (void)memcpy(output, baseline, baseline_length);
    if (U8_GET_FIELD((uint8_t)random_value, 7U, 1U) == 0U)
    {
        mutation->operation = "replace";
        mutation->length = 1U + (_stress_random(random_state) % 2U);
        mutation->position = baseline_length - mutation->length;
        if (mutation->length == 1U)
        {
            mutation->position -= _stress_random(random_state) % 2U;
        }
        mutation->injected_byte =
            (uint8_t)(_stress_random(random_state) | 1U);
        mutation->injected_value = 0U;
        for (uint32_t index = 0U; index < mutation->length; index++)
        {
            const uint8_t injected_byte =
                (uint8_t)(mutation->injected_byte + index);

            mutation->injected_value |=
                (uint32_t)injected_byte << (index * 8U);
            output[mutation->position + index] ^= injected_byte;
        }
        return baseline_length;
    }

    mutation->operation = "insert";
    mutation->position =
        _stress_random(random_state) % (baseline_length + 1U);
    mutation->length = 1U + (_stress_random(random_state) % 4U);
    (void)memmove(&output[mutation->position + mutation->length],
                  &output[mutation->position],
                  baseline_length - mutation->position);
    mutation->injected_byte =
        (uint8_t)(_stress_random(random_state) | 1U);
    mutation->injected_value = 0U;
    for (uint32_t index = 0U; index < mutation->length; index++)
    {
        const uint8_t injected_byte =
            (uint8_t)(mutation->injected_byte + index);

        mutation->injected_value |=
            (uint32_t)injected_byte << (index * 8U);
        output[mutation->position + index] = injected_byte;
    }
    mutated_length = baseline_length + mutation->length;
    {
        struct modbus_rtu_crc_wire *wire_crc =
            (struct modbus_rtu_crc_wire *)(void *)&output[mutated_length - 2U];
        const uint16_t calculated_crc = modbus_crc(output, mutated_length - 2U);

        if (LE16_TO_CPU(wire_crc->crc) == calculated_crc)
        {
            wire_crc->crc = CPU_TO_LE16((uint16_t)(calculated_crc + 1U));
        }
    }
    return mutated_length;
}

/// @brief 构造一个必然导致致命的 TCP Protocol ID 变异。
/// @param output [out] 接收变异后 ADU 的存储空间。
/// @param baseline [in] 合法的基准 ADU。
/// @param baseline_length [in] 基准长度，单位字节。
/// @param random_state [in,out] 确定性生成器状态。
/// @param mutation [out] 该变异的复现元数据。
/// @return 变异后 ADU 的长度，单位字节。
static uint32_t _stress_mutate_tcp_header(
    uint8_t *output, const uint8_t *baseline, uint32_t baseline_length,
    uint32_t *random_state, struct stress_mutation *mutation)
{
    uint32_t random_value = _stress_random(random_state);

    (void)memcpy(output, baseline, baseline_length);
    mutation->length = 1U + (_stress_random(random_state) % 2U);
    mutation->position = (mutation->length == 2U)
                             ? 2U
                             : 2U + (_stress_random(random_state) % 2U);
    mutation->injected_byte =
        (uint8_t)(_stress_random(random_state) | 1U);
    mutation->injected_value = 0U;
    if (U8_GET_FIELD((uint8_t)random_value, 7U, 1U) == 0U)
    {
        mutation->operation = "replace";
        for (uint32_t index = 0U; index < mutation->length; index++)
        {
            const uint8_t injected_byte =
                (uint8_t)(mutation->injected_byte + index);

            mutation->injected_value |=
                (uint32_t)injected_byte << (index * 8U);
            output[mutation->position + index] = injected_byte;
        }
        return baseline_length;
    }

    mutation->operation = "insert";
    (void)memmove(&output[mutation->position + mutation->length],
                  &output[mutation->position],
                  baseline_length - mutation->position);
    for (uint32_t index = 0U; index < mutation->length; index++)
    {
        output[mutation->position + index] = mutation->injected_byte;
        mutation->injected_value |=
            (uint32_t)mutation->injected_byte << (index * 8U);
    }
    return baseline_length + mutation->length;
}

/// @brief 初始化一个 RTU 从站并挂接 Unit ID 1。
/// @param self [out] 调用方持有的 RTU 从站夹具。
/// @param node [out] 调用方持有的节点夹具。
/// @param config [in] 本次调用借用的独立配置。
/// @return 当初始化与注册均成功时返回 true。
static bool _stress_init_rtu_slave(
    modbus_rtu_slave_t self, struct modbus_slave *node,
    const struct modbus_rtu_slave_config *config)
{
    if (modbus_rtu_slave_init(self, config) != 0)
    {
        return false;
    }
    if (modbus_slave_node_init(node, 1U, _stress_on_read,
                               _stress_on_write) != 0)
    {
        return false;
    }
    return modbus_rtu_slave_add_node(self, node) == 0;
}

/// @brief 初始化一个 TCP 从站并挂接 Unit ID 1。
/// @param self [out] 调用方持有的 TCP 从站夹具。
/// @param node [out] 调用方持有的节点夹具。
/// @param config [in] 本次调用借用的独立配置。
/// @return 当初始化与注册均成功时返回 true。
static bool _stress_init_tcp_slave(
    modbus_tcp_slave_t self, struct modbus_slave *node,
    const struct modbus_tcp_slave_config *config)
{
    if (modbus_tcp_slave_init(self, config) != 0)
    {
        return false;
    }
    if (modbus_slave_node_init(node, 1U, _stress_on_read,
                               _stress_on_write) != 0)
    {
        return false;
    }
    return modbus_tcp_slave_add_node(self, node) == 0;
}

/// @brief 校验 RTU 从站在收到合法 FC03 请求后能立即恢复。
/// @param self [in,out] 预期已就绪、可接收下一帧的从站。
/// @param request [in] 本次调用借用的合法请求。
/// @param request_length [in] 请求长度，单位字节。
/// @return 当该请求产生一次读和一次响应时返回 true。
static bool _stress_verify_rtu_slave(modbus_rtu_slave_t self,
                                     const uint8_t *request,
                                     uint32_t request_length)
{
    error_t result;

    _stress_reset_observation();
    result = modbus_rtu_slave_on_recv(self, request, request_length);
    if (result != 0)
    {
        return false;
    }
    result = modbus_rtu_slave_on_step(self, UINT32_MAX);
    return (result == 0) && (g_observation.read_count == 1U) &&
           (g_observation.write_count == 0U) &&
           (g_observation.last_read.id == 1U) &&
           (g_observation.last_read.cmd == MODBUS_READ_REGS) &&
           (g_observation.last_read.addr == 0U) &&
           (g_observation.last_read.data == 0x5A5AU) &&
           (g_observation.tx_count == 1U) &&
           !g_observation.tx_overflow;
}

/// @brief 校验 TCP 从站在收到合法 FC03 请求后能立即恢复。
/// @param self [in,out] 预期已连接并就绪的从站。
/// @param request [in] 本次调用借用的合法 ADU。
/// @param request_length [in] ADU 长度，单位字节。
/// @return 当该请求产生一次读和一次响应时返回 true。
static bool _stress_verify_tcp_slave(modbus_tcp_slave_t self,
                                     const uint8_t *request,
                                     uint32_t request_length)
{
    error_t result;

    _stress_reset_observation();
    result = modbus_tcp_slave_on_recv(self, request, request_length);
    if (result != 0)
    {
        return false;
    }
    return (g_observation.read_count == 1U) &&
           (g_observation.write_count == 0U) &&
           (g_observation.last_read.id == 1U) &&
           (g_observation.last_read.cmd == MODBUS_READ_REGS) &&
           (g_observation.last_read.addr == 0U) &&
           (g_observation.last_read.data == 0x5A5AU) &&
           (g_observation.tx_count == 1U) &&
           !g_observation.tx_overflow && !self->stopped &&
           (self->rx_length == 0U);
}

/// @brief 跨一个确定的分块边界喂入一次 TCP 从站输入。
/// @param self [in,out] 接收流分块的从站。
/// @param data [in] 为两次同步调用借用的输入字节。
/// @param length [in] 输入总长度，单位字节。
/// @param split [in] 首块长度，取值范围 0..length。
/// @return 第一个非零的接收结果，或第二个接收结果。
static error_t _stress_feed_tcp_slave(modbus_tcp_slave_t self,
                                      const uint8_t *data,
                                      uint32_t length, uint32_t split)
{
    error_t result = modbus_tcp_slave_on_recv(self, data, split);

    if (result != 0)
    {
        return result;
    }
    return modbus_tcp_slave_on_recv(self, &data[split], length - split);
}

/// @brief 跨一个确定的分块边界喂入一次 TCP 主站输入。
/// @param self [in,out] 接收流分块的主站。
/// @param data [in] 为两次同步调用借用的输入字节。
/// @param length [in] 输入总长度，单位字节。
/// @param split [in] 首块长度，取值范围 0..length。
/// @return 第一个非零的接收结果，或第二个接收结果。
static error_t _stress_feed_tcp_master(modbus_tcp_master_t self,
                                       const uint8_t *data,
                                       uint32_t length, uint32_t split)
{
    error_t result = modbus_tcp_master_on_recv(self, data, split);

    if (result != 0)
    {
        return result;
    }
    return modbus_tcp_master_on_recv(self, &data[split], length - split);
}

/// @brief 执行十亿级输入的 Modbus RTU 流与定时器测试战役。
/// @return 当所有输入都有界、按要求被检出并能恢复时返回 true。
static bool test_stress_rtu_billion(void)
{
    static const char baseline_text[] =
        "01 03 00 00 00 01 CRC_LO CRC_HI";
    const uint32_t seed = 0x52545531U;
    uint32_t random_state = seed;
    uint8_t request[8];
    uint8_t response[7];
    uint8_t candidate[MODBUS_RTU_BUFFER_SIZE + 4U];
    uint8_t random_bytes[MODBUS_RTU_BUFFER_SIZE + 1U];
    struct modbus_rtu_slave slave;
    struct modbus_slave node;
    struct modbus_rtu_master master;
    const struct modbus_rtu_slave_config slave_config = {
        .interval = 1U,
        .on_send = _stress_on_send,
        .on_read = NULL,
        .on_write = NULL,
    };
    const struct modbus_rtu_master_config master_config = {
        .interval = 1U,
        .on_send = _stress_on_send,
        .on_completion = _stress_on_rtu_completion,
    };
    uint16_t output = 0U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 0U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    uint64_t injected = 0U;
    uint64_t detected = 0U;
    uint64_t missed = 0U;
    uint64_t unconstrained = 0U;
    uint64_t valid_streams = 0U;
    uint64_t next_progress = 100000000ULL;
    uint64_t iteration = 0U;
    const uint32_t request_length = _stress_build_rtu_request(request);
    const uint32_t response_length = _stress_build_rtu_response(response);

    printf("\n    RTU seed=%" PRIu32 " iterations=%" PRIu64 " ",
           seed, (uint64_t)MODBUS_STRESS_ITERATIONS);
    STRESS_CHECK(_stress_init_rtu_slave(&slave, &node, &slave_config),
                 "rtu-slave", baseline_text, "init", 0U, 0U, 0U,
                 "initialization", "failed");
    STRESS_CHECK(modbus_rtu_master_init(&master, &master_config) == 0,
                 "rtu-master", baseline_text, "init", 0U, 0U, 0U,
                 "initialization", "failed");

    for (iteration = 0U; iteration < MODBUS_STRESS_ITERATIONS; iteration++)
    {
        const uint32_t mode = (uint32_t)(iteration % 8U);
        const uint32_t random_sample = _stress_random(&random_state);
        const uint32_t timer_case = (uint32_t)(iteration % 1000000U);
        const uint32_t random_us = (timer_case == 0U)
                                         ? 0U
                                         : (timer_case == 1U)
                                               ? UINT32_MAX
                                               : random_sample;
        struct stress_mutation mutation = {
            .operation = "none",
            .position = 0U,
            .length = 0U,
            .injected_byte = 0U,
            .injected_value = 0U,
        };

        if (mode <= 1U)
        {
            const uint32_t candidate_length = _stress_mutate_rtu(
                candidate, request, request_length, &random_state, &mutation);
            const uint32_t split =
                _stress_random(&random_state) % (candidate_length + 1U);

            injected++;
            _stress_reset_observation();
            STRESS_CHECK(modbus_rtu_slave_on_recv(
                             &slave, candidate, split) == 0 &&
                             modbus_rtu_slave_on_recv(
                                 &slave, &candidate[split],
                                 candidate_length - split) == 0,
                         "rtu-slave", baseline_text, mutation.operation,
                         mutation.position, mutation.length,
                         mutation.injected_value, "CRC or exact length",
                         "receive rejected synchronously");
            STRESS_CHECK(modbus_rtu_slave_on_step(&slave, random_us) == 0,
                         "rtu-slave", baseline_text, mutation.operation,
                         mutation.position, mutation.length,
                         mutation.injected_value, "random elapsed us",
                         "step failed");
            if (slave.interval > 0U)
            {
                STRESS_CHECK(modbus_rtu_slave_on_step(&slave, UINT32_MAX) == 0,
                             "rtu-slave", baseline_text, mutation.operation,
                             mutation.position, mutation.length,
                             mutation.injected_value, "frame delimiter",
                             "step failed");
            }
            if ((g_observation.tx_count == 0U) &&
                (g_observation.read_count == 0U) &&
                (g_observation.write_count == 0U) &&
                (slave.length == 0U))
            {
                detected++;
            }
            else
            {
                missed++;
            }
            STRESS_CHECK(missed == 0U, "rtu-slave", baseline_text,
                         mutation.operation, mutation.position,
                         mutation.length, mutation.injected_value,
                         "reject before side effects", "side effect observed");
            STRESS_CHECK(_stress_verify_rtu_slave(
                             &slave, request, request_length),
                         "rtu-slave", baseline_text, mutation.operation,
                         mutation.position, mutation.length,
                         mutation.injected_value, "post-rejection recovery",
                         "valid request failed");
        }
        else if (mode == 2U)
        {
            struct modbus_rtu_read_request_wire *invalid_request =
                (struct modbus_rtu_read_request_wire *)(void *)candidate;
            const uint16_t invalid_quantity =
                (U8_GET_FIELD((uint8_t)_stress_random(&random_state),
                              7U, 1U) == 0U)
                    ? 0U
                    : (MODBUS_MAX_READ_REGS + 1U);

            (void)memcpy(candidate, request, request_length);
            invalid_request->len = CPU_TO_BE16(invalid_quantity);
            invalid_request->crc = CPU_TO_LE16(modbus_crc(candidate, 6U));
            injected++;
            _stress_reset_observation();
            STRESS_CHECK(modbus_rtu_slave_on_recv(
                             &slave, candidate, request_length) == 0 &&
                             modbus_rtu_slave_on_step(
                                 &slave, UINT32_MAX) == 0,
                         "rtu-slave", baseline_text, "replace", 4U, 2U,
                         (uint32_t)invalid_quantity, "quantity range",
                         "processing failed");
            if ((g_observation.tx_count == 1U) &&
                (g_observation.read_count == 0U) &&
                (g_observation.write_count == 0U) &&
                (U8_GET_FIELD(g_observation.tx[1], 0U, 1U) == 1U))
            {
                detected++;
            }
            else
            {
                missed++;
            }
            STRESS_CHECK(missed == 0U, "rtu-slave", baseline_text,
                         "replace", 4U, 2U, (uint32_t)invalid_quantity,
                         "quantity reject before callbacks",
                         "missing exception or callback observed");
            STRESS_CHECK(_stress_verify_rtu_slave(
                             &slave, request, request_length),
                         "rtu-slave", baseline_text, "replace", 4U, 2U,
                         (uint32_t)invalid_quantity, "post-rejection recovery",
                         "valid request failed");
        }
        else if (mode == 3U)
        {
            const uint32_t random_length =
                _stress_random(&random_state) %
                (MODBUS_RTU_BUFFER_SIZE + 2U);
            const uint32_t split =
                _stress_random(&random_state) % (random_length + 1U);
            error_t result;

            unconstrained++;
            for (uint32_t index = 0U; index < random_length; index++)
            {
                random_bytes[index] = (uint8_t)_stress_random(&random_state);
            }
            _stress_reset_observation();
            result = modbus_rtu_slave_on_recv(
                &slave, random_bytes, split);
            if (result == 0)
            {
                result = modbus_rtu_slave_on_recv(
                    &slave, &random_bytes[split], random_length - split);
            }
            STRESS_CHECK(result ==
                             ((random_length > MODBUS_RTU_BUFFER_SIZE)
                                  ? EINVAL
                                  : 0),
                         "rtu-slave", "unconstrained", "random", split,
                         random_length,
                         (random_length > 0U) ? random_bytes[0] : 0U,
                         "bounded receive",
                         "unexpected return");
            STRESS_CHECK(modbus_rtu_slave_on_step(
                             &slave, UINT32_MAX) == 0 &&
                             (slave.length == 0U),
                         "rtu-slave", "unconstrained", "random", 0U,
                         random_length,
                         (random_length > 0U) ? random_bytes[0] : 0U,
                         "bounded convergence",
                         "parser retained data");
            STRESS_CHECK(_stress_verify_rtu_slave(
                             &slave, request, request_length),
                         "rtu-slave", "unconstrained", "random", 0U,
                         random_length,
                         (random_length > 0U) ? random_bytes[0] : 0U,
                         "continued operation",
                         "valid request failed");
        }
        else
        {
            uint32_t candidate_length;

            output = 0xA5A5U;
            STRESS_CHECK(modbus_rtu_master_init(
                             &master, &master_config) == 0 &&
                             modbus_rtu_master_execution(
                                 &master, &execute) == 0,
                         "rtu-master", baseline_text, "start", 0U, 0U, 0U,
                         "active transaction", "start failed");
            _stress_reset_observation();
            if (mode <= 5U)
            {
                candidate_length = _stress_mutate_rtu(
                    candidate, response, response_length,
                    &random_state, &mutation);
            }
            else if (mode == 6U)
            {
                struct modbus_rtu_crc_wire *crc;

                (void)memcpy(candidate, response, response_length);
                candidate[0] = 2U;
                crc = (struct modbus_rtu_crc_wire *)(void *)&candidate[5];
                crc->crc = CPU_TO_LE16(modbus_crc(candidate, 5U));
                candidate_length = response_length;
                mutation.operation = "replace";
                mutation.position = 0U;
                mutation.length = 1U;
                mutation.injected_byte = 2U;
                mutation.injected_value = 2U;
            }
            else
            {
                candidate_length =
                    _stress_random(&random_state) %
                    (MODBUS_RTU_BUFFER_SIZE + 2U);
                for (uint32_t index = 0U;
                     index < candidate_length; index++)
                {
                    candidate[index] =
                        (uint8_t)_stress_random(&random_state);
                }
                mutation.operation = "random";
                mutation.length = candidate_length;
                mutation.injected_byte =
                    (candidate_length > 0U) ? candidate[0] : 0U;
                mutation.injected_value = mutation.injected_byte;
                unconstrained++;
            }
            if (mode <= 6U)
            {
                injected++;
            }
            {
                const uint32_t split =
                    _stress_random(&random_state) % (candidate_length + 1U);
                error_t result = modbus_rtu_master_on_recv(
                    &master, candidate, split);

                if (result == 0)
                {
                    (void)modbus_rtu_master_on_recv(
                        &master, &candidate[split], candidate_length - split);
                }
            }
            STRESS_CHECK(modbus_rtu_master_on_step(
                             &master, random_us) == 0,
                         "rtu-master", "01 03 02 5A 5A CRC_LO CRC_HI",
                         mutation.operation, mutation.position,
                         mutation.length, mutation.injected_value,
                         "random elapsed us", "timer failed");
            if (master.interval > 0U)
            {
                STRESS_CHECK(modbus_rtu_master_on_step(
                                 &master, UINT32_MAX) == 0,
                             "rtu-master",
                             "01 03 02 5A 5A CRC_LO CRC_HI",
                             mutation.operation, mutation.position,
                             mutation.length, mutation.injected_value,
                             "frame delimiter", "timer failed");
            }
            if (mode <= 6U)
            {
                if (master.has_execute &&
                    (g_observation.completion_count == 0U) &&
                    (output == 0xA5A5U))
                {
                    detected++;
                }
                else
                {
                    missed++;
                }
                STRESS_CHECK(missed == 0U, "rtu-master",
                             "01 03 02 5A 5A CRC_LO CRC_HI",
                             mutation.operation, mutation.position,
                             mutation.length, mutation.injected_value,
                             "correlation or CRC rejection",
                             "false completion or output mutation");
            }
            (void)modbus_rtu_master_stop(&master);
            output = 0xA5A5U;
            STRESS_CHECK(modbus_rtu_master_init(
                             &master, &master_config) == 0 &&
                             modbus_rtu_master_execution(
                                 &master, &execute) == 0,
                         "rtu-master", baseline_text, "restart", 0U, 0U, 0U,
                         "post-rejection recovery", "restart failed");
            _stress_reset_observation();
            STRESS_CHECK(modbus_rtu_master_on_recv(
                             &master, response, response_length) == 0 &&
                             modbus_rtu_master_on_step(
                                 &master, UINT32_MAX) == 0 &&
                             (g_observation.completion_count == 1U) &&
                             (g_observation.completion_error == 0) &&
                             !g_observation.completion_had_active_request &&
                             (output == 0x5A5AU),
                         "rtu-master",
                         "01 03 02 5A 5A CRC_LO CRC_HI", "valid", 0U,
                         response_length, response[0], "continued operation",
                         "valid response failed");
        }

        execute.timeout = UINT32_MAX;
        output = 0U;
        STRESS_CHECK(modbus_rtu_master_init(&master, &master_config) == 0 &&
                         modbus_rtu_master_execution(&master, &execute) == 0,
                     "rtu-master", baseline_text, "timer-start", 0U, 0U, 0U,
                     "timer probe", "start failed");
        _stress_reset_observation();
        STRESS_CHECK(modbus_rtu_master_on_step(
                         &master, random_us) == 0,
                     "rtu-master", baseline_text, "timer", 0U,
                     sizeof(random_us), (uint8_t)random_us,
                     "0..UINT32_MAX timer input", "timer failed");
        if (random_us == UINT32_MAX)
        {
            STRESS_CHECK(!master.has_execute &&
                             (g_observation.completion_count == 1U) &&
                             (g_observation.completion_error == ETIMEDOUT),
                         "rtu-master", baseline_text, "timer", 0U,
                         sizeof(random_us), (uint8_t)random_us,
                         "exact timeout", "timeout did not converge");
        }
        else
        {
            STRESS_CHECK(master.has_execute &&
                             (master.timeout == UINT32_MAX - random_us) &&
                             (g_observation.completion_count == 0U),
                         "rtu-master", baseline_text, "timer", 0U,
                         sizeof(random_us), (uint8_t)random_us,
                         "saturating timeout arithmetic",
                         "unexpected completion or remaining time");
        }
        (void)modbus_rtu_master_stop(&master);
        execute.timeout = 0U;
        valid_streams++;

        if ((iteration + 1U) == next_progress)
        {
            printf(".");
            fflush(stdout);
            next_progress += 100000000ULL;
        }
    }

    printf(" injected=%" PRIu64 " detected=%" PRIu64
           " missed=%" PRIu64 " unconstrained=%" PRIu64
           " valid=%" PRIu64,
           injected, detected, missed, unconstrained, valid_streams);
    STRESS_CHECK((injected == detected) && (missed == 0U),
                 "rtu", baseline_text, "summary", 0U, 0U, 0U,
                 "injected == detected and missed == 0", "counter mismatch");
    return true;
}

/// @brief 执行十亿级输入的 Modbus TCP 流与定时器测试战役。
/// @return 当所有输入都有界、按要求被检出并能恢复时返回 true。
static bool test_stress_tcp_billion(void)
{
    static const char baseline_text[] =
        "00 01 00 00 00 06 01 03 00 00 00 01";
    const uint32_t seed = 0x54435031U;
    uint32_t random_state = seed;
    uint8_t request[12];
    uint8_t response[11];
    uint8_t candidate[MODBUS_TCP_BUFFER_SIZE + 4U];
    uint8_t random_bytes[MODBUS_TCP_BUFFER_SIZE + 1U];
    uint8_t concatenated[24];
    struct modbus_tcp_slave slave;
    struct modbus_slave node;
    struct modbus_tcp_master master;
    const struct modbus_tcp_slave_config slave_config = {
        .on_send = _stress_on_send,
        .on_disconnect = _stress_on_slave_disconnect,
    };
    const struct modbus_tcp_master_config master_config = {
        .interval = 0U,
        .on_send = _stress_on_send,
        .on_completion = _stress_on_tcp_completion,
        .on_disconnect = _stress_on_master_disconnect,
    };
    uint16_t output = 0U;
    struct modbus_execute execute = {
        .id = 1U,
        .cmd = MODBUS_READ_REGS,
        .timeout = 0U,
        .addr = 0U,
        .len = 1U,
        .data = &output,
    };
    uint64_t injected = 0U;
    uint64_t detected = 0U;
    uint64_t missed = 0U;
    uint64_t unconstrained = 0U;
    uint64_t valid_streams = 0U;
    uint64_t next_progress = 100000000ULL;
    uint64_t iteration = 0U;

    (void)_stress_build_tcp_request(request, 1U);
    (void)_stress_build_tcp_response(response, 1U);
    printf("\n    TCP seed=%" PRIu32 " iterations=%" PRIu64 " ",
           seed, (uint64_t)MODBUS_STRESS_ITERATIONS);
    STRESS_CHECK(_stress_init_tcp_slave(&slave, &node, &slave_config),
                 "tcp-slave", baseline_text, "init", 0U, 0U, 0U,
                 "initialization", "failed");
    STRESS_CHECK(modbus_tcp_master_init(&master, &master_config) == 0,
                 "tcp-master", baseline_text, "init", 0U, 0U, 0U,
                 "initialization", "failed");

    for (iteration = 0U; iteration < MODBUS_STRESS_ITERATIONS; iteration++)
    {
        const uint32_t mode = (uint32_t)(iteration % 10U);
        const uint32_t random_sample = _stress_random(&random_state);
        const uint32_t timer_case = (uint32_t)(iteration % 1000000U);
        const uint32_t random_us = (timer_case == 0U)
                                         ? 0U
                                         : (timer_case == 1U)
                                               ? UINT32_MAX
                                               : random_sample;
        struct stress_mutation mutation = {
            .operation = "none",
            .position = 0U,
            .length = 0U,
            .injected_byte = 0U,
            .injected_value = 0U,
        };

        if (mode <= 1U)
        {
            const uint32_t candidate_length = _stress_mutate_tcp_header(
                candidate, request, sizeof(request),
                &random_state, &mutation);
            const uint32_t split =
                _stress_random(&random_state) % (candidate_length + 1U);

            injected++;
            _stress_reset_observation();
            if (_stress_feed_tcp_slave(
                    &slave, candidate, candidate_length, split) == EINVAL &&
                slave.stopped && (slave.rx_length == 0U) &&
                (g_observation.disconnect_count == 1U) &&
                (g_observation.disconnect_error == EINVAL) &&
                g_observation.disconnect_observed_stopped &&
                (g_observation.tx_count == 0U) &&
                (g_observation.read_count == 0U) &&
                (g_observation.write_count == 0U))
            {
                detected++;
            }
            else
            {
                missed++;
            }
            STRESS_CHECK(missed == 0U, "tcp-slave", baseline_text,
                         mutation.operation, mutation.position,
                         mutation.length, mutation.injected_value,
                         "Protocol ID before side effects",
                         "fatal stop contract mismatch");
            STRESS_CHECK(_stress_init_tcp_slave(
                             &slave, &node, &slave_config),
                         "tcp-slave", baseline_text, "reconnect", 0U, 0U,
                         0U, "fresh init after fatal stream error",
                         "reinitialization failed");
            STRESS_CHECK(_stress_verify_tcp_slave(
                             &slave, request, sizeof(request)),
                         "tcp-slave", baseline_text, "valid", 0U,
                         sizeof(request), request[0], "continued operation",
                         "valid request failed");
        }
        else if (mode == 2U)
        {
            struct modbus_tcp_mbap_wire *header =
                (struct modbus_tcp_mbap_wire *)(void *)candidate;
            struct modbus_tcp_write_multiple_registers_wire *write_request =
                (struct modbus_tcp_write_multiple_registers_wire *)(void *)
                    &candidate[MODBUS_TCP_MBAP_SIZE];

            *header = (struct modbus_tcp_mbap_wire){
                .transaction_id = CPU_TO_BE16(1U),
                .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
                .length = CPU_TO_BE16(9U),
                .unit_id = 1U,
            };
            write_request->function = MODBUS_WRITE_MUL_REGS;
            write_request->address = CPU_TO_BE16(0U);
            write_request->quantity = CPU_TO_BE16(1U);
            write_request->byte_count = 1U;
            write_request->data[0] = CPU_TO_BE16(0x1234U);
            injected++;
            _stress_reset_observation();
            {
                const uint32_t split =
                    _stress_random(&random_state) % 16U;

                STRESS_CHECK(_stress_feed_tcp_slave(
                                 &slave, candidate, 15U, split) == 0,
                         "tcp-slave", baseline_text, "replace", 12U, 1U, 1U,
                             "quantity-derived byte count", "receive failed");
            }
            if ((g_observation.tx_count == 1U) &&
                (g_observation.write_count == 0U) &&
                (g_observation.read_count == 0U) && !slave.stopped)
            {
                detected++;
            }
            else
            {
                missed++;
            }
            STRESS_CHECK(missed == 0U, "tcp-slave", baseline_text,
                         "replace", 12U, 1U, 1U,
                         "byte count before write callback",
                         "write or fatal state observed");
            STRESS_CHECK(_stress_verify_tcp_slave(
                             &slave, request, sizeof(request)),
                         "tcp-slave", baseline_text, "valid", 0U,
                         sizeof(request), request[0], "continued operation",
                         "valid request failed");
        }
        else if (mode == 3U)
        {
            const uint32_t random_length =
                _stress_random(&random_state) %
                (MODBUS_TCP_BUFFER_SIZE + 2U);
            const uint32_t split =
                _stress_random(&random_state) % (random_length + 1U);
            error_t result;

            unconstrained++;
            for (uint32_t index = 0U; index < random_length; index++)
            {
                random_bytes[index] = (uint8_t)_stress_random(&random_state);
            }
            _stress_reset_observation();
            result = _stress_feed_tcp_slave(
                &slave, random_bytes, random_length, split);
            STRESS_CHECK((result == 0) || (result == EINVAL) ||
                             (result == EMSGSIZE),
                         "tcp-slave", "unconstrained", "random", 0U,
                         random_length,
                         (random_length > 0U) ? random_bytes[0] : 0U,
                         "bounded receive",
                         "unexpected return");
            (void)modbus_tcp_slave_stop(&slave);
            STRESS_CHECK(_stress_init_tcp_slave(
                             &slave, &node, &slave_config),
                         "tcp-slave", "unconstrained", "reset", 0U, 0U,
                         0U, "documented reset recovery", "init failed");
            STRESS_CHECK(_stress_verify_tcp_slave(
                             &slave, request, sizeof(request)),
                         "tcp-slave", "unconstrained", "valid", 0U,
                         sizeof(request), request[0], "continued operation",
                         "valid request failed");
        }
        else if (mode == 4U)
        {
            const uint32_t split =
                _stress_random(&random_state) % (sizeof(request) + 1U);

            valid_streams++;
            _stress_reset_observation();
            STRESS_CHECK(modbus_tcp_slave_on_recv(
                             &slave, request, split) == 0 &&
                             modbus_tcp_slave_on_recv(
                                 &slave, &request[split],
                                 sizeof(request) - split) == 0 &&
                             (g_observation.tx_count == 1U) &&
                             (g_observation.read_count == 1U) &&
                             (slave.rx_length == 0U),
                         "tcp-slave", baseline_text, "split", split, 0U,
                         request[split % sizeof(request)],
                         "every split point", "split request failed");
        }
        else if (mode == 5U)
        {
            const uint32_t candidate_length = _stress_mutate_tcp_header(
                candidate, response, sizeof(response),
                &random_state, &mutation);
            const uint32_t split =
                _stress_random(&random_state) % (candidate_length + 1U);

            output = 0xA5A5U;
            STRESS_CHECK(modbus_tcp_master_init(
                             &master, &master_config) == 0 &&
                             modbus_tcp_master_execution(
                                 &master, &execute) == 0,
                         "tcp-master", baseline_text, "start", 0U, 0U, 0U,
                         "active transaction", "start failed");
            _stress_reset_observation();
            injected++;
            if (_stress_feed_tcp_master(
                    &master, candidate, candidate_length, split) == EINVAL &&
                master.stopped && !master.has_execute &&
                (g_observation.disconnect_count == 1U) &&
                (g_observation.completion_count == 0U) &&
                (output == 0xA5A5U))
            {
                detected++;
            }
            else
            {
                missed++;
            }
            STRESS_CHECK(missed == 0U, "tcp-master",
                         "00 01 00 00 00 05 01 03 02 5A 5A",
                         mutation.operation, mutation.position,
                         mutation.length, mutation.injected_value,
                         "Protocol ID before completion",
                         "fatal stop contract mismatch");
        }
        else if (mode == 6U)
        {
            struct modbus_tcp_mbap_wire *wrong_header;

            output = 0xA5A5U;
            STRESS_CHECK(modbus_tcp_master_init(
                             &master, &master_config) == 0 &&
                             modbus_tcp_master_execution(
                                 &master, &execute) == 0,
                         "tcp-master", baseline_text, "start", 0U, 0U, 0U,
                         "active transaction", "start failed");
            (void)memcpy(candidate, response, sizeof(response));
            wrong_header = (struct modbus_tcp_mbap_wire *)(void *)candidate;
            wrong_header->transaction_id = CPU_TO_BE16(
                (uint16_t)(master.active_transaction_id + 1U));
            ((struct modbus_tcp_mbap_wire *)(void *)response)
                ->transaction_id = CPU_TO_BE16(master.active_transaction_id);
            _stress_reset_observation();
            injected++;
            STRESS_CHECK(modbus_tcp_master_on_recv(
                             &master, candidate, sizeof(response)) == 0 &&
                             master.has_execute &&
                             (g_observation.completion_count == 0U) &&
                             (output == 0xA5A5U),
                         "tcp-master",
                         "00 01 00 00 00 05 01 03 02 5A 5A",
                         "replace", 0U, 2U,
                         BE16_TO_CPU(wrong_header->transaction_id),
                         "Transaction ID correlation",
                         "false completion or output mutation");
            detected++;
            STRESS_CHECK(modbus_tcp_master_on_recv(
                             &master, response, sizeof(response)) == 0 &&
                             (g_observation.completion_count == 1U) &&
                             (g_observation.completion_error == 0) &&
                             (output == 0x5A5AU),
                         "tcp-master",
                         "00 01 00 00 00 05 01 03 02 5A 5A", "valid", 0U,
                         sizeof(response), response[0],
                         "matching response recovery", "completion failed");
        }
        else if (mode == 7U)
        {
            const uint32_t random_length =
                _stress_random(&random_state) %
                (MODBUS_TCP_BUFFER_SIZE + 2U);
            const uint32_t split =
                _stress_random(&random_state) % (random_length + 1U);
            error_t result;

            unconstrained++;
            output = 0xA5A5U;
            STRESS_CHECK(modbus_tcp_master_init(
                             &master, &master_config) == 0 &&
                             modbus_tcp_master_execution(
                                 &master, &execute) == 0,
                         "tcp-master", baseline_text, "start", 0U, 0U, 0U,
                         "active transaction", "start failed");
            for (uint32_t index = 0U; index < random_length; index++)
            {
                random_bytes[index] = (uint8_t)_stress_random(&random_state);
            }
            _stress_reset_observation();
            result = _stress_feed_tcp_master(
                &master, random_bytes, random_length, split);
            STRESS_CHECK((result == 0) || (result == EINVAL) ||
                             (result == EMSGSIZE),
                         "tcp-master", "unconstrained", "random", 0U,
                         random_length,
                         (random_length > 0U) ? random_bytes[0] : 0U,
                         "bounded receive",
                         "unexpected return");
        }
        else if (mode == 8U)
        {
            const uint32_t split =
                _stress_random(&random_state) % (sizeof(concatenated) + 1U);

            (void)memcpy(concatenated, request, sizeof(request));
            (void)_stress_build_tcp_request(
                &concatenated[sizeof(request)], 2U);
            valid_streams++;
            _stress_reset_observation();
            STRESS_CHECK(_stress_feed_tcp_slave(
                             &slave, concatenated,
                             sizeof(concatenated), split) == 0 &&
                             (g_observation.tx_count == 2U) &&
                             (g_observation.read_count == 2U) &&
                             (slave.rx_length == 0U),
                         "tcp-slave", baseline_text, "concatenate", 0U,
                         sizeof(concatenated), concatenated[0],
                         "multiple ADUs per input", "frame loss observed");
        }
        else
        {
            const uint32_t split =
                _stress_random(&random_state) % (sizeof(response) + 1U);

            output = 0xA5A5U;
            STRESS_CHECK(modbus_tcp_master_init(
                             &master, &master_config) == 0 &&
                             modbus_tcp_master_execution(
                                 &master, &execute) == 0,
                         "tcp-master", baseline_text, "start", 0U, 0U, 0U,
                         "active transaction", "start failed");
            ((struct modbus_tcp_mbap_wire *)(void *)response)
                ->transaction_id = CPU_TO_BE16(master.active_transaction_id);
            _stress_reset_observation();
            STRESS_CHECK(modbus_tcp_master_on_recv(
                             &master, response, split) == 0 &&
                             (g_observation.completion_count ==
                              ((split == sizeof(response)) ? 1U : 0U)) &&
                             modbus_tcp_master_on_recv(
                                 &master, &response[split],
                                 sizeof(response) - split) == 0 &&
                             (g_observation.completion_count == 1U) &&
                             (g_observation.completion_error == 0) &&
                             (output == 0x5A5AU),
                         "tcp-master",
                         "00 01 00 00 00 05 01 03 02 5A 5A", "split",
                         split, 0U, response[split % sizeof(response)],
                         "every split point", "split response failed");
            valid_streams++;
        }

        output = 0U;
        execute.timeout = UINT32_MAX;
        STRESS_CHECK(modbus_tcp_master_init(&master, &master_config) == 0 &&
                         modbus_tcp_master_execution(&master, &execute) == 0,
                     "tcp-master", baseline_text, "timer-start", 0U, 0U, 0U,
                     "timer probe", "start failed");
        _stress_reset_observation();
        STRESS_CHECK(modbus_tcp_master_on_step(
                         &master, random_us) == 0,
                     "tcp-master", baseline_text, "timer", 0U,
                     sizeof(random_us), (uint8_t)random_us,
                     "0..UINT32_MAX timer input", "timer failed");
        if (random_us == UINT32_MAX)
        {
            STRESS_CHECK(!master.has_execute &&
                             (g_observation.completion_count == 1U) &&
                             (g_observation.completion_error == ETIMEDOUT),
                         "tcp-master", baseline_text, "timer", 0U,
                         sizeof(random_us), (uint8_t)random_us,
                         "exact timeout", "timeout did not converge");
        }
        else
        {
            STRESS_CHECK(master.has_execute &&
                             (master.timeout == UINT32_MAX - random_us) &&
                             (g_observation.completion_count == 0U),
                         "tcp-master", baseline_text, "timer", 0U,
                         sizeof(random_us), (uint8_t)random_us,
                         "saturating timeout arithmetic",
                         "unexpected completion or remaining time");
        }
        (void)modbus_tcp_master_stop(&master);
        execute.timeout = 0U;

        if ((mode == 5U) || (mode == 7U))
        {
            output = 0xA5A5U;
            STRESS_CHECK(modbus_tcp_master_init(
                             &master, &master_config) == 0 &&
                             modbus_tcp_master_execution(
                                 &master, &execute) == 0,
                         "tcp-master", baseline_text, "reconnect", 0U, 0U,
                         0U, "fresh init after malformed stream",
                         "restart failed");
            ((struct modbus_tcp_mbap_wire *)(void *)response)
                ->transaction_id = CPU_TO_BE16(master.active_transaction_id);
            _stress_reset_observation();
            STRESS_CHECK(modbus_tcp_master_on_recv(
                             &master, response, sizeof(response)) == 0 &&
                             (g_observation.completion_count == 1U) &&
                             (g_observation.completion_error == 0) &&
                             (output == 0x5A5AU),
                         "tcp-master",
                         "00 01 00 00 00 05 01 03 02 5A 5A", "valid", 0U,
                         sizeof(response), response[0], "continued operation",
                         "valid response failed");
        }

        if ((iteration + 1U) == next_progress)
        {
            printf(".");
            fflush(stdout);
            next_progress += 100000000ULL;
        }
    }

    printf(" injected=%" PRIu64 " detected=%" PRIu64
           " missed=%" PRIu64 " unconstrained=%" PRIu64
           " valid=%" PRIu64,
           injected, detected, missed, unconstrained, valid_streams);
    STRESS_CHECK((injected == detected) && (missed == 0U),
                 "tcp", baseline_text, "summary", 0U, 0U, 0U,
                 "injected == detected and missed == 0", "counter mismatch");
    return true;
}

/// @brief 运行强制性的 RTU 与 TCP 十亿级输入压力门禁。
/// @return 两个协议测试战役均通过时返回 0，否则返回 1。
int main(void)
{
    bool rtu_passed;
    bool tcp_passed;

    printf("=== modbus billion-input stress gates ===\n");
    rtu_passed = test_stress_rtu_billion();
    printf(" %s\n", rtu_passed ? "PASS" : "FAIL");
    if (!rtu_passed)
    {
        return 1;
    }
    tcp_passed = test_stress_tcp_billion();
    printf(" %s\n", tcp_passed ? "PASS" : "FAIL");
    return tcp_passed ? 0 : 1;
}
