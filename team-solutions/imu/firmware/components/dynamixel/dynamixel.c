/// @file  dynamixel.c
/// @brief DYNAMIXEL Protocol 2.0 从机实现。
#include "dynamixel.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "base.h"

#pragma pack(push, 1)
struct dynamixel_request_view
{
    uint8_t id;
    uint16_t length;
    uint8_t instruction;
    uint8_t params[];
};
struct dynamixel_fast_segment_view
{
    uint8_t error;
    uint8_t id;
    uint8_t params[];
};
union _dynamixel_address_data
{
    uint8_t bytes[2];
    uint16_t address;
};
union _dynamixel_access_data
{
    uint8_t bytes[4];
    struct
    {
        uint16_t address;
        uint16_t length;
    } fields;
};
union _dynamixel_bulk_data
{
    uint8_t bytes[5];
    struct
    {
        uint8_t id;
        uint16_t address;
        uint16_t length;
    } fields;
};
union _dynamixel_ping_data
{
    uint8_t bytes[3];
    struct
    {
        uint16_t model;
        uint8_t firmware;
    } fields;
};
#pragma pack(pop)

_Static_assert(sizeof(struct dynamixel_request_view) == 4U,
               "DYNAMIXEL request view size mismatch");
_Static_assert(offsetof(struct dynamixel_request_view, id) == 0U,
               "DYNAMIXEL request ID offset mismatch");
_Static_assert(offsetof(struct dynamixel_request_view, length) == 1U,
               "DYNAMIXEL request length offset mismatch");
_Static_assert(offsetof(struct dynamixel_request_view, instruction) == 3U,
               "DYNAMIXEL request instruction offset mismatch");
_Static_assert(offsetof(struct dynamixel_request_view, params) == 4U,
               "DYNAMIXEL request params offset mismatch");
_Static_assert(sizeof(struct dynamixel_fast_segment_view) == 2U,
               "DYNAMIXEL Fast segment view size mismatch");
_Static_assert(offsetof(struct dynamixel_fast_segment_view, error) == 0U,
               "DYNAMIXEL Fast segment error offset mismatch");
_Static_assert(offsetof(struct dynamixel_fast_segment_view, id) == 1U,
               "DYNAMIXEL Fast segment ID offset mismatch");
_Static_assert(offsetof(struct dynamixel_fast_segment_view, params) == 2U,
               "DYNAMIXEL Fast segment params offset mismatch");
_Static_assert(sizeof(union _dynamixel_address_data) == 2U,
               "DYNAMIXEL address parameter size mismatch");
_Static_assert(offsetof(union _dynamixel_address_data, address) == 0U,
               "DYNAMIXEL address parameter offset mismatch");
_Static_assert(sizeof(union _dynamixel_access_data) == 4U,
               "DYNAMIXEL access parameter size mismatch");
_Static_assert(offsetof(union _dynamixel_access_data, fields.address) == 0U,
               "DYNAMIXEL access address offset mismatch");
_Static_assert(offsetof(union _dynamixel_access_data, fields.length) == 2U,
               "DYNAMIXEL access length offset mismatch");
_Static_assert(sizeof(union _dynamixel_bulk_data) == 5U,
               "DYNAMIXEL bulk member size mismatch");
_Static_assert(offsetof(union _dynamixel_bulk_data, fields.id) == 0U,
               "DYNAMIXEL bulk ID offset mismatch");
_Static_assert(offsetof(union _dynamixel_bulk_data, fields.address) == 1U,
               "DYNAMIXEL bulk address offset mismatch");
_Static_assert(offsetof(union _dynamixel_bulk_data, fields.length) == 3U,
               "DYNAMIXEL bulk length offset mismatch");
_Static_assert(sizeof(union _dynamixel_ping_data) == 3U,
               "DYNAMIXEL Ping data size mismatch");
_Static_assert(offsetof(union _dynamixel_ping_data, fields.model) == 0U,
               "DYNAMIXEL Ping model offset mismatch");
_Static_assert(offsetof(union _dynamixel_ping_data, fields.firmware) == 2U,
               "DYNAMIXEL Ping firmware offset mismatch");

enum
{
    DYNAMIXEL_LENGTH_MIN = offsetof(struct dynamixel_frame_view, params) -
        DYNAMIXEL_PREFIX_SIZE + DYNAMIXEL_FRAME_CRC_SIZE,
    DYNAMIXEL_STATUS_MIN_LENGTH = offsetof(struct dynamixel_status_view, params) -
        DYNAMIXEL_PREFIX_SIZE + DYNAMIXEL_FRAME_CRC_SIZE
};

#define DYNAMIXEL_STUFF_BYTE 0xFDU

static const uint8_t _dynamixel_header[DYNAMIXEL_HEADER_SIZE] = {
    0xFFU, 0xFFU, 0xFDU, 0x00U
};

_Static_assert(DYNAMIXEL_BUFFER_SIZE >=
                   (DYNAMIXEL_PREFIX_SIZE + DYNAMIXEL_STATUS_MIN_LENGTH),
               "DYNAMIXEL_BUFFER_SIZE cannot hold the minimum status packet");
_Static_assert((offsetof(struct dynamixel, rx_buffer) % _Alignof(uint32_t)) == 0U,
               "DYNAMIXEL RX buffer alignment mismatch");
_Static_assert((offsetof(struct dynamixel, tx_buffer) % _Alignof(uint32_t)) == 0U,
               "DYNAMIXEL TX buffer alignment mismatch");

enum
{
    DYNAMIXEL_PING_WIRE_BYTES = sizeof(struct dynamixel_status_view) +
        sizeof(union _dynamixel_ping_data) + DYNAMIXEL_FRAME_CRC_SIZE,
    DYNAMIXEL_PING_WIRE_BITS = DYNAMIXEL_PING_WIRE_BYTES * 10U
};

/* Fast 聚合帧布局：每个成员分段为 error + ID + data + CRC，
   第一个分段还额外携带帧前缀和指令。 */
enum
{
    DYNAMIXEL_FAST_SEGMENT_OVERHEAD = sizeof(struct dynamixel_fast_segment_view) +
        DYNAMIXEL_FRAME_CRC_SIZE,
    DYNAMIXEL_FAST_FIRST_OVERHEAD = DYNAMIXEL_FAST_SEGMENT_OVERHEAD +
        DYNAMIXEL_PREFIX_SIZE + 1U
};

/* 以能装进 RX 缓冲区的最小请求条目为界，限制本地成员列表的长度。
   对于小到装不下任何组请求的配置，仍保留一个数组元素。 */
enum
{
    DYNAMIXEL_REQUEST_OVERHEAD = sizeof(struct dynamixel_frame_view) +
        DYNAMIXEL_FRAME_CRC_SIZE,
    DYNAMIXEL_BULK_READ_CAPACITY = MIN(DYNAMIXEL_ID_MAX + 1U,
        MAX(1U, (DYNAMIXEL_BUFFER_SIZE - DYNAMIXEL_REQUEST_OVERHEAD) /
                 sizeof(union _dynamixel_bulk_data))),
    DYNAMIXEL_SYNC_WRITE_CAPACITY =
        (DYNAMIXEL_BUFFER_SIZE > DYNAMIXEL_REQUEST_OVERHEAD + sizeof(union _dynamixel_access_data))
        ? MIN(DYNAMIXEL_ID_MAX + 1U, MAX(1U,
              (DYNAMIXEL_BUFFER_SIZE - DYNAMIXEL_REQUEST_OVERHEAD -
               sizeof(union _dynamixel_access_data)) >> 1U)) : 1U,
    DYNAMIXEL_BULK_WRITE_CAPACITY = MIN(DYNAMIXEL_ID_MAX + 1U,
        MAX(1U, (DYNAMIXEL_BUFFER_SIZE - DYNAMIXEL_REQUEST_OVERHEAD) /
                 (sizeof(union _dynamixel_bulk_data) + 1U)))
};

/* 调用内解码后的请求；绝不暴露给应用。 */
struct _dynamixel_request
{
    uint8_t id;
    dynamixel_instruction_t instruction;
    uint16_t len;
    const uint8_t *data;
};

/* 普通包与 Fast 分段共用的 CRC。 */

