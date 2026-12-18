#ifndef _CANOPEN_DEFINE_H_
#define _CANOPEN_DEFINE_H_

#include "canopen_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

#define CANOPEN_CAN_DATA_SIZE 8U
#define CANOPEN_CAN_STD_ID_MASK 0x7FFUL
#define CANOPEN_CAN_EXT_ID_MASK 0x1FFFFFFFUL

#define CANOPEN_COB_ID_NMT            0x000UL
#define CANOPEN_COB_ID_SYNC_DEFAULT   0x080UL
#define CANOPEN_COB_ID_EMCY_BASE      0x080UL
#define CANOPEN_COB_ID_TIME_DEFAULT   0x100UL
#define CANOPEN_COB_ID_TPDO1_BASE     0x180UL
#define CANOPEN_COB_ID_RPDO1_BASE     0x200UL
#define CANOPEN_COB_ID_SDO_TX_BASE    0x580UL
#define CANOPEN_COB_ID_SDO_RX_BASE    0x600UL
#define CANOPEN_COB_ID_HEARTBEAT_BASE 0x700UL

#define CANOPEN_COB_FLAG_INVALID      0x80000000UL
#define CANOPEN_COB_FLAG_RTR_DISABLED 0x40000000UL
#define CANOPEN_COB_FLAG_EXTENDED     0x20000000UL
#define CANOPEN_COB_VALUE_MASK        0x1FFFFFFFUL
#define CANOPEN_SYNC_FLAG_PRODUCER    0x40000000UL
#define CANOPEN_TIME_FLAG_CONSUMER    0x80000000UL
#define CANOPEN_TIME_FLAG_PRODUCER    0x40000000UL

#define CANOPEN_OD_INDEX_DEVICE_TYPE        0x1000U
#define CANOPEN_OD_INDEX_ERROR_REGISTER     0x1001U
#define CANOPEN_OD_INDEX_MANUFACTURER_STATUS 0x1002U
#define CANOPEN_OD_INDEX_ERROR_HISTORY      0x1003U
#define CANOPEN_OD_INDEX_SYNC_COB_ID        0x1005U
#define CANOPEN_OD_INDEX_COMM_CYCLE_US      0x1006U
#define CANOPEN_OD_INDEX_SYNC_WINDOW_US     0x1007U
#define CANOPEN_OD_INDEX_DEVICE_NAME        0x1008U
#define CANOPEN_OD_INDEX_HARDWARE_VERSION   0x1009U
#define CANOPEN_OD_INDEX_SOFTWARE_VERSION   0x100AU
#define CANOPEN_OD_INDEX_GUARD_TIME         0x100CU
#define CANOPEN_OD_INDEX_LIFE_TIME_FACTOR   0x100DU
#define CANOPEN_OD_INDEX_STORE_PARAMETERS   0x1010U
#define CANOPEN_OD_INDEX_RESTORE_DEFAULTS   0x1011U
#define CANOPEN_OD_INDEX_TIME_COB_ID        0x1012U
#define CANOPEN_OD_INDEX_HIGH_RES_TIMESTAMP 0x1013U
#define CANOPEN_OD_INDEX_EMCY_COB_ID        0x1014U
#define CANOPEN_OD_INDEX_EMCY_INHIBIT       0x1015U
#define CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER 0x1016U
#define CANOPEN_OD_INDEX_HEARTBEAT_PRODUCER 0x1017U
#define CANOPEN_OD_INDEX_IDENTITY           0x1018U
#define CANOPEN_OD_INDEX_SYNC_OVERFLOW      0x1019U
#define CANOPEN_OD_INDEX_VERIFY_CONFIG      0x1020U
#define CANOPEN_OD_INDEX_STORE_EDS          0x1021U
#define CANOPEN_OD_INDEX_STORAGE_FORMAT     0x1022U
#define CANOPEN_OD_INDEX_OS_COMMAND         0x1023U
#define CANOPEN_OD_INDEX_OS_COMMAND_MODE    0x1024U
#define CANOPEN_OD_INDEX_OS_DEBUGGER        0x1025U
#define CANOPEN_OD_INDEX_OS_PROMPT          0x1026U
#define CANOPEN_OD_INDEX_MODULE_LIST        0x1027U
#define CANOPEN_OD_INDEX_EMCY_CONSUMER      0x1028U
#define CANOPEN_OD_INDEX_ERROR_BEHAVIOR     0x1029U

#define CANOPEN_OD_INDEX_SDO_SERVER_BASE 0x1200U
#define CANOPEN_OD_INDEX_SDO_CLIENT_BASE 0x1280U
#define CANOPEN_OD_INDEX_RPDO_COMM_BASE  0x1400U
#define CANOPEN_OD_INDEX_RPDO_MAP_BASE   0x1600U
#define CANOPEN_OD_INDEX_TPDO_COMM_BASE  0x1800U
#define CANOPEN_OD_INDEX_TPDO_MAP_BASE   0x1A00U

