/// @file  dynamixel_define.h
/// @brief DYNAMIXEL Protocol 2.0 从机对外公开的类型与常量。
#ifndef _DYNAMIXEL_DEFINE_H_
#define _DYNAMIXEL_DEFINE_H_

#include "dynamixel_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef _ERROR_T_DEFINED
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

/* 解析器与协议测试共用的线上字节视图。 */
#define DYNAMIXEL_HEADER_SIZE 4U
#define DYNAMIXEL_PREFIX_SIZE 7U
#define DYNAMIXEL_FRAME_CRC_SIZE 2U

#pragma pack(push, 1)
struct dynamixel_prefix_view {
    uint8_t header[DYNAMIXEL_HEADER_SIZE];
    uint8_t id;
    uint16_t length;
};
struct dynamixel_frame_view {
    struct dynamixel_prefix_view prefix;
    uint8_t instruction;
    uint8_t params[];
};
struct dynamixel_status_view {
    struct dynamixel_prefix_view prefix;
    uint8_t instruction;
    uint8_t error;
    uint8_t params[];
};
#pragma pack(pop)

_Static_assert(sizeof(struct dynamixel_prefix_view) == DYNAMIXEL_PREFIX_SIZE,
               "DYNAMIXEL prefix view size mismatch");
_Static_assert(offsetof(struct dynamixel_prefix_view, header) == 0U,
               "DYNAMIXEL header offset mismatch");
_Static_assert(offsetof(struct dynamixel_prefix_view, id) == 4U,
               "DYNAMIXEL ID offset mismatch");
_Static_assert(offsetof(struct dynamixel_prefix_view, length) == 5U,
               "DYNAMIXEL length offset mismatch");
_Static_assert(sizeof(struct dynamixel_frame_view) == 8U,
               "DYNAMIXEL frame view size mismatch");
_Static_assert(offsetof(struct dynamixel_frame_view, prefix) == 0U,
               "DYNAMIXEL frame prefix offset mismatch");
_Static_assert(offsetof(struct dynamixel_frame_view, instruction) == 7U,
               "DYNAMIXEL instruction offset mismatch");
_Static_assert(offsetof(struct dynamixel_frame_view, params) == 8U,
               "DYNAMIXEL params offset mismatch");
_Static_assert(sizeof(struct dynamixel_status_view) == 9U,
               "DYNAMIXEL status view size mismatch");
_Static_assert(offsetof(struct dynamixel_status_view, error) == 8U,
               "DYNAMIXEL status error offset mismatch");

/// @brief DYNAMIXEL Protocol 2.0 指令字段取值。
/// @note 线上指令字段为 1 个字节，可能携带不在本集合内的取值；解析侧的比较
///       必须能够容忍未知取值。
typedef enum dynamixel_instruction_t
{
    DYNAMIXEL_INST_PING = 0x01U,
    DYNAMIXEL_INST_READ = 0x02U,
    DYNAMIXEL_INST_WRITE = 0x03U,
    DYNAMIXEL_INST_REG_WRITE = 0x04U,
    DYNAMIXEL_INST_ACTION = 0x05U,
    DYNAMIXEL_INST_FACTORY_RESET = 0x06U,
    DYNAMIXEL_INST_REBOOT = 0x08U,
    DYNAMIXEL_INST_CLEAR = 0x10U,
    DYNAMIXEL_INST_CONTROL_TABLE_BACKUP = 0x20U,
    DYNAMIXEL_INST_STATUS = 0x55U, ///< Status 包的指令字段。
    DYNAMIXEL_INST_SYNC_READ = 0x82U,
    DYNAMIXEL_INST_SYNC_WRITE = 0x83U,
    DYNAMIXEL_INST_FAST_SYNC_READ = 0x8AU,
    DYNAMIXEL_INST_BULK_READ = 0x92U,
    DYNAMIXEL_INST_BULK_WRITE = 0x93U,
    DYNAMIXEL_INST_FAST_BULK_READ = 0x9AU
} dynamixel_instruction_t;

#define DYNAMIXEL_ID_MAX 0xFCU
#define DYNAMIXEL_BROADCAST_ID 0xFEU
#define DYNAMIXEL_NOT_A_MEMBER 0xFFU

