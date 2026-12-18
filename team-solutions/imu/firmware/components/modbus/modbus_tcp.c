/// @file  modbus_tcp.c
/// @brief Modbus TCP 公共工具实现。
#include "modbus_tcp.h"
#include "base.h"

#include <string.h>

error_t modbus_tcp_send(void (*on_send)(const void *, uint32_t),
                        union modbus_tcp_buffer *tx_buffer,
                        uint16_t tid, uint8_t unit_id,
                        const uint8_t *pdu, uint32_t pdu_len)
{
    struct modbus_tcp_mbap_wire *header;

    if ((tx_buffer == NULL) || ((pdu == NULL) && (pdu_len > 0U)))
    {
        return EINVAL;
    }
    if (on_send == NULL)
    {
        return ENODEV;
    }
    if ((pdu_len == 0U) || (pdu_len > MODBUS_TCP_MAX_PDU_SIZE))
    {
        return EINVAL;
    }
    if (pdu_len > (MODBUS_TCP_BUFFER_SIZE - MODBUS_TCP_MBAP_SIZE))
    {
        return EMSGSIZE;
    }

    if (pdu != &tx_buffer->bytes[MODBUS_TCP_MBAP_SIZE])
    {
        (void)memmove(&tx_buffer->bytes[MODBUS_TCP_MBAP_SIZE], pdu, pdu_len);
    }
    header = &tx_buffer->mbap;
    *header = (struct modbus_tcp_mbap_wire){
        .transaction_id = CPU_TO_BE16(tid),
        .protocol_id = CPU_TO_BE16(MODBUS_TCP_PROTOCOL_ID),
        .length = CPU_TO_BE16((uint16_t)(1U + pdu_len)),
        .unit_id = unit_id,
    };
    on_send(tx_buffer->bytes, MODBUS_TCP_MBAP_SIZE + pdu_len);
    return 0;
}

error_t modbus_tcp_recv(union modbus_tcp_buffer *rx_buffer,
                        uint32_t *rx_length, uint32_t rx_size,
                        const void *data, uint32_t len,
                        void (*handler)(const union modbus_tcp_buffer *,
                                        uint32_t, void *),
                        void *ctx)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t remaining = len;

    if (rx_buffer == NULL || rx_length == NULL)
    {
        return EINVAL;
    }
    if ((data == NULL) && (len > 0U))
    {
        return EINVAL;
    }
    if ((rx_size == 0U) || (rx_size > MODBUS_TCP_BUFFER_SIZE))
    {
        return EINVAL;
    }
    if (*rx_length > rx_size)
    {
        *rx_length = 0U;
        return EINVAL;
    }

    while (remaining > 0U)
    {
        uint32_t copy_len;

        if (*rx_length >= rx_size)
        {
            *rx_length = 0U;
            return EMSGSIZE;
        }

        copy_len = remaining;
        if (copy_len > (rx_size - *rx_length))
        {
            copy_len = rx_size - *rx_length;
        }

        if (p != &rx_buffer->bytes[*rx_length])
        {
            (void)memcpy(&rx_buffer->bytes[*rx_length], p, copy_len);
        }
        *rx_length += copy_len;
        p += copy_len;
        remaining -= copy_len;

        while (*rx_length >= MODBUS_TCP_MBAP_SIZE)
        {
            const struct modbus_tcp_mbap_wire *header = &rx_buffer->mbap;
            uint16_t protocol_id;
            uint16_t pdu_length;
            uint32_t total_len;

            protocol_id = BE16_TO_CPU(header->protocol_id);
            pdu_length = BE16_TO_CPU(header->length);

            if (protocol_id != MODBUS_TCP_PROTOCOL_ID)
            {
                *rx_length = 0U;
                return EINVAL;
            }
            if (pdu_length < 2U || pdu_length > (MODBUS_TCP_MAX_PDU_SIZE + 1U))
            {
                *rx_length = 0U;
                return EINVAL;
            }

            total_len = (uint32_t)(MODBUS_TCP_MBAP_SIZE + pdu_length - 1U);
            if (total_len > rx_size)
            {
                *rx_length = 0U;
                return EMSGSIZE;
            }
            if (*rx_length < total_len)
            {
                break;
            }

            if (handler != NULL)
            {
                handler(rx_buffer, total_len, ctx);
            }

            *rx_length -= total_len;
            if (*rx_length > 0U)
            {
                (void)memmove(rx_buffer->bytes,
                              &rx_buffer->bytes[total_len], *rx_length);
            }
        }
    }

    return 0;
}
