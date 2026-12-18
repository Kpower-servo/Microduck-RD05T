/// @file  canopen.c
/// @brief 经典 CANopen CiA-301 共享核心。
#include "canopen.h"

#include "../base/base.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

/// @brief 对一个无符号毫秒计数器做饱和加法。
uint32_t _canopen_elapsed_add(uint32_t value, uint32_t elapsed)
{
    if (elapsed > (UINT32_MAX - value))
    {
        return UINT32_MAX;
    }
    return value + elapsed;
}

/// @file  canopen.c
/// @brief 经典 CANopen CiA-301 管理器与受控设备实现。

uint16_t _canopen_crc16(uint16_t crc, const uint8_t *data,
                              uint32_t len)
{
    for (uint32_t index = 0U; index < len; index++)
    {
        crc ^= (uint16_t)((uint16_t)data[index] << 8U);
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            if ((crc & 0x8000U) != 0U)
            {
                crc = (uint16_t)((uint16_t)(crc << 1U) ^ 0x1021U);
                continue;
            }
            crc = (uint16_t)(crc << 1U);
        }
    }
    return crc;
}

/// @brief 检查一个 11 位标识符是否为预定义连接保留。
bool _canopen_standard_cob_id_restricted(uint32_t identifier)
{
    return identifier <= 0x07FU ||
           (identifier >= 0x101U && identifier <= 0x180U) ||
           (identifier >= 0x581U && identifier <= 0x5FFU) ||
           (identifier >= 0x601U && identifier <= 0x67FU) ||
           (identifier >= 0x6E0U && identifier <= 0x6FFU) ||
           (identifier >= 0x701U && identifier <= 0x7FFU);
}

/// @brief 检查一个已配置的标准或扩展 COB-ID。
bool _canopen_cob_id_valid(uint32_t cob_id, bool allow_invalid)
{
    uint32_t identifier;

    if (!allow_invalid && (cob_id & CANOPEN_COB_FLAG_INVALID) != 0U)
    {
        return false;
    }
    identifier = cob_id & CANOPEN_COB_VALUE_MASK;
    if ((cob_id & CANOPEN_COB_FLAG_EXTENDED) != 0U)
    {
        return identifier <= CANOPEN_CAN_EXT_ID_MASK;
    }
    return identifier <= CANOPEN_CAN_STD_ID_MASK &&
           !_canopen_standard_cob_id_restricted(identifier);
}

/// @brief 校验一个非默认 SDO 通道的 COB-ID。
bool _canopen_sdo_cob_id_valid(uint32_t cob_id)
{
    return (cob_id & CANOPEN_COB_FLAG_RTR_DISABLED) == 0U &&
           _canopen_cob_id_valid(cob_id, true);
}

/// @brief 校验一个 EMCY 消费者的 COB-ID 取值。
bool _canopen_emcy_consumer_valid(uint32_t cob_id)
{
    return (cob_id & CANOPEN_COB_FLAG_RTR_DISABLED) == 0U &&
           _canopen_cob_id_valid(cob_id, true);
}

/// @brief 将一帧已接收的报文与已配置的 COB-ID 进行匹配。
bool _canopen_cob_id_matches(uint32_t cob_id,
                                    const struct canopen_frame *frame)
{
    bool extended;

    if ((cob_id & CANOPEN_COB_FLAG_INVALID) != 0U)
    {
        return false;
    }
    extended = (cob_id & CANOPEN_COB_FLAG_EXTENDED) != 0U;
    if ((frame->ide != 0U) != extended)
    {
        return false;
    }
    return frame->id == (cob_id & CANOPEN_COB_VALUE_MASK);
}

/// @brief 匹配一帧 SYNC 报文，忽略未使用的 0x1005 第 31 位。
bool _canopen_sync_cob_id_matches(
    uint32_t cob_id, const struct canopen_frame *frame)
{
    bool extended = (cob_id & CANOPEN_COB_FLAG_EXTENDED) != 0U;

    if ((frame->ide != 0U) != extended)
    {
        return false;
    }
    return frame->id == (cob_id & CANOPEN_COB_VALUE_MASK);
}