/// @brief 支持的总线波特率。
/// @details 每个枚举项的数值即选择该速率的 DYNAMIXEL Baud Rate 寄存器
///          编码，因此应用可以直接把该值写入自己的控制表。
///          该集合是封闭的：组件不接受其他任何速率，
///          这让所有依赖波特率的量都只需查表，
///          而不需要在运行期做除法。
///          DYNAMIXEL_BAUD_DISABLED 表示不使用基于波特率的广播 Ping
///          间隔；它不对应寄存器编码。
typedef enum dynamixel_baud_t
{
    DYNAMIXEL_BAUD_9600 = 0,    ///< 9600 bps。
    DYNAMIXEL_BAUD_57600 = 1,   ///< 57600 bps。
    DYNAMIXEL_BAUD_115200 = 2,  ///< 115200 bps。
    DYNAMIXEL_BAUD_1000000 = 3, ///< 1000000 bps。
    DYNAMIXEL_BAUD_2000000 = 4, ///< 2000000 bps。
    DYNAMIXEL_BAUD_3000000 = 5, ///< 3000000 bps。
    DYNAMIXEL_BAUD_4000000 = 6, ///< 4000000 bps。
    DYNAMIXEL_BAUD_4500000 = 7, ///< 4500000 bps。
    DYNAMIXEL_BAUD_DISABLED = 8 ///< 不使用基于波特率的广播 Ping 时隙间隔。
} dynamixel_baud_t;

/// @brief 控制表可选的波特率数量。
#define DYNAMIXEL_BAUD_RATE_COUNT 8U

#define DYNAMIXEL_ERROR_NONE 0x00U
#define DYNAMIXEL_ERROR_RESULT_FAIL 0x01U
#define DYNAMIXEL_ERROR_INSTRUCTION 0x02U
#define DYNAMIXEL_ERROR_CRC 0x03U
#define DYNAMIXEL_ERROR_DATA_RANGE 0x04U
#define DYNAMIXEL_ERROR_DATA_LENGTH 0x05U
#define DYNAMIXEL_ERROR_DATA_LIMIT 0x06U
#define DYNAMIXEL_ERROR_ACCESS 0x07U
#define DYNAMIXEL_ERROR_ALERT 0x80U

struct dynamixel;
typedef struct dynamixel *dynamixel_t;

/// @brief 投递给 `on_write` 的、已完成校验的控制表写请求。
struct dynamixel_write
{
    bool reg; ///< `true` 表示 Reg Write 登记；`false` 表示立即 Write 或组 Write。
    uint16_t addr; ///< 本地控制表的字节地址，采用 CPU 字节序。
    uint16_t length; ///< `data` 中的字节数，非零。
    const void *data; ///< 纯写入字节，不含地址前缀；仅在回调期间有效。
};

/// @brief 投递给 `on_read` 的、已完成校验的控制表读请求。
struct dynamixel_read
{
    uint16_t addr; ///< 本地控制表的字节地址，采用 CPU 字节序。
    void *data; ///< 组件自有的可写存储区，容量恰为 `length` 字节；仅在回调期间有效。
    uint16_t length; ///< 请求的字节数，非零；已针对地址与本地容量完成校验。
};

/// @brief DYNAMIXEL 从机运行期配置。
/// @note 操作回调返回 0..255 作为原始协议状态；负的 errno 表示抑制本次应答。
///       大于 255 的取值违反契约，将被丢弃。
struct dynamixel_config
{
    uint8_t id;
    uint16_t model_number; ///< 自动 Ping 应答中上报的控制表型号编号；任意 16 位取值均合法。
    uint8_t firmware_version; ///< 自动 Ping 应答中上报的控制表固件版本。
    uint16_t timeout; ///< 残缺包的接收超时，单位微秒；0 表示禁用。最大 65535 us。
    dynamixel_baud_t baud; ///< 总线波特率选择。`DYNAMIXEL_BAUD_DISABLED` 表示禁用基于波特率的广播 Ping 间隔。
    uint32_t return_delay_us; ///< 本从机自身的 Return Delay Time，单位微秒，在每次单播应答和组内首个有序应答前无上限地施加；0 表示使用 `DYNAMIXEL_RETURN_DELAY_US`。广播 Ping 时隙延迟还会把该基准值限制在 `DYNAMIXEL_BACKOFF_MAX_US` 以内。
    void (*on_send)(const void *data, uint32_t len); ///< 可选的同步发送钩子：接收一个完整的普通包或一段 Fast 链分片。数据仅在调用期间有效；若用于 DMA/异步发送，请自行拷贝。不要重入或重新初始化 self。
    /// @brief 为任意被接受的 Read 变体填充恰好所请求的控制表字节。
    /// @param self [in,out] 发起调用的实例；请求的 id/instruction/member_index 可读；禁止重入同一实例的 API。
    /// @param request [in] 不可变的请求描述符；其 `data` 指向组件自有的可写输出存储区，描述符与该存储区仅在本次同步回调期间有效。
    /// @return 数据完全初始化时返回 0 或仅含 Alert；发生协议错误时返回原始 DYNAMIXEL_ERROR_* 字节；负的 errno 表示抑制本次应答且不做转换。NULL 表示禁用读。
    error_t (*on_read)(dynamixel_t self, const struct dynamixel_read *request);
    /// @brief 在校验之后执行或登记普通 Write、Sync、Bulk 或 Reg Write。
    /// @param self [in,out] 发起调用的实例；请求元数据可读；禁止重入同一实例的 API。
    /// @param request [in] 组件自有的、已校验的请求，仅在本次同步回调期间借用；`reg` 用于选择延迟执行的 Reg Write 登记。
    /// @return 原始协议状态字节；负的 errno 表示抑制本次应答；广播写始终不应答。NULL 表示禁用写。
    error_t (*on_write)(dynamixel_t self, const struct dynamixel_write *request);
    /// @brief 在参数形态校验之后执行 Action、Reboot、Reset、Clear 或 Backup。
    /// @param self [in,out] 发起调用的实例；禁止重入同一实例的 API，包括 init/delete。
    /// @param instruction [in] 已校验的控制指令；Ping 与未知指令由内部处理。
    /// @param data [in] 参数，仅在本次同步回调期间借用；len 为零时不得解引用。
    /// @param len [in] 该指令的确切参数个数。
    /// @return 原始协议状态字节；负的 errno 表示抑制本次应答；广播控制始终不应答。NULL 表示禁用这些操作。
    error_t (*on_control)(dynamixel_t self, dynamixel_instruction_t instruction, const void *data, uint16_t len);
};