#define CANOPEN_STORE_SIGNATURE   0x65766173UL
#define CANOPEN_RESTORE_SIGNATURE 0x64616F6CUL

typedef enum canopen_nmt_command
{
    CANOPEN_NMT_CMD_START      = 0x01U,
    CANOPEN_NMT_CMD_STOP       = 0x02U,
    CANOPEN_NMT_CMD_PRE_OP     = 0x80U,
    CANOPEN_NMT_CMD_RESET_NODE = 0x81U,
    CANOPEN_NMT_CMD_RESET_COMM = 0x82U
} canopen_nmt_command_t;

typedef enum canopen_nmt_state
{
    CANOPEN_NMT_STATE_INITIALIZING = 0x00U,
    CANOPEN_NMT_STATE_STOPPED      = 0x04U,
    CANOPEN_NMT_STATE_OPERATIONAL  = 0x05U,
    CANOPEN_NMT_STATE_PRE_OP       = 0x7FU
} canopen_nmt_state_t;

typedef enum canopen_abort_code
{
    CANOPEN_ABORT_NONE                  = 0x00000000U,
    CANOPEN_ABORT_TOGGLE_BIT            = 0x05030000U,
    CANOPEN_ABORT_SDO_TIMEOUT           = 0x05040000U,
    CANOPEN_ABORT_INVALID_COMMAND       = 0x05040001U,
    CANOPEN_ABORT_INVALID_BLOCK_SIZE    = 0x05040002U,
    CANOPEN_ABORT_INVALID_SEQUENCE      = 0x05040003U,
    CANOPEN_ABORT_CRC                   = 0x05040004U,
    CANOPEN_ABORT_OUT_OF_MEMORY         = 0x05040005U,
    CANOPEN_ABORT_UNSUPPORTED_ACCESS    = 0x06010000U,
    CANOPEN_ABORT_WRITE_ONLY            = 0x06010001U,
    CANOPEN_ABORT_READ_ONLY             = 0x06010002U,
    CANOPEN_ABORT_NOT_EXIST             = 0x06020000U,
    CANOPEN_ABORT_NOT_MAPPABLE          = 0x06040041U,
    CANOPEN_ABORT_MAPPING_LENGTH        = 0x06040042U,
    CANOPEN_ABORT_PARAMETER_INCOMPATIBLE = 0x06040043U,
    CANOPEN_ABORT_INTERNAL_INCOMPATIBLE = 0x06040047U,
    CANOPEN_ABORT_HARDWARE              = 0x06060000U,
    CANOPEN_ABORT_LENGTH                = 0x06070010U,
    CANOPEN_ABORT_LENGTH_HIGH           = 0x06070012U,
    CANOPEN_ABORT_LENGTH_LOW            = 0x06070013U,
    CANOPEN_ABORT_SUB_NOT_EXIST         = 0x06090011U,
    CANOPEN_ABORT_INVALID_VALUE         = 0x06090030U,
    CANOPEN_ABORT_VALUE_HIGH            = 0x06090031U,
    CANOPEN_ABORT_VALUE_LOW             = 0x06090032U,
    CANOPEN_ABORT_MAX_LESS_THAN_MIN     = 0x06090036U,
    CANOPEN_ABORT_GENERAL               = 0x08000000U,
    CANOPEN_ABORT_DATA_STORE            = 0x08000020U,
    CANOPEN_ABORT_DATA_LOCAL            = 0x08000021U,
    CANOPEN_ABORT_DEVICE_STATE          = 0x08000022U,
    CANOPEN_ABORT_NO_DYNAMIC_DICTIONARY = 0x08000023U,
    CANOPEN_ABORT_NO_DATA               = 0x08000024U
} canopen_abort_code_t;

typedef enum canopen_dispatch
{
    CANOPEN_DISPATCH_UNCLAIMED = 0,
    CANOPEN_DISPATCH_HANDLED   = 1,
    CANOPEN_DISPATCH_REJECTED  = 2
} canopen_dispatch_t;

typedef enum canopen_object_code
{
    CANOPEN_OBJECT_NULL     = 0x00U,
    CANOPEN_OBJECT_DOMAIN   = 0x02U,
    CANOPEN_OBJECT_DEFTYPE  = 0x05U,
    CANOPEN_OBJECT_DEFSTRUCT = 0x06U,
    CANOPEN_OBJECT_VAR      = 0x07U,
    CANOPEN_OBJECT_ARRAY    = 0x08U,
    CANOPEN_OBJECT_RECORD   = 0x09U
} canopen_object_code_t;

