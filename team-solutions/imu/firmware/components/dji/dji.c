/// @file  dji.c
/// @brief DJI 串行协议实现。
#include "dji.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "base.h"

#define DJI_FRAME_CRC_SIZE 2U

#pragma pack(push, 1)

struct dji_frame_prefix_view
{
    uint8_t sof;
    uint16_t version_length;
    uint8_t crc8;
};

struct dji_frame_envelope_view
{
    struct dji_frame_prefix_view prefix;
    uint8_t type_reserved;
};

struct dji_frame_view
{
    struct dji_frame_prefix_view prefix;
    uint8_t type_reserved;
    uint32_t keep;
    uint16_t cmd;
    uint16_t seq;
    uint8_t data[];
};

struct dji_frame_crc_view
{
    uint16_t crc16;
};

#pragma pack(pop)

#define DJI_FRAME_HEADER_SIZE ((uint16_t)sizeof(struct dji_frame_view))

_Static_assert(sizeof(struct dji_frame_prefix_view) == 4U,
               "DJI frame prefix view size mismatch");
_Static_assert(offsetof(struct dji_frame_prefix_view, sof) == 0U,
               "DJI SOF offset mismatch");
_Static_assert(offsetof(struct dji_frame_prefix_view, version_length) == 1U,
               "DJI version/length offset mismatch");
_Static_assert(offsetof(struct dji_frame_prefix_view, crc8) == 3U,
               "DJI CRC8 offset mismatch");
_Static_assert(sizeof(struct dji_frame_envelope_view) == 5U,
               "DJI frame envelope view size mismatch");
_Static_assert(offsetof(struct dji_frame_envelope_view, type_reserved) == 4U,
               "DJI type/reserved envelope offset mismatch");
_Static_assert(sizeof(struct dji_frame_view) == 13U,
               "DJI frame header view size mismatch");
_Static_assert(offsetof(struct dji_frame_view, prefix) == 0U,
               "DJI frame prefix offset mismatch");
_Static_assert(offsetof(struct dji_frame_view, type_reserved) == 4U,
               "DJI type/reserved offset mismatch");
_Static_assert(offsetof(struct dji_frame_view, keep) == 5U,
               "DJI keep offset mismatch");
_Static_assert(offsetof(struct dji_frame_view, cmd) == 9U,
               "DJI command offset mismatch");
_Static_assert(offsetof(struct dji_frame_view, seq) == 11U,
               "DJI sequence offset mismatch");
_Static_assert(offsetof(struct dji_frame_view, data) == 13U,
               "DJI payload offset mismatch");
_Static_assert(sizeof(struct dji_frame_crc_view) == DJI_FRAME_CRC_SIZE,
               "DJI CRC16 view size mismatch");
_Static_assert(offsetof(struct dji_frame_crc_view, crc16) == 0U,
               "DJI CRC16 offset mismatch");
_Static_assert(DJI_BUFFER_SIZE >=
                   (sizeof(struct dji_frame_view) + sizeof(struct dji_frame_crc_view)),
               "DJI_BUFFER_SIZE cannot hold the minimum frame");
_Static_assert(DJI_BUFFER_SIZE <= DJI_FRAME_LENGTH_MAX,
               "DJI_BUFFER_SIZE exceeds the 13-bit wire length field");
_Static_assert((offsetof(struct dji, rx_buffer) % _Alignof(uint32_t)) == 0U,
               "DJI RX buffer alignment mismatch");
_Static_assert((offsetof(struct dji, tx_buffer) % _Alignof(uint32_t)) == 0U,
               "DJI TX buffer alignment mismatch");

/// @brief DJI 帧头字节：第 1 字节含 version[7:5]/length[12:8]，第 2 字节
///        含 length[7:0]，第 3 字节为 CRC8，第 4 字节含 type[7]/reserved[6:0]。
#define DJI_FRAME_VERSION(raw) U16_GET_FIELD((raw), 0U, 3U)
#define DJI_FRAME_LENGTH(raw) U16_GET_FIELD((raw), 3U, 13U)
#define DJI_FRAME_TYPE(raw) U8_GET_FIELD((raw), 0U, 1U)
#define DJI_FRAME_RESERVED(raw) U8_GET_FIELD((raw), 1U, 7U)

/// @brief 计算 DJI 帧头的 CRC-8。
/// @param buffer CRC 输入字节。
/// @param length 需要处理的字节数。
/// @return 计算得到的 8 位 CRC 值。
static uint8_t _dji_crc8(const void *buffer, uint32_t length)
{
    const uint8_t *data = (const uint8_t *)buffer;
    uint8_t crc = 0U;

    while (length-- > 0U)
    {
        crc ^= *data++;
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            crc = (crc & 0x01U) ? (uint8_t)((crc >> 1U) ^ 0x8CU)
                                : (uint8_t)(crc >> 1U);
        }
    }
    return crc;
}

