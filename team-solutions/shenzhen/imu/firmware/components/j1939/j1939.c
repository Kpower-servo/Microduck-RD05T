/// @file  j1939.c
/// @brief J1939-21 传输协议实现。
#include "j1939.h"

#include "base.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define J1939_PDU2_FORMAT_MIN 240U
#define J1939_TP_MIN_LENGTH 9U
#define J1939_ID_BITS 29U
#define J1939_PGN_BITS 18U
#define J1939_ID_VIEW_OFFSET (32U - J1939_ID_BITS)
#define J1939_PGN_VIEW_OFFSET (32U - J1939_PGN_BITS)
#define J1939_ID_PRIORITY_OFFSET 0U
#define J1939_ID_EDP_OFFSET 3U
#define J1939_ID_DP_OFFSET 4U
#define J1939_ID_PF_OFFSET 5U
#define J1939_ID_PS_OFFSET 13U
#define J1939_ID_SA_OFFSET 21U
#define J1939_PGN_EDP_OFFSET 0U
#define J1939_PGN_DP_OFFSET 1U
#define J1939_PGN_PF_OFFSET 2U
#define J1939_PGN_PS_OFFSET 10U
#define J1939_PRIORITY_REQUEST 6U
#define J1939_PRIORITY_TRANSPORT 7U
#define J1939_TP_T1_TIMEOUT_US 750000UL
#define J1939_TP_T2_TIMEOUT_US 1250000UL
#define J1939_TP_T3_TIMEOUT_US 1250000UL
#define J1939_TP_T4_TIMEOUT_US 1050000UL
#define J1939_TP_BAM_PACKET_GAP_US 50000UL
/* 允许恰好间隔 200 ms 的分组，并在下一毫秒判定超时。 */
#define J1939_TP_BAM_TIMEOUT_US 201000UL
#define J1939_BUFFER_NONE ((size_t)J1939_BUFFER_POOL_SIZE)
#define J1939_POOL(self, index) ((self)->pool[(index)])
#define J1939_BUFFER_VALID(index) ((size_t)(index) < (size_t)J1939_BUFFER_POOL_SIZE)

enum
{
    J1939_TP_CM_RTS = 0x10U,
    J1939_TP_CM_CTS = 0x11U,
    J1939_TP_CM_EOM_ACK = 0x13U,
    J1939_TP_CM_BAM = 0x20U,
    J1939_TP_CM_ABORT = 0xFFU
};

enum
{
    J1939_TP_ABORT_CONNECTION_LIMIT = 0x01U,
    J1939_TP_ABORT_RESOURCES = 0x02U,
    J1939_TP_ABORT_TIMEOUT = 0x03U,
    J1939_TP_ABORT_CTS = 0x04U,
    J1939_TP_ABORT_RETRANSMIT = 0x05U,
    J1939_TP_ABORT_MESSAGE_TOO_LARGE = 0x09U,
    J1939_TP_ABORT_SNA = 0xFFU
};

#define J1939_TP_MAX_RETRIES 2U

typedef enum
{
    J1939_BUFFER_IDLE = 0U,
    J1939_BUFFER_RX,
    J1939_BUFFER_TX,
    J1939_BUFFER_DELIVERING,
    J1939_BUFFER_BUSOFF
} _j1939_buffer_owner_t;

/// @brief J1939 29 位 ID 布局：priority [28:26]、EDP [25]、DP [24]、
///        PF [23:16]、PS [15:8] 以及 SA [7:0]。
#define J1939_ID_MASKED(id) ((uint32_t)U32_GET_FIELD(                         \
    CPU_TO_BE32((uint32_t)(id)), J1939_ID_VIEW_OFFSET, J1939_ID_BITS))
/// @brief J1939 PGN 布局：EDP [17]、DP [16]、PF [15:8] 以及 PS [7:0]。
#define J1939_PGN_MASKED(pgn) ((uint32_t)U32_GET_FIELD(                       \
    CPU_TO_BE32((uint32_t)(pgn)), J1939_PGN_VIEW_OFFSET, J1939_PGN_BITS))
#define J1939_ID_FIELD(id, offset, width) ((uint8_t)U32_GET_FIELD(             \
    CPU_TO_BE32((uint32_t)(id)), J1939_ID_VIEW_OFFSET + (offset), width))
#define J1939_PGN_FIELD(pgn, offset, width) ((uint8_t)U32_GET_FIELD(           \
    CPU_TO_BE32((uint32_t)(pgn)), J1939_PGN_VIEW_OFFSET + (offset), width))
#define J1939_ID_PRIORITY(id) J1939_ID_FIELD((id), J1939_ID_PRIORITY_OFFSET, 3U)
#define J1939_ID_EDP(id) J1939_ID_FIELD((id), J1939_ID_EDP_OFFSET, 1U)
#define J1939_ID_DP(id) J1939_ID_FIELD((id), J1939_ID_DP_OFFSET, 1U)
#define J1939_ID_PF(id) J1939_ID_FIELD((id), J1939_ID_PF_OFFSET, 8U)
#define J1939_ID_PS(id) J1939_ID_FIELD((id), J1939_ID_PS_OFFSET, 8U)
#define J1939_ID_SA(id) J1939_ID_FIELD((id), J1939_ID_SA_OFFSET, 8U)
#define J1939_ID_IS_PDU1(id) (J1939_ID_PF(id) < J1939_PDU2_FORMAT_MIN)
#define J1939_ID_DESTINATION(id)                                              \
    (J1939_ID_IS_PDU1(id) ? J1939_ID_PS(id) : J1939_GLOBAL_ADDRESS)
#define J1939_PGN_PF(pgn) J1939_PGN_FIELD((pgn), J1939_PGN_PF_OFFSET, 8U)
#define J1939_PGN_PS(pgn) J1939_PGN_FIELD((pgn), J1939_PGN_PS_OFFSET, 8U)
#define J1939_PGN_IS_PDU1(pgn) (J1939_PGN_PF(pgn) < J1939_PDU2_FORMAT_MIN)
#define J1939_PACKET_COUNT(length)                                            \
    ((uint8_t)(((length) + (J1939_TP_PACKET_DATA_SIZE - 1U)) /                \
               J1939_TP_PACKET_DATA_SIZE))
#define J1939_PGN_PAGE_RESERVED(page) U8_GET_FIELD((page), 0U, 6U)
#define J1939_PGN_PAGE_VALUE(page) U8_GET_FIELD((page), 6U, 2U)
#define J1939_SET_PGN_PAGE(page, pgn) U8_SET_FIELD((page), 6U, 2U, J1939_PGN_FIELD((pgn), J1939_PGN_EDP_OFFSET, 2U))
/// @brief 使用稳定的标量参数校验 TP 长度与分组计数。
#define J1939_TP_HEADER_VALID(length, packet_count)                           \
    (((length) >= J1939_TP_MIN_LENGTH) &&                                    \
     ((length) <= J1939_TP_MAX_MESSAGE_SIZE) &&                              \
     ((packet_count) > 0U) &&                                                \
     ((packet_count) == J1939_PACKET_COUNT(length)))

#pragma pack(push, 1)
struct j1939_pgn_view
{
    uint16_t low;
    uint8_t page;
};

union j1939_tp_cm_view
{
    uint8_t bytes[J1939_CAN_DATA_SIZE];
    struct
    {
        uint8_t control;
        union
        {
            struct
            {
                uint16_t length;
                uint8_t packet_count;
                uint8_t max_block_size;
            } rts_bam;
            struct
            {
                uint8_t packets;
                uint8_t next_sequence;
                uint8_t reserved[2];
            } cts;
            struct
            {
                uint16_t length;
                uint8_t packet_count;
                uint8_t reserved;
            } eom_ack;
            struct
            {
                uint8_t reason;
                uint8_t reserved[3];
            } abort;
        };
        struct j1939_pgn_view pgn;
    };
};

union j1939_tp_dt_view
{
    uint8_t bytes[J1939_CAN_DATA_SIZE];
    struct
    {
        uint8_t sequence;
        uint8_t payload[J1939_TP_PACKET_DATA_SIZE];
    };
};

union j1939_request_view
{
    uint8_t bytes[3];
    struct j1939_pgn_view pgn;
};
#pragma pack(pop)

/* 以下布局校验仅在编译期生效，不引入任何运行时代码或存储开销。 */
_Static_assert(sizeof(struct j1939_pgn_view) == 3U,
               "J1939 PGN view must be three bytes");
_Static_assert(offsetof(struct j1939_pgn_view, low) == 0U,
               "J1939 PGN low-word offset mismatch");
_Static_assert(offsetof(struct j1939_pgn_view, page) == 2U,
               "J1939 PGN page offset mismatch");
_Static_assert(sizeof(union j1939_tp_cm_view) == J1939_CAN_DATA_SIZE,
               "J1939 TP.CM view must be eight bytes");