typedef enum canopen_data_type
{
    CANOPEN_DATA_BOOLEAN        = 0x0001U,
    CANOPEN_DATA_INTEGER8       = 0x0002U,
    CANOPEN_DATA_INTEGER16      = 0x0003U,
    CANOPEN_DATA_INTEGER32      = 0x0004U,
    CANOPEN_DATA_UNSIGNED8      = 0x0005U,
    CANOPEN_DATA_UNSIGNED16     = 0x0006U,
    CANOPEN_DATA_UNSIGNED32     = 0x0007U,
    CANOPEN_DATA_REAL32         = 0x0008U,
    CANOPEN_DATA_VISIBLE_STRING = 0x0009U,
    CANOPEN_DATA_OCTET_STRING   = 0x000AU,
    CANOPEN_DATA_UNICODE_STRING = 0x000BU,
    CANOPEN_DATA_TIME_OF_DAY    = 0x000CU,
    CANOPEN_DATA_TIME_DIFFERENCE = 0x000DU,
    CANOPEN_DATA_DOMAIN         = 0x000FU,
    CANOPEN_DATA_INTEGER24      = 0x0010U,
    CANOPEN_DATA_REAL64         = 0x0011U,
    CANOPEN_DATA_INTEGER40      = 0x0012U,
    CANOPEN_DATA_INTEGER48      = 0x0013U,
    CANOPEN_DATA_INTEGER56      = 0x0014U,
    CANOPEN_DATA_INTEGER64      = 0x0015U,
    CANOPEN_DATA_UNSIGNED24     = 0x0016U,
    CANOPEN_DATA_UNSIGNED40     = 0x0018U,
    CANOPEN_DATA_UNSIGNED48     = 0x0019U,
    CANOPEN_DATA_UNSIGNED56     = 0x001AU,
    CANOPEN_DATA_UNSIGNED64     = 0x001BU
} canopen_data_type_t;

typedef enum canopen_od_access
{
    CANOPEN_OD_ACCESS_RO = 0,
    CANOPEN_OD_ACCESS_WO = 1,
    CANOPEN_OD_ACCESS_RW = 2
} canopen_od_access_t;

typedef enum canopen_od_operation
{
    CANOPEN_OD_QUERY = 0,
    CANOPEN_OD_READ,
    CANOPEN_OD_WRITE,
    CANOPEN_OD_ABORT
} canopen_od_operation_t;

typedef enum canopen_pdo_direction
{
    CANOPEN_PDO_PRODUCE = 0,
    CANOPEN_PDO_CONSUME = 1
} canopen_pdo_direction_t;

typedef enum canopen_sdo_direction
{
    CANOPEN_SDO_UPLOAD = 0,
    CANOPEN_SDO_DOWNLOAD = 1
} canopen_sdo_direction_t;

typedef enum canopen_sdo_mode
{
    CANOPEN_SDO_MODE_AUTO = 0,
    CANOPEN_SDO_MODE_EXPEDITED,
    CANOPEN_SDO_MODE_SEGMENTED,
    CANOPEN_SDO_MODE_BLOCK
} canopen_sdo_mode_t;

typedef enum canopen_sdo_state
{
    CANOPEN_SDO_STATE_IDLE = 0,
    CANOPEN_SDO_STATE_DOWNLOAD_INIT,
    CANOPEN_SDO_STATE_DOWNLOAD_SEGMENT,
    CANOPEN_SDO_STATE_DOWNLOAD_BLOCK,
    CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END,
    CANOPEN_SDO_STATE_UPLOAD_INIT,
    CANOPEN_SDO_STATE_UPLOAD_SEGMENT,
    CANOPEN_SDO_STATE_UPLOAD_BLOCK,
    CANOPEN_SDO_STATE_UPLOAD_BLOCK_ACK,
    CANOPEN_SDO_STATE_UPLOAD_BLOCK_END
} canopen_sdo_state_t;

typedef enum canopen_monitor_mode
{
    CANOPEN_MONITOR_HEARTBEAT = 0,
    CANOPEN_MONITOR_GUARDING  = 1
} canopen_monitor_mode_t;

typedef enum canopen_error_behavior
{
    CANOPEN_ERROR_BEHAVIOR_PRE_OP    = 0,
    CANOPEN_ERROR_BEHAVIOR_NO_CHANGE = 1,
    CANOPEN_ERROR_BEHAVIOR_STOPPED   = 2
} canopen_error_behavior_t;

struct canopen_slave;
typedef struct canopen_slave *canopen_slave_t;

struct canopen_master;
typedef struct canopen_master *canopen_master_t;

#if CANOPEN_ENABLE_305
/// CiA-305 规定的 LSS COB-ID。
#define CANOPEN_LSS_COB_ID_RX 0x7E5U
#define CANOPEN_LSS_COB_ID_TX 0x7E4U

/// LSS 命令标识符（数据域的第一个字节）。
#define CANOPEN_LSS_CMD_SWITCH_MODE_GLOBAL          0x04U
#define CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_VENDOR   0x40U
#define CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_PRODUCT  0x41U
#define CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_REVISION 0x42U
#define CANOPEN_LSS_CMD_SWITCH_MODE_SELECT_SERIAL   0x43U
#define CANOPEN_LSS_CMD_CONFIGURE_NODE_ID           0x11U
#define CANOPEN_LSS_CMD_CONFIGURE_BIT_TIMING        0x13U
#define CANOPEN_LSS_CMD_ACTIVATE_BIT_TIMING         0x15U
#define CANOPEN_LSS_CMD_STORE_CONFIGURATION         0x17U
#define CANOPEN_LSS_CMD_INQUIRE_NODE_ID             0x5EU
#define CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE       0x4CU
#define CANOPEN_LSS_CMD_IDENTIFY_REMOTE_SLAVE_STOP  0x4FU
#define CANOPEN_LSS_CMD_IDENTIFY_LSS_SLAVE          0x46U