/// @brief 匹配一帧 TIME 消费者报文，其高位为角色标志。
bool _canopen_time_cob_id_matches(uint32_t cob_id,
                                         const struct canopen_frame *frame)
{
    bool extended;

    if ((cob_id & CANOPEN_TIME_FLAG_CONSUMER) == 0U)
    {
        return false;
    }
    extended = (cob_id & CANOPEN_COB_FLAG_EXTENDED) != 0U;
    if ((frame->ide != 0U) != extended)
    {
        return false;
    }
    return frame->id == (cob_id & CANOPEN_COB_VALUE_MASK);
}

/// @brief 根据已配置的 COB-ID 初始化一帧。
void _canopen_frame_init(struct canopen_frame *frame, uint32_t cob_id,
                                uint8_t dlc, uint8_t rtr)
{
    (void)memset(frame, 0, sizeof(*frame));
    frame->id = cob_id & CANOPEN_COB_VALUE_MASK;
    frame->ide = (cob_id & CANOPEN_COB_FLAG_EXTENDED) != 0U ? 1U : 0U;
    frame->rtr = rtr;
    frame->dlc = dlc;
}

/// @brief 校验一帧对外公开的 CAN 报文封装。
bool _canopen_frame_envelope_valid(const struct canopen_frame *frame)
{
    if (frame->ide > 1U || frame->rtr > 1U ||
        frame->dlc > CANOPEN_CAN_DATA_SIZE)
    {
        return false;
    }
    if (frame->ide == 0U)
    {
        return frame->id <= CANOPEN_CAN_STD_ID_MASK;
    }
    return frame->id <= CANOPEN_CAN_EXT_ID_MASK;
}

/// @brief 将一个对象字典中止码映射为本地 errno 值。
error_t _canopen_abort_to_errno(canopen_abort_code_t code)
{
    switch (code)
    {
    case CANOPEN_ABORT_NONE:
        return 0;
    case CANOPEN_ABORT_NOT_EXIST:
    case CANOPEN_ABORT_SUB_NOT_EXIST:
        return ENOENT;
    case CANOPEN_ABORT_WRITE_ONLY:
    case CANOPEN_ABORT_READ_ONLY:
    case CANOPEN_ABORT_UNSUPPORTED_ACCESS:
        return EPERM;
    case CANOPEN_ABORT_LENGTH:
    case CANOPEN_ABORT_LENGTH_HIGH:
    case CANOPEN_ABORT_LENGTH_LOW:
    case CANOPEN_ABORT_INVALID_VALUE:
    case CANOPEN_ABORT_VALUE_HIGH:
    case CANOPEN_ABORT_VALUE_LOW:
        return EINVAL;
    case CANOPEN_ABORT_OUT_OF_MEMORY:
        return ENOMEM;
    case CANOPEN_ABORT_SDO_TIMEOUT:
        return ETIMEDOUT;
    case CANOPEN_ABORT_DEVICE_STATE:
        return EPERM;
    default:
        return EINVAL;
    }
}

/// @brief 校验一个带方向的 PDO 配置及其映射。
bool _canopen_pdo_config_valid(const struct canopen_pdo_config *config,
                                      bool transmit)
{
    uint32_t mapped_bits = 0U;

    if (!_canopen_cob_id_valid(config->cob_id, true) ||
        config->mapping_count > CANOPEN_PDO_MAPPING_MAX)
    {
        return false;
    }
    if ((config->transmission_type > 240U) &&
        (config->transmission_type < 252U))
    {
        return false;
    }
    if (!transmit &&
        (config->transmission_type == 252U ||
         config->transmission_type == 253U ||
         config->inhibit_time_100us != 0U ||
         config->event_timer_ms != 0U || config->sync_start_value != 0U))
    {
        return false;
    }
    if (transmit && config->sync_start_value != 0U &&
        (config->transmission_type == 0U ||
         config->transmission_type > 240U))
    {
        return false;
    }
    for (uint8_t index = 0U; index < config->mapping_count; index++)
    {
        const struct canopen_pdo_mapping *mapping = &config->mapping[index];
        if (mapping->bit_length == 0U || mapping->bit_length > 64U)
        {
            return false;
        }
        mapped_bits += mapping->bit_length;
        if (mapped_bits > 64U)
        {
            return false;
        }
    }
    return true;
}