_Static_assert(offsetof(union j1939_tp_cm_view, control) == 0U,
               "J1939 TP.CM control offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, rts_bam.length) == 1U,
               "J1939 TP.CM length offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, rts_bam.packet_count) == 3U,
               "J1939 TP.CM packet-count offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, rts_bam.max_block_size) == 4U,
               "J1939 TP.CM byte-four offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, cts.packets) == 1U,
               "J1939 TP.CM CTS packet-count offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, cts.next_sequence) == 2U,
               "J1939 TP.CM CTS sequence offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, cts.reserved) == 3U,
               "J1939 TP.CM CTS reserved offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, eom_ack.reserved) == 4U,
               "J1939 TP.CM EOM reserved offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, abort.reason) == 1U,
               "J1939 TP.CM abort-reason offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, abort.reserved) == 2U,
               "J1939 TP.CM abort reserved offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, pgn) == 5U,
               "J1939 TP.CM PGN offset mismatch");
_Static_assert(offsetof(union j1939_tp_cm_view, pgn.page) == 7U,
               "J1939 TP.CM PGN page offset mismatch");
_Static_assert(sizeof(union j1939_tp_dt_view) == J1939_CAN_DATA_SIZE,
               "J1939 TP.DT view must be eight bytes");
_Static_assert(offsetof(union j1939_tp_dt_view, sequence) == 0U,
               "J1939 TP.DT sequence offset mismatch");
_Static_assert(offsetof(union j1939_tp_dt_view, payload) == 1U,
               "J1939 TP.DT payload offset mismatch");
_Static_assert(sizeof(union j1939_request_view) == 3U,
               "J1939 Request view must be three bytes");
_Static_assert(offsetof(union j1939_request_view, pgn) == 0U,
               "J1939 Request PGN offset mismatch");
_Static_assert((offsetof(struct j1939_frame, data) % _Alignof(uint32_t)) == 0U,
               "J1939 frame payload must be aligned");
_Static_assert(_Alignof(struct j1939_frame) >= _Alignof(uint32_t),
               "J1939 frame alignment is too small");

struct j1939_id
{
    uint8_t priority;
    uint8_t extended_data_page;
    uint8_t data_page;
    uint8_t pdu_format;
    uint8_t pdu_specific;
    uint8_t source_address;
};

/// @brief 对 PGN 取掩码，并清除 PDU1 的目标特定字节。
/// @param pgn [in] 待处理的参数组编号。
/// @return 规范化后的 18 位 PGN，其 PDU1 的 PS 字段为零。
static uint32_t _j1939_normalize_pgn(uint32_t pgn);
/// @brief 构造一个经过校验的 29 位 J1939 CAN 标识符。
/// @param priority [in] CAN 标识符优先级，取值范围 0..7。
/// @param pgn [in] 规范化的参数组编号。
/// @param da [in] 用于 PDU1 标识符的目标地址。
/// @param source [in] 标识符中所用的源地址。
/// @return 编码后的 29 位 CAN 标识符。
static uint32_t _j1939_make_id(uint8_t priority, uint32_t pgn, uint8_t da,
                               uint8_t source);
/// @brief 校验并拆分一个 29 位 CAN 标识符。
/// @param id [in] 待校验的 CAN 标识符。
/// @param out [out] 解析出的字段，仅在标识符合法时才会被写入。
/// @return id 为 29 位标识符时返回 true，否则返回 false。
static bool _j1939_parse_id(uint32_t id, struct j1939_id *out);
/// @brief 从 CAN 标识符还原出它所表示的规范化 PGN。
/// @param id [in] 合法的 29 位 J1939 CAN 标识符。
/// @return id 所编码的规范化 PGN。
static uint32_t _j1939_pgn_from_id(uint32_t id);
/// @brief 将一次异步协议失败上报给可选钩子。
/// @param self [in,out] 已初始化的协议对象。
/// @param error [in] 待报告的异步 errno 值。
/// @param pgn [in] 与该失败关联的规范化 PGN。
static void _j1939_report_error(j1939_t self, error_t error, uint32_t pgn);
/// @brief 构造并同步提交一帧 CAN 帧。
/// @param self [in,out] 已初始化的协议对象。
/// @param id [in] 合法的 29 位 CAN 标识符。
/// @param data [in] 可选的载荷数据，仅在本次调用期间被借用。
/// @param dlc [in] 载荷长度，单位为字节，取值范围 0..8。
/// @return 必需的 on_send 回调所返回的结果。
static error_t _j1939_send_frame(j1939_t self, uint32_t id,
                                 const uint8_t *data, uint8_t dlc);
/// @brief 编码并发送一帧传输协议中止帧。
/// @param self [in,out] 已初始化的协议对象。
/// @param destination [in] 对端的目标地址。
/// @param pgn [in] 与被中止传输关联的 PGN。
/// @param reason [in] SAE J1939-21 连接中止原因。
/// @return 必需的 on_send 回调所返回的结果。
static error_t _j1939_send_abort(j1939_t self, uint8_t destination,
                                 uint32_t pgn,
                                 uint8_t reason);
/// @brief 发送一个定向的 Clear-To-Send 窗口。
/// @param self [in,out] 已初始化的协议对象。
/// @param destination [in] 对端的目标地址。
/// @param pgn [in] 与该接收会话关联的 PGN。
/// @param packets [in] 本块中被授权的分组数。
/// @param next_sequence [in] 本块中被授权的首个分组序号。
/// @return 必需的 on_send 回调所返回的结果。
static error_t _j1939_send_cts(j1939_t self, uint8_t destination,
                               uint32_t pgn, uint8_t packets,
                               uint8_t next_sequence);
/// @brief 确认一条定向 TP 消息已被完整接收。
/// @param self [in,out] 已初始化的协议对象。
/// @param destination [in] 对端的目标地址。
/// @param pgn [in] 与已完成的接收会话关联的 PGN。
/// @param length [in] 完整消息长度，单位为字节。
/// @param packet_count [in] 完整消息的分组计数。
/// @return 必需的 on_send 回调所返回的结果。
static error_t _j1939_send_eom_ack(j1939_t self, uint8_t destination,
                                   uint32_t pgn, uint16_t length,
                                   uint8_t packet_count);
/// @brief 投递一条完整收到的单帧消息或重组后的消息。
/// @param self [in,out] 已初始化的协议对象。
/// @param pgn [in] 接收到的参数组编号。
/// @param priority [in] 来自所收消息或 TP 会话的优先级。
/// @param source [in] 接收到的源地址。
/// @param destination [in] 接收到的本地或全局目标地址。
/// @param data [in] 消息字节，仅在回调期间有效。
/// @param length [in] 消息长度，单位为字节。
static void _j1939_deliver_message(j1939_t self, uint32_t pgn,
                                    uint8_t priority, uint8_t source,
                                    uint8_t destination, const uint8_t *data,
                                    uint16_t length);
/// @brief 在会话完成之后或错误通知之前清空一个会话槽位。
/// @param self [in,out] 已初始化的协议对象。
/// @param index [in] 合法的池槽位索引。
static void _j1939_release_buffer(j1939_t self, size_t index);
/// @brief 为 RX 或 TX 占用权抢占第一个空闲的池槽位。
/// @param self [in,out] 已初始化的协议对象。
/// @param owner [in] 赋给所抢占槽位的非空闲占用者。
/// @return 所抢占槽位的索引；池已满时返回 J1939_BUFFER_NONE。
static size_t _j1939_alloc_buffer(j1939_t self, _j1939_buffer_owner_t owner);
/// @brief 按对端源地址与本地或全局目标地址查找 RX 会话。
/// @param self [in] 已初始化的协议对象。
/// @param source [in] 对端源地址。
/// @param destination [in] 本地或全局目标地址。
/// @return 匹配的槽位索引；不存在时返回 J1939_BUFFER_NONE。
static size_t _j1939_find_rx(j1939_t self, uint8_t source, uint8_t destination);
/// @brief 按目标地址查找处于活动或投递中的本地 TX 占用权。
/// @param self [in] 已初始化的协议对象。
/// @param destination [in] 对端或全局目标地址。
/// @return 匹配的槽位索引；不存在时返回 J1939_BUFFER_NONE。
static size_t _j1939_find_tx(j1939_t self, uint8_t destination);
/// @brief 将收到的 TP.CM 响应与一个定向 TX 会话关联起来。
/// @param self [in] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
/// @param pgn [in] 从 TP.CM 载荷中解码出的 PGN。
/// @return 匹配的槽位索引；不存在时返回 J1939_BUFFER_NONE。
static size_t _j1939_find_tx_cm(j1939_t self,
                                const struct j1939_frame *frame,
                                uint32_t pgn);
/// @brief 将收到的 TP.CM 控制字节与一个 RX 会话关联起来。
/// @param self [in] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
/// @param pgn [in] 从 TP.CM 载荷中解码出的 PGN。
/// @return 匹配的槽位索引；不存在时返回 J1939_BUFFER_NONE。
static size_t _j1939_find_rx_cm(j1939_t self,
                                const struct j1939_frame *frame,
                                uint32_t pgn);