struct canopen_lss_slave;

/// @brief 由 LSS 受控设备初始化器复制的配置。
struct canopen_lss_slave_config
{
    uint8_t node_id;
    uint32_t vendor_id;
    uint32_t product_code;
    uint32_t revision_number;
    uint32_t serial_number;
    /// 可选的同步存储回调；禁止对同一实例重入。
    void (*on_store)(void);
    /// 在首次延时之后同步应用标准波特率表索引。
    /// 成功返回 0，否则返回一个本地负 errno 值。失败时
    /// 必须保持原有的硬件时序。波特率激活必须提供该回调；
    /// 为 NULL 时返回 -ENOSYS。调用期间 self 为借用引用；禁止重入。
    error_t (*on_set_baudrate)(struct canopen_lss_slave *self, uint8_t table_index);
};

/// @brief 最近一次位时序激活的可观测状态。
typedef enum canopen_lss_baud_state
{
    CANOPEN_LSS_BAUD_IDLE = 0,
    CANOPEN_LSS_BAUD_WAIT,
    CANOPEN_LSS_BAUD_SETTLE,
    CANOPEN_LSS_BAUD_COMPLETE,
    CANOPEN_LSS_BAUD_FAILED
} canopen_lss_baud_state_t;

/// @brief LSS 受控设备运行时上下文。
struct canopen_lss_slave
{
    bool lss_mode;       ///< 处于 LSS 配置模式时为 true
    bool selected;       ///< 当前被选中的从站时为 true
    bool identify;       ///< identify 处于激活状态时为 true
    bool pending_baud;   ///< 切换前延时与切换后延时期间始终为 true
    uint8_t pending_baud_index;
    uint32_t pending_baud_delay_ms;
    uint32_t elapsed_us; ///< 延迟波特率切换的计时器（微秒）
    uint8_t node_id;     ///< 当前 node-ID
    uint32_t vendor_id;
    uint32_t product_code;
    uint32_t revision_number;
    uint32_t serial_number;
    void (*on_store)(void);  ///< 回调：持久化 node-id 与波特率
    /* 内部响应跟踪。 */
    bool response_pending;
    uint8_t response_cmd;
    uint32_t response_data;
    struct canopen_lss_slave_config config;
    struct
    {
        bool baud_configured; ///< 已收到受支持的候选索引。
        uint8_t selection_step; ///< 下一个期望的选择地址字段，取值 0..3。
        canopen_lss_baud_state_t baud_state;
        error_t baud_result; ///< 0 或最近一次回调的错误码；缺少钩子时为 -ENOSYS。
    };
};

#endif /* CANOPEN_ENABLE_305 */

#if CANOPEN_ENABLE_304
/// @brief CiA-304 安全通信配置。
struct canopen_safety_config
{
    uint32_t srdo_tx_cob_id_1;
    uint32_t srdo_tx_cob_id_2;
    uint32_t srdo_rx_cob_id_1;
    uint32_t srdo_rx_cob_id_2;
    uint8_t  tx_data_len;       ///< 当前编解码器中 1..5 个应用字节；0 表示禁用 TX。
    uint8_t  rx_data_len;       ///< 当前编解码器中 1..5 个应用字节；0 表示禁用 RX。
    uint32_t rx_timeout_ms;     ///< 完整对看门狗与配对超时，单位毫秒；0 表示两者都禁用。
    /// 可选的同步状态变更回调；禁止对同一实例重入。
    void (*on_safe_state)(bool safe);
    /// 可选的同步配对结果；data 仅在调用期间有效。
    /// 禁止对同一实例重入。
    void (*on_srdo_recv)(const uint8_t *data, uint8_t len, bool valid);
};

/// @brief CiA-304 安全通信运行时上下文。
struct canopen_safety
{
    struct canopen_safety_config config;
    bool initialized;
    bool safe_state;
    uint8_t tx_data[8];
    uint8_t tx_data_len;
    uint8_t tx_sequence;
    uint32_t last_rx_time_ms;
    uint16_t tx_crc;
    bool rx_pending;
    bool rx_first_valid;
    uint8_t rx_data_1[8];
    uint16_t rx_crc_1;
    uint32_t rx_timeout_ms;
    uint64_t rx_elapsed_us;     ///< 自初始化或最近一次有效完整对以来的微秒数。
    uint64_t rx_pair_elapsed_us; ///< 自待处理首帧以来的微秒数。
    uint32_t tx_elapsed_us;
    bool tx_pending_1;
    bool tx_pending_2;
};
#endif /* CANOPEN_ENABLE_304 */