/* 高位在前的 CRC-16 多项式 0x8005。 */
static const uint16_t _dynamixel_crc_table[256] = {
    0x0000U, 0x8005U, 0x800FU, 0x000AU, 0x801BU, 0x001EU, 0x0014U, 0x8011U,
    0x8033U, 0x0036U, 0x003CU, 0x8039U, 0x0028U, 0x802DU, 0x8027U, 0x0022U,
    0x8063U, 0x0066U, 0x006CU, 0x8069U, 0x0078U, 0x807DU, 0x8077U, 0x0072U,
    0x0050U, 0x8055U, 0x805FU, 0x005AU, 0x804BU, 0x004EU, 0x0044U, 0x8041U,
    0x80C3U, 0x00C6U, 0x00CCU, 0x80C9U, 0x00D8U, 0x80DDU, 0x80D7U, 0x00D2U,
    0x00F0U, 0x80F5U, 0x80FFU, 0x00FAU, 0x80EBU, 0x00EEU, 0x00E4U, 0x80E1U,
    0x00A0U, 0x80A5U, 0x80AFU, 0x00AAU, 0x80BBU, 0x00BEU, 0x00B4U, 0x80B1U,
    0x8093U, 0x0096U, 0x009CU, 0x8099U, 0x0088U, 0x808DU, 0x8087U, 0x0082U,
    0x8183U, 0x0186U, 0x018CU, 0x8189U, 0x0198U, 0x819DU, 0x8197U, 0x0192U,
    0x01B0U, 0x81B5U, 0x81BFU, 0x01BAU, 0x81ABU, 0x01AEU, 0x01A4U, 0x81A1U,
    0x01E0U, 0x81E5U, 0x81EFU, 0x01EAU, 0x81FBU, 0x01FEU, 0x01F4U, 0x81F1U,
    0x81D3U, 0x01D6U, 0x01DCU, 0x81D9U, 0x01C8U, 0x81CDU, 0x81C7U, 0x01C2U,
    0x0140U, 0x8145U, 0x814FU, 0x014AU, 0x815BU, 0x015EU, 0x0154U, 0x8151U,
    0x8173U, 0x0176U, 0x017CU, 0x8179U, 0x0168U, 0x816DU, 0x8167U, 0x0162U,
    0x8123U, 0x0126U, 0x012CU, 0x8129U, 0x0138U, 0x813DU, 0x8137U, 0x0132U,
    0x0110U, 0x8115U, 0x811FU, 0x011AU, 0x810BU, 0x010EU, 0x0104U, 0x8101U,
    0x8303U, 0x0306U, 0x030CU, 0x8309U, 0x0318U, 0x831DU, 0x8317U, 0x0312U,
    0x0330U, 0x8335U, 0x833FU, 0x033AU, 0x832BU, 0x032EU, 0x0324U, 0x8321U,
    0x0360U, 0x8365U, 0x836FU, 0x036AU, 0x837BU, 0x037EU, 0x0374U, 0x8371U,
    0x8353U, 0x0356U, 0x035CU, 0x8359U, 0x0348U, 0x834DU, 0x8347U, 0x0342U,
    0x03C0U, 0x83C5U, 0x83CFU, 0x03CAU, 0x83DBU, 0x03DEU, 0x03D4U, 0x83D1U,
    0x83F3U, 0x03F6U, 0x03FCU, 0x83F9U, 0x03E8U, 0x83EDU, 0x83E7U, 0x03E2U,
    0x83A3U, 0x03A6U, 0x03ACU, 0x83A9U, 0x03B8U, 0x83BDU, 0x83B7U, 0x03B2U,
    0x0390U, 0x8395U, 0x839FU, 0x039AU, 0x838BU, 0x038EU, 0x0384U, 0x8381U,
    0x0280U, 0x8285U, 0x828FU, 0x028AU, 0x829BU, 0x029EU, 0x0294U, 0x8291U,
    0x82B3U, 0x02B6U, 0x02BCU, 0x82B9U, 0x02A8U, 0x82ADU, 0x82A7U, 0x02A2U,
    0x82E3U, 0x02E6U, 0x02ECU, 0x82E9U, 0x02F8U, 0x82FDU, 0x82F7U, 0x02F2U,
    0x02D0U, 0x82D5U, 0x82DFU, 0x02DAU, 0x82CBU, 0x02CEU, 0x02C4U, 0x82C1U,
    0x8243U, 0x0246U, 0x024CU, 0x8249U, 0x0258U, 0x825DU, 0x8257U, 0x0252U,
    0x0270U, 0x8275U, 0x827FU, 0x027AU, 0x826BU, 0x026EU, 0x0264U, 0x8261U,
    0x0220U, 0x8225U, 0x822FU, 0x022AU, 0x823BU, 0x023EU, 0x0234U, 0x8231U,
    0x8213U, 0x0216U, 0x021CU, 0x8219U, 0x0208U, 0x820DU, 0x8207U, 0x0202U,
};

/* 各受支持波特率选择对应的总线速率（比特每秒），
   禁用选项排在最后，且不表示速率。 */
static const uint32_t _dynamixel_baud_bps[DYNAMIXEL_BAUD_RATE_COUNT + 1U] = {
    9600U, 57600U, 115200U, 1000000U, 2000000U, 3000000U, 4000000U, 4500000U, 0U
};

/* 各受支持速率下一个 14 字节 Ping Status 帧的线时间，单位微秒：
   该帧占用 140 个位时间，因此取值为 ceil(140 * 1e6 / baud)。
   该表免除了每次应答的除法运算。
   禁用选项没有时隙宽度。 */
static const uint32_t _dynamixel_baud_wire_us[DYNAMIXEL_BAUD_RATE_COUNT + 1U] = {
    14584U, 2431U, 1216U, 140U, 70U, 47U, 35U, 32U, 0U
};

/// @brief 计算 DYNAMIXEL 包的 CRC-16（多项式 0x8005，高位在前，初值为零）。
/// @param crc [in] 累积的 CRC；传入零表示开始一个新包。
/// @param buffer [in] 参与 CRC 计算的输入字节。
/// @param length [in] 需要处理的字节数。
/// @return 计算得到的 16 位 CRC 值。
static uint16_t _dynamixel_crc16_update(uint16_t crc, const void *buffer, uint32_t length)
{
    const uint8_t *data = (const uint8_t *)buffer;

    while (length-- > 0U)
    {
        const uint8_t index = (uint8_t)((crc >> 8U) ^ *data++);
        crc = (uint16_t)((crc << 8U) ^ _dynamixel_crc_table[index]);
    }
    return crc;
}

#define _dynamixel_crc16(buffer, length) _dynamixel_crc16_update(0U, (buffer), (length))

/// @brief 把设备 ID 映射为它的广播 Ping 时隙序号，其中 ID 0 排在最后。
/// @param id [in] 0..DYNAMIXEL_ID_MAX 范围内的设备 ID。
/// @return 时隙序号：ID 0 映射为 DYNAMIXEL_ID_MAX，其余 ID 映射为 ID - 1。
static uint32_t _dynamixel_ping_slot_of(uint8_t id)
{
    return (id == 0U) ? DYNAMIXEL_ID_MAX : (uint32_t)id - 1U;
}

/// @brief 计算广播 Ping 应答时隙之间的最小间隔。
/// @param self [in] 协议对象，其配置的波特率决定线时间下限。
/// @return 基于波特率的广播调度被禁用时返回零；否则返回配置的保护间隔
///         与该波特率下固定 Ping Status 线时间两者中的较大值，单位微秒。
static uint32_t _dynamixel_ping_slot_us(const struct dynamixel *self)
{
    const uint32_t wire_us = _dynamixel_baud_wire_us[self->config.baud];
    if (wire_us == 0U)
    {
        return 0U;
    }
    return (wire_us > (uint32_t)DYNAMIXEL_GUARD_US) ? wire_us : (uint32_t)DYNAMIXEL_GUARD_US;
}

/// @brief 计算有上限的广播 Ping 延迟，且不会使定时器溢出。
/// @param base_us [in] 已按配置上限截断的 Return Delay Time。
/// @param slot_count [in] 基准延迟之后的 Ping 时隙数量。
/// @param slot_us [in] 单个 Ping 时隙的间隔，单位微秒。
/// @return 截断后的延迟，单位微秒。
static uint32_t _dynamixel_ping_delay_us(uint32_t base_us, uint32_t slot_count,
                                         uint32_t slot_us)
{
    if (slot_count == 0U)
    {
        return base_us;
    }

    /* 时隙跨度以 64 位比较，因为较宽的时隙乘以完整 ID 范围会超出 32 位；
       上限保证结果仍能存放在 32 位之内。 */
    const uint64_t span_us = (uint64_t)slot_count * (uint64_t)slot_us;

    if (span_us > (uint64_t)(DYNAMIXEL_BACKOFF_MAX_US - base_us))
    {
        return DYNAMIXEL_BACKOFF_MAX_US;
    }
    return base_us + (uint32_t)span_us;
}

/* 普通包与 Fast 分片共用的调度器。 */

/// @brief 立即发送普通的零延迟应答，或把它暂存到共用的应答定时器中。
/// @param self [in,out] 实例，其 tx_buffer 中已有校验过的应答，且设置了发送钩子。
/// @param length [in] 完整包或 Fast 分片的长度，单位字节。
/// @param delay_us [in] 由应答路径选定的应答延迟，单位微秒。
/// @param broadcast [in] 该应答是否可被广播前驱帧重新锚定。
static void _dynamixel_schedule_reply(dynamixel_t self, uint32_t length,
                                       uint32_t delay_us, bool broadcast)
{
    const bool ordered_group = broadcast &&
        (self->member_index != DYNAMIXEL_NOT_A_MEMBER);

    if (!self->fast_active && !ordered_group && (delay_us == 0U))
    {
        self->config.on_send(self->tx_buffer, length);
        return;
    }

    self->pending_length = length;
    self->pending_us = delay_us;
    self->pending_broadcast = broadcast;
    self->pending = true;
}