/// @brief 校验一份固定的三字节 Request 载荷。
/// @param data [in] 已对齐的三字节请求载荷，仅在本次调用期间有效。
/// @return 所请求的 PGN 规范时返回 true，否则返回 false。
static bool _j1939_request_payload_valid(const uint8_t *data);
/// @brief 启动或替换一个 BAM 或 RTS 接收会话。
/// @param self [in,out] 已初始化的协议对象。
/// @param index [in] 为该 RX 会话预留的合法池槽位索引。
/// @param broadcast [in] BAM 时为 true，定向 CMDT 时为 false。
/// @param pgn [in] 正在接收的规范化参数组编号。
/// @param priority [in] 从发起方 TP.CM 帧中解码出的优先级。
/// @param source [in] 对端源地址。
/// @param destination [in] 本地或全局目标地址。
/// @param length [in] 完整消息长度，单位为字节。
/// @param packet_count [in] 完整消息的分组计数。
/// @param max_block_size [in] 单个块内允许的最大分组数。
static void _j1939_start_rx_session(j1939_t self, size_t index,
                                     bool broadcast, uint32_t pgn,
                                     uint8_t priority, uint8_t source,
                                     uint8_t destination, uint16_t length,
                                     uint8_t packet_count,
                                     uint8_t max_block_size);
/// @brief 校验 RTS、分配一个定向 RX 会话并发送首个 CTS。
/// @param self [in,out] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
/// @param cm [in] 指向帧数据的打包视图，仅在本次调用期间有效。
/// @param pgn [in] 从 TP.CM 载荷中解码出的规范化 PGN。
static void _j1939_handle_rts(j1939_t self,
                              const struct j1939_frame *frame,
                              const union j1939_tp_cm_view *cm,
                              uint32_t pgn);
/// @brief 校验 BAM 并分配一个广播 RX 会话。
/// @param self [in,out] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
/// @param cm [in] 指向帧数据的打包视图，仅在本次调用期间有效。
/// @param pgn [in] 从 TP.CM 载荷中解码出的规范化 PGN。
static void _j1939_handle_bam(j1939_t self,
                              const struct j1939_frame *frame,
                              const union j1939_tp_cm_view *cm,
                              uint32_t pgn);
/// @brief 关联 CTS 并授权所请求的定向 TX 窗口。
/// @param self [in,out] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
/// @param cm [in] 指向帧数据的打包视图，仅在本次调用期间有效。
/// @param pgn [in] 从 TP.CM 载荷中解码出的规范化 PGN。
static void _j1939_handle_cts(j1939_t self,
                              const struct j1939_frame *frame,
                              const union j1939_tp_cm_view *cm,
                              uint32_t pgn);
/// @brief 在收到匹配的 EOM ACK 时结束一个已完整发出的定向会话。
/// @param self [in,out] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
/// @param cm [in] 指向帧数据的打包视图，仅在本次调用期间有效。
/// @param pgn [in] 从 TP.CM 载荷中解码出的规范化 PGN。
static void _j1939_handle_eom_ack(j1939_t self,
                                  const struct j1939_frame *frame,
                                  const union j1939_tp_cm_view *cm,
                                  uint32_t pgn);
/// @brief 释放由关联上的对端中止所选中的会话。
/// @param self [in,out] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
/// @param cm [in] 指向帧数据的打包视图，仅在本次调用期间有效。
/// @param pgn [in] 从 TP.CM 载荷中解码出的规范化 PGN。
static void _j1939_handle_cm_abort(j1939_t self,
                                   const struct j1939_frame *frame,
                                   const union j1939_tp_cm_view *cm,
                                   uint32_t pgn);
/// @brief 释放一个定向 TX 会话并发出 TP 中止帧。
/// @param self [in,out] 已初始化的协议对象。
/// @param index [in] 合法的池槽位索引。
/// @param reason [in] SAE J1939-21 连接中止原因。
static void _j1939_abort_tx(j1939_t self, size_t index, uint8_t reason);
/// @brief 按控制字节分发一帧完全匹配的 TP.CM 帧。
/// @param self [in,out] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.CM 帧，仅在本次调用期间有效。
static void _j1939_handle_tp_cm(j1939_t self, const struct j1939_frame *frame);
/// @brief 校验一帧 TP.DT 分组并将其追加到所属的 RX 会话。
/// @param self [in,out] 已初始化的协议对象。
/// @param frame [in] 收到的 TP.DT 帧，仅在本次调用期间有效。
static void _j1939_handle_tp_dt(j1939_t self, const struct j1939_frame *frame);
/// @brief 在应答 CMDT 之后释放并投递一个完整的 RX 会话。
/// @param self [in,out] 已初始化的协议对象。
/// @param index [in] 合法的 RX 池槽位索引。
static void _j1939_finish_rx(j1939_t self, size_t index);
/// @brief 在序号违规之后中止或释放一个 RX 会话。
/// @param self [in,out] 已初始化的协议对象。
/// @param index [in] 合法的 RX 池槽位索引。
static void _j1939_handle_bad_rx_sequence(j1939_t self, size_t index);
/// @brief 在当前已获授权时提交并发送下一个 TP.DT 分组。
/// @param self [in,out] 已初始化的协议对象。
/// @param index [in] 合法的 TX 池槽位索引。
static void _j1939_send_next_dt(j1939_t self, size_t index);
/// @brief 连续发送当前已获授权的 TX 分组，直到出现等待条件。
/// @param self [in,out] 已初始化的协议对象。
/// @param index [in] 合法的 TX 池槽位索引。
static void _j1939_tx_step(j1939_t self, size_t index);

static uint32_t _j1939_normalize_pgn(uint32_t pgn)
{
    uint32_t pgn_view;

    pgn = J1939_PGN_MASKED(pgn);
    if (J1939_PGN_IS_PDU1(pgn))
    {
        pgn_view = CPU_TO_BE32(pgn);
        (void)U32_SET_FIELD(pgn_view,
                            J1939_PGN_VIEW_OFFSET + J1939_PGN_PS_OFFSET,
                            8U, 0U);
        pgn = BE32_TO_CPU(pgn_view);
    }

    return pgn;
}

static void _j1939_report_error(j1939_t self, error_t error, uint32_t pgn)
{
    if (self->config.on_error != NULL)
    {
        self->config.on_error(self, error, pgn);
    }
}

static error_t _j1939_send_frame(j1939_t self, uint32_t id,
                                 const uint8_t *data, uint8_t dlc)
{
    struct j1939_frame frame = {
        .id = J1939_ID_MASKED(id),
        .ide = 1U,
        .rtr = 0U,
        .dlc = dlc,
        .data = {0xFFU, 0xFFU, 0xFFU, 0xFFU,
                 0xFFU, 0xFFU, 0xFFU, 0xFFU},
    };

    if ((data != NULL) && (dlc > 0U))
    {
        (void)memcpy(frame.data, data, dlc);
    }

    return self->config.on_send(&frame);
}