#if CANOPEN_ENABLE_305
/// @brief LSS 管理器运行时上下文。
struct canopen_lss_master
{
    uint32_t vendor_id;
    uint32_t product_code;
    uint32_t revision_number;
    uint32_t serial_number;
    uint8_t address_field; ///< 当前正在匹配的字段（0=vendor，1=product，2=revision，3=serial）
};
#endif

#pragma pack(push, 1)
union canopen_payload
{
    uint8_t bytes[CANOPEN_CAN_DATA_SIZE];
    struct
    {
        uint8_t command;
        uint8_t node_id;
        uint8_t reserved[6];
    } nmt;
    struct
    {
        uint8_t counter;
        uint8_t reserved[7];
    } sync;
    struct
    {
        uint32_t milliseconds_le;
        uint16_t days_le;
        uint8_t reserved[2];
    } time;
    struct
    {
        uint16_t error_code_le;
        uint8_t error_register;
        uint8_t vendor[5];
    } emcy;
    struct
    {
        uint8_t command;
        uint16_t index_le;
        uint8_t subindex;
        uint8_t data[4];
    } sdo;
    struct
    {
        uint8_t command;
        uint8_t data[7];
    } sdo_segment;
    struct
    {
        uint8_t state;
        uint8_t reserved[7];
    } heartbeat;
};
#pragma pack(pop)

_Static_assert(sizeof(union canopen_payload) == CANOPEN_CAN_DATA_SIZE,
               "CANopen payload must occupy eight bytes");
_Static_assert(offsetof(union canopen_payload, sdo.index_le) == 1U,
               "SDO index must start at byte one");
_Static_assert(offsetof(union canopen_payload, sdo.data) == 4U,
               "SDO data must start at byte four");
_Static_assert(offsetof(union canopen_payload, emcy.vendor) == 3U,
               "EMCY vendor data must start at byte three");

struct canopen_frame
{
    uint32_t id;
    uint8_t ide;
    uint8_t rtr;
    uint8_t dlc;
    _Alignas(uint32_t) union canopen_payload payload;
};

struct canopen_identity
{
    uint8_t highest_subindex; ///< 0x1018 中已实现的最高子索引，取值范围 1..4；已实现的取值可以为零。
    uint32_t vendor_id;
    uint32_t product_code;
    uint32_t revision_number;
    uint32_t serial_number;
};

struct canopen_od_info
{
    canopen_object_code_t object_code;
    canopen_data_type_t data_type;
    canopen_od_access_t access;
    uint32_t size;
    bool pdo_mappable;
};

struct canopen_od_request
{
    canopen_od_operation_t operation;
    uint16_t index;
    uint8_t subindex;
    uint32_t offset;
    union
    {
        struct
        {
            struct canopen_od_info info;
        } query;
        struct
        {
            void *data;
            uint32_t capacity;
            uint32_t length;
            bool first;
            bool last;
        } read;
        struct
        {
            const void *data;
            uint32_t length;
            uint32_t total_size;
            bool first;
            bool last;
        } write;
        struct
        {
            canopen_abort_code_t code;
        } abort;
    };
};

struct canopen_pdo_mapping
{
    uint16_t index;
    uint8_t subindex;
    uint8_t bit_length;
};

struct canopen_pdo_config
{
    uint32_t cob_id;
    uint8_t transmission_type;
    uint16_t inhibit_time_100us;
    uint16_t event_timer_ms;
    uint8_t sync_start_value;
    struct canopen_pdo_mapping mapping[CANOPEN_PDO_MAPPING_MAX];
    uint8_t mapping_count;
};

struct canopen_pdo_message
{
    canopen_pdo_direction_t direction;
    uint16_t pdo_number;
    uint32_t cob_id;
    uint8_t transmission_type;
    uint8_t sync_counter;
    union
    {
        struct
        {
            uint8_t *data;
            uint8_t capacity;
            uint8_t length;
        } produce;
        struct
        {
            const uint8_t *data;
            uint8_t length;
        } consume;
    };
};

struct canopen_sdo_server_config
{
    uint32_t request_cob_id;
    uint32_t response_cob_id;
    uint8_t client_node_id;
};

struct canopen_sdo_client_config
{
    uint32_t request_cob_id;
    uint32_t response_cob_id;
    uint8_t server_node_id;
};

struct canopen_heartbeat_consumer_config
{
    uint8_t node_id;
    uint16_t timeout_ms;
};

struct canopen_guarding_consumer_config
{
    uint8_t node_id;
    uint16_t guard_time_ms;
    uint8_t life_time_factor;
};

struct canopen_emcy_consumer_config
{
    uint8_t node_id;
    uint32_t cob_id;
};

struct canopen_remote_node_state
{
    uint8_t node_id;
    canopen_nmt_state_t state;
    canopen_monitor_mode_t mode;
    bool alive;
    bool booted;
};

struct canopen_emcy
{
    uint16_t error_code;
    uint8_t error_register;
    uint8_t vendor[5];
};