/// @brief 把待定的广播回退重新锚定到刚听到的应答末尾。
/// @param self [in,out] 协议对象。
/// @param heard_id [in] 刚收到的完整外部 Status 帧的设备 ID。
/// @note 有序组应答只在下一个列出的前驱到达之后才放行；
///       Ping 应答会跳过更早的 ID 时隙，并在听到的应答之后等待。
static void _dynamixel_backoff_rechain(dynamixel_t self, uint8_t heard_id)
{
    uint32_t delay_us;

    if (self->member_index != DYNAMIXEL_NOT_A_MEMBER)
    {
        if ((self->broadcast_next_index >= self->member_index) ||
            (self->broadcast_member_ids[self->broadcast_next_index] != heard_id))
        {
            return;
        }

        self->broadcast_next_index++;
        self->pending_us = 0U;
        return;
    }

    /* 广播 Ping 保持按 ID 排序、感知波特率的时隙调度。 */
    {
        const uint32_t return_delay_us = self->broadcast_base_us;
        const uint32_t slot_us = _dynamixel_ping_slot_us(self);
        const uint32_t own_slot = _dynamixel_ping_slot_of(self->config.id);
        const uint32_t heard_slot = _dynamixel_ping_slot_of(heard_id);

        if ((slot_us == 0U) || (heard_slot >= own_slot) ||
            (heard_slot < self->broadcast_next_index))
        {
            return;
        }
        self->broadcast_next_index = (uint8_t)(heard_slot + 1U);
        delay_us = _dynamixel_ping_delay_us(return_delay_us,
                                             own_slot - heard_slot - 1U,
                                             slot_us);
    }

    self->pending_us = delay_us;

}

/// @brief 推进共用的应答定时器，并在延迟与前驱门控都允许时发出应答。
/// @param self [in,out] 协议对象。
/// @param elapsed_us [in] 距离上一次调用以来流逝的微秒数。
static void _dynamixel_pending_step(dynamixel_t self, uint32_t elapsed_us)
{
    if (!self->pending)
    {
        return;
    }

    const bool ordered_group = self->pending_broadcast &&
        (self->member_index != DYNAMIXEL_NOT_A_MEMBER);
    if (ordered_group && (self->broadcast_next_index < self->member_index))
    {
        return;
    }
    if (self->fast_active && self->fast_waiting)
    {
        return;
    }
    /* 残缺的广播 Status 包必须在下一个 Ping 时隙之前完成。 */
    if (self->pending_broadcast && !ordered_group &&
        ((self->index > 0U) || (self->rx_skip > 0U)))
    {
        return;
    }
    if (elapsed_us < self->pending_us)
    {
        self->pending_us -= elapsed_us;
        return;
    }

    self->pending = false;
    self->pending_us = 0U;
    self->pending_broadcast = false;
    if (self->fast_active)
    {
        self->fast_remaining = (uint32_t)self->fast_total_length + DYNAMIXEL_PREFIX_SIZE -
            self->fast_rx_count - self->pending_length;
        self->fast_receiving = false;
        if (self->fast_remaining == 0U)
        {
            self->fast_active = false;
        }
    }
    if (self->config.on_send != NULL)
    {
        self->config.on_send(self->tx_buffer, self->pending_length);
    }
}

/* 应答构造：普通包与 Fast 分片。 */

/// @brief 构造一个普通 Status 包并提交给共用调度器。
/// @param self [in,out] 已接受的请求，此前没有暂存过应答。
/// @param error [in] 原始协议错误字节。
/// @param data [in] 本次调用期间借用的 Status 参数；仅当 len 为零时才允许为 NULL。
/// @param len [in] 参数长度，单位字节。
/// @param delay_us [in] 由所属操作选定的应答延迟，单位微秒。
/// @return 提交成功返回零；没有发送端返回 ENODEV；原始包或填充后的包
///         超出缓冲区或线上 Length 时返回 EINVAL。
/// @note 步骤：预先核算长度并统计字节填充个数，写入 Status 头部，
///       放置参数（直接拷贝或逆向插入），然后追加 CRC，
///       最后把包交给共用调度器。
static error_t _dynamixel_status_reply(dynamixel_t self, uint8_t error,
                                        const void *data, uint16_t len, uint32_t delay_us)
{
    const uint8_t *params = (const uint8_t *)data;
    uint32_t stuff_count = 0U;
    uint32_t total_length;
    uint16_t crc;
    uint8_t a = DYNAMIXEL_INST_STATUS;
    uint8_t b = error;
    struct dynamixel_status_view *status =
        (struct dynamixel_status_view *)(void *)self->tx_buffer;

    if (self->config.on_send == NULL)
    {
        return ENODEV;
    }
    if ((uint32_t)len + sizeof(struct dynamixel_status_view) +
            DYNAMIXEL_FRAME_CRC_SIZE > DYNAMIXEL_BUFFER_SIZE)
    {
        return EINVAL;
    }
    /* 写入之前先做预估：所有 16 位 API 长度都保持宽类型，直到确认
       完整的填充后线长度同时满足两个上限。 */
    for (uint32_t i = 0U; i < len; i++)
    {
        const uint8_t c = params[i];
        if ((a == 0xFFU) && (b == 0xFFU) && (c == DYNAMIXEL_STUFF_BYTE))
        {
            stuff_count++;
        }
        a = b;
        b = c;
    }
    total_length = (uint32_t)len + sizeof(struct dynamixel_status_view) +
                   DYNAMIXEL_FRAME_CRC_SIZE + stuff_count;
    if ((total_length > DYNAMIXEL_BUFFER_SIZE) ||
        (total_length - DYNAMIXEL_PREFIX_SIZE > UINT16_MAX))
    {
        return EINVAL;
    }
    (void)memcpy(status->prefix.header, _dynamixel_header,
                 sizeof(_dynamixel_header));
    status->prefix.id = self->config.id;
    status->prefix.length = CPU_TO_LE16((uint16_t)(total_length - DYNAMIXEL_PREFIX_SIZE));
    status->instruction = DYNAMIXEL_INST_STATUS;
    status->error = error;
    if (stuff_count == 0U)
    {
        /* 回调可能已经把负载直接写进了参数区；
           只有源数据位于别处时才拷贝。 */
        if ((len != 0U) && (params != status->params))
        {
            (void)memcpy(status->params, params, len);
        }
    }
    else
    {
        /* 字节填充在每段 FF FF FD 之后插入一个 0xFD；每次插入只取决于
           前面两个源字节。自尾向首改写可让目标游标始终领先源游标，
           因此即使 params 与 tx_buffer 的数据区重叠，
           未读字节也不会丢失。 */
        uint32_t src = len;
        uint32_t dst = len + stuff_count;

        while (src > 0U)
        {
            src--;
            const uint8_t c = params[src];
            const uint8_t prev1 = (src >= 1U) ? params[src - 1U] : error;
            const uint8_t prev2 = (src >= 2U) ? params[src - 2U]
                                              : ((src == 1U) ? error : DYNAMIXEL_INST_STATUS);
            if ((prev2 == 0xFFU) && (prev1 == 0xFFU) && (c == DYNAMIXEL_STUFF_BYTE))
            {
                status->params[dst - 1U] = DYNAMIXEL_STUFF_BYTE;
                dst--;
            }
            status->params[dst - 1U] = c;
            dst--;
        }
    }
    crc = _dynamixel_crc16(self->tx_buffer,
                           total_length - DYNAMIXEL_FRAME_CRC_SIZE);
    {
        const uint16_t wire_crc = CPU_TO_LE16(crc);
        (void)memcpy(&self->tx_buffer[total_length - DYNAMIXEL_FRAME_CRC_SIZE],
                     &wire_crc, DYNAMIXEL_FRAME_CRC_SIZE);
    }

    _dynamixel_schedule_reply(self, total_length, delay_us, self->id == DYNAMIXEL_BROADCAST_ID);
    return 0;
}

/// @brief 在 Fast Read 聚合帧中暂存本成员未填充的片段。
/// @param self [in,out] 活动的 Fast 请求，容量已校验且回调数据已写入 TX 分段；
///        没有待定应答。协议错误会丢弃回调数据。
/// @param error [in] 原始协议错误字节，含可能存在的 alert 位。
/// @param delay_us [in] 由读操作选定的应答延迟，单位微秒。
/// @return 暂存成功返回零；没有发送回调时返回 ENODEV。
/// @note 步骤：为第一个成员写入聚合前缀，填写分段头部，
///       发生协议错误时清零数据区，
///       未等待前驱时再追加累计 CRC。
static error_t _dynamixel_fast_reply(dynamixel_t self, uint8_t error, uint32_t delay_us)
{
    if (self->config.on_send == NULL)
    {
        return ENODEV;
    }
    const uint32_t prefix_length = (self->member_index == 0U)
        ? sizeof(struct dynamixel_frame_view) : 0U;
    const uint16_t member_length = self->fast_lengths[self->member_index];
    const uint32_t body_length = prefix_length + sizeof(struct dynamixel_fast_segment_view) +
        (uint32_t)member_length;
    const uint32_t wire_length = body_length + DYNAMIXEL_FRAME_CRC_SIZE;

    if (prefix_length > 0U)
    {
        struct dynamixel_frame_view prefix = {
            .prefix = {
                .id = DYNAMIXEL_BROADCAST_ID,
                .length = CPU_TO_LE16(self->fast_total_length)
            },
            .instruction = DYNAMIXEL_INST_STATUS
        };
        (void)memcpy(prefix.prefix.header, _dynamixel_header,
                     sizeof(_dynamixel_header));
        (void)memcpy(self->tx_buffer, &prefix, sizeof(prefix));
    }
    struct dynamixel_fast_segment_view *segment =
        (struct dynamixel_fast_segment_view *)(void *)&self->tx_buffer[prefix_length];
    segment->error = error;
    segment->id = self->config.id;
    if (U8_GET_FIELD(error, 1U, 7U) != 0U)
    {
        (void)memset(segment->params, 0, member_length);
    }
    if (!self->fast_waiting)
    {
        const uint16_t wire_crc = CPU_TO_LE16(_dynamixel_crc16_update(
            self->fast_crc, self->tx_buffer, body_length));
        (void)memcpy(&self->tx_buffer[body_length], &wire_crc,
                     DYNAMIXEL_FRAME_CRC_SIZE);
    }
    _dynamixel_schedule_reply(self, wire_length, delay_us, false);
    return 0;
}