/// @brief 计算 DJI 帧的 CRC-16。
/// @param buffer CRC 输入字节。
/// @param length 需要处理的字节数。
/// @return 计算得到的 16 位 CRC 值。
static uint16_t _dji_crc16(const void *buffer, uint32_t length)
{
    const uint8_t *data = (const uint8_t *)buffer;
    uint16_t crc = 0U;

    while (length-- > 0U)
    {
        crc ^= *data++;
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            crc = (crc & 0x0001U) ? (uint16_t)((crc >> 1U) ^ 0xA001U)
                                  : (uint16_t)(crc >> 1U);
        }
    }
    return crc;
}

/// @brief 丢弃已解析或噪声前缀，同时保留不完整的尾部数据。
/// @param self 协议对象。
/// @param length 需要丢弃的前导字节数。
static void _dji_remove_prefix(dji_t self, uint16_t length)
{
    if (length >= self->index)
    {
        self->index = 0U;
        return;
    }

    self->index = (uint16_t)(self->index - length);
    (void)memmove(self->rx_buffer, &self->rx_buffer[length], self->index);
}

/// @brief 扫描缓冲区中的字节并处理完整有效的帧。
/// @param self 协议对象。
/// @param allow_incomplete_resync 为 true 时，在超时重扫期间丢弃看似合理但不完整的半帧。
static void _dji_analysis(dji_t self, bool allow_incomplete_resync)
{
    uint16_t offset = 0U;

    while (offset < self->index)
    {
        const struct dji_frame_prefix_view *prefix;
        const struct dji_frame_envelope_view *envelope;
        const struct dji_frame_view *frame;
        const struct dji_frame_crc_view *trailer;
        uint16_t raw_version_length;
        uint16_t frame_length;
        uint16_t payload_length;
        uint16_t received_crc;
        uint16_t expected_crc;
        uint8_t raw_type_reserved;
        bool envelope_invalid;

        if ((uint16_t)(self->index - offset) <
            sizeof(struct dji_frame_prefix_view))
        {
            break;
        }

        prefix = (const struct dji_frame_prefix_view *)(const void *)
            &self->rx_buffer[offset];
        if (prefix->sof != DJI_SOFT)
        {
            offset++;
            continue;
        }
        if (prefix->crc8 != _dji_crc8(prefix,
                                      offsetof(struct dji_frame_prefix_view, crc8)))
        {
            offset++;
            continue;
        }

        raw_version_length = prefix->version_length;
        envelope_invalid =
            (DJI_FRAME_VERSION(raw_version_length) != DJI_VERSION);
        frame_length = DJI_FRAME_LENGTH(raw_version_length);
        if ((frame_length < (DJI_FRAME_HEADER_SIZE + DJI_FRAME_CRC_SIZE)) ||
            (frame_length > DJI_BUFFER_SIZE))
        {
            offset++;
            continue;
        }
        if ((uint16_t)(self->index - offset) >=
            sizeof(struct dji_frame_envelope_view))
        {
            envelope = (const struct dji_frame_envelope_view *)(const void *)
                prefix;
            raw_type_reserved = envelope->type_reserved;
            envelope_invalid = envelope_invalid ||
                (DJI_FRAME_TYPE(raw_type_reserved) != 0U) ||
                (DJI_FRAME_RESERVED(raw_type_reserved) != 0U);
        }
        if ((uint32_t)offset + frame_length > self->index)
        {
            if (!allow_incomplete_resync && !envelope_invalid)
            {
                break;
            }
            offset++;
            continue;
        }

        frame = (const struct dji_frame_view *)(const void *)prefix;
        payload_length = (uint16_t)(frame_length - DJI_FRAME_HEADER_SIZE -
                                    DJI_FRAME_CRC_SIZE);
        trailer = (const struct dji_frame_crc_view *)(const void *)
            &frame->data[payload_length];
        received_crc = LE16_TO_CPU(trailer->crc16);
        expected_crc = _dji_crc16(frame, frame_length - DJI_FRAME_CRC_SIZE);
        if (received_crc != expected_crc)
        {
            offset++;
            continue;
        }
        raw_type_reserved = frame->type_reserved;
        if ((DJI_FRAME_VERSION(raw_version_length) != DJI_VERSION) ||
            (DJI_FRAME_TYPE(raw_type_reserved) != 0U) ||
            (DJI_FRAME_RESERVED(raw_type_reserved) != 0U))
        {
            offset = (uint16_t)(offset + frame_length);
            continue;
        }

        {
            struct dji_message message = {0};
            const uint16_t consumed = (uint16_t)(offset + frame_length);

            if (payload_length > 0U)
            {
                (void)memcpy(self->message_buffer, frame->data,
                             payload_length);
            }
            self->keep = LE32_TO_CPU(frame->keep);
            self->cmd = LE16_TO_CPU(frame->cmd);
            self->seq = LE16_TO_CPU(frame->seq);
            self->has_request = true;
            _dji_remove_prefix(self, consumed);
            offset = 0U;

            if (self->config.on_message != NULL)
            {
                message.cmd = self->cmd;
                message.len = payload_length;
                message.data = self->message_buffer;
                self->config.on_message(self, &message);
            }
        }
    }

    if (offset > 0U)
    {
        _dji_remove_prefix(self, offset);
    }
}

