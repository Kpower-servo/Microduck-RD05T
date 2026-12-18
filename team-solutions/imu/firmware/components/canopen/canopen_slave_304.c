/// @file  canopen_slave_304.c
/// @brief 经典 CANopen CiA-304 安全通信（SRDO）实现。
#include "canopen_slave_304.h"

#if CANOPEN_ENABLE_304

#include "canopen.h"

#include "../base/base.h"

#include <string.h>

#define CANOPEN_SRDO_FRAME_LENGTH 8U
#define CANOPEN_SRDO_DATA_MAX 5U
#define CANOPEN_SRDO_TX_INTERVAL_US 10000U

/* 安全 CRC-16 多项式（CCITT），第二帧的 CRC 取反。 */
#define CANOPEN_SRDO_CRC_INVERT 0xFFFFU

/// @brief 构造一个带安全 CRC 的 SRDO 帧负载。
/// @param self [in] 已初始化且 TX 负载长度已校验的实例。
/// @param inverted [in] 该帧是否为帧对中的第二帧。
/// @param payload [out] 同步消费的八字节帧负载。
static void _canopen_safety_build_frame(const struct canopen_safety *self,
                                        bool inverted,
                                        uint8_t *payload)
{
    uint8_t data_len = self->tx_data_len;
    uint16_t crc;

    (void)memset(payload, 0, CANOPEN_SRDO_FRAME_LENGTH);
    payload[0] = self->tx_sequence;
    (void)memcpy(&payload[1], self->tx_data, data_len);
    crc = _canopen_crc16(0U, payload, 1U + data_len);
    if (inverted)
    {
        crc ^= CANOPEN_SRDO_CRC_INVERT;
    }
    payload[6] = (uint8_t)(crc & 0xFFU);
    payload[7] = (uint8_t)((crc >> 8U) & 0xFFU);
}

/// @brief 校验一帧已接收的 SRDO 帧负载。
/// @param inverted [in] 该帧是否为帧对中的第二帧。
/// @param payload [in] 本次调用期间借用的八字节帧负载。
/// @param data_len [in] 应用负载字节数，1..5。
/// @return 有界负载的 CRC 符合预期时返回 true。
static bool _canopen_safety_check_frame(bool inverted,
                                        const uint8_t *payload,
                                        uint8_t data_len)
{
    uint16_t received_crc;
    uint16_t computed_crc;

    if (data_len == 0U || data_len > CANOPEN_SRDO_DATA_MAX)
    {
        return false;
    }
    received_crc = (uint16_t)payload[6] | ((uint16_t)payload[7] << 8U);
    computed_crc = _canopen_crc16(0U, payload, 1U + data_len);
    if (inverted)
    {
        computed_crc ^= CANOPEN_SRDO_CRC_INVERT;
    }
    return received_crc == computed_crc;
}

/* ---- 内部派发入口 ---- */

bool _canopen_safety_recv(struct canopen_safety *self,
                          const struct canopen_frame *frame)
{
    uint8_t data_len;
    bool is_first;
    bool is_second;
    bool inverted;
    bool valid;

    if (self == NULL || frame == NULL || !self->initialized)
    {
        return false;
    }
    if (frame->ide != 0U || frame->rtr != 0U ||
        frame->dlc != CANOPEN_SRDO_FRAME_LENGTH)
    {
        return false;
    }
    data_len = self->config.rx_data_len;
    if (data_len == 0U || data_len > CANOPEN_SRDO_DATA_MAX)
    {
        return false;
    }
    is_first  = frame->id == self->config.srdo_rx_cob_id_1;
    is_second = frame->id == self->config.srdo_rx_cob_id_2;
    if (!is_first && !is_second)
    {
        return false;
    }
    inverted = is_second;
    valid = _canopen_safety_check_frame(inverted, frame->payload.bytes,
                                        data_len);
    if (is_first)
    {
        self->rx_pending      = true;
        self->rx_first_valid  = valid;
        /* 不完整的报文不得刷新完整帧对看门狗。 */
        self->rx_pair_elapsed_us = 0U;
        (void)memcpy(self->rx_data_1, frame->payload.bytes,
                     CANOPEN_SRDO_FRAME_LENGTH);
        return true;
    }
    /* 已收到第二帧 —— 与第一帧交叉校验。 */
    if (!self->rx_pending)
    {
        /* 第二帧到达，但没有匹配的第一帧。 */
        self->rx_elapsed_us = (uint64_t)self->rx_timeout_ms * 1000U;
        return true;
    }
    self->rx_pending = false;
    self->rx_pair_elapsed_us = 0U;
    /* 交叉校验：两帧都必须通过 CRC 校验，且数据字节必须一致。 */
    if (self->rx_first_valid && valid)
    {
        uint8_t i;
        bool match = true;
        for (i = 0U; i < data_len; i++)
        {
            if (self->rx_data_1[1U + i] != frame->payload.bytes[1U + i])
            {
                match = false;
                break;
            }
        }
        if (match)
        {
            self->last_rx_time_ms = 0U;
            self->rx_elapsed_us = 0U;
            if (self->config.on_srdo_recv != NULL)
            {
                self->config.on_srdo_recv(&frame->payload.bytes[1],
                                          data_len, true);
            }
            return true;
        }
    }
    /* 校验失败 —— 安全数据无效。 */
    {
        uint8_t zero_data[8] = {0};
        if (self->config.on_srdo_recv != NULL)
        {
            self->config.on_srdo_recv(zero_data, data_len, false);
        }
        /* 交叉校验失败将触发安全状态。 */
        canopen_safety_sto_activate(self);
    }
    return true;
}