/* Fast 流的校验与恢复。 */

/// @brief 中止一条 Fast Read 链，不发出孤立分片。
/// @param self [in,out] 协议对象，其活动链被放弃。
static void _dynamixel_fast_abort(dynamixel_t self)
{
    self->fast_active = false;
    self->fast_waiting = false;
    self->fast_receiving = false;
    self->fast_rx_count = 0U;
    self->fast_remaining = 0U;
    self->fast_segment_index = 0U;
    self->fast_segment_offset = 0U;
    self->fast_crc = 0U;
    self->fast_received_crc = 0U;
    self->pending = false;
    self->pending_broadcast = false;
    self->pending_length = 0U;
    self->pending_us = 0U;
    self->timeout_us = 0U;
}

/// @brief 流式接收并校验一条 Fast Read 聚合帧中属于前驱的部分。
/// @param self [in,out] 存在活动 Fast 请求且已捕获成员列表的对象。
/// @param data [in] 仅在本次调用期间借用的连续聚合字节；
///        首次调用从其 8 字节前缀开始，后续调用接着继续。
/// @param len [in] 本片段中可用的聚合字节数。
/// @return 消耗到前驱边界或首个无效片段为止的字节数。
///         未消耗的字节仍归调用方的流解析器所有。
/// @note 循环阶段：先比对 8 字节聚合前缀，
///       然后每次迭代走完一个前驱分段：头部 ID、
///       数据区间以及末尾的累计 CRC；
///       循环在紧邻本地成员之前的那个分段校验通过后立即结束。
static uint32_t _dynamixel_fast_recv(dynamixel_t self, const uint8_t *data,
                                    uint32_t len)
{
    uint32_t consumed = 0U;

    while ((consumed < len) && self->fast_active && self->fast_waiting)
    {
        if (self->fast_rx_count < sizeof(struct dynamixel_frame_view))
        {
            struct dynamixel_frame_view expected = {
                .prefix = {
                    .id = DYNAMIXEL_BROADCAST_ID,
                    .length = CPU_TO_LE16(self->fast_total_length)
                },
                .instruction = DYNAMIXEL_INST_STATUS
            };
            (void)memcpy(expected.prefix.header, _dynamixel_header,
                         sizeof(_dynamixel_header));
            const uint8_t *expected_bytes = (const uint8_t *)(const void *)&expected;
            const uint32_t available = len - consumed;
            const uint32_t remaining = sizeof(struct dynamixel_frame_view) - self->fast_rx_count;
            const uint32_t take = (available < remaining) ? available : remaining;

            if (memcmp(&data[consumed], &expected_bytes[self->fast_rx_count], take) != 0)
            {
                consumed += take;
                self->rx_skip = (uint32_t)self->fast_total_length + DYNAMIXEL_PREFIX_SIZE -
                    self->fast_rx_count - take;
                _dynamixel_fast_abort(self);
                return consumed;
            }
            self->fast_crc = _dynamixel_crc16_update(self->fast_crc, &data[consumed], take);
            self->fast_rx_count += take;
            consumed += take;
            continue;
        }

        {
            const uint32_t data_end =
                (uint32_t)self->fast_lengths[self->fast_segment_index] +
                sizeof(struct dynamixel_fast_segment_view);
            const uint32_t segment_offset = self->fast_segment_offset;

            if (segment_offset < offsetof(struct dynamixel_fast_segment_view, params))
            {
                const uint8_t byte = data[consumed++];
                if ((segment_offset == offsetof(struct dynamixel_fast_segment_view, id)) &&
                    (byte != self->broadcast_member_ids[self->fast_segment_index]))
                {
                    self->rx_skip = (uint32_t)self->fast_total_length + DYNAMIXEL_PREFIX_SIZE -
                        self->fast_rx_count - 1U;
                    _dynamixel_fast_abort(self);
                    return consumed;
                }
                self->fast_crc = _dynamixel_crc16_update(self->fast_crc, &byte, 1U);
                self->fast_segment_offset++;
                self->fast_rx_count++;
                continue;
            }

            if (segment_offset < data_end)
            {
                const uint32_t available = len - consumed;
                const uint32_t remaining = data_end - segment_offset;
                const uint32_t take = (available < remaining) ? available : remaining;

                self->fast_crc = _dynamixel_crc16_update(self->fast_crc,
                                                        &data[consumed], take);
                self->fast_segment_offset += take;
                self->fast_rx_count += take;
                consumed += take;
                continue;
            }

            {
                uint8_t *crc_bytes = (uint8_t *)(void *)&self->fast_received_crc;

                crc_bytes[segment_offset - data_end] = data[consumed++];
                self->fast_segment_offset++;
                self->fast_rx_count++;
                if (self->fast_segment_offset < data_end + DYNAMIXEL_FRAME_CRC_SIZE)
                {
                    continue;
                }
                if (LE16_TO_CPU(self->fast_received_crc) != self->fast_crc)
                {
                    self->rx_skip = (uint32_t)self->fast_total_length + DYNAMIXEL_PREFIX_SIZE -
                        self->fast_rx_count;
                    _dynamixel_fast_abort(self);
                    return consumed;
                }

                /* 下一个累计 CRC 会把线上这个已校验的 CRC 也算进去。 */
                self->fast_crc = _dynamixel_crc16_update(self->fast_crc, crc_bytes,
                                                         DYNAMIXEL_FRAME_CRC_SIZE);
                self->fast_segment_index++;
                self->fast_segment_offset = 0U;
                if (self->fast_segment_index != self->member_index)
                {
                    continue;
                }

                self->fast_waiting = false;
                self->fast_receiving = false;
                self->timeout_us = 0U;
                if (self->pending)
                {
                    const uint32_t body_length = self->pending_length -
                        DYNAMIXEL_FRAME_CRC_SIZE;
                    const uint16_t wire_crc = CPU_TO_LE16(_dynamixel_crc16_update(
                        self->fast_crc, self->tx_buffer, body_length));
                    (void)memcpy(&self->tx_buffer[body_length], &wire_crc,
                                 DYNAMIXEL_FRAME_CRC_SIZE);
                    /* 调度器给这个靠后的成员分配了零延迟。
                       校验前驱只是打开发送门控。 */
                }
                return consumed;
            }
        }
    }

    if (self->fast_active && self->fast_waiting && (consumed > 0U))
    {
        self->timeout_us = self->config.timeout;
    }
    return consumed;
}

/* 请求接收与各指令专用的处理函数。 */

/// @brief 在任何应答或应用回调之前提交一个已完整校验的请求。
/// @param self [in,out] 实例，其先前的请求和待定应答被替换。
/// @param message [in] 仅在本次调用期间借用的、已校验的请求。
/// @param member_index [in] 本地组内位置；普通请求为 DYNAMIXEL_NOT_A_MEMBER。
/// @param members [in] 本次调用期间借用的有序成员 ID；count 为零时为 NULL。
/// @param count [in] 已校验的成员 ID 数量。
static void _dynamixel_accept_request(dynamixel_t self,
                                      const struct _dynamixel_request *message,
                                      uint8_t member_index, const uint8_t *members, uint8_t count)
{
    self->id = message->id;
    self->instruction = (uint8_t)message->instruction;
    self->member_index = member_index;
    self->broadcast_next_index = 0U;
    if (count > 0U)
    {
        (void)memcpy(self->broadcast_member_ids, members, count);
    }
    self->pending = false;
    self->pending_us = 0U;
    self->pending_broadcast = false;
    self->fast_active = false;
    self->fast_receiving = false;
    self->fast_waiting = false;
    self->fast_remaining = 0U;
}