struct canopen_sdo_transfer
{
    uint8_t channel;
    uint16_t index;
    uint8_t subindex;
    canopen_sdo_mode_t mode;
    void *data;
    uint32_t size;
    uint16_t timeout_ms;
    uint8_t protocol_switch_threshold; ///< 可选的块上传切换阈值，单位字节；为零表示保持块传输。
    bool crc_enabled;
};

struct canopen_sdo_result
{
    uint8_t channel;
    uint8_t node_id;
    uint16_t index;
    uint8_t subindex;
    canopen_sdo_direction_t direction;
    canopen_sdo_mode_t mode;
    void *data;
    uint32_t transferred;
    error_t error;
    canopen_abort_code_t abort_code;
};

struct canopen_sdo_server
{
    struct canopen_sdo_server_config config;
    canopen_sdo_state_t state;
    canopen_sdo_direction_t direction;
    canopen_sdo_mode_t mode;
    uint16_t index;
    uint8_t subindex;
    uint8_t toggle;
    uint8_t block_size;
    uint8_t sequence;
    uint8_t acknowledged_sequence;
    uint8_t last_segment_length;
    uint32_t total_size;
    uint32_t transferred;
    uint32_t block_start_offset;
    uint32_t block_window;
    uint32_t timeout_count;
    uint16_t crc;
    uint16_t block_start_crc;
    uint8_t buffer[8];
    bool size_indicated;
    bool crc_enabled;
    bool block_retransmit;
    bool active;
};

struct canopen_sdo_client
{
    struct canopen_sdo_client_config config;
    canopen_sdo_state_t state;
    canopen_sdo_direction_t direction;
    canopen_sdo_mode_t mode;
    uint16_t index;
    uint8_t subindex;
    uint8_t toggle;
    uint8_t block_size;
    uint8_t sequence;
    uint8_t acknowledged_sequence;
    uint8_t last_segment_length;
    void *data;
    uint32_t capacity;
    uint32_t total_size;
    uint32_t transferred;
    uint32_t block_start_offset;
    uint32_t block_window;
    uint32_t timeout_count;
    uint16_t timeout_ms;
    uint16_t crc;
    uint8_t buffer[8];
    bool size_indicated;
    bool crc_enabled;
    bool block_retransmit;
    bool busoff_pending;
    bool active;
};

struct canopen_pdo_channel
{
    struct canopen_pdo_config config;
    uint32_t inhibit_elapsed_100us;
    uint32_t event_elapsed_ms;
    uint8_t sync_count;
    uint8_t data[CANOPEN_CAN_DATA_SIZE];
    uint8_t data_length;
    bool event_pending;
    bool received_pending;
    bool sync_sample_ready;
    bool sync_window_pending;
    bool sync_started;
    bool active;
};

struct canopen_remote_node
{
    struct canopen_remote_node_state public_state;
    uint32_t elapsed_ms;
    uint32_t timeout_ms;
    uint32_t guard_request_elapsed_ms;
    uint16_t guard_time_ms;
    uint8_t life_time_factor;
    uint8_t expected_toggle;
    bool guarding_request_pending;
    bool configured;
};