static error_t _j1939_send_abort(j1939_t self, uint8_t destination,
                                 uint32_t pgn,
                                 uint8_t reason)
{
    uint8_t pgn_page = 0U;

    pgn = _j1939_normalize_pgn(pgn);
    (void)J1939_SET_PGN_PAGE(pgn_page, pgn);

    _Alignas(uint32_t) const union j1939_tp_cm_view cm = {
        .control = J1939_TP_CM_ABORT,
        .abort = {
            .reason = reason,
            .reserved = {0xFFU, 0xFFU, 0xFFU},
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    return _j1939_send_frame(
        self,
        _j1939_make_id(J1939_PRIORITY_TRANSPORT, J1939_PGN_TP_CM, destination,
                       self->config.addr),
        cm.bytes, J1939_CAN_DATA_SIZE);
}

static error_t _j1939_send_cts(j1939_t self, uint8_t destination,
                               uint32_t pgn, uint8_t packets,
                               uint8_t next_sequence)
{
    uint8_t pgn_page = 0U;

    pgn = _j1939_normalize_pgn(pgn);
    (void)J1939_SET_PGN_PAGE(pgn_page, pgn);

    _Alignas(uint32_t) const union j1939_tp_cm_view cm = {
        .control = J1939_TP_CM_CTS,
        .cts = {
            .packets = packets,
            .next_sequence = next_sequence,
            .reserved = {0xFFU, 0xFFU},
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    return _j1939_send_frame(
        self,
        _j1939_make_id(J1939_PRIORITY_TRANSPORT, J1939_PGN_TP_CM, destination,
                       self->config.addr),
        cm.bytes, J1939_CAN_DATA_SIZE);
}

static error_t _j1939_send_eom_ack(j1939_t self, uint8_t destination,
                                   uint32_t pgn, uint16_t length,
                                   uint8_t packet_count)
{
    uint8_t pgn_page = 0U;

    pgn = _j1939_normalize_pgn(pgn);
    (void)J1939_SET_PGN_PAGE(pgn_page, pgn);

    _Alignas(uint32_t) const union j1939_tp_cm_view cm = {
        .control = J1939_TP_CM_EOM_ACK,
        .eom_ack = {
            .length = CPU_TO_LE16(length),
            .packet_count = packet_count,
            .reserved = 0xFFU,
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    return _j1939_send_frame(
        self,
        _j1939_make_id(J1939_PRIORITY_TRANSPORT, J1939_PGN_TP_CM, destination,
                       self->config.addr),
        cm.bytes, J1939_CAN_DATA_SIZE);
}

static void _j1939_deliver_message(j1939_t self, uint32_t pgn,
                                   uint8_t priority, uint8_t source,
                                   uint8_t destination, const uint8_t *data,
                                   uint16_t length)
{
    if (self->config.on_message == NULL)
    {
        return;
    }

    const struct j1939_message message = {
        .pgn = _j1939_normalize_pgn(pgn),
        .priority = priority,
        .source_address = source,
        .destination_address = destination,
        .length = length,
        .data = data,
    };

    self->config.on_message(self, &message);
}

static void _j1939_release_buffer(j1939_t self, size_t index)
{
    (void)memset(&J1939_POOL(self, index), 0, sizeof(J1939_POOL(self, index)));
}

static size_t _j1939_alloc_buffer(j1939_t self, _j1939_buffer_owner_t owner)
{
    size_t index;

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        if (J1939_POOL(self, index).owner == J1939_BUFFER_IDLE)
        {
            _j1939_release_buffer(self, index);
            J1939_POOL(self, index).owner = owner;
            return index;
        }
    }

    return J1939_BUFFER_NONE;
}

static size_t _j1939_find_rx(j1939_t self, uint8_t source, uint8_t destination)
{
    size_t index;

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        if ((J1939_POOL(self, index).owner == J1939_BUFFER_RX) &&
            (J1939_POOL(self, index).source_address == source) &&
            (J1939_POOL(self, index).destination_address == destination))
        {
            return index;
        }
    }

    return J1939_BUFFER_NONE;
}

static size_t _j1939_find_tx(j1939_t self, uint8_t destination)
{
    size_t index;

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        const bool owns_tx_destination =
            (J1939_POOL(self, index).owner == J1939_BUFFER_TX) ||
            ((J1939_POOL(self, index).owner == J1939_BUFFER_DELIVERING) &&
             (J1939_POOL(self, index).source_address == self->config.addr));

        if (!owns_tx_destination)
        {
            continue;
        }
        if (J1939_POOL(self, index).destination_address != destination)
        {
            continue;
        }

        return index;
    }

    return J1939_BUFFER_NONE;
}

static size_t _j1939_find_tx_cm(j1939_t self,
                                const struct j1939_frame *frame,
                                uint32_t pgn)
{
    const uint8_t source = J1939_ID_SA(frame->id);
    const uint8_t destination = J1939_ID_DESTINATION(frame->id);
    size_t index;

    pgn = _j1939_normalize_pgn(pgn);

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        if ((J1939_POOL(self, index).owner == J1939_BUFFER_TX) &&
            (!J1939_POOL(self, index).broadcast) &&
            (J1939_POOL(self, index).pgn == pgn) &&
            (J1939_POOL(self, index).destination_address == source) &&
            (destination == self->config.addr))
        {
            return index;
        }
    }

    return J1939_BUFFER_NONE;
}

static size_t _j1939_find_rx_cm(j1939_t self,
                                const struct j1939_frame *frame,
                                uint32_t pgn)
{
    const uint8_t source = J1939_ID_SA(frame->id);
    const uint8_t destination = J1939_ID_DESTINATION(frame->id);
    const size_t index = _j1939_find_rx(self, source, destination);

    if (J1939_BUFFER_VALID(index) &&
        (J1939_POOL(self, index).pgn == _j1939_normalize_pgn(pgn)))
    {
        return index;
    }

    return J1939_BUFFER_NONE;
}

static bool _j1939_request_payload_valid(const uint8_t *data)
{
    const union j1939_request_view *request =
        (const union j1939_request_view *)(const void *)data;
    uint32_t requested_pgn;
    uint32_t pgn_view;

    if (J1939_PGN_PAGE_RESERVED(request->pgn.page) != 0U)
    {
        return false;
    }

    requested_pgn = LE16_TO_CPU(request->pgn.low);
    pgn_view = CPU_TO_BE32(requested_pgn);
    (void)U32_SET_FIELD(
        pgn_view, J1939_PGN_VIEW_OFFSET + J1939_PGN_EDP_OFFSET, 2U,
        J1939_PGN_PAGE_VALUE(request->pgn.page));
    requested_pgn = BE32_TO_CPU(pgn_view);

    return !J1939_PGN_IS_PDU1(requested_pgn) ||
           (J1939_PGN_PS(requested_pgn) == 0U);
}

static void _j1939_start_rx_session(j1939_t self,
                                     size_t index,
                                     bool broadcast,
                                     uint32_t pgn,
                                     uint8_t priority,
                                     uint8_t source,
                                     uint8_t destination,
                                     uint16_t length,
                                     uint8_t packet_count,
                                     uint8_t max_block_size)
{
    uint8_t block_size;

    (void)memset(&J1939_POOL(self, index), 0, sizeof(J1939_POOL(self, index)));

    block_size = J1939_TP_DEFAULT_BLOCK_SIZE;
    if (block_size > max_block_size)
    {
        block_size = max_block_size;
    }
    if (block_size > packet_count)
    {
        block_size = packet_count;
    }

    J1939_POOL(self, index).owner = J1939_BUFFER_RX;
    J1939_POOL(self, index).broadcast = broadcast;
    J1939_POOL(self, index).pgn = _j1939_normalize_pgn(pgn);
    J1939_POOL(self, index).priority = priority;
    J1939_POOL(self, index).source_address = source;
    J1939_POOL(self, index).destination_address = destination;
    J1939_POOL(self, index).length = length;
    J1939_POOL(self, index).packet_count = packet_count;
    J1939_POOL(self, index).next_sequence = 1U;
    J1939_POOL(self, index).block_size = block_size;
    J1939_POOL(self, index).block_remaining = block_size;
    J1939_POOL(self, index).offset = 0U;
    J1939_POOL(self, index).timeout = broadcast
                                           ? J1939_TP_T1_TIMEOUT_US
                                           : J1939_TP_T2_TIMEOUT_US;
}

static void _j1939_handle_rts(j1939_t self,
                               const struct j1939_frame *frame,
                               const union j1939_tp_cm_view *cm,
                               uint32_t pgn)
{
    const uint32_t source_id = J1939_ID_MASKED(frame->id);
    const uint8_t source = J1939_ID_SA(source_id);
    const uint8_t destination = J1939_ID_DESTINATION(source_id);
    const uint16_t length = LE16_TO_CPU(cm->rts_bam.length);
    const uint8_t packet_count = cm->rts_bam.packet_count;
    size_t index;
    error_t result;

    if (destination != self->config.addr)
    {
        return;
    }
    if (length > J1939_TP_MAX_MESSAGE_SIZE)
    {
        (void)_j1939_send_abort(self, source, pgn,
                                 J1939_TP_ABORT_MESSAGE_TOO_LARGE);
        _j1939_report_error(self, EMSGSIZE, pgn);
        return;
    }
    if (!J1939_TP_HEADER_VALID(length, packet_count) ||
        (cm->rts_bam.max_block_size == 0U))
    {
        (void)_j1939_send_abort(self, source, pgn,
                                 J1939_TP_ABORT_SNA);
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }
    index = _j1939_find_rx(self, source, destination);
    if (J1939_BUFFER_VALID(index))
    {
        const uint32_t old_pgn = J1939_POOL(self, index).pgn;

        _j1939_release_buffer(self, index);
        _j1939_report_error(self, EINVAL, old_pgn);
    }
    if (length > J1939_TP_BUFFER_SIZE)
    {
        (void)_j1939_send_abort(self, source, pgn,
                                 J1939_TP_ABORT_RESOURCES);
        _j1939_report_error(self, ENOSPC, pgn);
        return;
    }
    index = _j1939_alloc_buffer(self, J1939_BUFFER_RX);
    if (!J1939_BUFFER_VALID(index))
    {
        (void)_j1939_send_abort(self, source, pgn,
                                 J1939_TP_ABORT_RESOURCES);
        _j1939_report_error(self, ENOSPC, pgn);
        return;
    }

    _j1939_start_rx_session(self, index, false, pgn,
                            J1939_ID_PRIORITY(source_id), source, destination,
                            length, packet_count,
                            cm->rts_bam.max_block_size);
    result = _j1939_send_cts(self, source, pgn,
                              J1939_POOL(self, index).block_size,
                              J1939_POOL(self, index).next_sequence);
    if (result != 0)
    {
        _j1939_release_buffer(self, index);
        _j1939_report_error(self, result, pgn);
    }
}

static void _j1939_handle_bam(j1939_t self,
                               const struct j1939_frame *frame,
                               const union j1939_tp_cm_view *cm,
                               uint32_t pgn)
{
    const uint32_t source_id = J1939_ID_MASKED(frame->id);
    const uint8_t source = J1939_ID_SA(source_id);
    const uint16_t length = LE16_TO_CPU(cm->rts_bam.length);
    const uint8_t packet_count = cm->rts_bam.packet_count;
    size_t index;

    if (J1939_ID_DESTINATION(source_id) != J1939_GLOBAL_ADDRESS)
    {
        return;
    }
    if (length > J1939_TP_MAX_MESSAGE_SIZE)
    {
        _j1939_report_error(self, EMSGSIZE, pgn);
        return;
    }
    if ((cm->rts_bam.max_block_size != 0xFFU) ||
        !J1939_TP_HEADER_VALID(length, packet_count))
    {
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }
    index = _j1939_find_rx(self, source, J1939_GLOBAL_ADDRESS);
    if (J1939_BUFFER_VALID(index))
    {
        const uint32_t old_pgn = J1939_POOL(self, index).pgn;

        _j1939_release_buffer(self, index);
        _j1939_report_error(self, EINVAL, old_pgn);
    }
    if (length > J1939_TP_BUFFER_SIZE)
    {
        _j1939_report_error(self, ENOSPC, pgn);
        return;
    }
    index = _j1939_alloc_buffer(self, J1939_BUFFER_RX);
    if (!J1939_BUFFER_VALID(index))
    {
        _j1939_report_error(self, ENOSPC, pgn);
        return;
    }

    _j1939_start_rx_session(self, index, true, pgn,
                            J1939_ID_PRIORITY(source_id), source,
                            J1939_GLOBAL_ADDRESS, length, packet_count,
                            packet_count);
}

static void _j1939_handle_cts(j1939_t self,
                               const struct j1939_frame *frame,
                               const union j1939_tp_cm_view *cm,
                               uint32_t pgn)
{
    size_t index;
    uint8_t packets;
    uint8_t next_sequence;
    uint16_t offset;
    bool retransmit;

    if ((cm->cts.reserved[0] != 0xFFU) ||
        (cm->cts.reserved[1] != 0xFFU))
    {
        return;
    }

    index = _j1939_find_tx_cm(self, frame, pgn);
    if (!J1939_BUFFER_VALID(index))
    {
        return;
    }

    packets = cm->cts.packets;
    next_sequence = cm->cts.next_sequence;

    retransmit = (next_sequence >= 1U) &&
                 ((uint16_t)next_sequence < J1939_POOL(self, index).next_sequence);

    if (!J1939_POOL(self, index).waiting_cts && !retransmit)
    {
        _j1939_abort_tx(self, index, J1939_TP_ABORT_CTS);
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }
    if (!retransmit &&
        ((uint16_t)next_sequence != J1939_POOL(self, index).next_sequence))
    {
        _j1939_abort_tx(self, index, J1939_TP_ABORT_SNA);
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }

    if (retransmit)
    {
        J1939_POOL(self, index).next_sequence = next_sequence;
        J1939_POOL(self, index).offset =
            (uint16_t)((uint16_t)(next_sequence - 1U) * J1939_TP_PACKET_DATA_SIZE);
        if (packets > 0U)
        {
            J1939_POOL(self, index).block_remaining = packets;
            J1939_POOL(self, index).waiting_cts = false;
            J1939_POOL(self, index).timeout = J1939_TP_T3_TIMEOUT_US;
            J1939_POOL(self, index).gap = 0U;
            _j1939_tx_step(self, index);
        }
        return;
    }

    if ((next_sequence == 0U) || (next_sequence > J1939_POOL(self, index).packet_count))
    {
        _j1939_abort_tx(self, index, J1939_TP_ABORT_SNA);
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }
    if (packets == 0U)
    {
        J1939_POOL(self, index).timeout = J1939_TP_T4_TIMEOUT_US;
        J1939_POOL(self, index).gap = 0U;
        return;
    }

    offset = (uint16_t)((uint16_t)(next_sequence - 1U) * J1939_TP_PACKET_DATA_SIZE);
    if ((packets > J1939_POOL(self, index).block_size) ||
        (offset >= J1939_POOL(self, index).length) ||
        ((uint16_t)packets >
         (uint16_t)(J1939_POOL(self, index).packet_count - (next_sequence - 1U))))
    {
        _j1939_abort_tx(self, index, J1939_TP_ABORT_SNA);
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }

    J1939_POOL(self, index).next_sequence = next_sequence;
    J1939_POOL(self, index).offset = offset;
    J1939_POOL(self, index).block_remaining = packets;
    J1939_POOL(self, index).waiting_cts = false;
    J1939_POOL(self, index).timeout = J1939_TP_T3_TIMEOUT_US;
    J1939_POOL(self, index).gap = 0U;
    _j1939_tx_step(self, index);
}

static void _j1939_handle_eom_ack(j1939_t self,
                                   const struct j1939_frame *frame,
                                   const union j1939_tp_cm_view *cm,
                                   uint32_t pgn)
{
    size_t index;
    uint16_t eom_length;
    uint8_t eom_packet_count;

    if (cm->eom_ack.reserved != 0xFFU)
    {
        return;
    }

    index = _j1939_find_tx_cm(self, frame, pgn);
    if (!J1939_BUFFER_VALID(index))
    {
        return;
    }

    /* 仅在所有 DT 均已发出、正等待 EOM ACK 时才接受 EOM_ACK */
    if (!J1939_POOL(self, index).waiting_cts ||
        (J1939_POOL(self, index).offset != J1939_POOL(self, index).length) ||
        (J1939_POOL(self, index).next_sequence !=
         ((uint16_t)J1939_POOL(self, index).packet_count + 1U)))
    {
        return;
    }

    /* 校验 EOM 各字段与会话相符 */
    eom_length = LE16_TO_CPU(cm->eom_ack.length);
    eom_packet_count = cm->eom_ack.packet_count;
    if (eom_length != J1939_POOL(self, index).length ||
        eom_packet_count != J1939_POOL(self, index).packet_count)
    {
        return;
    }

    _j1939_release_buffer(self, index);
}

static void _j1939_handle_cm_abort(j1939_t self,
                                    const struct j1939_frame *frame,
                                    const union j1939_tp_cm_view *cm,
                                    uint32_t pgn)
{
    size_t tx_index;
    size_t rx_index;
    bool tx_matched;
    bool rx_matched;

    if ((cm->abort.reserved[0] != 0xFFU) ||
        (cm->abort.reserved[1] != 0xFFU) ||
        (cm->abort.reserved[2] != 0xFFU))
    {
        return;
    }

    tx_index = _j1939_find_tx_cm(self, frame, pgn);
    rx_index = _j1939_find_rx_cm(self, frame, pgn);
    tx_matched = J1939_BUFFER_VALID(tx_index);
    rx_matched = J1939_BUFFER_VALID(rx_index);

    if (tx_matched)
    {
        _j1939_release_buffer(self, tx_index);
    }
    if (rx_matched && (!tx_matched || (rx_index != tx_index)))
    {
        _j1939_release_buffer(self, rx_index);
    }

    if (tx_matched)
    {
        _j1939_report_error(self, EINVAL, pgn);
    }
    if (rx_matched)
    {
        _j1939_report_error(self, EINVAL, pgn);
    }
}

static void _j1939_handle_tp_cm(j1939_t self, const struct j1939_frame *frame)
{
    const union j1939_tp_cm_view *cm;
    uint32_t pgn;
    uint32_t pgn_view;

    if (frame->dlc != J1939_CAN_DATA_SIZE)
    {
        return;
    }

    cm = (const union j1939_tp_cm_view *)(const void *)frame->data;
    if (J1939_PGN_PAGE_RESERVED(cm->pgn.page) != 0U)
    {
        return;
    }

    pgn = LE16_TO_CPU(cm->pgn.low);
    pgn_view = CPU_TO_BE32(pgn);
    (void)U32_SET_FIELD(
        pgn_view, J1939_PGN_VIEW_OFFSET + J1939_PGN_EDP_OFFSET, 2U,
        J1939_PGN_PAGE_VALUE(cm->pgn.page));
    pgn = BE32_TO_CPU(pgn_view);
    if (J1939_PGN_IS_PDU1(pgn) && (J1939_PGN_PS(pgn) != 0U))
    {
        return;
    }
    pgn = _j1939_normalize_pgn(pgn);

    switch (cm->control)
    {
    case J1939_TP_CM_RTS:
        _j1939_handle_rts(self, frame, cm, pgn);
        break;
    case J1939_TP_CM_CTS:
        _j1939_handle_cts(self, frame, cm, pgn);
        break;
    case J1939_TP_CM_EOM_ACK:
        _j1939_handle_eom_ack(self, frame, cm, pgn);
        break;
    case J1939_TP_CM_BAM:
        _j1939_handle_bam(self, frame, cm, pgn);
        break;
    case J1939_TP_CM_ABORT:
        _j1939_handle_cm_abort(self, frame, cm, pgn);
        break;
    default:
        break;
    }
}

static void _j1939_finish_rx(j1939_t self, size_t index)
{
    const uint32_t pgn = J1939_POOL(self, index).pgn;
    const uint8_t priority = J1939_POOL(self, index).priority;
    const uint8_t source = J1939_POOL(self, index).source_address;
    const uint8_t destination = J1939_POOL(self, index).destination_address;
    const uint16_t length = J1939_POOL(self, index).length;
    const uint8_t packet_count = J1939_POOL(self, index).packet_count;
    const bool broadcast = J1939_POOL(self, index).broadcast;
    error_t result;

    J1939_POOL(self, index).owner = J1939_BUFFER_DELIVERING;

    if (!broadcast)
    {
        result = _j1939_send_eom_ack(self, source, pgn, length,
                                      packet_count);
        if (result != 0)
        {
            if ((J1939_POOL(self, index).owner == J1939_BUFFER_DELIVERING) &&
                (J1939_POOL(self, index).pgn == pgn))
            {
                _j1939_release_buffer(self, index);
            }
            _j1939_report_error(self, result, pgn);
            return;
        }
    }

    if ((J1939_POOL(self, index).owner != J1939_BUFFER_DELIVERING) ||
        (J1939_POOL(self, index).pgn != pgn))
    {
        return;
    }

    _j1939_deliver_message(self, pgn, priority, source, destination,
                            J1939_POOL(self, index).data, length);

    if ((J1939_POOL(self, index).owner == J1939_BUFFER_DELIVERING) &&
        (J1939_POOL(self, index).pgn == pgn))
    {
        _j1939_release_buffer(self, index);
    }
}

static void _j1939_handle_bad_rx_sequence(j1939_t self, size_t index)
{
    const uint32_t pgn = J1939_POOL(self, index).pgn;
    const uint8_t source = J1939_POOL(self, index).source_address;
    const bool broadcast = J1939_POOL(self, index).broadcast;

    if (broadcast)
    {
        _j1939_release_buffer(self, index);
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }

    if (J1939_POOL(self, index).retry_count >= J1939_TP_MAX_RETRIES)
    {
        _j1939_release_buffer(self, index);
        (void)_j1939_send_abort(self, source, pgn,
                                 J1939_TP_ABORT_RETRANSMIT);
        _j1939_report_error(self, EINVAL, pgn);
        return;
    }

    J1939_POOL(self, index).retry_count++;
    (void)_j1939_send_cts(self, source, pgn,
                           J1939_POOL(self, index).block_remaining,
                           J1939_POOL(self, index).next_sequence);
    J1939_POOL(self, index).timeout = J1939_TP_T2_TIMEOUT_US;
}

static void _j1939_handle_tp_dt(j1939_t self, const struct j1939_frame *frame)
{
    const uint8_t source = J1939_ID_SA(frame->id);
    const uint8_t destination = J1939_ID_DESTINATION(frame->id);
    const union j1939_tp_dt_view *packet;
    size_t index;
    uint8_t copy_len;
    uint8_t remaining_packets;
    uint16_t remaining_bytes;
    error_t result;

    if (frame->dlc != J1939_CAN_DATA_SIZE)
    {
        return;
    }

    packet = (const union j1939_tp_dt_view *)(const void *)frame->data;
    index = _j1939_find_rx(self, source, destination);
    if (!J1939_BUFFER_VALID(index))
    {
        return;
    }

    if (packet->sequence != J1939_POOL(self, index).next_sequence)
    {
        _j1939_handle_bad_rx_sequence(self, index);
        return;
    }

    remaining_bytes = (uint16_t)(J1939_POOL(self, index).length - J1939_POOL(self, index).offset);
    copy_len = (remaining_bytes > J1939_TP_PACKET_DATA_SIZE) ? J1939_TP_PACKET_DATA_SIZE : (uint8_t)remaining_bytes;
    (void)memcpy(&J1939_POOL(self, index).data[J1939_POOL(self, index).offset],
                 packet->payload, copy_len);
    J1939_POOL(self, index).offset = (uint16_t)(J1939_POOL(self, index).offset + copy_len);
    J1939_POOL(self, index).next_sequence++;
    J1939_POOL(self, index).timeout = J1939_TP_T1_TIMEOUT_US;

    if (J1939_POOL(self, index).offset >= J1939_POOL(self, index).length)
    {
        _j1939_finish_rx(self, index);
        return;
    }

    if (J1939_POOL(self, index).broadcast)
    {
        return;
    }
    if (J1939_POOL(self, index).block_remaining > 0U)
    {
        J1939_POOL(self, index).block_remaining--;
    }
    if (J1939_POOL(self, index).block_remaining > 0U)
    {
        return;
    }

    remaining_packets = (uint8_t)(J1939_POOL(self, index).packet_count - (J1939_POOL(self, index).next_sequence - 1U));
    J1939_POOL(self, index).block_remaining = J1939_POOL(self, index).block_size;
    if (J1939_POOL(self, index).block_remaining > remaining_packets)
    {
        J1939_POOL(self, index).block_remaining = remaining_packets;
    }
    J1939_POOL(self, index).timeout = J1939_TP_T2_TIMEOUT_US;
    result = _j1939_send_cts(self,
                              J1939_POOL(self, index).source_address,
                              J1939_POOL(self, index).pgn,
                              J1939_POOL(self, index).block_remaining,
                              J1939_POOL(self, index).next_sequence);
    if (result != 0)
    {
        const uint32_t pgn = J1939_POOL(self, index).pgn;

        _j1939_release_buffer(self, index);
        _j1939_report_error(self, result, pgn);
    }
}

static void _j1939_send_next_dt(j1939_t self, size_t index)
{
    _Alignas(uint32_t) union j1939_tp_dt_view packet = {
        .sequence = 0U,
        .payload = {0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU},
    };
    uint8_t copy_len;
    uint16_t remaining_bytes;
    bool broadcast_complete;
    bool broadcast;
    uint32_t pgn;
    error_t result;

    if ((J1939_POOL(self, index).owner != J1939_BUFFER_TX) ||
        J1939_POOL(self, index).waiting_cts ||
        (J1939_POOL(self, index).next_sequence == 0U))
    {
        return;
    }
    if ((J1939_POOL(self, index).next_sequence > J1939_POOL(self, index).packet_count) ||
        (J1939_POOL(self, index).offset >= J1939_POOL(self, index).length))
    {
        if (!J1939_POOL(self, index).broadcast)
        {
            J1939_POOL(self, index).waiting_cts = true;
            J1939_POOL(self, index).timeout = J1939_TP_T3_TIMEOUT_US;
            return;
        }

        _j1939_release_buffer(self, index);
        return;
    }
    if ((!J1939_POOL(self, index).broadcast) && (J1939_POOL(self, index).block_remaining == 0U))
    {
        J1939_POOL(self, index).waiting_cts = true;
        J1939_POOL(self, index).timeout = J1939_TP_T3_TIMEOUT_US;
        return;
    }

    packet.sequence = (uint8_t)J1939_POOL(self, index).next_sequence;
    broadcast = J1939_POOL(self, index).broadcast;
    pgn = J1939_POOL(self, index).pgn;

    remaining_bytes = (uint16_t)(J1939_POOL(self, index).length - J1939_POOL(self, index).offset);
    copy_len = (remaining_bytes > J1939_TP_PACKET_DATA_SIZE) ? J1939_TP_PACKET_DATA_SIZE : (uint8_t)remaining_bytes;
    (void)memcpy(packet.payload,
                 &J1939_POOL(self, index).data[J1939_POOL(self, index).offset],
                 copy_len);

    /* 在调用 on_send 之前先提交状态，避免重入导致状态错乱 */
    J1939_POOL(self, index).offset = (uint16_t)(J1939_POOL(self, index).offset + copy_len);
    J1939_POOL(self, index).next_sequence++;
    if (!J1939_POOL(self, index).broadcast && (J1939_POOL(self, index).block_remaining > 0U))
    {
        J1939_POOL(self, index).block_remaining--;
    }
    if (!J1939_POOL(self, index).broadcast &&
        ((J1939_POOL(self, index).offset >= J1939_POOL(self, index).length) ||
         (J1939_POOL(self, index).block_remaining == 0U)))
    {
        J1939_POOL(self, index).waiting_cts = true;
    }
    J1939_POOL(self, index).gap = J1939_POOL(self, index).broadcast ? J1939_TP_BAM_PACKET_GAP_US : 0UL;
    J1939_POOL(self, index).timeout = broadcast
                                           ? J1939_TP_BAM_TIMEOUT_US
                                           : J1939_TP_T3_TIMEOUT_US;
    broadcast_complete = J1939_POOL(self, index).broadcast &&
                         (J1939_POOL(self, index).offset >=
                          J1939_POOL(self, index).length);
    if (broadcast_complete)
    {
        J1939_POOL(self, index).owner = J1939_BUFFER_DELIVERING;
    }

    result = _j1939_send_frame(
        self,
        _j1939_make_id(J1939_PRIORITY_TRANSPORT, J1939_PGN_TP_DT,
                       J1939_POOL(self, index).destination_address,
                       self->config.addr),
        packet.bytes, J1939_CAN_DATA_SIZE);

    if (result != 0)
    {
        if (broadcast)
        {
            if (((J1939_POOL(self, index).owner == J1939_BUFFER_TX) ||
                 (J1939_POOL(self, index).owner == J1939_BUFFER_DELIVERING)) &&
                (J1939_POOL(self, index).pgn == pgn))
            {
                _j1939_release_buffer(self, index);
            }
        }
        else
        {
            _j1939_release_buffer(self, index);
        }
        _j1939_report_error(self, result, pgn);
        return;
    }

    if (!broadcast_complete)
    {
        return;
    }

    if (J1939_POOL(self, index).owner == J1939_BUFFER_DELIVERING)
    {
        _j1939_release_buffer(self, index);
    }
}

static void _j1939_tx_step(j1939_t self, size_t index)
{
    while ((J1939_POOL(self, index).owner == J1939_BUFFER_TX) &&
           (!J1939_POOL(self, index).waiting_cts) &&
           (J1939_POOL(self, index).gap == 0U))
    {
        const uint16_t sequence_before = J1939_POOL(self, index).next_sequence;

        _j1939_send_next_dt(self, index);
        if ((J1939_POOL(self, index).owner != J1939_BUFFER_TX) ||
            (J1939_POOL(self, index).next_sequence == sequence_before))
        {
            break;
        }
    }
}

static uint32_t _j1939_make_id(uint8_t priority, uint32_t pgn, uint8_t da,
                               uint8_t source)
{
    uint32_t id_view = 0UL;
    uint8_t pdu_format;

    pgn = _j1939_normalize_pgn(pgn);
    pdu_format = J1939_PGN_PF(pgn);

    (void)U32_SET_FIELD(id_view,
                        J1939_ID_VIEW_OFFSET + J1939_ID_PRIORITY_OFFSET,
                        3U, priority);
    (void)U32_SET_FIELD(id_view,
                        J1939_ID_VIEW_OFFSET + J1939_ID_EDP_OFFSET,
                        1U, J1939_PGN_FIELD(pgn, J1939_PGN_EDP_OFFSET, 1U));
    (void)U32_SET_FIELD(id_view,
                        J1939_ID_VIEW_OFFSET + J1939_ID_DP_OFFSET,
                        1U, J1939_PGN_FIELD(pgn, J1939_PGN_DP_OFFSET, 1U));
    (void)U32_SET_FIELD(id_view,
                        J1939_ID_VIEW_OFFSET + J1939_ID_PF_OFFSET,
                        8U, pdu_format);
    (void)U32_SET_FIELD(
        id_view, J1939_ID_VIEW_OFFSET + J1939_ID_PS_OFFSET, 8U,
        (pdu_format < J1939_PDU2_FORMAT_MIN) ? da : J1939_PGN_PS(pgn));
    (void)U32_SET_FIELD(id_view,
                        J1939_ID_VIEW_OFFSET + J1939_ID_SA_OFFSET,
                        8U, source);

    return BE32_TO_CPU(id_view);
}

static bool _j1939_parse_id(uint32_t id, struct j1939_id *out)
{
    uint8_t edp;

    if (J1939_ID_MASKED(id) != id)
    {
        return false;
    }

    edp = J1939_ID_EDP(id);
    if (edp != 0U)
    {
        return false;
    }

    out->priority = J1939_ID_PRIORITY(id);
    out->extended_data_page = edp;
    out->data_page = J1939_ID_DP(id);
    out->pdu_format = J1939_ID_PF(id);
    out->pdu_specific = J1939_ID_PS(id);
    out->source_address = J1939_ID_SA(id);

    return true;
}

static uint32_t _j1939_pgn_from_id(uint32_t id)
{
    uint32_t pgn_view = 0UL;

    id = J1939_ID_MASKED(id);
    (void)U32_SET_FIELD(pgn_view,
                        J1939_PGN_VIEW_OFFSET + J1939_PGN_EDP_OFFSET,
                        1U, J1939_ID_EDP(id));
    (void)U32_SET_FIELD(pgn_view,
                        J1939_PGN_VIEW_OFFSET + J1939_PGN_DP_OFFSET,
                        1U, J1939_ID_DP(id));
    (void)U32_SET_FIELD(pgn_view,
                        J1939_PGN_VIEW_OFFSET + J1939_PGN_PF_OFFSET,
                        8U, J1939_ID_PF(id));
    if (!J1939_ID_IS_PDU1(id))
    {
        (void)U32_SET_FIELD(pgn_view,
                            J1939_PGN_VIEW_OFFSET + J1939_PGN_PS_OFFSET,
                            8U, J1939_ID_PS(id));
    }

    return BE32_TO_CPU(pgn_view);
}

error_t j1939_init(j1939_t self, const struct j1939_config *config)
{
    J1939_ASSERT(self != NULL, EINVAL);
    J1939_ASSERT(config != NULL, EINVAL);

    if ((config->addr >= J1939_NULL_ADDRESS) ||
        (config->on_send == NULL))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;

    return 0;
}

j1939_t j1939_create(const struct j1939_config *config)
{
    j1939_t self;

    if (config == NULL)
    {
        return NULL;
    }
    self = (j1939_t)malloc(sizeof(struct j1939));
    if (self == NULL)
    {
        return NULL;
    }
    if (j1939_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t j1939_delete(j1939_t *self)
{
    J1939_ASSERT(self != NULL, EINVAL);
    J1939_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

error_t j1939_on_step(j1939_t self, uint32_t elapsed_us)
{
    J1939_ASSERT(self != NULL, EINVAL);

    size_t index;

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        if ((J1939_POOL(self, index).owner != J1939_BUFFER_RX) &&
            (J1939_POOL(self, index).owner != J1939_BUFFER_TX))
        {
            continue;
        }
        if (J1939_POOL(self, index).timeout > 0UL)
        {
            J1939_POOL(self, index).timeout =
                (elapsed_us >= J1939_POOL(self, index).timeout)
                    ? 0UL
                    : (J1939_POOL(self, index).timeout - elapsed_us);
        }
        if ((J1939_POOL(self, index).owner == J1939_BUFFER_TX) &&
            (J1939_POOL(self, index).gap > 0UL))
        {
            J1939_POOL(self, index).gap =
                (elapsed_us >= J1939_POOL(self, index).gap)
                    ? 0UL
                    : (J1939_POOL(self, index).gap - elapsed_us);
        }
    }

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        if (J1939_POOL(self, index).owner == J1939_BUFFER_RX)
        {
            if (J1939_POOL(self, index).timeout != 0UL)
            {
                continue;
            }

            {
                const uint32_t pgn = J1939_POOL(self, index).pgn;
                const uint8_t source = J1939_POOL(self, index).source_address;
                const bool broadcast = J1939_POOL(self, index).broadcast;

                _j1939_release_buffer(self, index);
                if (!broadcast)
                {
                    (void)_j1939_send_abort(self, source, pgn,
                                             J1939_TP_ABORT_TIMEOUT);
                }
                _j1939_report_error(self, ETIMEDOUT, pgn);
            }
            continue;
        }
        if (J1939_POOL(self, index).owner != J1939_BUFFER_TX)
        {
            continue;
        }
        if (J1939_POOL(self, index).timeout == 0UL)
        {
            const uint32_t pgn = J1939_POOL(self, index).pgn;
            const uint8_t destination =
                J1939_POOL(self, index).destination_address;
            const bool broadcast = J1939_POOL(self, index).broadcast;

            _j1939_release_buffer(self, index);
            if (!broadcast)
            {
                (void)_j1939_send_abort(self, destination, pgn,
                                         J1939_TP_ABORT_TIMEOUT);
            }
            _j1939_report_error(self, ETIMEDOUT, pgn);
            continue;
        }
        _j1939_tx_step(self, index);
    }

    return 0;
}

error_t j1939_on_busoff(j1939_t self)
{
    J1939_ASSERT(self != NULL, EINVAL);

    size_t index;

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        if ((J1939_POOL(self, index).owner == J1939_BUFFER_RX) ||
            (J1939_POOL(self, index).owner == J1939_BUFFER_TX))
        {
            J1939_POOL(self, index).owner = J1939_BUFFER_BUSOFF;
        }
    }

    for (index = 0U; index < (size_t)J1939_BUFFER_POOL_SIZE; index++)
    {
        uint32_t pgn;

        if (J1939_POOL(self, index).owner != J1939_BUFFER_BUSOFF)
        {
            continue;
        }

        pgn = J1939_POOL(self, index).pgn;
        _j1939_release_buffer(self, index);
        _j1939_report_error(self, ENODEV, pgn);
    }

    return 0;
}

error_t j1939_on_recv(j1939_t self, const struct j1939_frame *frame)
{
    J1939_ASSERT(self != NULL, EINVAL);
    J1939_ASSERT(frame != NULL, EINVAL);

    uint32_t pgn;
    struct j1939_id parsed_id;

    if ((frame->ide == 0U) || (frame->rtr != 0U) || (frame->dlc > J1939_CAN_DATA_SIZE))
    {
        return EINVAL;
    }
    if (!_j1939_parse_id(frame->id, &parsed_id))
    {
        return EINVAL;
    }
    if (parsed_id.source_address == J1939_GLOBAL_ADDRESS)
    {
        return EINVAL;
    }
    if (parsed_id.source_address == J1939_NULL_ADDRESS)
    {
        return 0;
    }
    if ((parsed_id.pdu_format < J1939_PDU2_FORMAT_MIN) &&
        (parsed_id.pdu_specific != self->config.addr) &&
        (parsed_id.pdu_specific != J1939_GLOBAL_ADDRESS))
    {
        return 0;
    }

    pgn = _j1939_pgn_from_id(frame->id);
    if (pgn == J1939_PGN_TP_CM)
    {
        _j1939_handle_tp_cm(self, frame);
        return 0;
    }
    if (pgn == J1939_PGN_TP_DT)
    {
        _j1939_handle_tp_dt(self, frame);
        return 0;
    }
    if ((pgn == J1939_PGN_REQUEST) &&
        ((frame->dlc != sizeof(union j1939_request_view)) ||
         !_j1939_request_payload_valid(frame->data)))
    {
        _j1939_report_error(self, EINVAL, pgn);
        return 0;
    }

    _j1939_deliver_message(self, pgn, parsed_id.priority,
                            parsed_id.source_address,
                            J1939_ID_DESTINATION(frame->id), frame->data,
                            frame->dlc);
    return 0;
}

error_t j1939_send(j1939_t self, uint8_t priority, uint32_t pgn, uint8_t da,
                   const void *data, uint16_t len)
{
    J1939_ASSERT(self != NULL, EINVAL);
    J1939_ASSERT((data != NULL) || (len == 0U), EINVAL);

    size_t index;
    uint8_t packet_count;
    uint8_t pgn_page = 0U;
    _Alignas(uint32_t) union j1939_tp_cm_view cm;
    error_t result;

    if (priority > 7U)
    {
        return EINVAL;
    }
    if (J1939_PGN_MASKED(pgn) != pgn)
    {
        return EINVAL;
    }
    if (J1939_PGN_IS_PDU1(pgn) && (J1939_PGN_PS(pgn) != 0U))
    {
        return EINVAL;
    }
    if ((pgn == J1939_PGN_TP_CM) || (pgn == J1939_PGN_TP_DT))
    {
        return EINVAL;
    }
    if ((pgn == J1939_PGN_REQUEST) &&
        ((priority != J1939_PRIORITY_REQUEST) ||
         (len != sizeof(union j1939_request_view)) ||
         !_j1939_request_payload_valid((const uint8_t *)data)))
    {
        return EINVAL;
    }
    if (len > J1939_TP_BUFFER_SIZE)
    {
        return EINVAL;
    }
    if (J1939_PGN_IS_PDU1(pgn) == false)
    {
        da = J1939_GLOBAL_ADDRESS;
    }
    else if (da == J1939_NULL_ADDRESS)
    {
        return EINVAL;
    }

    if (len <= J1939_CAN_DATA_SIZE)
    {
        return _j1939_send_frame(
            self,
            _j1939_make_id(priority, pgn, da,
                           self->config.addr),
            (const uint8_t *)data, (uint8_t)len);
    }

    packet_count = J1939_PACKET_COUNT(len);
    if ((len < J1939_TP_MIN_LENGTH) || (len > J1939_TP_MAX_MESSAGE_SIZE) || (packet_count == 0U))
    {
        return EINVAL;
    }
    index = _j1939_find_tx(self, da);
    if (J1939_BUFFER_VALID(index))
    {
        return EBUSY;
    }

    index = _j1939_alloc_buffer(self, J1939_BUFFER_TX);
    if (!J1939_BUFFER_VALID(index))
    {
        return ENOSPC;
    }

    J1939_POOL(self, index).owner = J1939_BUFFER_TX;
    J1939_POOL(self, index).broadcast = (da == J1939_GLOBAL_ADDRESS);
    J1939_POOL(self, index).waiting_cts = !J1939_POOL(self, index).broadcast;
    pgn = _j1939_normalize_pgn(pgn);
    J1939_POOL(self, index).pgn = pgn;
    J1939_POOL(self, index).source_address = self->config.addr;
    J1939_POOL(self, index).destination_address = J1939_POOL(self, index).broadcast ? J1939_GLOBAL_ADDRESS : da;
    J1939_POOL(self, index).length = len;
    J1939_POOL(self, index).packet_count = packet_count;
    J1939_POOL(self, index).next_sequence = 1U;
    J1939_POOL(self, index).block_size = J1939_TP_DEFAULT_BLOCK_SIZE;
    J1939_POOL(self, index).block_remaining = J1939_POOL(self, index).broadcast ? packet_count : 0U;
    J1939_POOL(self, index).offset = 0U;
    J1939_POOL(self, index).timeout = J1939_POOL(self, index).broadcast
                                           ? J1939_TP_BAM_TIMEOUT_US
                                           : J1939_TP_T3_TIMEOUT_US;
    J1939_POOL(self, index).gap = J1939_POOL(self, index).broadcast ? J1939_TP_BAM_PACKET_GAP_US : 0UL;
    (void)memcpy(J1939_POOL(self, index).data, data, len);

    (void)J1939_SET_PGN_PAGE(pgn_page, pgn);
    cm = (union j1939_tp_cm_view){
        .control = J1939_POOL(self, index).broadcast
                       ? J1939_TP_CM_BAM
                       : J1939_TP_CM_RTS,
        .rts_bam = {
            .length = CPU_TO_LE16(len),
            .packet_count = packet_count,
            .max_block_size = J1939_POOL(self, index).broadcast
                                  ? 0xFFU
                                  : J1939_TP_DEFAULT_BLOCK_SIZE,
        },
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)pgn),
            .page = pgn_page,
        },
    };

    result = _j1939_send_frame(
        self,
        _j1939_make_id(J1939_PRIORITY_TRANSPORT,
                       J1939_PGN_TP_CM,
                       J1939_POOL(self, index).destination_address,
                       self->config.addr),
        cm.bytes, J1939_CAN_DATA_SIZE);
    if (result != 0)
    {
        _j1939_release_buffer(self, index);
        return result;
    }

    return 0;
}