error_t dji_init(dji_t self, const struct dji_config *config)
{
    DJI_ASSERT(self != NULL, EINVAL);
    DJI_ASSERT(config != NULL, EINVAL);

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    self->timeout = config->timeout;
    return 0;
}

dji_t dji_create(const struct dji_config *config)
{
    dji_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (dji_t)malloc(sizeof(struct dji));
    if (self == NULL)
    {
        return NULL;
    }
    if (dji_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t dji_delete(dji_t *self)
{
    DJI_ASSERT(self != NULL, EINVAL);
    DJI_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t dji_on_step(dji_t self, uint32_t elapsed_us)
{
    DJI_ASSERT(self != NULL, EINVAL);

    if ((self->timeout_count == 0U) || (elapsed_us == 0U))
    {
        return 0;
    }
    if (elapsed_us < self->timeout_count)
    {
        self->timeout_count -= elapsed_us;
        return 0;
    }

    self->timeout_count = 0U;
    _dji_analysis(self, true);
    self->index = 0U;
    return 0;
}

error_t dji_on_recv(dji_t self, const uint8_t *data, uint32_t len)
{
    DJI_ASSERT(self != NULL, EINVAL);
    DJI_ASSERT((data != NULL) || (len == 0U), EINVAL);

    if (len == 0U)
    {
        return 0;
    }

    while (len > 0U)
    {
        uint32_t space;
        uint32_t copy_length;

        _dji_analysis(self, false);
        if (self->index >= DJI_BUFFER_SIZE)
        {
            _dji_remove_prefix(self, 1U);
        }

        space = DJI_BUFFER_SIZE - self->index;
        copy_length = (len < space) ? len : space;
        (void)memcpy(&self->rx_buffer[self->index], data, copy_length);
        self->index = (uint16_t)(self->index + copy_length);
        data += copy_length;
        len -= copy_length;
        _dji_analysis(self, false);
    }

    self->timeout_count = (self->index > 0U) ? self->timeout : 0U;
    return 0;
}

error_t dji_echo(dji_t self, const void *data, uint32_t len)
{
    struct dji_frame_view *frame;
    struct dji_frame_crc_view *trailer;
    uint16_t raw_version_length = 0U;
    uint16_t total_length;
    uint16_t crc;
    uint8_t raw_type_reserved = 0U;

    DJI_ASSERT(self != NULL, EINVAL);
    DJI_ASSERT((data != NULL) || (len == 0U), EINVAL);

    if (!self->has_request)
    {
        return ENODEV;
    }

    if (self->config.on_send == NULL)
    {
        return ENODEV;
    }
    if (len > (DJI_BUFFER_SIZE - DJI_FRAME_HEADER_SIZE - DJI_FRAME_CRC_SIZE))
    {
        return EINVAL;
    }

    total_length = (uint16_t)(len + DJI_FRAME_HEADER_SIZE + DJI_FRAME_CRC_SIZE);
    (void)memset(self->tx_buffer, 0, total_length);
    frame = (struct dji_frame_view *)(void *)self->tx_buffer;
    frame->prefix.sof = DJI_SOFT;
    U16_SET_FIELD(raw_version_length, 0U, 3U, DJI_VERSION);
    U16_SET_FIELD(raw_version_length, 3U, 13U, total_length);
    frame->prefix.version_length = raw_version_length;
    U8_SET_FIELD(raw_type_reserved, 0U, 1U, 1U);
    frame->type_reserved = raw_type_reserved;
    frame->prefix.crc8 = _dji_crc8(
        frame, offsetof(struct dji_frame_prefix_view, crc8));
    frame->keep = CPU_TO_LE32(self->keep);
    frame->cmd = CPU_TO_LE16(self->cmd);
    frame->seq = CPU_TO_LE16(self->seq);
    if (len > 0U)
    {
        (void)memcpy(frame->data, data, len);
    }
    crc = _dji_crc16(frame, total_length - DJI_FRAME_CRC_SIZE);
    trailer = (struct dji_frame_crc_view *)(void *)&frame->data[len];
    trailer->crc16 = CPU_TO_LE16(crc);
    self->config.on_send(self, (const uint8_t *)(const void *)frame,
                         total_length);
    return 0;
}