struct canopen_slave_config
{
    uint8_t node_id;
    uint32_t device_type;
    struct canopen_identity identity;
    const char *device_name;
    const char *hardware_version;
    const char *software_version;
    uint32_t sync_cob_id;
    uint32_t sync_cycle_us;
    uint32_t sync_window_us;
    uint8_t sync_overflow;
    uint32_t time_cob_id;
    uint32_t emcy_cob_id;
    uint16_t emcy_inhibit_100us;
    uint16_t heartbeat_producer_ms;
    uint16_t guard_time_ms;
    uint8_t life_time_factor;
    const struct canopen_sdo_server_config *sdo_servers;
    uint16_t sdo_server_count;
    const struct canopen_pdo_config *tpdos;
    uint16_t tpdo_count;
    const struct canopen_pdo_config *rpdos;
    uint16_t rpdo_count;
    const struct canopen_heartbeat_consumer_config *heartbeat_consumers;
    uint8_t heartbeat_consumer_count;
    const struct canopen_guarding_consumer_config *guarding_consumers;
    uint8_t guarding_consumer_count;
    const struct canopen_emcy_consumer_config *emcy_consumers; ///< 借用的上电 0x1028 表项，含应用可见的源 node-ID。
    uint8_t emcy_consumer_count; ///< emcy_consumers 中有效上电表项的数量。
    canopen_error_behavior_t communication_error_behavior; ///< 上电 0x1029:01，对 bus-off、心跳超时或生存保护超时的响应行为。
    canopen_error_behavior_t device_error_behavior; ///< 上电 0x1029:02，对通过 EMCY 上报设备剖面或厂商特定错误的响应行为。
    /// @brief 必需的同步 CAN 发送钩子；帧存储仅在调用期间有效。该钩子可以通过 recv 同步投递对端报文，但禁止对同一实例执行生命周期调用以及并发访问。
    void (*on_send)(canopen_slave_t self, const struct canopen_frame *frame);
    /// @brief 可选的同步应用层对象字典钩子，用于处理未被本实现占用的对象以及存储/恢复请求。请求存储仅在调用期间有效；流式写入在收到 last 之前始终处于暂定状态，收到 CANOPEN_OD_ABORT 时必须丢弃。禁止对同一实例重入 recv、对象字典或生命周期 API。
    canopen_abort_code_t (*on_od)(canopen_slave_t self,
                                  struct canopen_od_request *request);
    /// @brief 可选的同步钩子，用于未映射 PDO 的生产/消费以及已映射 PDO 的观测。报文与载荷存储仅在调用期间有效；禁止对同一实例执行生命周期调用及递归 PDO 操作。
    error_t (*on_pdo)(canopen_slave_t self,
                      struct canopen_pdo_message *message);
    /// @brief 可选的同步 NMT 通知，在新状态提交之后触发。禁止对同一实例执行生命周期调用。
    void (*on_nmt)(canopen_slave_t self, canopen_nmt_state_t state);
    /// @brief 可选的同步复位通知，在通信状态被清除之后触发；communication_only 用于区分 Reset Communication 与 Reset Node。禁止对同一实例执行生命周期调用。
    void (*on_reset)(canopen_slave_t self, bool communication_only);
    /// @brief 可选的同步远端 EMCY 消费者通知；emcy 仅在调用期间有效。禁止对同一实例执行生命周期调用。
    void (*on_emcy)(canopen_slave_t self, uint8_t node_id,
                    const struct canopen_emcy *emcy);
    /// @brief 可选的心跳或 guarding 状态通知，在状态提交之后触发；state 仅在调用期间有效。禁止对同一实例执行生命周期调用。
    void (*on_node_state)(canopen_slave_t self,
                          const struct canopen_remote_node_state *state);
    /// @brief 可选的同步 SYNC 通知，在同步 PDO 处理之后触发。禁止对同一实例执行生命周期调用。
    void (*on_sync)(canopen_slave_t self, uint8_t counter);
    /// @brief 可选的同步 TIME 消费者通知，在时间戳提交之后触发。禁止对同一实例执行生命周期调用。
    void (*on_time)(canopen_slave_t self, uint64_t timestamp_ms);
};

struct canopen_master_config
{
    uint32_t sync_cob_id;
    uint32_t sync_cycle_us;
    uint32_t sync_window_us;
    uint8_t sync_overflow;
    uint32_t time_cob_id;
    const struct canopen_sdo_client_config *sdo_clients;
    uint16_t sdo_client_count;
    const struct canopen_pdo_config *rpdos;
    uint16_t rpdo_count;
    const struct canopen_pdo_config *tpdos;
    uint16_t tpdo_count;
    const struct canopen_heartbeat_consumer_config *heartbeat_consumers;
    uint8_t heartbeat_consumer_count;
    const struct canopen_guarding_consumer_config *guarding_consumers;
    uint8_t guarding_consumer_count;
    const struct canopen_emcy_consumer_config *emcy_consumers; ///< 借用的 EMCY 消费者表项，含应用可见的源 node-ID。
    uint8_t emcy_consumer_count; ///< emcy_consumers 中的表项数量。
    /// @brief 必需的同步 CAN 发送钩子；帧存储仅在调用期间有效。该钩子可以通过 recv 同步投递对端报文，但禁止对同一实例执行生命周期调用以及并发访问。
    void (*on_send)(canopen_master_t self, const struct canopen_frame *frame);
    /// @brief 配置了 PDO 通道时必需；同步产生 RPDO 数据或消费 TPDO 数据。报文与载荷存储仅在调用期间有效；禁止递归 PDO 操作及生命周期调用。
    error_t (*on_pdo)(canopen_master_t self,
                      struct canopen_pdo_message *message);
    /// @brief 配置了 SDO 客户端通道时必需；在通道被释放之后调用。result 存储仅在调用期间有效，允许在其中启动下一次 SDO 事务；禁止调用生命周期 API。
    void (*on_sdo_complete)(canopen_master_t self,
                            const struct canopen_sdo_result *result);
    /// @brief 可选的同步远端 EMCY 通知；emcy 仅在调用期间有效。禁止对同一实例执行生命周期调用。
    void (*on_emcy)(canopen_master_t self, uint8_t node_id,
                    const struct canopen_emcy *emcy);
    /// @brief 可选的心跳或 guarding 状态通知，在状态提交之后触发；state 仅在调用期间有效。禁止对同一实例执行生命周期调用。
    void (*on_node_state)(canopen_master_t self,
                          const struct canopen_remote_node_state *state);
    /// @brief 可选的同步 SYNC 通知，在本地计数器与窗口状态提交之后触发。禁止对同一实例执行生命周期调用。
    void (*on_sync)(canopen_master_t self, uint8_t counter);
    /// @brief 可选的同步 TIME 消费者通知，在时间戳提交之后触发。禁止对同一实例执行生命周期调用。
    void (*on_time)(canopen_master_t self, uint64_t timestamp_ms);
};