/// @brief 获取控制表数据，并自动暂存一个普通应答或 Fast 应答。
/// @param self [in,out] 实例，其请求已被完整接受，并可能带有 Fast 状态。
/// @param address [in] 本地字节地址，采用 CPU 字节序。
/// @param length [in] 请求的字节数；Fast 分段容量已校验。
static void _dynamixel_read(dynamixel_t self, uint16_t address, uint16_t length)
{
    if (self->config.on_read == NULL)
    {
        if (self->fast_active)
        {
            _dynamixel_fast_abort(self);
        }
        return;
    }

    uint32_t delay_us = self->config.return_delay_us;
    /* 普通应答直接把参数写入 TX 参数区，
       这样 _dynamixel_status_reply 就能就地完成字节填充；
       Fast 分段使用自己不做填充的区域。 */
    uint8_t *data = &self->tx_buffer[sizeof(struct dynamixel_status_view)];
    if (self->fast_active)
    {
        /* Fast 数据不做填充，因此回调可以填写最终的 TX 分段。 */
        const bool first = self->member_index == 0U;
        const uint32_t prefix_length = first ? sizeof(struct dynamixel_frame_view) : 0U;
        data = &self->tx_buffer[prefix_length +
                                 offsetof(struct dynamixel_fast_segment_view, params)];
        delay_us = first ? self->config.return_delay_us : 0U;
    }
    else if (self->id == DYNAMIXEL_BROADCAST_ID)
    {
        /* 组应答遵循请求列表：只有第一个成员使用 Return Delay Time，
           靠后的成员等待各自的前驱。 */
        delay_us = (self->member_index == 0U) ? self->config.return_delay_us : 0U;
    }
    if (!self->fast_active &&
        ((uint32_t)length + sizeof(struct dynamixel_status_view) +
        DYNAMIXEL_FRAME_CRC_SIZE > DYNAMIXEL_BUFFER_SIZE))
    {
        (void)_dynamixel_status_reply(self, DYNAMIXEL_ERROR_DATA_LIMIT, NULL, 0U, delay_us);
        return;
    }

    const struct dynamixel_read request = {
        .addr = address,
        .data = data,
        .length = length,
    };
    const error_t result = self->config.on_read(self, &request);
    if ((result < 0) || (result > UINT8_MAX))
    {
        if (self->fast_active)
        {
            _dynamixel_fast_abort(self);
        }
        return;
    }
    const uint8_t error = (uint8_t)result;
    if (self->fast_active)
    {
        if (_dynamixel_fast_reply(self, error, delay_us) != 0)
        {
            _dynamixel_fast_abort(self);
        }
        return;
    }
    const uint16_t data_length = (U8_GET_FIELD(error, 1U, 7U) == 0U) ? length : 0U;
    if (_dynamixel_status_reply(self, error, data, data_length, delay_us) == EINVAL)
    {
        (void)_dynamixel_status_reply(self, DYNAMIXEL_ERROR_DATA_LIMIT, NULL, 0U, delay_us);
    }
}

/// @brief 执行或登记已校验的写入字节，并自动对单播作出确认。
/// @param self [in,out] 实例，其普通或组请求已被完整接受。
/// @param address [in] 本地字节地址，采用 CPU 字节序。
/// @param data [in] 纯写入负载，仅在同步回调期间借用。
/// @param length [in] 已校验的非零负载字节数。
static void _dynamixel_write(dynamixel_t self, uint16_t address,
                              const void *data, uint16_t length)
{
    if (self->config.on_write == NULL)
    {
        return;
    }
    const struct dynamixel_write request = {
        .addr = address,
        .data = data,
        .length = length,
        .reg = self->instruction == DYNAMIXEL_INST_REG_WRITE
    };
    const error_t result = self->config.on_write(self, &request);
    if ((self->id == DYNAMIXEL_BROADCAST_ID) || (result < 0) || (result > UINT8_MAX))
    {
        return;
    }
    (void)_dynamixel_status_reply(self, (uint8_t)result, NULL, 0U, self->config.return_delay_us);
}

/// @brief 在存好有序成员长度之后，启动一次已校验的 Fast 读。
/// @param self [in,out] 实例，其请求标识、成员 ID 和长度均已提交。
/// @param total_length [in] 已校验的聚合 Length 字段，单位字节。
static void _dynamixel_start_fast_read(dynamixel_t self, uint16_t total_length)
{
    self->fast_active = true;
    self->fast_total_length = total_length;
    self->fast_crc = 0U;
    self->fast_rx_count = 0U;
    self->fast_segment_index = 0U;
    self->fast_segment_offset = 0U;
    self->fast_received_crc = 0U;
    self->fast_waiting = self->member_index != 0U;
    self->timeout_us = self->fast_waiting ? self->config.timeout : 0U;
}

/// @brief 在组内重复检测位图中标记一个成员 ID。
/// @param seen [in,out] 32 字节位图，按 `id >> 3` 与 `id & 7` 索引。
/// @param id [in] 来自请求列表的候选成员 ID。
/// @return 新标记成功返回 true；ID 越界或重复返回 false。
static bool _dynamixel_member_mark(uint8_t seen[32], uint8_t id)
{
    const uint8_t byte = id >> 3U;
    const uint8_t bit = id & 7U;

    if ((id > DYNAMIXEL_ID_MAX) || (U8_GET_FIELD(seen[byte], bit, 1U) != 0U))
    {
        return false;
    }
    U8_SET_FIELD(seen[byte], bit, 1U, 1U);
    return true;
}

/// @brief 针对 16 位地址空间检查一个控制表访问窗口。
/// @param address [in] 访问的首字节地址。
/// @param length [in] 请求的字节数；零长度从来不是合法访问。
/// @return 整个窗口不发生回绕返回 true。
static bool _dynamixel_range_valid(uint16_t address, uint16_t length)
{
    return (length != 0U) && ((uint32_t)address + length <= 65536U);
}

/// @brief 校验 Ping，并自动用配置好的设备标识作出应答。
/// @param self [in,out] 协议实例。
/// @param message [in] 仅在本次调用期间借用的解码后请求。
static void _dynamixel_handle_ping(dynamixel_t self,
                                   const struct _dynamixel_request *message)
{
    if (message->len != 0U)
    {
        return;
    }

    const union _dynamixel_ping_data reply = {
        .fields = {
            .model = CPU_TO_LE16(self->config.model_number),
            .firmware = self->config.firmware_version
        }
    };
    _dynamixel_accept_request(self, message, DYNAMIXEL_NOT_A_MEMBER, NULL, 0U);
    uint32_t delay_us = self->config.return_delay_us;
    if (message->id == DYNAMIXEL_BROADCAST_ID)
    {
        const uint32_t slot_us = _dynamixel_ping_slot_us(self);
        if (slot_us == 0U)
        {
            delay_us = 0U;
        }
        else
        {
            const uint32_t own_slot = _dynamixel_ping_slot_of(self->config.id);
            delay_us = _dynamixel_ping_delay_us(self->broadcast_base_us,
                                                 own_slot, slot_us);
        }
    }
    (void)_dynamixel_status_reply(self, DYNAMIXEL_ERROR_NONE,
                                  reply.bytes, (uint16_t)sizeof(reply.bytes), delay_us);
}

/// @brief 在调用控制表回调之前校验一次单播 Read。
/// @param self [in,out] 协议实例。
/// @param message [in] 在同步投递期间借用的解码后请求。
static void _dynamixel_handle_read(dynamixel_t self,
                                   const struct _dynamixel_request *message)
{
    if ((message->id == DYNAMIXEL_BROADCAST_ID) ||
        (message->len != sizeof(union _dynamixel_access_data)))
    {
        return;
    }

    const union _dynamixel_access_data *request =
        (const union _dynamixel_access_data *)(const void *)message->data;
    const uint16_t address = LE16_TO_CPU(request->fields.address);
    const uint16_t length = LE16_TO_CPU(request->fields.length);
    if (!_dynamixel_range_valid(address, length))
    {
        return;
    }

    _dynamixel_accept_request(self, message, DYNAMIXEL_NOT_A_MEMBER, NULL, 0U);
    _dynamixel_read(self, address, length);
}

/// @brief 校验 Write 或 Reg Write，并只投递给本机的写入字节。
/// @param self [in,out] 协议实例。
/// @param message [in] 在同步投递期间借用的解码后请求。
static void _dynamixel_handle_write(dynamixel_t self,
                                    const struct _dynamixel_request *message)
{
    if (message->len < sizeof(union _dynamixel_address_data) + 1U)
    {
        return;
    }

    const union _dynamixel_address_data *request =
        (const union _dynamixel_address_data *)(const void *)message->data;
    const uint16_t address = LE16_TO_CPU(request->address);
    const uint32_t length = (uint32_t)message->len - sizeof(*request);
    if ((uint32_t)address + length > 65536U)
    {
        return;
    }

    _dynamixel_accept_request(self, message, DYNAMIXEL_NOT_A_MEMBER, NULL, 0U);
    _dynamixel_write(self, address, message->data + sizeof(*request), (uint16_t)length);
}

/// @brief 校验一个定长控制指令，并交由应用执行。
/// @param self [in,out] 协议实例。
/// @param message [in] 在同步投递期间借用的解码后请求。
/// @param length [in] 所选指令的确切参数长度，单位字节。
static void _dynamixel_handle_control(dynamixel_t self,
                                      const struct _dynamixel_request *message,
                                      uint16_t length)
{
    if (message->len != length)
    {
        return;
    }

    _dynamixel_accept_request(self, message, DYNAMIXEL_NOT_A_MEMBER, NULL, 0U);
    if (self->config.on_control == NULL)
    {
        return;
    }
    const error_t result = self->config.on_control(self, message->instruction,
                                                   message->data, length);
    if ((message->id == DYNAMIXEL_BROADCAST_ID) || (result < 0) || (result > UINT8_MAX))
    {
        return;
    }
    (void)_dynamixel_status_reply(self, (uint8_t)result, NULL, 0U, self->config.return_delay_us);
}

