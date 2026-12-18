#ifndef _MODBUS_DEFINE_H_
#define _MODBUS_DEFINE_H_

#include "modbus_config.h"

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>

#if !defined(__error_t_defined) && !defined(_ERROR_T_DEFINED)
typedef int error_t;
#define _ERROR_T_DEFINED 1
#endif

struct modbus_slave;
struct modbus_slave_root;
typedef struct modbus_slave *modbus_slave_t;
typedef struct modbus_slave_root *modbus_slave_root_t;

/// @brief Modbus 功能码。
typedef enum modbus_cmd_t
{
    MODBUS_NONE_COMM = 0,
    MODBUS_READ_COIL,
    MODBUS_READ_INPUT_COIL,
    MODBUS_READ_REGS,
    MODBUS_READ_INPUT_REGS,
    MODBUS_WRITE_SINGLE_COIL,
    MODBUS_WRITE_SINGLE_REG,
    MODBUS_WRITE_MUL_COILS = 15,
    MODBUS_WRITE_MUL_REGS,
    MODBUS_READ_WRITE_REGS = 23,
} modbus_cmd_t;

/// @brief Modbus 线上传输的异常码。
typedef enum modbus_exception_t
{
    MODBUS_EXCEPTION_ILLEGAL_FUNCTION = 1U,
    MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS = 2U,
    MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE = 3U,
    MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE = 4U,
    MODBUS_EXCEPTION_ACKNOWLEDGE = 5U,
    MODBUS_EXCEPTION_SLAVE_DEVICE_BUSY = 6U,
    MODBUS_EXCEPTION_MEMORY_PARITY_ERROR = 8U,
    MODBUS_EXCEPTION_GATEWAY_PATH_UNAVAILABLE = 10U,
    MODBUS_EXCEPTION_GATEWAY_TARGET_FAILED = 11U,
} modbus_exception_t;

/// @brief Modbus 规范规定的数据量上限。
#define MODBUS_MAX_READ_COILS 2000U
#define MODBUS_MAX_READ_DISCRETES 2000U
#define MODBUS_MAX_READ_REGS 125U
#define MODBUS_MAX_WRITE_COILS 1968U
#define MODBUS_MAX_WRITE_REGS 123U
#define MODBUS_MAX_RW_READ_REGS 125U
#define MODBUS_MAX_RW_WRITE_REGS 121U

/// @brief 所有 Modbus 操作通用的主站请求描述符。
/// @details 对于标准操作 (cmd != MODBUS_READ_WRITE_REGS)：
///          使用 addr、len、data。读命令向 data 写入 `len` 个元素；
///          写命令读取 `len` 个元素，调用方必须保证其内容在整个操作到达
///          终态之前始终有效且不被修改。
///          对于功能码 23 (cmd == MODBUS_READ_WRITE_REGS)：
///          使用 read_addr、read_len、read_data、write_addr、write_len、write_data。
///          read_data 提供 `read_len` 个可写元素；write_data 提供 `write_len`
///          个元素，其内容在整个操作到达终态之前必须始终有效且不被修改。
///          timeout 为零表示禁用主站超时；非零值的单位是微秒，与主站
///          on_step 回调的 `elapsed_us` 参数保持一致。
struct modbus_execute
{
    uint8_t id;
    modbus_cmd_t cmd;
    uint32_t timeout;
    uint16_t addr;
    uint16_t len;
    uint16_t *data;
    uint16_t read_addr;
    uint16_t read_len;
    uint16_t *read_data;
    uint16_t write_addr;
    uint16_t write_len;
    uint16_t *write_data;
};

/// @brief Modbus 从站回调消息。
/// @details 读回调中该结构可写，回调将响应数据写入 `data`。
///          写回调中该指针为 `const`，回调不得修改其内容。
///          `request_addr` 和 `request_len` 字段携带原始请求的完整范围，
///          因此第 k 个元素上的回调可以用
///          `request_len - (addr - request_addr)` 自行算出自身位置，无需额外状态。
struct modbus_message
{
    uint8_t id;
    uint16_t addr;          ///< 当前元素地址，每次回调后递增。
    uint16_t data;          ///< 当前元素的值。
    modbus_cmd_t cmd;       ///< 请求的功能码。
    uint16_t request_addr;  ///< 当前请求的起始地址。
    uint16_t request_len;   ///< 当前请求的元素总数。
};

/// @brief 带读写回调的 Modbus 从站节点。
struct modbus_slave
{
    uint8_t id;
    modbus_slave_t next;
    modbus_slave_root_t owner;
    bool dynamically_allocated;
    modbus_exception_t (*on_read)(struct modbus_message *); ///< 可选的同步读钩子；成功返回 0，否则返回 Modbus 异常码；返回前须设置 message->data；禁止对所属实例的生命周期、解析器及注册表进行重入。
    modbus_exception_t (*on_write)(const struct modbus_message *); ///< 可选的同步写钩子；成功返回 0，否则返回 Modbus 异常码；message 为调用局部对象；禁止对所属实例的生命周期、解析器及注册表进行重入。
};

/// @brief Modbus 从站回调列表的根节点。
struct modbus_slave_root
{
    struct modbus_slave slave;
};

/// @brief Modbus TCP 的 MBAP 头长度。
#define MODBUS_TCP_MBAP_SIZE 7U
#define MODBUS_TCP_PROTOCOL_ID 0x0000U
#define MODBUS_TCP_MAX_PDU_SIZE 253U

#endif /* _MODBUS_DEFINE_H_ */