/// @brief 返回 0x1018 identity 中已实现的最高子索引。
uint8_t _canopen_identity_subindex_count(
    const struct canopen_identity *identity)
{
    if (identity->highest_subindex < 1U ||
        identity->highest_subindex > 4U || identity->vendor_id == 0U)
    {
        return 0U;
    }
    return identity->highest_subindex;
}

/// @brief 返回一个 PDO 通道映射位长度的总和。
uint32_t _canopen_pdo_mapped_bits(
    const struct canopen_pdo_channel *pdo)
{
    uint32_t bits = 0U;

    for (uint8_t index = 0U; index < pdo->config.mapping_count; index++)
    {
        bits += pdo->config.mapping[index].bit_length;
    }
    return bits;
}

/// @brief 推进一个同步 PDO 的发送调度。
bool _canopen_pdo_sync_due(struct canopen_pdo_channel *pdo,
                                  uint8_t counter, bool counter_wrapped)
{
    uint8_t type = pdo->config.transmission_type;

    if (type == 0U)
    {
        return pdo->event_pending;
    }
    if (type > 240U)
    {
        return false;
    }
    if (pdo->config.sync_start_value != 0U && counter != 0U)
    {
        if (counter_wrapped)
        {
            pdo->sync_started = false;
            pdo->sync_count = 0U;
        }
        if (!pdo->sync_started)
        {
            if (counter != pdo->config.sync_start_value)
            {
                return false;
            }
            pdo->sync_started = true;
            pdo->sync_count = 0U;
            return true;
        }
    }
    pdo->sync_count++;
    if (pdo->sync_count < type)
    {
        return false;
    }
    pdo->sync_count = 0U;
    return true;
}

/// @brief 按最低有效位在前的字节序拷贝 CANopen PDO 位。
void _canopen_pdo_bits_copy(uint8_t *destination,
                                   uint32_t destination_offset,
                                   const uint8_t *source,
                                   uint32_t source_offset,
                                   uint32_t bit_length)
{
    for (uint32_t bit = 0U; bit < bit_length; bit++)
    {
        uint32_t source_bit = source_offset + bit;
        uint32_t destination_bit = destination_offset + bit;
        uint8_t source_byte = source[source_bit / 8U];
        uint8_t field = U8_GET_FIELD(source_byte,
                                     7U - (source_bit % 8U), 1U);
        U8_SET_FIELD(destination[destination_bit / 8U],
                     7U - (destination_bit % 8U), 1U, field);
    }
}

/// @brief 将一帧格式完全匹配的 TIME 报文解码为自 1984 年起的毫秒数。
bool _canopen_time_decode(const struct canopen_frame *frame,
                                 uint64_t *timestamp_ms)
{
    uint32_t milliseconds =
        LE32_TO_CPU(frame->payload.time.milliseconds_le);
    uint16_t days = LE16_TO_CPU(frame->payload.time.days_le);

    if (frame->rtr != 0U || frame->dlc != 6U ||
        milliseconds >= CANOPEN_MILLISECONDS_PER_DAY)
    {
        return false;
    }
    *timestamp_ms = (uint64_t)days * CANOPEN_MILLISECONDS_PER_DAY +
                    milliseconds;
    return true;
}

/// @brief 编码一个 TIME 生产者负载。
bool _canopen_time_encode(union canopen_payload *payload,
                                 uint64_t timestamp_ms)
{
    uint64_t days = timestamp_ms / CANOPEN_MILLISECONDS_PER_DAY;
    uint32_t milliseconds =
        (uint32_t)(timestamp_ms % CANOPEN_MILLISECONDS_PER_DAY);

    if (days > CANOPEN_TIME_DAY_MAX)
    {
        return false;
    }
    payload->time.milliseconds_le = CPU_TO_LE32(milliseconds);
    payload->time.days_le = CPU_TO_LE16((uint16_t)days);
    return true;
}