/// @brief 校验 Sync Read 或 Fast Sync Read，并捕获请求的成员顺序。
/// @param self [in,out] 协议实例。
/// @param message [in] 仅在本次调用期间借用的解码后请求。
static void _dynamixel_handle_sync_read(dynamixel_t self,
                                        const struct _dynamixel_request *message)
{
    if ((message->id != DYNAMIXEL_BROADCAST_ID) ||
        (message->len < sizeof(union _dynamixel_access_data) + 1U))
    {
        return;
    }

    const union _dynamixel_access_data *request =
        (const union _dynamixel_access_data *)(const void *)message->data;
    const uint16_t address = LE16_TO_CPU(request->fields.address);
    const uint16_t length = LE16_TO_CPU(request->fields.length);
    const uint32_t count = (uint32_t)message->len - sizeof(*request);
    const uint8_t *members = message->data + sizeof(*request);
    const bool fast = message->instruction == DYNAMIXEL_INST_FAST_SYNC_READ;
    uint8_t seen[32] = {0};
    uint8_t member_index = DYNAMIXEL_NOT_A_MEMBER;

    if (!_dynamixel_range_valid(address, length) ||
        (count > DYNAMIXEL_ID_MAX + 1U))
    {
        return;
    }

    for (uint32_t i = 0U; i < count; i++)
    {
        const uint8_t id = members[i];
        if (!_dynamixel_member_mark(seen, id))
        {
            return;
        }
        if (id == self->config.id)
        {
            member_index = (uint8_t)i;
        }
    }
    if (member_index == DYNAMIXEL_NOT_A_MEMBER)
    {
        return;
    }

    const uint32_t total_length =
        1U + count * ((uint32_t)length + DYNAMIXEL_FAST_SEGMENT_OVERHEAD);
    if (fast && ((total_length > UINT16_MAX) ||
        ((uint32_t)length + ((member_index == 0U) ? DYNAMIXEL_FAST_FIRST_OVERHEAD
                                                 : DYNAMIXEL_FAST_SEGMENT_OVERHEAD) >
         DYNAMIXEL_BUFFER_SIZE)))
    {
        return;
    }

    _dynamixel_accept_request(self, message, member_index, members, (uint8_t)count);
    if (fast)
    {
        for (uint32_t i = 0U; i < count; i++)
        {
            self->fast_lengths[i] = length;
        }
        _dynamixel_start_fast_read(self, (uint16_t)total_length);
    }
    _dynamixel_read(self, address, length);
}

/// @brief 在提交任何成员状态之前校验 Bulk Read 或 Fast Bulk Read。
/// @param self [in,out] 协议实例。
/// @param message [in] 仅在本次调用期间借用的解码后请求。
static void _dynamixel_handle_bulk_read(dynamixel_t self,
                                        const struct _dynamixel_request *message)
{
    if ((message->id != DYNAMIXEL_BROADCAST_ID) ||
        (message->len < sizeof(union _dynamixel_bulk_data)))
    {
        return;
    }

    struct
    {
        uint8_t ids[DYNAMIXEL_BULK_READ_CAPACITY];
        uint16_t lengths[DYNAMIXEL_BULK_READ_CAPACITY];
        uint8_t seen[32];
        uint8_t count;
        uint32_t total_length;
    } group = {
        .ids = {0},
        .lengths = {0},
        .seen = {0},
        .count = 0U,
        .total_length = 1U
    };
    struct
    {
        uint8_t index;
        uint16_t address;
        uint16_t length;
    } local = {.index = DYNAMIXEL_NOT_A_MEMBER, .address = 0U, .length = 0U};
    const bool fast = message->instruction == DYNAMIXEL_INST_FAST_BULK_READ;
    const uint8_t *data = message->data;
    uint32_t remaining = message->len;

    while (remaining > 0U)
    {
        if ((remaining < sizeof(union _dynamixel_bulk_data)) ||
            (group.count >= DYNAMIXEL_BULK_READ_CAPACITY))
        {
            return;
        }

        const union _dynamixel_bulk_data *member =
            (const union _dynamixel_bulk_data *)(const void *)data;
        const uint8_t id = member->fields.id;
        const uint16_t address = LE16_TO_CPU(member->fields.address);
        const uint16_t length = LE16_TO_CPU(member->fields.length);
        if (!_dynamixel_member_mark(group.seen, id) ||
            !_dynamixel_range_valid(address, length))
        {
            return;
        }

        group.ids[group.count] = id;
        if (fast)
        {
            group.lengths[group.count] = length;
            group.total_length += (uint32_t)length + DYNAMIXEL_FAST_SEGMENT_OVERHEAD;
            if (group.total_length > UINT16_MAX)
            {
                return;
            }
        }
        if (id == self->config.id)
        {
            if (fast && ((uint32_t)length + ((group.count == 0U)
                                             ? DYNAMIXEL_FAST_FIRST_OVERHEAD
                                             : DYNAMIXEL_FAST_SEGMENT_OVERHEAD) >
                         DYNAMIXEL_BUFFER_SIZE))
            {
                return;
            }
            local.index = group.count;
            local.address = address;
            local.length = length;
        }
        group.count++;
        data += sizeof(*member);
        remaining -= sizeof(*member);
    }
    if (local.index == DYNAMIXEL_NOT_A_MEMBER)
    {
        return;
    }

    _dynamixel_accept_request(self, message, local.index, group.ids, group.count);
    if (fast)
    {
        (void)memcpy(self->fast_lengths, group.lengths,
                     (size_t)group.count << 1U);
        _dynamixel_start_fast_read(self, (uint16_t)group.total_length);
    }
    _dynamixel_read(self, local.address, local.length);
}

/// @brief 在投递本机的那份数据之前，校验 Sync Write 的每一个成员。
/// @param self [in,out] 协议实例。
/// @param message [in] 仅在本次调用期间借用的解码后请求。
static void _dynamixel_handle_sync_write(dynamixel_t self,
                                         const struct _dynamixel_request *message)
{
    if ((message->id != DYNAMIXEL_BROADCAST_ID) ||
        (message->len < sizeof(union _dynamixel_access_data) + 1U))
    {
        return;
    }

    const union _dynamixel_access_data *request =
        (const union _dynamixel_access_data *)(const void *)message->data;
    const uint16_t address = LE16_TO_CPU(request->fields.address);
    const uint16_t length = LE16_TO_CPU(request->fields.length);
    if (!_dynamixel_range_valid(address, length))
    {
        return;
    }

    struct
    {
        uint8_t ids[DYNAMIXEL_SYNC_WRITE_CAPACITY];
        uint8_t seen[32];
        uint8_t count;
    } group = {.ids = {0}, .seen = {0}, .count = 0U};
    struct
    {
        uint8_t index;
        const uint8_t *data;
    } local = {.index = DYNAMIXEL_NOT_A_MEMBER, .data = NULL};
    const uint8_t *data = message->data + sizeof(*request);
    uint32_t remaining = (uint32_t)message->len - sizeof(*request);

    while (remaining > 0U)
    {
        if ((remaining < (uint32_t)length + 1U) ||
            (group.count >= DYNAMIXEL_SYNC_WRITE_CAPACITY))
        {
            return;
        }

        const uint8_t id = *data++;
        if (!_dynamixel_member_mark(group.seen, id))
        {
            return;
        }
        group.ids[group.count] = id;
        if (id == self->config.id)
        {
            local.index = group.count;
            local.data = data;
        }
        group.count++;
        data += length;
        remaining -= (uint32_t)length + 1U;
    }
    if (local.index == DYNAMIXEL_NOT_A_MEMBER)
    {
        return;
    }

    _dynamixel_accept_request(self, message, local.index, group.ids, group.count);
    _dynamixel_write(self, address, local.data, length);
}

/// @brief 在投递本机的那份数据之前，校验 Bulk Write 的每一个成员。
/// @param self [in,out] 协议实例。
/// @param message [in] 仅在本次调用期间借用的解码后请求。
static void _dynamixel_handle_bulk_write(dynamixel_t self,
                                         const struct _dynamixel_request *message)
{
    if ((message->id != DYNAMIXEL_BROADCAST_ID) ||
        (message->len < sizeof(union _dynamixel_bulk_data)))
    {
        return;
    }

    struct
    {
        uint8_t ids[DYNAMIXEL_BULK_WRITE_CAPACITY];
        uint8_t seen[32];
        uint8_t count;
    } group = {.ids = {0}, .seen = {0}, .count = 0U};
    struct
    {
        uint8_t index;
        uint16_t address;
        uint16_t length;
        const uint8_t *data;
    } local = {
        .index = DYNAMIXEL_NOT_A_MEMBER,
        .address = 0U,
        .length = 0U,
        .data = NULL
    };
    const uint8_t *data = message->data;
    uint32_t remaining = message->len;

    while (remaining > 0U)
    {
        if ((remaining < sizeof(union _dynamixel_bulk_data)) ||
            (group.count >= DYNAMIXEL_BULK_WRITE_CAPACITY))
        {
            return;
        }

        const union _dynamixel_bulk_data *member =
            (const union _dynamixel_bulk_data *)(const void *)data;
        const uint8_t id = member->fields.id;
        const uint16_t address = LE16_TO_CPU(member->fields.address);
        const uint16_t length = LE16_TO_CPU(member->fields.length);
        if (!_dynamixel_member_mark(group.seen, id) ||
            !_dynamixel_range_valid(address, length) ||
            ((uint32_t)length > remaining - sizeof(*member)))
        {
            return;
        }

        data += sizeof(*member);
        remaining -= sizeof(*member);
        group.ids[group.count] = id;
        if (id == self->config.id)
        {
            local.index = group.count;
            local.address = address;
            local.length = length;
            local.data = data;
        }
        group.count++;
        data += length;
        remaining -= length;
    }
    if (local.index == DYNAMIXEL_NOT_A_MEMBER)
    {
        return;
    }

    _dynamixel_accept_request(self, message, local.index, group.ids, group.count);
    _dynamixel_write(self, local.address, local.data, local.length);
}