struct canopen_slave
{
    struct canopen_slave_config config;
    struct
    {
        uint32_t sync_cob_id;
        uint32_t sync_cycle_us;
        uint32_t sync_window_us;
        uint32_t time_cob_id;
        uint32_t emcy_cob_id;
        uint16_t emcy_inhibit_100us;
        uint16_t heartbeat_producer_ms;
        uint16_t guard_time_ms;
        uint8_t life_time_factor;
        uint8_t sync_overflow;
        canopen_error_behavior_t communication_error_behavior;
        canopen_error_behavior_t device_error_behavior;
    } communication;
    uint8_t node_id;
    canopen_nmt_state_t nmt_state;
    uint8_t error_register;
    uint8_t sync_counter;
    uint8_t guarding_toggle;
    uint16_t elapsed_ms_remainder_us;
    uint8_t elapsed_100us_remainder_us;
    uint32_t heartbeat_elapsed_ms;
    uint32_t life_guard_elapsed_ms;
    uint32_t sync_elapsed_us;
    uint32_t sync_window_elapsed_us;
    uint32_t emcy_inhibit_elapsed_100us;
    uint32_t high_resolution_timestamp_us;
    uint64_t time_of_day_ms;
    uint32_t emcy_history[CANOPEN_EMCY_HISTORY_MAX > 0U
                              ? CANOPEN_EMCY_HISTORY_MAX
                              : 1U];
    uint8_t emcy_history_count;
    struct
    {
        struct canopen_emcy value;
        bool pending;
    } pending_emcy;
    struct canopen_sdo_server sdo_servers[CANOPEN_SLAVE_SDO_SERVER_MAX];
    struct canopen_pdo_channel
        tpdos[CANOPEN_SLAVE_TPDO_MAX > 0U ? CANOPEN_SLAVE_TPDO_MAX : 1U];
    struct canopen_pdo_channel
        rpdos[CANOPEN_SLAVE_RPDO_MAX > 0U ? CANOPEN_SLAVE_RPDO_MAX : 1U];
    struct canopen_remote_node
        heartbeat_nodes[CANOPEN_HEARTBEAT_CONSUMER_MAX > 0U
                            ? CANOPEN_HEARTBEAT_CONSUMER_MAX
                            : 1U];
    struct canopen_remote_node
        guarding_nodes[CANOPEN_GUARDING_CONSUMER_MAX > 0U
                           ? CANOPEN_GUARDING_CONSUMER_MAX
                           : 1U];
    uint32_t emcy_consumers[CANOPEN_EMCY_CONSUMER_MAX > 0U
                                ? CANOPEN_EMCY_CONSUMER_MAX
                                : 1U];
    bool bootup_pending;
    bool sync_window_open;
    bool life_guard_active;
    bool life_guard_error;
    bool initialized;
#if CANOPEN_ENABLE_305
    struct canopen_lss_slave lss;
#endif
#if CANOPEN_ENABLE_304
    struct canopen_safety safety;
#endif
};

struct canopen_master
{
    struct canopen_master_config config;
    uint8_t sync_counter;
    uint16_t elapsed_ms_remainder_us;
    uint32_t sync_elapsed_us;
    uint32_t sync_window_elapsed_us;
    uint64_t time_of_day_ms;
    struct canopen_sdo_client
        sdo_clients[CANOPEN_MASTER_SDO_CLIENT_MAX > 0U
                        ? CANOPEN_MASTER_SDO_CLIENT_MAX
                        : 1U];
    struct canopen_pdo_channel
        rpdos[CANOPEN_MASTER_RPDO_MAX > 0U ? CANOPEN_MASTER_RPDO_MAX : 1U];
    struct canopen_pdo_channel
        tpdos[CANOPEN_MASTER_TPDO_MAX > 0U ? CANOPEN_MASTER_TPDO_MAX : 1U];
    struct canopen_remote_node
        heartbeat_nodes[CANOPEN_HEARTBEAT_CONSUMER_MAX > 0U
                            ? CANOPEN_HEARTBEAT_CONSUMER_MAX
                            : 1U];
    struct canopen_remote_node
        guarding_nodes[CANOPEN_GUARDING_CONSUMER_MAX > 0U
                           ? CANOPEN_GUARDING_CONSUMER_MAX
                           : 1U];
    bool sync_window_open;
    bool initialized;
#if CANOPEN_ENABLE_305
    struct canopen_lss_master lss;
#endif
};

_Static_assert(CANOPEN_PDO_MAPPING_MAX <= UINT8_MAX,
               "PDO mapping count must fit in uint8_t");
_Static_assert(CANOPEN_HEARTBEAT_CONSUMER_MAX <= UINT8_MAX,
               "Heartbeat consumer count must fit in uint8_t");
_Static_assert(CANOPEN_EMCY_CONSUMER_MAX <= UINT8_MAX,
               "EMCY consumer count must fit in uint8_t");

#endif /* _CANOPEN_DEFINE_H_ */