error_t j1939_request(j1939_t self, uint32_t req_pgn, uint8_t da)
{
    J1939_ASSERT(self != NULL, EINVAL);

    uint8_t pgn_page = 0U;
    _Alignas(uint32_t) union j1939_request_view request;

    if (J1939_PGN_MASKED(req_pgn) != req_pgn)
    {
        return EINVAL;
    }
    if (J1939_PGN_IS_PDU1(req_pgn) && (J1939_PGN_PS(req_pgn) != 0U))
    {
        return EINVAL;
    }

    req_pgn = _j1939_normalize_pgn(req_pgn);
    (void)J1939_SET_PGN_PAGE(pgn_page, req_pgn);
    request = (union j1939_request_view){
        .pgn = {
            .low = CPU_TO_LE16((uint16_t)req_pgn),
            .page = pgn_page,
        },
    };
    return j1939_send(self, J1939_PRIORITY_REQUEST, J1939_PGN_REQUEST, da,
                      request.bytes, sizeof(request.bytes));
}

static void _j1939_abort_tx(j1939_t self, size_t index, uint8_t reason)
{
    if (J1939_POOL(self, index).owner != J1939_BUFFER_TX)
    {
        return;
    }

    {
        const bool broadcast = J1939_POOL(self, index).broadcast;
        const uint8_t destination =
            J1939_POOL(self, index).destination_address;
        const uint32_t pgn = J1939_POOL(self, index).pgn;

        _j1939_release_buffer(self, index);
        if (!broadcast)
        {
            (void)_j1939_send_abort(self, destination, pgn, reason);
        }
    }
}