/// @brief 把一个已通过 CRC 校验、已去除字节填充的请求路由到对应的指令处理函数。
/// @param self [in,out] 协议实例。
/// @param body [in] 在同步派发期间借用的、解码后从 ID 到参数的字节。
/// @param body_length [in] 解码后的字节数，已校验至少为四。
static void _dynamixel_dispatch(dynamixel_t self, const uint8_t *body, uint32_t body_length)
{
    const struct dynamixel_request_view *view =
        (const struct dynamixel_request_view *)(const void *)body;
    const struct _dynamixel_request message = {
        .id = view->id,
        .instruction = (dynamixel_instruction_t)view->instruction,
        .len = (uint16_t)(body_length - sizeof(*view)),
        .data = view->params
    };

    switch (message.instruction)
    {
    case DYNAMIXEL_INST_PING:
        _dynamixel_handle_ping(self, &message);
        return;
    case DYNAMIXEL_INST_READ:
        _dynamixel_handle_read(self, &message);
        return;
    case DYNAMIXEL_INST_WRITE:
    case DYNAMIXEL_INST_REG_WRITE:
        _dynamixel_handle_write(self, &message);
        return;
    case DYNAMIXEL_INST_SYNC_READ:
    case DYNAMIXEL_INST_FAST_SYNC_READ:
        _dynamixel_handle_sync_read(self, &message);
        return;
    case DYNAMIXEL_INST_BULK_READ:
    case DYNAMIXEL_INST_FAST_BULK_READ:
        _dynamixel_handle_bulk_read(self, &message);
        return;
    case DYNAMIXEL_INST_SYNC_WRITE:
        _dynamixel_handle_sync_write(self, &message);
        return;
    case DYNAMIXEL_INST_BULK_WRITE:
        _dynamixel_handle_bulk_write(self, &message);
        return;
    case DYNAMIXEL_INST_ACTION:
    case DYNAMIXEL_INST_REBOOT:
        _dynamixel_handle_control(self, &message, 0U);
        return;
    case DYNAMIXEL_INST_FACTORY_RESET:
        _dynamixel_handle_control(self, &message, 1U);
        return;
    case DYNAMIXEL_INST_CLEAR:
    case DYNAMIXEL_INST_CONTROL_TABLE_BACKUP:
        _dynamixel_handle_control(self, &message, 5U);
        return;
    default:
        _dynamixel_accept_request(self, &message, DYNAMIXEL_NOT_A_MEMBER, NULL, 0U);
        if (message.id != DYNAMIXEL_BROADCAST_ID)
        {
            (void)_dynamixel_status_reply(self, DYNAMIXEL_ERROR_INSTRUCTION, NULL, 0U,
                                          self->config.return_delay_us);
        }
        return;
    }
}

/* 接收分帧与字节填充还原。 */

/// @brief 丢弃已解析/噪声前缀，同时保留未完整的尾部。
/// @param self [in,out] 协议对象。
/// @param length [in] 要丢弃的前导字节数。
static void _dynamixel_remove_prefix(dynamixel_t self, uint32_t length)
{
    if (length >= self->index)
    {
        self->index = 0U;
        return;
    }

    self->index -= length;
    (void)memmove(self->rx_buffer, &self->rx_buffer[length], self->index);
}

/// @brief 校验字节填充，并就地还原消息体。
/// @param frame [in,out] 已通过 CRC 校验的帧，其从 ID 到参数的字节会被
///        就地去填充；头部与 CRC 不受影响。
/// @param frame_length [in] 完整线长度，单位字节。
/// @param decoded [out] 借用的、解码后从 ID 到参数的字节。
/// @return 解码后的消息体长度；缺少必需的填充字节时返回零。
/// @note 只扫描一次，并且只在移除填充字节之后才移动完整的区间。
static uint32_t _dynamixel_remove_stuffing(struct dynamixel_frame_view *frame,
                                           uint32_t frame_length,
                                           const uint8_t **decoded)
{
    uint8_t *body = &frame->prefix.id;
    const uint32_t body_length = frame_length - DYNAMIXEL_HEADER_SIZE -
        DYNAMIXEL_FRAME_CRC_SIZE;
    uint8_t *read = &frame->instruction;
    uint8_t *written = read;
    uint8_t *scan = read;
    uint8_t *end = body + body_length;

    *decoded = body;
    while ((size_t)(end - scan) >= sizeof(_dynamixel_header) - 1U)
    {
        const size_t remaining = (size_t)(end - scan);
        scan = memchr(scan, _dynamixel_header[0],
                      remaining - (sizeof(_dynamixel_header) - 2U));
        if (scan == NULL)
        {
            break;
        }
        if (memcmp(scan, _dynamixel_header, sizeof(_dynamixel_header) - 1U) != 0)
        {
            ++scan;
            continue;
        }
        if (((size_t)(end - scan) < sizeof(_dynamixel_header)) ||
            (scan[sizeof(_dynamixel_header) - 1U] != DYNAMIXEL_STUFF_BYTE))
        {
            return 0U;
        }
        /* 保留直到 FF FF FD 的区间，并跳过紧随其后的填充字节。 */
        const size_t length = (size_t)(scan + sizeof(_dynamixel_header) - 1U - read);
        if (written != read)
        {
            (void)memmove(written, read, length);
        }
        written += length;
        scan += sizeof(_dynamixel_header);
        read = scan;
    }
    if (written != read)
    {
        (void)memmove(written, read, (size_t)(end - read));
    }
    return (uint32_t)((written - body) + (end - read));
}

/// @brief 跳过一个发往别处的帧；若它是相关的 Status 包，则重新锚定待定的广播调度。
/// @param self [in,out] 协议对象，当前扫描偏移处有一个结构合法的帧。
/// @param frame [in] 指向 rx_buffer 的帧视图；其 CRC 区域仅为重新锚定而读取。
/// @param length [in] 该帧声明的线上 Length 字段。
/// @param frame_length [in] 该帧的完整线长度。
/// @return 需要消耗的字节数；始终为该帧的完整长度。
static uint32_t _dynamixel_skip_foreign(dynamixel_t self,
                                        const struct dynamixel_frame_view *frame,
                                        uint16_t length, uint32_t frame_length)
{
    /* 无关的外部流量走快速跳过路径；
       只有能够推进未完成广播调度的 Status 包
       才值得付出 CRC 校验的代价。 */
    if (self->pending && self->pending_broadcast &&
        (frame->prefix.id <= DYNAMIXEL_ID_MAX) &&
        (frame->prefix.id != self->config.id) &&
        (length >= DYNAMIXEL_STATUS_MIN_LENGTH) &&
        (frame_length <= DYNAMIXEL_BUFFER_SIZE) &&
        (frame->instruction == DYNAMIXEL_INST_STATUS))
    {
        const uint8_t *frame_bytes = (const uint8_t *)(const void *)frame;
        uint16_t received_crc;

        (void)memcpy(&received_crc,
                     &frame_bytes[frame_length - DYNAMIXEL_FRAME_CRC_SIZE],
                     DYNAMIXEL_FRAME_CRC_SIZE);
        if (LE16_TO_CPU(received_crc) ==
            _dynamixel_crc16(frame_bytes, frame_length - DYNAMIXEL_FRAME_CRC_SIZE))
        {
            _dynamixel_backoff_rechain(self, frame->prefix.id);
        }
    }
    return frame_length;
}