/// @brief DYNAMIXEL 从机协议对象。
/// @note 应静态分配该对象并用 `dynamixel_init` 初始化；在请求处理过程中
///       绝不可拷贝它。
///       应用只可读取标记为"app-readable"的字段，且只能在回调内部读取；
///       其余全部字段都是协议私有状态。
///       除通过 API 之外，在 `dynamixel_init` 之外写入任何字段都是未定义行为。
struct dynamixel
{
    /* 请求元数据，回调期间对应用可读。 */
    struct
    {
        uint8_t id; ///< 应用可读：请求 ID；组请求时为 `DYNAMIXEL_BROADCAST_ID`。
        uint8_t instruction; ///< 应用可读：当前服务的指令，例如用于只接受普通 Write。
        uint8_t member_index; ///< 应用可读：在组列表中的位置；非组成员为 `DYNAMIXEL_NOT_A_MEMBER`。
        uint8_t broadcast_next_index; ///< 尚未计分的最早前驱槽位；会忽略过期或重复的应答。
        uint8_t broadcast_member_ids[DYNAMIXEL_ID_MAX + 1U]; ///< 按请求列表顺序捕获的成员 ID。
    };
    struct
    {
        uint16_t timeout_us; ///< 残缺包接收超时的剩余时间，单位微秒。
        uint32_t index;
        uint32_t rx_skip; ///< 无关广播聚合帧中剩余待跳过的字节数；其原始数据不得被重新扫描。
        uint32_t broadcast_base_us; ///< 有上限的广播 Return Delay Time，仅用作 Ping 时隙延迟的基准。
    };
    struct
    {
        bool pending; ///< 应用可读：一个 Status 包仍在 `tx_buffer` 中等待其回退时间或 Return Delay Time。
        bool pending_broadcast; ///< 当当前等待属于广播请求时为真，此时在收到一个完整的外来 Status 帧后可以重新锚定。
        uint32_t pending_length; ///< 待定 Status 包的线上长度，单位字节。
        uint32_t pending_us; ///< 广播应答回退时间或 Return Delay Time 的剩余量，单位微秒。
    };
    struct dynamixel_config config; ///< 应用可读：生效中的配置；只能通过重新初始化来变更。
    struct
    {
        bool fast_active; ///< 有一条 Fast 读链处于活动状态。
        bool fast_waiting; ///< 本地分片正在等待已校验的前驱分片。
        bool fast_receiving; ///< 一个已校验的聚合前缀选择了流式接收。
        uint16_t fast_crc; ///< 累计的聚合 CRC，包含此前的 CRC 字节。
        uint16_t fast_total_length; ///< 聚合帧的线上 Length 字段。
        uint16_t fast_received_crc;
        uint32_t fast_rx_count;
        uint32_t fast_remaining; ///< 发出本地分片后仍需排空的原始后缀字节数。
        uint8_t fast_segment_index;
        uint32_t fast_segment_offset;
        uint16_t fast_lengths[DYNAMIXEL_ID_MAX + 1U]; ///< 各分片的预期数据长度。
    };
    struct
    {
        _Alignas(uint32_t) uint8_t rx_buffer[DYNAMIXEL_BUFFER_SIZE];
        _Alignas(uint32_t) uint8_t tx_buffer[DYNAMIXEL_BUFFER_SIZE];
    };
};

#endif /* _DYNAMIXEL_DEFINE_H_ */