void _canopen_safety_send(struct canopen_safety *self,
                          struct canopen_frame *frame)
{
    if (self == NULL || frame == NULL || !self->initialized)
    {
        return;
    }
    if ((!self->tx_pending_1 && !self->tx_pending_2) ||
        self->tx_data_len == 0U || self->tx_data_len > CANOPEN_SRDO_DATA_MAX)
    {
        return;
    }
    if (self->tx_pending_1)
    {
        _canopen_frame_init(frame, self->config.srdo_tx_cob_id_1,
                            CANOPEN_SRDO_FRAME_LENGTH, 0U);
        _canopen_safety_build_frame(self, false, frame->payload.bytes);
        self->tx_pending_1 = false;
        return;
    }
    /* tx_pending_2 */
    _canopen_frame_init(frame, self->config.srdo_tx_cob_id_2,
                        CANOPEN_SRDO_FRAME_LENGTH, 0U);
    _canopen_safety_build_frame(self, true, frame->payload.bytes);
    self->tx_pending_2 = false;
}

void _canopen_safety_poll(struct canopen_safety *self,
                          uint32_t elapsed_us)
{
    if (self == NULL || !self->initialized || elapsed_us == 0U)
    {
        return;
    }
    /* TX 调度。 */
    const uint64_t tx_elapsed_us = (uint64_t)self->tx_elapsed_us + elapsed_us;
    self->tx_elapsed_us = (uint32_t)(tx_elapsed_us % CANOPEN_SRDO_TX_INTERVAL_US);
    if (tx_elapsed_us >= CANOPEN_SRDO_TX_INTERVAL_US && self->tx_data_len > 0U)
    {
        self->tx_sequence++;
        if (self->tx_sequence == 0U)
        {
            self->tx_sequence = 1U;
        }
        self->tx_pending_1 = true;
        self->tx_pending_2 = true;
    }
    /* RX 超时 —— SRDO 缺失将触发安全状态。 */
    if (self->config.rx_data_len > 0U && self->rx_timeout_ms > 0U)
    {
        const uint64_t timeout_us = (uint64_t)self->rx_timeout_ms * 1000U;

        if (self->rx_elapsed_us >= timeout_us ||
            elapsed_us >= timeout_us - self->rx_elapsed_us)
        {
            self->rx_elapsed_us = timeout_us;
            /* SRDO 超时 —— 进入安全状态。 */
            canopen_safety_sto_activate(self);
        }
        else
        {
            self->rx_elapsed_us += elapsed_us;
        }
        if (self->rx_pending)
        {
            if (self->rx_pair_elapsed_us >= timeout_us ||
                elapsed_us >= timeout_us - self->rx_pair_elapsed_us)
            {
                self->rx_pending = false;
                self->rx_pair_elapsed_us = timeout_us;
            }
            else
            {
                self->rx_pair_elapsed_us += elapsed_us;
            }
        }
    }
}

/* ---- 公开 API ---- */

void canopen_safety_init(struct canopen_safety *self,
                         const struct canopen_safety_config *config)
{
    if (self == NULL || config == NULL)
    {
        return;
    }
    (void)memset(self, 0, sizeof(*self));
    self->config       = *config;
    self->rx_timeout_ms = config->rx_timeout_ms;
    self->safe_state    = true;  /* 初始处于安全状态（STO 激活）。 */
    if (config->tx_data_len > CANOPEN_SRDO_DATA_MAX ||
        config->rx_data_len > CANOPEN_SRDO_DATA_MAX)
    {
        return;
    }
    self->tx_data_len   = config->tx_data_len;
    self->initialized   = true;
}

void canopen_safety_poll(struct canopen_safety *self, uint32_t elapsed_us)
{
    if (self == NULL || !self->initialized)
    {
        return;
    }
    _canopen_safety_poll(self, elapsed_us);
}

void canopen_safety_data_set(struct canopen_safety *self,
                             const uint8_t *data, uint8_t len)
{
    if (self == NULL || data == NULL || !self->initialized ||
        len == 0U || len > CANOPEN_SRDO_DATA_MAX)
    {
        return;
    }
    self->tx_data_len = len;
    (void)memcpy(self->tx_data, data, len);
}

void canopen_safety_sto_activate(struct canopen_safety *self)
{
    if (self == NULL || self->safe_state)
    {
        return;
    }
    self->safe_state = true;
    if (self->config.on_safe_state != NULL)
    {
        self->config.on_safe_state(true);
    }
}

void canopen_safety_sto_deactivate(struct canopen_safety *self)
{
    if (self == NULL || !self->safe_state)
    {
        return;
    }
    self->safe_state = false;
    if (self->config.on_safe_state != NULL)
    {
        self->config.on_safe_state(false);
    }
}

bool canopen_safety_state_get(const struct canopen_safety *self)
{
    if (self == NULL)
    {
        return true;
    }
    return self->safe_state;
}

#else
typedef int _canopen_dummy_304_t;
#endif /* CANOPEN_ENABLE_304 */