/// @brief 扫描缓冲字节并处理完整且合法的包。
/// @param self [in,out] 协议对象。
/// @param allow_incomplete_resync [in] 在超时重扫期间丢弃不完整的候选帧。
/// @note 循环的每次迭代都按顺序执行以下阶段，并且要么消耗字节，
///       要么跳出等待更多数据：
///       1. 排空已由 `rx_skip` 声明的外部广播封套。
///       2. 用 `memchr` 在首个头部字节上重新同步；当 `DYNAMIXEL_PREFIX_SIZE`
///          个字节到齐后再比对完整的 4 字节头部。
///       3. 走接收侧的快速路径：`fast_waiting` 期间的 Fast 聚合帧，
///          或其他任何广播 Status 帧——它们按各自声明的长度排空，
///          而不被解析。
///       4. 拒绝不可能的长度或 ID，然后等待声明的帧长度
///          （或在超时重扫期间对其重新同步）。
///       5. 跳过发给其他 ID 的帧且不做 CRC 校验，只有当听到的前驱能够
///          推进待定的广播调度时才重新锚定。
///       6. 校验 CRC-16、就地去除字节填充，并派发 ID..参数。
///       `offset` 只在已消耗的字节上前进，剩余尾部在循环结束后统一下移一次，
///       而不是每处理一个包就下移一次。
static void _dynamixel_analysis(dynamixel_t self, bool allow_incomplete_resync)
{
    uint32_t offset = 0U;
    while (offset < self->index)
    {
        if (self->rx_skip > 0U)
        {
            const uint32_t available = self->index - offset;
            const uint32_t consumed = (available < self->rx_skip) ? available : self->rx_skip;
            self->rx_skip -= consumed;
            offset += consumed;
            continue;
        }
        struct dynamixel_frame_view *frame;
        uint16_t length;
        uint32_t frame_length;
        uint16_t received_crc;
        uint32_t body_length;
        const uint8_t *body;
        const uint8_t *candidate;
        uint8_t id;

        candidate = memchr(&self->rx_buffer[offset], _dynamixel_header[0],
                           self->index - offset);
        if (candidate == NULL)
        {
            offset = self->index;
            break;
        }
        if (candidate != &self->rx_buffer[offset])
        {
            offset = (uint32_t)(candidate - self->rx_buffer);
        }

        if (self->index - offset < DYNAMIXEL_PREFIX_SIZE)
        {
            break;
        }
        frame = (struct dynamixel_frame_view *)(void *)&self->rx_buffer[offset];
        if (memcmp(frame->prefix.header, _dynamixel_header,
                   sizeof(_dynamixel_header)) != 0)
        {
            offset++;
            continue;
        }
        length = LE16_TO_CPU(frame->prefix.length);
        id = frame->prefix.id;
        frame_length = DYNAMIXEL_PREFIX_SIZE + (uint32_t)length;
        if ((id == DYNAMIXEL_BROADCAST_ID) &&
            (self->index - offset == sizeof(struct dynamixel_prefix_view)) &&
            !allow_incomplete_resync)
        {
            break;
        }
        if (self->fast_active && self->fast_waiting &&
            (id == DYNAMIXEL_BROADCAST_ID) &&
            (self->index - offset >= sizeof(struct dynamixel_frame_view)) &&
            (frame->instruction == DYNAMIXEL_INST_STATUS))
        {
            uint32_t consumed;
            self->fast_receiving = true;
            consumed = _dynamixel_fast_recv(self, &self->rx_buffer[offset], self->index - offset);
            _dynamixel_remove_prefix(self, offset + consumed);
            offset = 0U;
            continue;
        }
        if ((id == DYNAMIXEL_BROADCAST_ID) &&
            (self->index - offset >= sizeof(struct dynamixel_frame_view)) &&
            (frame->instruction == DYNAMIXEL_INST_STATUS) &&
            (length >= DYNAMIXEL_STATUS_MIN_LENGTH))
        {
            /* Fast 负载是原始数据：即便非成员也必须排空该封套，
               而不能把嵌套的头部当作指令来解释。 */
            const uint32_t available = self->index - offset;
            const uint32_t consumed = (available < frame_length) ? available : frame_length;
            self->rx_skip = frame_length - consumed;
            offset += consumed;
            continue;
        }
        if ((length < DYNAMIXEL_LENGTH_MIN) ||
            (frame_length > DYNAMIXEL_BUFFER_SIZE) ||
            ((id > DYNAMIXEL_ID_MAX) && (id != DYNAMIXEL_BROADCAST_ID)))
        {
            offset++;
            continue;
        }
        if (frame_length > self->index - offset)
        {
            if (!allow_incomplete_resync)
            {
                break;
            }
            offset++;
            continue;
        }
        if (((id != self->config.id) && (id != DYNAMIXEL_BROADCAST_ID)) ||
            (frame->instruction == DYNAMIXEL_INST_STATUS))
        {
            offset += _dynamixel_skip_foreign(self, frame, length, frame_length);
            continue;
        }
        (void)memcpy(&received_crc,
                     &self->rx_buffer[offset + frame_length -
                                       DYNAMIXEL_FRAME_CRC_SIZE],
                     DYNAMIXEL_FRAME_CRC_SIZE);
        if (LE16_TO_CPU(received_crc) !=
            _dynamixel_crc16(&self->rx_buffer[offset],
                             frame_length - DYNAMIXEL_FRAME_CRC_SIZE))
        {
            offset++;
            continue;
        }
        body_length = _dynamixel_remove_stuffing(frame, frame_length, &body);
        offset += frame_length;
        if (body_length >= sizeof(struct dynamixel_request_view))
        {
            _dynamixel_dispatch(self, body, body_length);
        }
    }
    if (offset > 0U)
    {
        _dynamixel_remove_prefix(self, offset);
    }
}

/* 对外 API。 */

error_t dynamixel_init(dynamixel_t self, const struct dynamixel_config *config)
{
    DYNAMIXEL_ASSERT(self != NULL, EINVAL);
    DYNAMIXEL_ASSERT(config != NULL, EINVAL);
    if ((config->id > DYNAMIXEL_ID_MAX) ||
        ((uint32_t)config->baud > (uint32_t)DYNAMIXEL_BAUD_DISABLED))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    if (self->config.return_delay_us == 0U)
    {
        self->config.return_delay_us = DYNAMIXEL_RETURN_DELAY_US;
    }
    self->broadcast_base_us = MIN(self->config.return_delay_us,
                                  (uint32_t)DYNAMIXEL_BACKOFF_MAX_US);
    return 0;
}

uint32_t dynamixel_baud_rate(dynamixel_baud_t baud)
{
    return _dynamixel_baud_bps[baud];
}

dynamixel_t dynamixel_create(const struct dynamixel_config *config)
{
    dynamixel_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (dynamixel_t)malloc(sizeof(struct dynamixel));
    if (self == NULL)
    {
        return NULL;
    }
    if (dynamixel_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t dynamixel_delete(dynamixel_t *self)
{
    DYNAMIXEL_ASSERT(self != NULL, EINVAL);
    DYNAMIXEL_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t dynamixel_on_recv(dynamixel_t self, const uint8_t *data, uint32_t len)
{
    DYNAMIXEL_ASSERT(self != NULL, EINVAL);
    DYNAMIXEL_ASSERT((data != NULL) || (len == 0U), EINVAL);

    if (len == 0U)
    {
        return 0;
    }

    while (len > 0U)
    {
        uint32_t space;
        uint32_t copy_length;

        if (self->rx_skip != 0U)
        {
            const uint32_t consumed = (len < self->rx_skip) ? len : self->rx_skip;
            self->rx_skip -= consumed;
            data += consumed;
            len -= consumed;
            continue;
        }
        if (self->fast_remaining != 0U)
        {
            const uint32_t consumed = (len < self->fast_remaining) ? len : self->fast_remaining;
            self->fast_remaining -= consumed;
            data += consumed;
            len -= consumed;
            if (self->fast_remaining == 0U)
            {
                self->fast_active = false;
            }
            continue;
        }
        if (self->fast_receiving)
        {
            const uint32_t consumed = _dynamixel_fast_recv(self, data, len);
            data += consumed;
            len -= consumed;
            continue;
        }
        if (self->index >= DYNAMIXEL_BUFFER_SIZE)
        {
            _dynamixel_remove_prefix(self, 1U);
        }

        space = DYNAMIXEL_BUFFER_SIZE - self->index;
        copy_length = (len < space) ? len : space;
        (void)memcpy(&self->rx_buffer[self->index], data, copy_length);
        self->index += copy_length;
        data += copy_length;
        len -= copy_length;
        _dynamixel_analysis(self, false);
    }

    if (self->rx_skip != 0U)
    {
        /* 按声明长度排空时，保持由第一个被跳过字节所设定的截止时间，
           而不是重新计时，这样持续的字节流也无法无限期地推迟恢复。
           其他未完成状态则重新计时。 */
        if (self->timeout_us == 0U)
        {
            self->timeout_us = self->config.timeout;
        }
    }
    else
    {
        self->timeout_us = ((self->index > 0U) || self->fast_waiting ||
                            self->fast_receiving || (self->fast_remaining != 0U))
            ? self->config.timeout : 0U;
    }
    return 0;
}

error_t dynamixel_on_step(dynamixel_t self, uint32_t elapsed_us)
{
    DYNAMIXEL_ASSERT(self != NULL, EINVAL);

    if (elapsed_us == 0U)
    {
        return 0;
    }

    while (elapsed_us > 0U)
    {
        uint32_t step_us = elapsed_us;
        if ((self->timeout_us != 0U) && (step_us > self->timeout_us))
        {
            step_us = self->timeout_us;
        }
        _dynamixel_pending_step(self, step_us);
        elapsed_us -= step_us;
        if (self->timeout_us == 0U)
        {
            continue;
        }
        self->timeout_us = (uint16_t)(self->timeout_us - step_us);
        if (self->timeout_us != 0U)
        {
            continue;
        }
        if (self->fast_active &&
            (self->fast_waiting || self->fast_receiving ||
             (self->fast_remaining != 0U)))
        {
            _dynamixel_fast_abort(self);
        }
        _dynamixel_analysis(self, true);
        self->index = 0U;
        self->rx_skip = 0U;
    }
    return 0;
}
