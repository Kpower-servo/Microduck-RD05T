/// @file  test_main.c
/// @brief DYNAMIXEL Protocol 2.0 从机 SIL 测试。
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "compat.h"
#include "base.h"
#include "dynamixel.h"

#define ASSERT(cond, msg) do { if (!(cond)) { printf("  FAIL: %s (line %d)\n", msg, __LINE__); return false; } } while(0)
#define PASS(name) printf("  PASS: %s\n", name)
typedef bool (*test_fn)(void);
typedef struct { const char *name; test_fn fn; } test_t;

#pragma pack(push, 1)

struct dynamixel_test_frame_view
{
    uint8_t header[4];
    uint8_t id;
    uint16_t length;
    uint8_t instruction;
    uint8_t params[];
};

#pragma pack(pop)

_Static_assert(sizeof(struct dynamixel_test_frame_view) == 8U,
               "DYNAMIXEL test frame view size mismatch");
_Static_assert(offsetof(struct dynamixel_test_frame_view, id) == 4U,
               "DYNAMIXEL test ID offset mismatch");
_Static_assert(offsetof(struct dynamixel_test_frame_view, length) == 5U,
               "DYNAMIXEL test length offset mismatch");
_Static_assert(offsetof(struct dynamixel_test_frame_view, instruction) == 7U,
               "DYNAMIXEL test instruction offset mismatch");
_Static_assert(offsetof(struct dynamixel_test_frame_view, params) == 8U,
               "DYNAMIXEL test params offset mismatch");
static struct
{
    uint32_t before;
    struct dynamixel object;
    uint32_t after;
} g_guarded;
#define g_dxl g_guarded.object
#define TEST_CANARY 0xD719CAFEUL
static uint32_t g_msg_count;
static uint32_t g_send_count;
static uint8_t g_last_id;
static uint8_t g_last_instruction;
static uint16_t g_last_len;
static uint8_t g_last_member_index;
static uint16_t g_last_member_address;
static uint16_t g_last_member_len;
static uint8_t g_last_data[DYNAMIXEL_BUFFER_SIZE];
static uint8_t g_last_tx[DYNAMIXEL_BUFFER_SIZE];
static uint32_t g_last_tx_len;
static dynamixel_t g_last_self;
static error_t g_callback_status;
static const void *g_reply_data;
static uint32_t g_read_count;
static uint32_t g_write_count;
static uint32_t g_reg_write_count;
static uint32_t g_control_count;

/// @brief 校验独立的 Fast Sync/Bulk Read 应答链向量。
/// @return 每个 Fast 应答与恢复用例都通过时返回 true。
extern bool test_fast(void);

/// @brief 计算独立的测试用 CRC-16（多项式 0x8005，高位在前）。
/// @param data [in] 参与 CRC 计算的输入字节。
/// @param length [in] 需要处理的字节数。
/// @return 计算得到的 16 位 CRC 值。
static uint16_t _crc16(const uint8_t *data, uint32_t length)
{
    uint16_t crc = 0U;
    while (length-- > 0U)
    {
        crc ^= (uint16_t)((uint16_t)*data++ << 8U);
        for (uint8_t bit = 0U; bit < 8U; bit++)
        {
            crc = (crc & 0x8000U) ? (uint16_t)((crc << 1U) ^ 0x8005U)
                                  : (uint16_t)(crc << 1U);
        }
    }
    return crc;
}

/// @brief 在由调用方持有的测试存储区中构造一个指令包，
///        用一套独立的正向插入实现施加字节填充。
/// @param frame [out] 由调用方持有的帧缓冲区。
/// @param id [in] 目标包 ID。
/// @param instruction [in] 指令码。
/// @param params [in] 参数字节（param_length 为 0 时可以为 NULL）。
/// @param param_length [in] 参数长度，单位字节。
/// @return 帧的总长度，单位字节。
static uint32_t _build_instruction(uint8_t *frame,
                                   uint8_t id,
                                   uint8_t instruction,
                                   const uint8_t *params,
                                   uint16_t param_length)
{
    uint8_t staged[4U + 260U];
    const uint16_t staged_length = (uint16_t)(4U + param_length);
    uint16_t stuff = 0U;
    uint32_t out = 0U;
    uint16_t length_field;
    uint16_t crc;

    staged[0] = id;
    staged[1] = 0U;
    staged[2] = 0U;
    staged[3] = instruction;
    if (param_length > 0U)
    {
        (void)memcpy(&staged[4], params, param_length);
    }

    frame[out++] = 0xFFU;
    frame[out++] = 0xFFU;
    frame[out++] = 0xFDU;
    frame[out++] = 0x00U;
    for (uint16_t i = 0U; i < staged_length; i++)
    {
        frame[out++] = staged[i];
        if ((i >= 5U) && (staged[i - 2U] == 0xFFU) &&
            (staged[i - 1U] == 0xFFU) && (staged[i] == 0xFDU))
        {
            frame[out++] = 0xFDU;
            stuff++;
        }
    }
    length_field = (uint16_t)(1U + param_length + stuff + 2U);
    ((struct dynamixel_test_frame_view *)(void *)frame)->length =
        CPU_TO_LE16(length_field);
    crc = _crc16(frame, out);
    {
        const uint16_t wire_crc = CPU_TO_LE16(crc);
        (void)memcpy(&frame[out], &wire_crc, DYNAMIXEL_FRAME_CRC_SIZE);
    }
    return out + DYNAMIXEL_FRAME_CRC_SIZE;
}

/// @brief 用一套独立的实现从包体中去除字节填充。
/// @param body [in] 从 ID 字段开始的包体字节。
/// @param body_length [in] 填充后的包体长度，单位字节。
/// @param out [out] 由调用方持有的去填充输出缓冲区。
/// @return 去填充后的长度，单位字节。
static uint16_t _remove_stuffing(const uint8_t *body, uint16_t body_length, uint8_t *out)
{
    uint16_t read = 0U;
    uint16_t written = 0U;

    while (read < body_length)
    {
        if ((read + 3U < body_length) && (body[read] == 0xFFU) &&
            (body[read + 1U] == 0xFFU) && (body[read + 2U] == 0xFDU) &&
            (body[read + 3U] == 0xFDU))
        {
            out[written++] = 0xFFU;
            out[written++] = 0xFFU;
            out[written++] = 0xFDU;
            read = (uint16_t)(read + 4U);
        }
        else
        {
            out[written++] = body[read];
            read++;
        }
    }
    return written;
}

/// @brief 记录已发送的字节。
/// @param data [in] 已发送的字节。
/// @param length [in] 已发送的长度。
static void _on_send(const void *data, uint32_t length)
{
    g_send_count++;
    g_last_tx_len = length;
    if (length <= sizeof(g_last_tx))
    {
        (void)memcpy(g_last_tx, data, length);
    }
}

/// @brief 独立于组件存储捕获归一化的操作参数。
/// @param self [in,out] 发起调用的实例，无 API 重入。
/// @param address [in] 归一化的控制表字节地址；控制操作为零。
/// @param data [in] 借用的操作字节；length 为零时未使用。
/// @param length [in] 操作字节数。
static void _record(dynamixel_t self, uint16_t address, const void *data, uint16_t length)
{
    g_last_self = self;
    g_msg_count++;
    g_last_id = self->id;
    g_last_instruction = self->instruction;
    g_last_len = length;
    g_last_member_index = self->member_index;
    g_last_member_address = address;
    g_last_member_len = length;
    if (length > 0U)
    {
        (void)memcpy(g_last_data, data, length);
    }
}

/// @brief 在返回配置好的状态之前，提供全部被请求的读字节。
/// @param self [in,out] 发起调用的实例，无 API 重入。
/// @param request [in] 不可变的描述符，带有可写输出存储，仅在本次回调期间有效。
/// @return 配置好的原始状态；负的 errno 表示抑制本次应答。
static error_t _on_read(dynamixel_t self, const struct dynamixel_read *request)
{
    g_read_count++;
    if (g_reply_data != NULL)
    {
        (void)memcpy(request->data, g_reply_data, request->length);
    }
    else
    {
        (void)memset(request->data, 0, request->length);
    }
    _record(self, request->addr, request->data, request->length);
    return g_callback_status;
}

/// @brief 记录立即写或登记写的字节，不解码协议参数。
/// @param self [in,out] 发起调用的实例，无 API 重入。
/// @param request [in] 已校验的写请求，仅在本次回调期间借用。
/// @return 配置好的状态；若派发选择了错误的操作则返回负的 EINVAL。
static error_t _on_write(dynamixel_t self, const struct dynamixel_write *request)
{
    if ((request == NULL) ||
        ((self->instruction != DYNAMIXEL_INST_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_REG_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_SYNC_WRITE) &&
         (self->instruction != DYNAMIXEL_INST_BULK_WRITE)) ||
        (request->reg != (self->instruction == DYNAMIXEL_INST_REG_WRITE)))
    {
        return -EINVAL;
    }
    if (request->reg)
    {
        g_reg_write_count++;
    }
    else
    {
        g_write_count++;
    }
    _record(self, request->addr, request->data, request->length);
    return g_callback_status;
}

/// @brief 记录一次已校验的控制操作，不执行生命周期重入。
/// @param self [in,out] 发起调用的实例，无 API 重入。
/// @param instruction [in] 控制指令。
/// @param data [in] 借用的参数；length 为零时未使用。
/// @param length [in] 已校验的参数字节数。
/// @return 配置好的原始状态；元数据不一致时返回负的 EINVAL。
static error_t _on_control(dynamixel_t self, dynamixel_instruction_t instruction,
                            const void *data, uint16_t length)
{
    g_control_count++;
    if (self->instruction != instruction)
    {
        return -EINVAL;
    }
    _record(self, 0U, data, length);
    return g_callback_status;
}

/// @brief 用选定的控制表内容与状态驱动一次真实的 Read 请求。
/// @param self [in,out] 已初始化的接收侧实例。
/// @param status [in] 回调的原始协议状态。
/// @param data [in] 在本次接收调用期间有效的夹具字节；NULL 表示提供全零。
/// @param length [in] 请求的字节数；为零时使用一个字节的请求以触发错误应答。
/// @return 接收 API 的结果。
static error_t _request_read(dynamixel_t self, uint8_t status, const void *data, uint16_t length)
{
    uint8_t frame[32];
    const uint16_t parameters[2] = {
        CPU_TO_LE16(0U), CPU_TO_LE16(length == 0U ? 1U : length)
    };
    g_reply_data = data;
    g_callback_status = status;
    const uint32_t wire_length = _build_instruction(frame, self->config.id,
        DYNAMIXEL_INST_READ, (const uint8_t *)(const void *)parameters, sizeof(parameters));
    const error_t result = dynamixel_on_recv(self, frame, wire_length);
    g_reply_data = NULL;
    return result;
}

/// @brief 重置测试状态并初始化共用的协议对象。
/// @param id [in] 本地设备 ID。
/// @param timeout [in] 接收超时，单位微秒。
/// @param baud [in] 总线波特率选择；`DYNAMIXEL_BAUD_DISABLED` 表示不使用 Ping 时隙间隔。
/// @return 初始化结果。
static error_t _setup_full(uint8_t id, uint16_t timeout, dynamixel_baud_t baud)
{
    struct dynamixel_config config = {
        .id = id,
        .model_number = 0x0406U,
        .firmware_version = 0x26U,
        .timeout = timeout,
        .baud = baud,
        .on_send = _on_send,
        .on_read = _on_read, .on_write = _on_write,
        .on_control = _on_control,
    };

    g_msg_count = 0U;
    g_send_count = 0U;
    g_last_id = 0U;
    g_last_instruction = 0U;
    g_last_len = 0U;
    g_last_member_index = 0U;
    g_last_member_address = 0U;
    g_last_member_len = 0U;
    g_last_tx_len = 0U;
    g_last_self = NULL;
    g_callback_status = -EINVAL;
    g_reply_data = NULL;
    g_read_count = 0U;
    g_write_count = 0U;
    g_reg_write_count = 0U;
    g_control_count = 0U;
    g_guarded.before = TEST_CANARY;
    g_guarded.after = TEST_CANARY;
    (void)memset(g_last_data, 0, sizeof(g_last_data));
    (void)memset(g_last_tx, 0, sizeof(g_last_tx));
    return dynamixel_init(&g_dxl, &config);
}

/// @brief 重置测试状态并初始化共用的协议对象，不启用回退延迟。
/// @param id [in] 本地设备 ID。
/// @param timeout [in] 接收超时，单位微秒。
static void _setup(uint8_t id, uint16_t timeout)
{
    (void)_setup_full(id, timeout, DYNAMIXEL_BAUD_DISABLED);
}

/// @brief 推进共用对象，足够冲刷出一个延迟的单播应答。
static void _flush_reply(void)
{
    (void)dynamixel_on_step(&g_dxl, 1000000U);
}

/// @brief 独立地重新计算预期的初始广播 Ping 延迟。
/// @param id [in] 本地设备 ID。
/// @param return_delay_us [in] 配置好的 Return Delay Time，单位微秒。
/// @param baud [in] 总线波特率选择；`DYNAMIXEL_BAUD_DISABLED` 表示不使用时隙间隔。
/// @return 预期的回退延迟，单位微秒。
/// @note 每个在前的 ID 占据的是"配置的保护间隔"与"8N1 下 14 字节 Ping
///       Status 帧线时间"两者中的较大者，从指令尾部开始计数。
///       ID 0 的延伸使用 ID 252 之后的一个独立末尾时隙。此处用除法
///       重新计算线时间，而不是读取组件的查表结果，
///       这样该表本身仍处于被测试的状态。
static uint32_t _expected_backoff_us(uint8_t id, uint32_t return_delay_us,
                                     dynamixel_baud_t baud)
{
    uint64_t delay_us = (uint64_t)return_delay_us;
    uint32_t slot_us = 0U;

    if (baud != DYNAMIXEL_BAUD_DISABLED)
    {
        const uint32_t bps = dynamixel_baud_rate(baud);
        const uint32_t wire_us = (140000000U - 1U) / bps + 1U;
        slot_us = (wire_us > DYNAMIXEL_GUARD_US) ? wire_us : DYNAMIXEL_GUARD_US;
    }

    if (id == 0U)
    {
        delay_us += 252ULL * (uint64_t)slot_us;
    }
    else if (id > 1U)
    {
        delay_us += ((uint64_t)id - 1ULL) * (uint64_t)slot_us;
    }

    if (delay_us > (uint64_t)DYNAMIXEL_BACKOFF_MAX_US)
    {
        delay_us = (uint64_t)DYNAMIXEL_BACKOFF_MAX_US;
    }
    return (uint32_t)delay_us;
}

/// @brief 独立地重新计算预期的链式回退延迟。
/// @param id [in] 本地设备 ID。
/// @param heard_id [in] 刚听到的完整 Status 帧的设备 ID。
/// @param return_delay_us [in] 配置好的 Return Delay Time，单位微秒。
/// @param baud [in] 总线波特率选择。
/// @return 预期的剩余回退延迟，单位微秒。
static uint32_t _expected_rechain_us(uint8_t id, uint8_t heard_id,
                                     uint32_t return_delay_us,
                                     dynamixel_baud_t baud)
{
    uint64_t delay_us = (uint64_t)return_delay_us;
    const uint32_t bps = dynamixel_baud_rate(baud);
    const uint32_t wire_us = (140000000U - 1U) / bps + 1U;
    const uint32_t slot_us = (wire_us > DYNAMIXEL_GUARD_US)
        ? wire_us : DYNAMIXEL_GUARD_US;

    if ((uint32_t)id > ((uint32_t)heard_id + 1U))
    {
        delay_us += ((uint64_t)((uint32_t)id - (uint32_t)heard_id - 1U))
                    * (uint64_t)slot_us;
    }

    if (delay_us > (uint64_t)DYNAMIXEL_BACKOFF_MAX_US)
    {
        delay_us = (uint64_t)DYNAMIXEL_BACKOFF_MAX_US;
    }
    return (uint32_t)delay_us;
}

/// @brief 校验协议对象的动态分配与释放。
/// @return 通过返回 true。
static bool test_create_delete(void)
{
    const struct dynamixel_config config = {
        .id = 9U,
        .timeout = 9U,
        .on_send = _on_send,
        .on_read = _on_read, .on_write = _on_write,
        .on_control = _on_control,
    };
    dynamixel_t object = dynamixel_create(&config);

    ASSERT(object != NULL, "create succeeds");
    ASSERT(object->config.id == config.id && object->config.timeout == config.timeout,
           "created object is initialized from config");
    ASSERT(dynamixel_create(NULL) == NULL, "NULL config returns NULL");
    ASSERT(dynamixel_delete(NULL) == EINVAL, "NULL owner rejected");
    ASSERT(dynamixel_delete(&object) == 0, "delete succeeds");
    ASSERT(object == NULL, "delete clears owned pointer");
    ASSERT(dynamixel_delete(&object) == EINVAL, "NULL object rejected");

    PASS("create_delete");
    return true;
}

/// @brief 校验官方黄金包、独立的 CRC 向量与字节填充。
/// @return 通过返回 true。
static bool test_golden_frame(void)
{
    static const uint8_t ping_frame[] = {
        0xFFU, 0xFFU, 0xFDU, 0x00U, 0x01U, 0x03U, 0x00U, 0x01U, 0x19U, 0x4EU};
    static const uint8_t stuffed_write[] = {
        0xFFU, 0xFFU, 0xFDU, 0x00U, 0x01U, 0x09U, 0x00U, 0x03U,
        0x00U, 0x00U, 0xFFU, 0xFFU, 0xFDU, 0xFDU, 0xB6U, 0xE5U};
    static const uint8_t expected_status[] = {
        0xFFU, 0xFFU, 0xFDU, 0x00U, 0x01U, 0x07U, 0x00U, 0x55U,
        0x00U, 0x06U, 0x04U, 0x26U, 0x65U, 0x5DU};
    static const uint8_t expected_stuffed_status[] = {
        0xFFU, 0xFFU, 0xFDU, 0x00U, 0x01U, 0x09U, 0x00U, 0x55U, 0x00U,
        0xFFU, 0xFFU, 0xFDU, 0xFDU, 0x01U, 0xDDU, 0x1CU};
    static const uint8_t stuffed_params[4] = {0xFFU, 0xFFU, 0xFDU, 0x01U};

    ASSERT(_crc16((const uint8_t *)"123456789", 9U) == 0xFEE8U,
           "independent CRC16 vector");

    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, ping_frame, sizeof(ping_frame)) == 0,
           "receive official ping frame");
    ASSERT(g_msg_count == 0U, "ping is answered internally, no callback");
    ASSERT((g_dxl.instruction != 0U) && g_dxl.id == 1U &&
               g_dxl.instruction == DYNAMIXEL_INST_PING,
           "reply correlation committed");
    _flush_reply();
    ASSERT(g_send_count == 1U, "automatic ping reply transmitted");
    ASSERT(g_last_tx_len == sizeof(expected_status) &&
               memcmp(g_last_tx, expected_status, sizeof(expected_status)) == 0,
           "golden status packet bytes");

    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, stuffed_write, sizeof(stuffed_write)) == 0,
           "receive stuffed write frame");
    ASSERT(g_msg_count == 1U && g_last_instruction == DYNAMIXEL_INST_WRITE &&
               g_last_len == 3U,
           "stuffed write metadata");
    ASSERT(memcmp(g_last_data,
                  (uint8_t[]){0xFFU, 0xFFU, 0xFDU}, 3U) == 0,
           "de-stuffed parameters");
    ASSERT(_request_read(&g_dxl, DYNAMIXEL_ERROR_NONE, stuffed_params,
                           sizeof(stuffed_params)) == 0,
           "stuffed reply");
    _flush_reply();
    ASSERT(g_last_tx_len == sizeof(expected_stuffed_status) &&
               memcmp(g_last_tx, expected_stuffed_status,
                      sizeof(expected_stuffed_status)) == 0,
           "golden stuffed status packet bytes");

    PASS("golden_frame");
    return true;
}

/// @brief 校验内置的 Ping 应答在单播与广播请求下的表现。
/// @return 通过返回 true。
static bool test_ping_reply(void)
{
    uint8_t frame[32];
    const struct dynamixel_test_frame_view *reply;
    uint16_t received_crc;
    uint32_t length;

    /* 单播 Ping：在 Return Delay Time 之后用配置好的标识作出应答。 */
    length = _build_instruction(frame, 7U, DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(_setup_full(7U, 0U, DYNAMIXEL_BAUD_DISABLED) == 0, "unicast: init");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "unicast: recv");
    ASSERT(g_msg_count == 0U && g_send_count == 0U,
           "unicast: answered internally, reply deferred by RDT");
    _flush_reply();
    ASSERT(g_send_count == 1U && g_last_tx_len == 14U,
           "unicast: one 14-byte status packet after Return Delay Time");
    reply = (const struct dynamixel_test_frame_view *)(const void *)g_last_tx;
    (void)memcpy(&received_crc,
                 &g_last_tx[g_last_tx_len - DYNAMIXEL_FRAME_CRC_SIZE],
                 DYNAMIXEL_FRAME_CRC_SIZE);
    ASSERT(reply->id == 7U && LE16_TO_CPU(reply->length) == 7U &&
               reply->instruction == DYNAMIXEL_INST_STATUS,
           "unicast: status header fields");
    ASSERT(reply->params[0] == DYNAMIXEL_ERROR_NONE &&
               reply->params[1] == 0x06U && reply->params[2] == 0x04U &&
               reply->params[3] == 0x26U,
           "unicast: model number and firmware version");
    ASSERT(LE16_TO_CPU(received_crc) ==
               _crc16(g_last_tx, g_last_tx_len - DYNAMIXEL_FRAME_CRC_SIZE),
           "unicast: status CRC16");

    /* 上报的标识来自运行期配置，而不是编译期常量。 */
    {
        struct dynamixel_config identity = {
            .id = 3U,
            .model_number = 0x1234U,
            .firmware_version = 0xABU,
            .on_send = _on_send,
            .on_read = _on_read, .on_write = _on_write,
            .on_control = _on_control,
        };

        g_msg_count = 0U;
        g_send_count = 0U;
        ASSERT(dynamixel_init(&g_dxl, &identity) == 0, "identity: init");
        length = _build_instruction(frame, 3U, DYNAMIXEL_INST_PING, NULL, 0U);
        ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "identity: recv");
        _flush_reply();
        ASSERT(g_last_tx[9] == 0x34U && g_last_tx[10] == 0x12U &&
                   g_last_tx[11] == 0xABU,
               "identity: configured model number and firmware version");
    }

    /* 缺少发送端不得让解析器卡死：Ping 被接受，
       失败的自动应答被丢弃，之后的流量仍能送达。 */
    {
        struct dynamixel_config no_send = {
            .id = 1U,
            .model_number = 0x0406U,
            .firmware_version = 0x26U,
            .timeout = 1U,
            .on_send = NULL,
            .on_read = _on_read, .on_write = _on_write,
            .on_control = _on_control,
        };
        uint8_t write_frame[32];
        const uint8_t write_params[3] = {0x40U, 0x00U, 0x01U};
        const uint32_t write_length = _build_instruction(
            write_frame, 1U, DYNAMIXEL_INST_WRITE, write_params,
            sizeof(write_params));

        g_msg_count = 0U;
        g_send_count = 0U;
        ASSERT(dynamixel_init(&g_dxl, &no_send) == 0, "no sender: init");
        length = _build_instruction(frame, 1U, DYNAMIXEL_INST_PING, NULL, 0U);
        ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "no sender: recv");
        ASSERT(g_msg_count == 0U && (g_dxl.instruction != 0U),
               "no sender: ping accepted without a reply path");
        ASSERT(dynamixel_on_recv(&g_dxl, write_frame, write_length) == 0 &&
                   g_msg_count == 1U,
               "no sender: parser remains operational");
    }

    PASS("ping_reply");
    return true;
}

/// @brief 用 Instruction Error 应答未定义的指令码，不触发回调。
/// @return 通过返回 true。
static bool test_unknown_instruction(void)
{
    uint8_t frame[16];
    uint32_t length;

    /* 单播未定义指令码：内部以 Instruction Error 应答。 */
    length = _build_instruction(frame, 1U, 0x07U, NULL, 0U);
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "unicast unknown recv");
    ASSERT(g_msg_count == 0U, "unknown instruction never reaches the application");
    ASSERT(g_send_count == 0U && g_dxl.pending,
           "error reply withheld by Return Delay Time");
    _flush_reply();
    ASSERT(g_send_count == 1U && g_last_tx_len == 11U,
           "one minimal error status packet");
    ASSERT(g_last_tx[7] == DYNAMIXEL_INST_STATUS && g_last_tx[8] == 0x02U,
           "Instruction Error code in the status packet");

    /* 广播未定义指令码：不作应答，应用也不参与。 */
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, 0x07U, NULL, 0U);
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "broadcast unknown recv");
    ASSERT(g_msg_count == 0U, "broadcast unknown never reaches the application");
    ASSERT(g_send_count == 0U && !g_dxl.pending,
           "broadcast unknown gets no reply");

    PASS("unknown_instruction");
    return true;
}

/// @brief 解析本从机在 Sync/Bulk 成员列表中的位置与数据切片。
/// @return 通过返回 true。
static bool test_member_resolve(void)
{
    uint8_t frame[64];
    const uint8_t sync_write_params[] = {
        0x74U, 0x00U, 0x02U, 0x00U, /* 地址 0x0074，长度 2 */
        0x05U, 0xAAU, 0xBBU,         /* 成员 id 5，数据 */
        0x01U, 0x11U, 0x22U          /* 成员 id 1（自身），数据 */
    };
    const uint8_t sync_read_params[] = {
        0x74U, 0x00U, 0x02U, 0x00U, /* 地址，长度 */
        0x05U, 0x01U, 0x07U          /* 成员 id */
    };
    const uint8_t bulk_write_params[] = {
        0x05U, 0x10U, 0x00U, 0x02U, 0x00U, 0xEEU, 0xFFU, /* id 5，地址 0x0010，长度 2，数据 */
        0x01U, 0x30U, 0x00U, 0x01U, 0x00U, 0x77U          /* id 1，地址 0x0030，长度 1，数据 */
    };
    const uint8_t fast_sync_read_params[] = {
        0x74U, 0x00U, 0x02U, 0x00U, /* 地址 0x0074，长度 2 —— Sync Read 布局 */
        0x05U, 0x01U, 0x09U          /* 成员 id；自身 (1) 排在第 2 位 */
    };
    const uint8_t fast_bulk_read_params[] = {
        0x05U, 0x10U, 0x00U, 0x02U, 0x00U, /* id 5，地址 0x0010，长度 2 */
        0x01U, 0x30U, 0x00U, 0x01U, 0x00U  /* id 1（自身），地址 0x0030，长度 1 */
    };
    const uint8_t absent_params[] = {
        0x74U, 0x00U, 0x02U, 0x00U, 0x05U, 0xAAU, 0xBBU, 0x07U, 0x11U, 0x22U
    };
    uint32_t length;

    /* Sync Write：地址与长度共享，data 指向本从机的那份切片。 */
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, DYNAMIXEL_INST_SYNC_WRITE,
                                sync_write_params, sizeof(sync_write_params));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "sync write recv");
    ASSERT(g_msg_count == 1U && g_last_member_index == 1U,
           "sync write member index");
    ASSERT(g_last_member_address == 0x0074U && g_last_member_len == 2U,
           "sync write address and length");
    ASSERT(g_last_len == 2U && g_last_data[0] == 0x11U && g_last_data[1] == 0x22U,
           "sync write data slice");

    /* Sync Read：地址与长度已解析，index 标识应答顺序。 */
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, DYNAMIXEL_INST_SYNC_READ,
                                sync_read_params, sizeof(sync_read_params));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "sync read recv");
    ASSERT(g_msg_count == 1U && g_last_member_index == 1U,
           "sync read member index");
    ASSERT(g_last_member_address == 0x0074U && g_last_member_len == 2U,
           "sync read address and length");

    /* Bulk Write：每个成员各有地址与长度，data 指向本从机的切片。 */
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, DYNAMIXEL_INST_BULK_WRITE,
                                bulk_write_params, sizeof(bulk_write_params));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "bulk write recv");
    ASSERT(g_msg_count == 1U && g_last_member_index == 1U,
           "bulk write member index");
    ASSERT(g_last_member_address == 0x0030U && g_last_member_len == 1U,
           "bulk write per-member address and length");
    ASSERT(g_last_len == 1U && g_last_data[0] == 0x77U, "bulk write data slice");

    /* Fast Bulk Read 与 Bulk Read 共用逐成员的布局。 */
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, DYNAMIXEL_INST_FAST_BULK_READ,
                                fast_bulk_read_params, sizeof(fast_bulk_read_params));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "fast bulk read recv");
    ASSERT(g_msg_count == 1U && g_last_member_index == 1U,
           "fast bulk read member index");
    ASSERT(g_last_member_address == 0x0030U && g_last_member_len == 1U,
           "fast bulk read per-member address and length");

    /* Fast Sync Read 与 Sync Read 共用同一布局——地址和长度都包含在内。
       差别仅在于 Status 包的形态，而不在于指令参数。 */
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, DYNAMIXEL_INST_FAST_SYNC_READ,
                                fast_sync_read_params, sizeof(fast_sync_read_params));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "fast sync read recv");
    ASSERT(g_msg_count == 1U && g_last_member_index == 1U,
           "fast sync read member index");
    ASSERT(g_last_member_address == 0x0074U && g_last_member_len == 2U,
           "fast sync read address and length");

    /* 不含本从机 ID 的成员列表对应用没有任何影响。 */
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, DYNAMIXEL_INST_SYNC_WRITE,
                                absent_params, sizeof(absent_params));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "absent member recv");
    ASSERT(g_msg_count == 0U && (g_dxl.instruction == 0U),
           "absent member has no callback or pending reply");

    PASS("member_resolve");
    return true;
}

/// @brief 校验在每一个包切分边界上的投递行为。
/// @return 通过返回 true。
static bool test_split_boundary(void)
{
    uint8_t frame[32];
    const uint8_t params[3] = {0x74U, 0x00U, 0x2AU};
    const uint32_t length = _build_instruction(
        frame, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    for (uint32_t split = 1U; split < length; split++)
    {
        _setup(1U, 0U);
        ASSERT(dynamixel_on_recv(&g_dxl, frame, split) == 0, "first fragment");
        ASSERT(g_msg_count == 0U, "fragment not delivered");
        ASSERT(dynamixel_on_recv(&g_dxl, &frame[split], length - split) == 0,
               "second fragment");
        ASSERT(g_msg_count == 1U && g_last_len == sizeof(params) - 2U,
               "split packet delivered once");
        ASSERT(memcmp(g_last_data, &params[2], sizeof(params) - 2U) == 0,
               "split packet parameters");
    }

    PASS("split_boundary");
    return true;
}

/// @brief 校验在噪声中拼接包的解析与恢复。
/// @return 通过返回 true。
static bool test_recovery_boundary(void)
{
    uint8_t valid[32];
    uint8_t stream[96];
    const uint8_t params[3] = {0x5AU, 0x11U, 0x01U};
    const uint32_t length = _build_instruction(
        valid, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    (void)memset(stream, 0xA5, sizeof(stream));
    (void)memcpy(&stream[5], valid, length);
    (void)memcpy(&stream[5U + length], valid, length);
    stream[5U + length + length - 1U] ^= 1U;
    (void)memcpy(&stream[5U + (2U * length)], valid, length);

    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, stream, 5U + (3U * length)) == 0,
           "stream receive");
    ASSERT(g_msg_count == 2U, "valid-invalid-valid recovery");

    PASS("recovery_boundary");
    return true;
}

/// @brief 校验超时清理与超长主机输入的处理。
/// @return 通过返回 true。
static bool test_timeout_boundary(void)
{
    uint8_t frame[32];
    uint8_t stream[352];
    const uint8_t params[3] = {7U, 8U, 1U};
    const uint32_t length = _build_instruction(
        frame, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    _setup(1U, 5U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, 8U) == 0, "partial packet");
    ASSERT(dynamixel_on_step(&g_dxl, 4U) == 0 && g_dxl.index > 0U,
           "before timeout");
    ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0 && g_dxl.index == 0U,
           "exact timeout clears partial");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0,
           "valid after timeout");
    ASSERT(g_msg_count == 1U, "recovered after timeout");

    _setup(1U, 0U);
    (void)memset(stream, 0xAA, 300U);
    (void)memcpy(&stream[300], frame, length);
    ASSERT(dynamixel_on_recv(&g_dxl, stream, 300U + length) == 0,
           "oversized chunk accepted incrementally");
    ASSERT(g_msg_count == 1U, "valid tail recovered from oversized chunk");

    PASS("timeout_boundary");
    return true;
}

/// @brief 校验在包与应答边界上的字节填充编码/解码。
/// @return 通过返回 true。
static bool test_stuffing_boundary(void)
{
    uint8_t frame[64];
    uint8_t destuffed[64];
    const uint8_t double_pattern[6] = {0xFFU, 0xFFU, 0xFDU, 0xFFU, 0xFFU, 0xFDU};
    const uint8_t stuffed_data[4] = {0xFFU, 0xFFU, 0xFDU, 0xFDU};
    const uint8_t tail_pattern[4] = {0x10U, 0xFFU, 0xFFU, 0xFDU};
    const uint8_t read_params[4] = {0U, 0U, 6U, 0U};
    uint8_t write_params[8] = {0U, 0U};
    const struct dynamixel_test_frame_view *reply;
    uint32_t length;
    uint16_t body_length;
    uint16_t received_crc;

    (void)memcpy(&write_params[2], double_pattern, sizeof(double_pattern));
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_WRITE,
                                write_params, sizeof(write_params));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "double pattern");
    ASSERT(g_msg_count == 1U && g_last_len == sizeof(write_params) - 2U &&
               memcmp(g_last_data, &write_params[2], sizeof(write_params) - 2U) == 0,
           "double pattern de-stuffed");

    (void)memcpy(&write_params[2], stuffed_data, sizeof(stuffed_data));
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_WRITE,
                                write_params, 2U + sizeof(stuffed_data));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "stuffed data byte");
    ASSERT(g_msg_count == 1U && g_last_len == sizeof(stuffed_data) &&
               memcmp(g_last_data, stuffed_data, sizeof(stuffed_data)) == 0,
           "FF FF FD FD payload round trip");

    (void)memcpy(&write_params[2], tail_pattern, sizeof(tail_pattern));
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_WRITE,
                                write_params, 2U + sizeof(tail_pattern));
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0,
           "pattern at parameter tail");
    ASSERT(g_msg_count == 1U && g_last_len == sizeof(tail_pattern) &&
               memcmp(g_last_data, tail_pattern, sizeof(tail_pattern)) == 0,
           "tail pattern de-stuffed");

    _setup(1U, 0U);
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_READ,
                                read_params, sizeof(read_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "read request");
    ASSERT(_request_read(&g_dxl, DYNAMIXEL_ERROR_NONE, double_pattern,
                           sizeof(double_pattern)) == 0,
           "reply with double pattern");
    _flush_reply();
    reply = (const struct dynamixel_test_frame_view *)(const void *)g_last_tx;
    ASSERT(LE16_TO_CPU(reply->length) == 12U && g_last_tx_len == 19U,
           "reply length accounts for stuffing");
    (void)memcpy(&received_crc,
                 &g_last_tx[g_last_tx_len - DYNAMIXEL_FRAME_CRC_SIZE],
                 DYNAMIXEL_FRAME_CRC_SIZE);
    ASSERT(_crc16(g_last_tx, g_last_tx_len - 2U) ==
               LE16_TO_CPU(received_crc),
           "stuffed reply CRC covers stuffed bytes");
    body_length = _remove_stuffing(&g_last_tx[4],
                                   (uint16_t)(g_last_tx_len - 4U - 2U),
                                   destuffed);
    ASSERT(body_length == 5U + sizeof(double_pattern) &&
               memcmp(&destuffed[5], double_pattern,
                      sizeof(double_pattern)) == 0,
           "reply body de-stuffs to original parameters");

    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0,
           "read request for stuffed reply");
    ASSERT(_request_read(&g_dxl, DYNAMIXEL_ERROR_NONE, stuffed_data,
                           sizeof(stuffed_data)) == 0,
           "reply with FF FF FD FD parameters");
    _flush_reply();
    body_length = _remove_stuffing(&g_last_tx[4],
                                   (uint16_t)(g_last_tx_len - 4U - 2U),
                                   destuffed);
    ASSERT(body_length == 5U + sizeof(stuffed_data) &&
               memcmp(&destuffed[5], stuffed_data, sizeof(stuffed_data)) == 0,
           "FF FF FD FD reply round trip");

    PASS("stuffing_boundary");
    return true;
}

/// @brief 校验最大 Status 参数与紧凑打包的 Status 编码。
/// @return 通过返回 true。
static bool test_reply_boundary(void)
{
    uint8_t frame[32];
    uint8_t params[DYNAMIXEL_BUFFER_SIZE - 11U];
    const uint8_t read_params[4] = {0x74U, 0x00U, 0x04U, 0x00U};
    const struct dynamixel_test_frame_view *reply;
    uint16_t received_crc;
    uint32_t length;

    for (uint32_t i = 0U; i < sizeof(params); i++)
    {
        params[i] = (uint8_t)i;
    }
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_READ,
                                read_params, sizeof(read_params));

    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "read request");
    ASSERT(_request_read(&g_dxl, DYNAMIXEL_ERROR_NONE, params,
                           sizeof(params)) == 0,
           "maximum reply");
    _flush_reply();
    ASSERT(g_last_tx_len == DYNAMIXEL_BUFFER_SIZE,
           "maximum reply fills buffer exactly");
    reply = (const struct dynamixel_test_frame_view *)(const void *)g_last_tx;
    (void)memcpy(&received_crc,
                 &g_last_tx[g_last_tx_len - DYNAMIXEL_FRAME_CRC_SIZE],
                 DYNAMIXEL_FRAME_CRC_SIZE);
    ASSERT(reply->id == 1U && reply->instruction == DYNAMIXEL_INST_STATUS,
           "status header fields");
    ASSERT(LE16_TO_CPU(reply->length) == 249U, "status length field");
    ASSERT(reply->params[0] == DYNAMIXEL_ERROR_NONE, "status error byte");
    ASSERT(memcmp(&reply->params[1], params, sizeof(params)) == 0,
           "status parameters");
    ASSERT(LE16_TO_CPU(received_crc) ==
               _crc16(g_last_tx, g_last_tx_len - DYNAMIXEL_FRAME_CRC_SIZE),
           "status CRC16");

    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0,
           "read request for alert reply");
    ASSERT(_request_read(&g_dxl,
                           (uint8_t)(DYNAMIXEL_ERROR_DATA_RANGE |
                                     DYNAMIXEL_ERROR_ALERT),
                           NULL, 0U) == 0,
           "alert reply");
    _flush_reply();
    ASSERT(g_last_tx[8] == 0x84U && g_last_tx_len == 11U,
           "alert bit and error number encoding");

    PASS("reply_boundary");
    return true;
}

/// @brief 校验对外 API 的 NULL 参数契约。
/// @return 通过返回 true。
static bool test_null_error(void)
{
    ASSERT(dynamixel_init(NULL, NULL) == EINVAL, "null init");
    ASSERT(dynamixel_on_recv(NULL, NULL, 0U) == EINVAL, "null recv");
    ASSERT(dynamixel_on_step(NULL, 1U) == EINVAL, "null step");
    PASS("null_error");
    return true;
}

/// @brief 校验用外部配置重新初始化时会清除先前的运行期状态。
/// @return 通过返回 true。
static bool test_init_reinit(void)
{
    struct dynamixel_config replacement = {
        .id = 2U,
        .timeout = 2U,
        .on_send = _on_send,
        .on_read = _on_read, .on_write = _on_write,
        .on_control = _on_control,
    };
    struct dynamixel_config invalid = {
        .id = 253U,
        .timeout = 1U,
        .on_send = _on_send,
        .on_read = _on_read, .on_write = _on_write,
        .on_control = _on_control,
    };
    uint8_t frame[32];
    const uint8_t params[3] = {0x40U, 0x00U, 0x01U};
    const uint32_t length = _build_instruction(
        frame, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    _setup(1U, 7U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, 5U) == 0 && g_dxl.index == 5U,
           "first configuration owns partial runtime state");
    invalid.id = 253U;
    ASSERT(dynamixel_init(&g_dxl, &invalid) == EINVAL,
           "ID 253 rejected");
    invalid.id = 0xFFU;
    ASSERT(dynamixel_init(&g_dxl, &invalid) == EINVAL,
           "ID 255 rejected");
    ASSERT(dynamixel_init(&g_dxl, &replacement) == 0,
           "external configuration may reinitialize an existing object");
    ASSERT(g_dxl.config.id == 2U && g_dxl.config.timeout == 2U &&
               g_dxl.config.on_send == _on_send &&
               g_dxl.config.on_read == _on_read && g_dxl.config.on_write == _on_write && g_dxl.index == 0U &&
               g_dxl.timeout_us == 0U && (g_dxl.instruction == 0U),
           "reinitialization installs new configuration and clears old state");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
               g_msg_count == 0U,
           "old local ID no longer matches");
    frame[4] = 2U;
    {
        const uint16_t wire_crc = CPU_TO_LE16(_crc16(
            frame, length - DYNAMIXEL_FRAME_CRC_SIZE));
        (void)memcpy(&frame[length - DYNAMIXEL_FRAME_CRC_SIZE], &wire_crc,
                     DYNAMIXEL_FRAME_CRC_SIZE);
    }
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
               g_msg_count == 1U,
           "reinitialized parser is immediately operational");

    PASS("init_reinit");
    return true;
}

/// @brief 在改变应答关联关系之前，拒绝 CRC/地址/Status 指令类错误。
/// @return 通过返回 true。
static bool test_validate_order(void)
{
    uint8_t baseline[32];
    uint8_t invalid[32];
    uint8_t recovery[32];
    const uint8_t params[3] = {0x5AU, 0x11U, 0x01U};
    const uint8_t read_params[4] = {0x5AU, 0x11U, 0x01U, 0x00U};
    const uint32_t baseline_len = _build_instruction(
        baseline, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));
    const uint32_t recovery_len = _build_instruction(
        recovery, 1U, DYNAMIXEL_INST_READ, read_params, sizeof(read_params));

    _setup(1U, 2U);
    ASSERT(dynamixel_on_recv(&g_dxl, baseline, baseline_len) == 0,
           "baseline write");
    ASSERT(g_msg_count == 1U, "baseline delivered");

    (void)memcpy(invalid, recovery, recovery_len);
    invalid[recovery_len - 1U] ^= 0x01U;
    ASSERT(dynamixel_on_recv(&g_dxl, invalid, recovery_len) == 0,
           "bad CRC discarded");

    (void)memcpy(invalid, recovery, recovery_len);
    invalid[4] = 7U;
    {
        const uint16_t crc = _crc16(invalid, recovery_len - 2U);
        invalid[recovery_len - 2U] = (uint8_t)(crc & 0xFFU);
        invalid[recovery_len - 1U] = (uint8_t)(crc >> 8U);
    }
    ASSERT(dynamixel_on_recv(&g_dxl, invalid, recovery_len) == 0,
           "foreign ID packet consumed silently");

    (void)memcpy(invalid, recovery, recovery_len);
    invalid[7] = DYNAMIXEL_INST_STATUS;
    {
        const uint16_t crc = _crc16(invalid, recovery_len - 2U);
        invalid[recovery_len - 2U] = (uint8_t)(crc & 0xFFU);
        invalid[recovery_len - 1U] = (uint8_t)(crc >> 8U);
    }
    ASSERT(dynamixel_on_recv(&g_dxl, invalid, recovery_len) == 0,
           "status instruction packet consumed silently");

    ASSERT(g_msg_count == 1U, "invalid packets have no callback effect");
    ASSERT(g_dxl.id == 1U && g_dxl.instruction == DYNAMIXEL_INST_WRITE &&
               (g_dxl.instruction != 0U),
           "invalid packets preserve reply correlation");
    ASSERT(dynamixel_on_recv(&g_dxl, recovery, recovery_len) == 0,
           "valid packet after malformed packets");
    ASSERT(g_msg_count == 2U && g_dxl.instruction == DYNAMIXEL_INST_READ &&
               g_last_len == 1U && g_last_member_address == 0x115AU,
           "parser recovers and commits only valid metadata");

    PASS("validate_order");
    return true;
}

/// @brief 校验每一种指令类别的广播应答抑制规则。
/// @return 通过返回 true。
static bool test_broadcast_boundary(void)
{
    uint8_t frame[48];
    const uint8_t sync_write_golden[24] = {
        0xFFU, 0xFFU, 0xFDU, 0x00U, 0xFEU, 0x11U, 0x00U, 0x83U,
        0x74U, 0x00U, 0x04U, 0x00U, 0x01U, 0x20U, 0x00U, 0x00U,
        0x00U, 0x02U, 0x30U, 0x00U, 0x00U, 0x00U, 0xF2U, 0xC0U};
    const uint8_t write_params[3] = {0x40U, 0x00U, 0x01U};
    const uint8_t read_params[4] = {0x84U, 0x00U, 0x04U, 0x00U};
    const uint8_t sync_read_params[5] = {0x84U, 0x00U, 0x04U, 0x00U, 0x01U};
    uint32_t length;
    uint32_t sends_before;

    _setup(1U, 0U);
    g_callback_status = 0;
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "broadcast ping");
    ASSERT(g_msg_count == 0U, "broadcast ping is answered internally");
    ASSERT(g_send_count == 1U, "unarmed broadcast ping replies at once");
    ASSERT(g_last_tx[4] == 1U, "status packet carries local ID");
    ASSERT(g_last_tx[7] == DYNAMIXEL_INST_STATUS &&
               g_last_tx_len == 14U,
           "automatic broadcast ping reply carries the identity");

    _setup(1U, 0U);
    g_callback_status = 0;
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_WRITE,
                                write_params, sizeof(write_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "broadcast write");
    ASSERT(g_msg_count == 1U, "broadcast write delivered for control table");
    sends_before = g_send_count;
    ASSERT(!g_dxl.pending && g_send_count == 0U,
           "broadcast write reply suppressed");
    ASSERT(g_send_count == sends_before, "suppressed reply does not transmit");

    _setup(1U, 0U);
    g_callback_status = 0;
    ASSERT(dynamixel_on_recv(&g_dxl, sync_write_golden,
                             sizeof(sync_write_golden)) == 0,
           "golden broadcast sync write");
    ASSERT(g_msg_count == 1U &&
               g_last_instruction == DYNAMIXEL_INST_SYNC_WRITE,
           "sync write delivered");
    ASSERT(!g_dxl.pending && g_send_count == 0U,
           "sync write reply suppressed");

    _setup(1U, 0U);
    g_callback_status = 0;
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_READ,
                                read_params, sizeof(read_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "broadcast read");
    ASSERT(g_msg_count == 0U && (g_dxl.instruction == 0U) &&
               !g_dxl.pending,
           "broadcast read ignored without callback or pending reply");

    _setup(1U, 0U);
    g_callback_status = 0;
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_SYNC_READ,
                                sync_read_params, sizeof(sync_read_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "broadcast sync read");
    ASSERT((g_dxl.pending || g_send_count == 1U),
           "sync read reply permitted");

    _setup(1U, 0U);
    g_callback_status = 0;
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_WRITE,
                                write_params, sizeof(write_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "unicast write");
    ASSERT((g_dxl.pending || g_send_count == 1U),
           "unicast write reply permitted");

    PASS("broadcast_boundary");
    return true;
}

/// @brief 校验对外部、保留和广播 ID 的地址过滤。
/// @return 通过返回 true。
static bool test_address_boundary(void)
{
    static const uint8_t foreign_ids[] = {0U, 2U, 252U, 0xFDU, 0xFFU};
    uint8_t frame[32];
    uint32_t length;

    _setup(1U, 1U);
    for (uint32_t i = 0U; i < (sizeof(foreign_ids) / sizeof(foreign_ids[0])); i++)
    {
        length = _build_instruction(frame, foreign_ids[i],
                                    DYNAMIXEL_INST_PING, NULL, 0U);
        ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0,
               "foreign packet accepted by API");
        ASSERT(g_msg_count == 0U, "foreign or reserved ID never reaches callback");
        ASSERT((g_dxl.instruction == 0U), "foreign packet sets no correlation");
        ASSERT(g_send_count == 0U, "foreign packet triggers no reply");
        ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0 && g_dxl.index == 0U,
               "reserved-ID trailing header candidates converge on timeout");
    }

    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
               g_send_count == 0U,
           "local ping deferred by Return Delay Time");
    _flush_reply();
    ASSERT(g_send_count == 1U, "local ID answered after foreign traffic");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
               g_send_count == 2U,
           "broadcast ID answered after foreign traffic");
    ASSERT(g_msg_count == 0U, "ping traffic never reaches the application");

    PASS("address_boundary");
    return true;
}

/// @brief 把外部 ID 的帧和 Status 帧当作整块跳过，不做 CRC 也不触发回调。
/// @return 通过返回 true。
static bool test_foreign_skip_boundary(void)
{
    uint8_t foreign[48];
    uint8_t status_frame[32];
    uint8_t ours[32];
    uint8_t stream[96];
    const uint8_t write_params[3] = {0x40U, 0x00U, 0x01U};
    uint16_t crc;
    uint32_t foreign_len;
    uint32_t status_len;
    uint32_t ours_len;
    uint32_t at = 0U;

    ours_len = _build_instruction(ours, 1U, DYNAMIXEL_INST_PING, NULL, 0U);

    /* 手工构造一个外部帧，其参数恰好是一个完整的本地 ping 包，
       并故意让内层头部保持未填充状态：整块跳过绝不能
       把这些字节重新解释成一个新包。 */
    foreign[0] = 0xFFU;
    foreign[1] = 0xFFU;
    foreign[2] = 0xFDU;
    foreign[3] = 0x00U;
    foreign[4] = 9U;
    foreign[5] = (uint8_t)(1U + ours_len + 2U);
    foreign[6] = 0U;
    foreign[7] = DYNAMIXEL_INST_WRITE;
    (void)memcpy(&foreign[8], ours, ours_len);
    crc = _crc16(foreign, 8U + ours_len);
    foreign[8U + ours_len] = (uint8_t)(crc & 0xFFU);
    foreign[9U + ours_len] = (uint8_t)(crc >> 8U);
    foreign_len = 10U + ours_len;

    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, foreign, foreign_len) == 0,
           "trap frame accepted by API");
    ASSERT(g_msg_count == 0U && g_dxl.index == 0U && (g_dxl.instruction == 0U),
           "foreign frame skipped as one block, smuggled packet not delivered");

    /* 即使 CRC 已损坏，声明的长度仍然有效：外部帧不归本解析器处理，
       控制器会自行重试。 */
    foreign[foreign_len - 1U] ^= 0x01U;
    ASSERT(dynamixel_on_recv(&g_dxl, foreign, foreign_len) == 0,
           "corrupt trap frame accepted by API");
    ASSERT(g_msg_count == 0U && g_dxl.index == 0U && (g_dxl.instruction == 0U),
           "corrupt foreign frame swallowed by declared length");
    foreign[foreign_len - 1U] ^= 0x01U;

    /* Status 包（包括本从机自身的回显）以同样的方式跳过。 */
    status_len = _build_instruction(status_frame, 1U, DYNAMIXEL_INST_STATUS,
                                    (uint8_t[]){DYNAMIXEL_ERROR_NONE}, 1U);
    ASSERT(dynamixel_on_recv(&g_dxl, status_frame, status_len) == 0,
           "own echo accepted by API");
    ASSERT(g_msg_count == 0U && g_dxl.index == 0U && (g_dxl.instruction == 0U),
           "own echo skipped without callback or correlation");

    /* 外部包 + Status 包 + 本地包拼接：只有本地包得到应答。 */
    foreign_len = _build_instruction(foreign, 9U, DYNAMIXEL_INST_WRITE,
                                     write_params, sizeof(write_params));
    (void)memcpy(&stream[at], foreign, foreign_len);
    at += foreign_len;
    (void)memcpy(&stream[at], status_frame, status_len);
    at += status_len;
    (void)memcpy(&stream[at], ours, ours_len);
    at += ours_len;
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, stream, at) == 0, "mixed stream received");
    ASSERT(g_msg_count == 0U && g_send_count == 0U && g_dxl.index == 0U &&
               g_dxl.id == 1U,
           "only the local packet is accepted from mixed traffic");
    _flush_reply();
    ASSERT(g_send_count == 1U && g_last_tx[7] == DYNAMIXEL_INST_STATUS,
           "local packet answered after its Return Delay Time");

    /* 在帧中间被切断的外部包会被补全并跳过，
       不会挡住排在它后面的本地包。 */
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, foreign, 5U) == 0, "foreign fragment");
    ASSERT(g_msg_count == 0U && g_dxl.index == 5U, "foreign fragment buffered");
    ASSERT(dynamixel_on_recv(&g_dxl, &foreign[5], foreign_len - 5U) == 0,
           "foreign remainder");
    ASSERT(g_msg_count == 0U && g_dxl.index == 0U,
           "completed foreign frame skipped");
    ASSERT(dynamixel_on_recv(&g_dxl, ours, ours_len) == 0 &&
               g_send_count == 0U,
           "local packet accepted after split foreign frame");
    _flush_reply();
    ASSERT(g_send_count == 1U, "local packet answered after split foreign frame");

    PASS("foreign_skip_boundary");
    return true;
}

/// @brief 在一个看似合理但不完整的伪头部之后恢复出完整的包。
/// @return 通过返回 true。
static bool test_resync_boundary(void)
{
    uint8_t stream[40] = {0};
    uint8_t valid[32];
    const uint8_t params[3] = {0x5AU, 0x11U, 0x01U};
    const uint32_t valid_length = _build_instruction(
        valid, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    stream[0] = 0xFFU;
    stream[1] = 0xFFU;
    stream[2] = 0xFDU;
    stream[3] = 0x00U;
    stream[4] = 1U;
    stream[5] = 30U;
    stream[6] = 0U;
    (void)memcpy(&stream[7], valid, valid_length);

    _setup(1U, 1U);
    ASSERT(dynamixel_on_recv(&g_dxl, stream, 7U + valid_length) == 0 &&
               g_msg_count == 0U,
           "normal receive preserves the earliest plausible partial packet");
    ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0 && g_msg_count == 1U &&
               g_dxl.index == 0U && (g_dxl.instruction != 0U),
           "timeout resynchronization delivers the complete trailing packet");

    PASS("resync_boundary");
    return true;
}

/// @brief 让零长度输入保持无害，并跳过已知无效的不完整头部。
/// @return 通过返回 true。
static bool test_guard_boundary(void)
{
    uint8_t valid[32];
    uint8_t stream[40] = {0};
    const uint8_t params[3] = {0x5AU, 0x11U, 0x01U};
    const uint32_t valid_length = _build_instruction(
        valid, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    _setup(1U, 5U);
    ASSERT(dynamixel_on_recv(&g_dxl, valid, 7U) == 0 &&
               g_dxl.index == 7U && g_dxl.timeout_us == 5U,
           "partial prefix starts its timeout");
    ASSERT(dynamixel_on_step(&g_dxl, 4U) == 0 && g_dxl.timeout_us == 1U,
           "partial prefix approaches the timeout deadline");
    ASSERT(dynamixel_on_recv(&g_dxl, NULL, 0U) == 0 && g_dxl.timeout_us == 1U,
           "zero-length receive does not reload timeout");
    ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0 && g_dxl.index == 0U,
           "partial prefix expires at the original deadline");

    (void)memset(stream, 0, sizeof(stream));
    stream[0] = 0xFFU;
    stream[1] = 0xFFU;
    stream[2] = 0xFDU;
    stream[3] = 0x00U;
    stream[4] = 1U;
    stream[5] = 0xFFU;
    stream[6] = 0xFFU;
    (void)memcpy(&stream[7], valid, valid_length);
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, stream, 7U + valid_length) == 0 &&
               g_msg_count == 1U && g_dxl.index == 0U,
           "invalid-length prefix cannot block a valid packet");

    (void)memset(stream, 0, sizeof(stream));
    stream[0] = 0xFFU;
    stream[1] = 0xFFU;
    stream[2] = 0xFDU;
    stream[3] = 0x01U;
    (void)memcpy(&stream[4], valid, valid_length);
    _setup(1U, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, stream, 4U + valid_length) == 0 &&
               g_msg_count == 1U && g_dxl.index == 0U,
           "nonzero reserved header byte cannot block a valid packet");

    PASS("guard_boundary");
    return true;
}

/// @brief 校验回调状态、被禁用的操作以及自动应答的上限。
/// @return 通过返回 true。
static bool test_reply_error(void)
{
    uint8_t request[32];
    const uint8_t parameters[] = {0x40U, 0U, 0x11U};
    const uint32_t size = _build_instruction(request, 1U, DYNAMIXEL_INST_WRITE,
                                             parameters, sizeof(parameters));
    _setup(1U, 1U);
    g_callback_status = 0;
    g_dxl.config.on_send = NULL;
    ASSERT(dynamixel_on_recv(&g_dxl, request, size) == 0 && g_write_count == 1U,
           "write still executes without a transmitter");
    ASSERT(!g_dxl.pending && g_send_count == 0U, "missing sender leaves no pending reply");

    _setup(1U, 1U);
    g_callback_status = -EPERM;
    ASSERT(dynamixel_on_recv(&g_dxl, request, size) == 0, "negative callback status");
    _flush_reply();
    ASSERT(g_write_count == 1U && g_send_count == 0U && !g_dxl.pending,
           "negative errno is not translated into a wire status");

    _setup(1U, 1U);
    g_callback_status = 0x84;
    ASSERT(dynamixel_on_recv(&g_dxl, request, size) == 0, "raw callback error");
    _flush_reply();
    ASSERT(g_send_count == 1U && g_last_tx_len == 11U && g_last_tx[8] == 0x84U,
           "raw error and alert preserved");

    for (uint32_t status = 0U; status <= UINT8_MAX; ++status)
    {
        _setup(1U, 1U);
        ASSERT(_request_read(&g_dxl, (uint8_t)status, NULL, 2U) == 0,
               "complete raw callback status domain");
        _flush_reply();
        const bool has_data = (status == 0U) || (status == DYNAMIXEL_ERROR_ALERT);
        ASSERT(g_read_count == 1U && g_send_count == 1U &&
               g_last_tx[8] == status && g_last_tx_len == (has_data ? 13U : 11U),
               "only success and Alert-only retain read data");
    }

    _setup(1U, 1U);
    g_callback_status = UINT8_MAX + 1;
    ASSERT(dynamixel_on_recv(&g_dxl, request, size) == 0, "invalid callback status");
    _flush_reply();
    ASSERT(g_write_count == 1U && g_send_count == 0U && !g_dxl.pending,
           "out-of-domain result cannot wrap into success");

    _setup(1U, 1U);
    g_dxl.config.on_write = NULL;
    ASSERT(dynamixel_on_recv(&g_dxl, request, size) == 0, "disabled write callback");
    _flush_reply();
    ASSERT(g_write_count == 0U && g_send_count == 0U, "disabled writes stay silent");

    _setup(1U, 1U);
    ASSERT(_request_read(&g_dxl, 0U, NULL, DYNAMIXEL_BUFFER_SIZE - 10U) == 0,
           "oversized read request");
    _flush_reply();
    ASSERT(g_read_count == 0U && g_last_tx_len == 11U &&
           g_last_tx[8] == DYNAMIXEL_ERROR_DATA_LIMIT,
           "capacity rejected before output callback");
    PASS("reply_error");
    return true;
}

/// @brief 保证解析器缓冲区和请求元数据在各个实例之间相互隔离。
/// @return 通过返回 true。
static bool test_isolation(void)
{
    struct dynamixel first;
    struct dynamixel second;
    struct dynamixel_config config_first = {
        .id = 1U,
        .timeout = 3U,
        .on_send = _on_send,
        .on_read = _on_read, .on_write = _on_write,
        .on_control = _on_control,
    };
    struct dynamixel_config config_second = {
        .id = 2U,
        .timeout = 3U,
        .on_send = _on_send,
        .on_read = _on_read, .on_write = _on_write,
        .on_control = _on_control,
    };
    uint8_t frame_a[32];
    uint8_t frame_b[32];
    const uint32_t len_a =
        _build_instruction(frame_a, 1U, DYNAMIXEL_INST_PING, NULL, 0U);
    const uint32_t len_b =
        _build_instruction(frame_b, 2U, DYNAMIXEL_INST_PING, NULL, 0U);

    g_msg_count = 0U;
    g_last_self = NULL;
    ASSERT(dynamixel_init(&first, &config_first) == 0 &&
               dynamixel_init(&second, &config_second) == 0,
           "initialize two parsers");
    ASSERT(dynamixel_on_recv(&first, frame_a, 5U) == 0,
           "first instance retains partial packet");
    ASSERT(first.index == 5U && second.index == 0U,
           "partial buffers are isolated");
    ASSERT(dynamixel_on_recv(&second, frame_b, len_b) == 0,
           "second instance parses independently");
    ASSERT((first.instruction == 0U) && (second.instruction != 0U) &&
               second.instruction == DYNAMIXEL_INST_PING,
           "second metadata does not alter first");
    ASSERT(dynamixel_on_step(&second, 1000000U) == 0 && g_last_tx[4] == 2U,
           "second answers its own ping with its own identity");
    ASSERT(dynamixel_on_recv(&first, &frame_a[5], len_a - 5U) == 0,
           "first instance completes later");
    ASSERT(dynamixel_on_step(&first, 1000000U) == 0 && g_last_tx[4] == 1U,
           "first answers with its own identity, second keeps its correlation");
    ASSERT((first.instruction != 0U) && (second.instruction != 0U) &&
               first.instruction == DYNAMIXEL_INST_PING &&
               second.instruction == DYNAMIXEL_INST_PING,
           "both instances retain independent correlation");

    PASS("isolation");
    return true;
}

/// @brief 允许同步指令回调产生一个 Status 应答。
/// @return 通过返回 true。
static bool test_reply_integration(void)
{
    uint8_t request[32];
    const struct dynamixel_test_frame_view *reply;
    uint16_t received_crc;
    const uint8_t params[3] = {0x40U, 0x00U, 0x01U};
    const uint32_t request_length = _build_instruction(
        request, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    _setup(1U, 2U);
    g_callback_status = 0;
    ASSERT(dynamixel_on_recv(&g_dxl, request, request_length) == 0,
           "request invokes instruction callback");
    ASSERT(g_msg_count == 1U && g_send_count == 0U &&
               g_dxl.pending,
           "instruction callback sends one automatic reply");
    _flush_reply();
    ASSERT(g_send_count == 1U, "automatic reply transmitted after Return Delay Time");
    ASSERT(g_last_tx_len == 11U, "automatic reply has minimum packet length");
    reply = (const struct dynamixel_test_frame_view *)(const void *)g_last_tx;
    (void)memcpy(&received_crc,
                 &g_last_tx[g_last_tx_len - DYNAMIXEL_FRAME_CRC_SIZE],
                 DYNAMIXEL_FRAME_CRC_SIZE);
    ASSERT(reply->id == 1U && reply->instruction == DYNAMIXEL_INST_STATUS &&
               reply->params[0] == DYNAMIXEL_ERROR_NONE &&
               LE16_TO_CPU(received_crc) ==
                   _crc16(g_last_tx, g_last_tx_len - DYNAMIXEL_FRAME_CRC_SIZE),
           "automatic reply uses committed request correlation");

    PASS("reply_integration");
    return true;
}

/// @brief 校验自动应答恰好发生一次，以及各操作回调相互独立。
/// @return 通过返回 true。
static bool test_reply_gate(void)
{
    uint8_t frame[48];
    uint32_t length;
    const uint8_t parameters[] = {0x40U, 0U, 0x11U};
    _setup(1U, 0U);
    g_callback_status = 0;
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_WRITE, parameters, sizeof(parameters));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
           g_write_count == 1U && g_dxl.pending, "one callback stages one reply");
    _flush_reply();
    _flush_reply();
    ASSERT(g_send_count == 1U, "repeated stepping never duplicates reply");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "next write");
    _flush_reply();
    ASSERT(g_write_count == 2U && g_send_count == 2U, "one reply for each request");

    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_REG_WRITE, parameters, sizeof(parameters));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
           g_reg_write_count == 1U && g_write_count == 2U, "Reg Write sets the request reg option");
    _flush_reply();
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_ACTION, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
           g_control_count == 1U, "Action uses control callback");
    _flush_reply();
    ASSERT(g_send_count == 4U, "registration and Action each acknowledge");

    g_dxl.config.on_write = NULL;
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_REG_WRITE, parameters, sizeof(parameters));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "disabled Reg Write");
    _flush_reply();
    ASSERT(g_reg_write_count == 1U && g_write_count == 2U && g_send_count == 4U,
           "disabled writes stay silent for Reg Write");

    g_dxl.config.on_control = NULL;
    length = _build_instruction(frame, 1U, DYNAMIXEL_INST_ACTION, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "disabled control");
    _flush_reply();
    ASSERT(g_control_count == 1U && g_send_count == 4U, "disabled control stays silent");

    g_dxl.config.on_read = NULL;
    ASSERT(_request_read(&g_dxl, 0U, NULL, 1U) == 0, "disabled read");
    _flush_reply();
    ASSERT(g_read_count == 0U && g_send_count == 4U, "disabled read stays silent");

    _setup(1U, 0U);
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID, DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
           g_msg_count == 0U && g_send_count == 1U, "Ping is internal");
    length = _build_instruction(frame, 1U, 0x07U, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0 &&
           g_msg_count == 0U && g_dxl.pending, "unknown instruction is internal");
    _flush_reply();
    ASSERT(g_send_count == 2U && g_last_tx[8] == DYNAMIXEL_ERROR_INSTRUCTION,
           "unknown instruction returns its protocol error");
    PASS("automatic_reply");
    return true;
}

/// @brief 遍历线长度字段与主机分块长度的各种取值，并验证恢复能力。
/// @return 通过返回 true。
static bool test_length_boundary(void)
{
    uint8_t prefix[7] = {0xFFU, 0xFFU, 0xFDU, 0x00U, 1U, 0U, 0U};
    uint8_t valid[32];
    uint8_t noise[DYNAMIXEL_BUFFER_SIZE];
    const uint8_t params[3] = {0x5AU, 0x11U, 0x01U};
    const uint32_t valid_length = _build_instruction(
        valid, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));

    (void)memset(noise, 0x55, sizeof(noise));
    for (uint32_t declared = 0U; declared <= 0xFFFFU; declared++)
    {
        _setup(1U, 1U);
        prefix[5] = (uint8_t)(declared & 0xFFU);
        prefix[6] = (uint8_t)(declared >> 8U);
        ASSERT(dynamixel_on_recv(&g_dxl, prefix, sizeof(prefix)) == 0,
               "every 16-bit declared length is handled safely");
        ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0,
               "every incomplete or rejected length converges on timeout");
        ASSERT(dynamixel_on_recv(&g_dxl, valid, valid_length) == 0 &&
                   g_msg_count == 1U,
               "valid packet recovers after every declared length");
    }
    for (uint32_t length = 0U; length <= sizeof(noise); length++)
    {
        _setup(1U, 1U);
        ASSERT(dynamixel_on_recv(&g_dxl, noise, length) == 0,
               "every host chunk length through capacity is accepted");
        ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0,
               "noise chunk converges on timeout");
        ASSERT(dynamixel_on_recv(&g_dxl, valid, valid_length) == 0 &&
                   g_msg_count == 1U,
               "valid packet recovers after every host chunk length");
    }

    PASS("length_boundary");
    return true;
}

/// @brief 推进确定性的测试 PRNG，避免出现过短的字节值循环。
/// @param state [in,out] 非零的随机数生成器状态。
/// @return 下一个确定性的伪随机值。
static uint32_t _random_next(uint32_t *state)
{
    uint32_t value = *state;
    value ^= value << 13U;
    value ^= value >> 17U;
    value ^= value << 5U;
    *state = value;
    return value;
}

/// @brief 在独立变换过的流中检测是否存在完整的、CRC 有效的包。
/// @param data [in] 候选流的字节。
/// @param length [in] 候选流的长度，单位字节。
/// @return 若该变换可能包含一个有效包、必须重新生成，则返回 true。
static bool _contains_valid_packet(const uint8_t *data, uint32_t length)
{
    for (uint32_t at = 0U; at + 10U <= length; at++)
    {
        const struct dynamixel_test_frame_view *frame;
        uint32_t packet_length;

        if (memcmp(&data[at], (uint8_t[]){0xFFU, 0xFFU, 0xFDU, 0U}, 4U) != 0)
        {
            continue;
        }
        frame = (const struct dynamixel_test_frame_view *)(const void *)&data[at];
        packet_length = 7U + LE16_TO_CPU(frame->length);
        if ((packet_length < 10U) || (packet_length > length - at))
        {
            continue;
        }
        uint16_t received_crc;
        (void)memcpy(&received_crc,
                     &data[at + packet_length - DYNAMIXEL_FRAME_CRC_SIZE],
                     DYNAMIXEL_FRAME_CRC_SIZE);
        if (_crc16(&data[at], packet_length - DYNAMIXEL_FRAME_CRC_SIZE) ==
            LE16_TO_CPU(received_crc))
        {
            return true;
        }
    }
    return false;
}

/// @brief 校验十亿个随机流分块中每一个的安全性与即时恢复能力。
/// @return 通过返回 true。
static bool test_stress_random_chunks(void)
{
    static uint8_t noise[65536U];
    uint8_t valid[32];
    const uint8_t params[3] = {0x5AU, 0x11U, 0x01U};
    const uint32_t valid_length = _build_instruction(
        valid, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));
    const uint32_t seed = 0xD7105EEDUL;
    uint32_t state = seed;
    uint64_t calls = 0ULL;
    uint64_t next_report = 100000000ULL;

    printf("\n    seed=%lu filling noise buffer...", (unsigned long)seed);
    for (uint32_t j = 0U; j < sizeof(noise); j++)
    {
        noise[j] = (uint8_t)_random_next(&state);
    }

    _setup(1U, 1U);
    for (uint64_t i = 0ULL; i < 1000000000ULL; i++)
    {
        const uint32_t length = _random_next(&state) % (DYNAMIXEL_BUFFER_SIZE + 1U);
        const uint32_t offset = _random_next(&state) % (sizeof(noise) - DYNAMIXEL_BUFFER_SIZE);
        const uint32_t split = _random_next(&state) % (length + 1U);
        const uint32_t elapsed_us = (i % 64ULL == 0ULL) ? 0U : _random_next(&state);
        uint32_t msg_before;

        if ((dynamixel_on_recv(&g_dxl, &noise[offset], split) != 0) ||
            (dynamixel_on_recv(&g_dxl, &noise[offset + split], length - split) != 0) ||
            (dynamixel_on_step(&g_dxl, elapsed_us) != 0) ||
            ((elapsed_us == 0U) && (dynamixel_on_step(&g_dxl, 1U) != 0)) ||
            (g_guarded.before != TEST_CANARY) || (g_guarded.after != TEST_CANARY) ||
            (g_dxl.index != 0U))
        {
            printf("\n    seed=%lu iteration=%llu module=dynamixel random offset=%lu length=%lu split=%lu elapsed_us=%lu safety/cleanup failed\n",
                   (unsigned long)seed, (unsigned long long)i, (unsigned long)offset,
                   (unsigned long)length, (unsigned long)split, (unsigned long)elapsed_us);
            return false;
        }
        calls += 2ULL;
        msg_before = g_msg_count;
        if ((dynamixel_on_recv(&g_dxl, valid, valid_length) != 0) ||
            (g_msg_count != msg_before + 1U) || (g_last_len != sizeof(params) - 2U) ||
            (memcmp(g_last_data, &params[2], sizeof(params) - 2U) != 0) ||
            (g_guarded.before != TEST_CANARY) || (g_guarded.after != TEST_CANARY))
        {
            printf("\n    seed=%lu iteration=%llu module=dynamixel random recovery failed\n",
                   (unsigned long)seed, (unsigned long long)i);
            return false;
        }

        if (i + 1ULL == next_report)
        {
            printf("\n    %lluM inputs, %llu calls, immediate recovery checked ...",
                   (unsigned long long)((i + 1ULL) / 1000000ULL),
                   (unsigned long long)calls);
            fflush(stdout);
            next_report += 100000000ULL;
        }
    }

    printf("\n    inputs=1000000000 total randomized receive calls=%llu",
           (unsigned long long)calls);
    PASS("stress_random_chunks");
    return true;
}

/// @brief 拒绝十亿个随机的替换/插入异常，并立即恢复。
/// @return 通过返回 true。
static bool test_stress_anomaly_injection(void)
{
    uint8_t frame[32];
    uint8_t recovery[32];
    uint8_t mutation[40];
    const uint8_t params[3] = {0x00U, 0x00U, 0x01U};
    const uint32_t frame_length = _build_instruction(
        frame, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));
    const uint32_t recovery_length = _build_instruction(
        recovery, 1U, DYNAMIXEL_INST_WRITE, params, sizeof(params));
    const uint32_t seed = 0x5EEDD710UL;
    uint64_t injected = 0ULL;
    uint64_t detected = 0ULL;
    uint64_t next_report = 100000000ULL;
    uint32_t state = seed;

    _setup(1U, 1U);
    ASSERT(dynamixel_on_recv(&g_dxl, recovery, recovery_length) == 0 &&
               g_msg_count == 1U && (g_dxl.instruction != 0U),
           "baseline correlation established");

    printf("\n    seed=%lu baseline=", (unsigned long)seed);
    for (uint32_t j = 0U; j < frame_length; j++)
    {
        printf("%02X", frame[j]);
    }
    printf(" running anomaly injection...");

    for (uint64_t i = 0ULL; i < 1000000000ULL; i++)
    {
        uint32_t pos;
        uint32_t operation_length;
        uint32_t mutation_length;
        uint32_t split;
        uint32_t elapsed_us;
        bool insert;
        const uint32_t msg_pre = g_msg_count;
        const uint32_t send_pre = g_send_count;

        do
        {
            pos = _random_next(&state) % frame_length;
            operation_length = 1U + _random_next(&state) % 4U;
            insert = (_random_next(&state) & 1U) != 0U;
            if (!insert && (operation_length > frame_length - pos))
            {
                operation_length = frame_length - pos;
            }
            mutation_length = frame_length + (insert ? operation_length : 0U);
            (void)memcpy(mutation, frame, pos);
            for (uint32_t j = 0U; j < operation_length; j++)
            {
                mutation[pos + j] = (uint8_t)_random_next(&state);
            }
            (void)memcpy(&mutation[pos + operation_length],
                         &frame[pos + (insert ? 0U : operation_length)],
                         frame_length - pos - (insert ? 0U : operation_length));
        } while (_contains_valid_packet(mutation, mutation_length));

        split = _random_next(&state) % (mutation_length + 1U);
        elapsed_us = (i % 64ULL == 0ULL) ? 0U : _random_next(&state);
        injected++;
        if ((dynamixel_on_recv(&g_dxl, mutation, split) != 0) ||
            (dynamixel_on_recv(&g_dxl, &mutation[split], mutation_length - split) != 0) ||
            (dynamixel_on_step(&g_dxl, elapsed_us) != 0) ||
            ((elapsed_us == 0U) && (dynamixel_on_step(&g_dxl, 1U) != 0)) ||
            (g_msg_count != msg_pre) || (g_dxl.instruction == 0U) ||
            (g_dxl.id != 1U) ||
            (g_dxl.instruction != DYNAMIXEL_INST_WRITE) ||
            (g_send_count != send_pre) || (g_dxl.index != 0U) || g_dxl.pending ||
            (memcmp(g_last_data, &params[2], sizeof(params) - 2U) != 0) ||
            (g_guarded.before != TEST_CANARY) || (g_guarded.after != TEST_CANARY))
        {
            printf("\n    seed=%lu iteration=%llu module=dynamixel operation=%s position=%lu operation_length=%lu split=%lu elapsed_us=%lu invariant=framing/length/CRC/correlation observed=side-effect-or-no-cleanup bytes=",
                   (unsigned long)seed, (unsigned long long)i, insert ? "insert" : "replace",
                   (unsigned long)pos, (unsigned long)operation_length, (unsigned long)split,
                   (unsigned long)elapsed_us);
            for (uint32_t j = 0U; j < mutation_length; j++)
            {
                printf("%02X", mutation[j]);
            }
            printf("\n");
            return false;
        }
        detected++;
        if ((dynamixel_on_recv(&g_dxl, recovery, recovery_length) != 0) ||
            (g_msg_count != msg_pre + 1U) || (g_last_len != sizeof(params) - 2U) ||
            (memcmp(g_last_data, &params[2], sizeof(params) - 2U) != 0) ||
            (g_guarded.before != TEST_CANARY) || (g_guarded.after != TEST_CANARY))
        {
            printf("\n    seed=%lu iteration=%llu module=dynamixel operation=%s position=%lu operation_length=%lu recovery failed\n",
                   (unsigned long)seed, (unsigned long long)i, insert ? "insert" : "replace",
                   (unsigned long)pos, (unsigned long)operation_length);
            return false;
        }

        if (injected >= next_report)
        {
            printf("\n    %lluM / 1000M injected=%llu detected=%llu missed=0",
                   (unsigned long long)(injected / 1000000ULL),
                   (unsigned long long)injected,
                   (unsigned long long)detected);
            fflush(stdout);
            next_report = injected + 100000000ULL;
        }
    }

    ASSERT(detected == injected, "every counted anomaly was rejected and recovered");
    ASSERT(injected == 1000000000ULL, "all injections counted");

    PASS("stress_anomaly_injection");
    return true;
}

/// @brief 校验延迟广播 Ping 的调度与感知波特率的时隙时序。
/// @return 通过返回 true。
static bool test_broadcast_backoff(void)
{
    static uint8_t payload[DYNAMIXEL_BUFFER_SIZE];
    uint8_t frame[48];
    const uint8_t write_params[3] = {0x40U, 0x00U, 0x01U};
    const uint8_t sync_read_params[5] = {0x84U, 0x00U, 0x04U, 0x00U, 0x03U};
    uint8_t cap_sync_read_params[5] = {0x84U, 0x00U, 0x04U, 0x00U, 0xFCU};
    const uint16_t max_len = (uint16_t)(DYNAMIXEL_BUFFER_SIZE - 11U);
    uint32_t length;
    uint32_t sends_before;
    uint32_t backoff;

    /* 回退延迟是可选的：没有波特率时应答立即发出。 */
    ASSERT(_setup_full(1U, 0U, DYNAMIXEL_BAUD_DISABLED) == 0, "baud 0: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "baud 0: recv");
    ASSERT(g_send_count == 1U, "baud 0: sends at once");
    ASSERT(!g_dxl.pending, "baud 0: nothing pending");

    /* ID 1 前面没有应答时隙，因此波特率不会增加延迟。
       实测硬件：线上 521 us（500 us + 约 21 us 固件抖动）。 */
    ASSERT(_setup_full(1U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "armed: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "armed: recv");
    ASSERT(g_send_count == 0U, "armed: nothing sent inside the callback");
    ASSERT(g_dxl.pending, "armed: reply is pending");
    ASSERT(g_dxl.pending_length == 14U, "armed: pending wire length is 14");
    ASSERT(g_dxl.pending_us == 500U, "armed: golden back-off is 500 us");
    ASSERT(g_dxl.pending_us ==
               _expected_backoff_us(1U, (uint32_t)DYNAMIXEL_RETURN_DELAY_US, DYNAMIXEL_BAUD_1000000),
           "armed: back-off matches the independent model");
    ASSERT(g_msg_count == 0U, "automatic Ping bypasses application callbacks");

    /* 距离截止时间还差一微秒时不得发送。 */
    backoff = g_dxl.pending_us;
    ASSERT(dynamixel_on_step(&g_dxl, backoff - 1U) == 0, "armed: step one us short");
    ASSERT(g_send_count == 0U, "armed: still held one us short");
    ASSERT(g_dxl.pending && (g_dxl.pending_us == 1U), "armed: one microsecond left");

    /* 到达截止时间时恰好发送一次。 */
    ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0, "armed: step the last microsecond");
    ASSERT(g_send_count == 1U, "armed: transmitted at the deadline");
    ASSERT(!g_dxl.pending, "armed: pending cleared");
    ASSERT(g_last_tx_len == 14U, "armed: status packet length preserved");
    ASSERT(g_last_tx[7] == DYNAMIXEL_INST_STATUS, "armed: status packet instruction");

    /* 越过截止时间同样只触发一次。在 57600 波特率下，
       14 字节的线时间低于 3 ms 保护间隔，因此由保护间隔决定时隙宽度。 */
    ASSERT(_setup_full(20U, 0U, DYNAMIXEL_BAUD_57600) == 0, "overshoot: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "overshoot: recv");
    backoff = g_dxl.pending_us;
    ASSERT(backoff == 57500U, "overshoot: golden back-off is 57500 us");
    ASSERT(backoff ==
               _expected_backoff_us(20U, (uint32_t)DYNAMIXEL_RETURN_DELAY_US, DYNAMIXEL_BAUD_57600),
           "overshoot: back-off matches the independent model");
    ASSERT(dynamixel_on_step(&g_dxl, backoff * 4U) == 0, "overshoot: step past deadline");
    ASSERT(g_send_count == 1U, "overshoot: transmitted once");
    ASSERT(!g_dxl.pending, "overshoot: pending cleared");

    /* 在最慢的受支持波特率下，一个 Ping Status 包占用 14.584 ms；
       因此线时间取代较短的保护间隔，成为时隙宽度。 */
    ASSERT(_setup_full(2U, 0U, DYNAMIXEL_BAUD_9600) == 0, "slow slot: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "fixed slot: recv");
    ASSERT(g_dxl.pending, "fixed slot: reply is pending");
    ASSERT(g_dxl.pending_us == 15084U, "slow slot: golden back-off is 15084 us");
    ASSERT(g_dxl.pending_us ==
               _expected_backoff_us(2U, (uint32_t)DYNAMIXEL_RETURN_DELAY_US,
                                     DYNAMIXEL_BAUD_9600),
           "slow slot: back-off matches the independent model");

    /* 假定的 Return Delay Time 是运行期取值，而不是编译期默认值。 */
    {
        struct dynamixel_config config = {
            .id = 1U,
            .model_number = 0x0406U,
            .firmware_version = 0x26U,
            .baud = DYNAMIXEL_BAUD_1000000,
            .return_delay_us = 1000U,
            .on_send = _on_send,
            .on_read = _on_read, .on_write = _on_write,
            .on_control = _on_control,
        };

        (void)dynamixel_init(&g_dxl, &config);
        length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                    DYNAMIXEL_INST_PING, NULL, 0U);
        ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "rdt: recv");
        ASSERT(g_dxl.pending_us == 1000U, "rdt: golden back-off is 1000 us");
        ASSERT(g_dxl.pending_us == _expected_backoff_us(1U, 1000U, DYNAMIXEL_BAUD_1000000),
               "rdt: back-off matches the independent model");
    }

    /* 流逝时间为零时两个定时器都不受影响。 */
    ASSERT(_setup_full(20U, 5U, DYNAMIXEL_BAUD_57600) == 0, "zero step: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "zero step: recv");
    backoff = g_dxl.pending_us;
    ASSERT(backoff > 0U, "zero step: back-off armed");
    ASSERT(g_send_count == 0U, "zero step: nothing transmitted yet");
    ASSERT(dynamixel_on_step(&g_dxl, 0U) == 0, "zero step: accepted");
    ASSERT(g_dxl.pending_us == backoff, "zero step: back-off untouched");
    ASSERT(g_send_count == 0U, "zero step: nothing transmitted");

    /* 出现新的指令意味着控制器已停止等待；丢弃过期的应答。 */
    ASSERT(_setup_full(20U, 0U, DYNAMIXEL_BAUD_57600) == 0, "supersede: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "supersede: recv ping");
    ASSERT(g_dxl.pending, "supersede: pending before the next packet");
    length = _build_instruction(frame, 20U, DYNAMIXEL_INST_WRITE,
                                write_params, sizeof(write_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "supersede: recv unicast");
    ASSERT(!g_dxl.pending, "supersede: stale reply dropped");
    ASSERT(dynamixel_on_step(&g_dxl, 100000U) == 0, "supersede: step past deadline");
    ASSERT(g_send_count == 0U, "supersede: nothing transmitted");
    g_callback_status = 0;
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0,
           "supersede: fresh unicast write stages automatic response");
    ASSERT(g_dxl.pending && g_send_count == 0U, "supersede: nothing sent yet");
    ASSERT(dynamixel_on_step(&g_dxl, 100000U) == 0, "supersede: flush reply");
    ASSERT(g_send_count == 1U, "supersede: unicast transmitted");

    /* 单播应答不受时隙回退影响，但会遵守 Return Delay Time。 */
    ASSERT(_setup_full(20U, 0U, DYNAMIXEL_BAUD_57600) == 0, "unicast: init");
    length = _build_instruction(frame, 20U, DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "unicast: recv");
    ASSERT(g_send_count == 0U && g_dxl.pending,
           "unicast: reply withheld by Return Delay Time");
    ASSERT(dynamixel_on_step(&g_dxl, 100000U) == 0, "unicast: flush");
    ASSERT(g_send_count == 1U && !g_dxl.pending,
           "unicast: transmitted after Return Delay Time");

    /* 被抑制的广播永远不会进入调度器。 */
    ASSERT(_setup_full(20U, 0U, DYNAMIXEL_BAUD_57600) == 0, "suppressed: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_WRITE,
                                write_params, sizeof(write_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "suppressed: recv");
    sends_before = g_send_count;
    ASSERT(!g_dxl.pending,
           "suppressed: broadcast write rejected");
    ASSERT(!g_dxl.pending, "suppressed: nothing scheduled");
    ASSERT(g_send_count == sends_before, "suppressed: nothing transmitted");

    /* Sync Read 可以广播应答，因此也会被调度。 */
    ASSERT(_setup_full(3U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "sync read: init");
    g_callback_status = 0;
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_SYNC_READ,
                                sync_read_params, sizeof(sync_read_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "sync read: recv");
    sends_before = g_send_count;
    ASSERT(g_dxl.pending,
           "sync read: reply accepted");
    ASSERT(g_dxl.pending, "sync read: scheduled");
    ASSERT(g_send_count == sends_before, "sync read: nothing sent yet");
    ASSERT(g_dxl.pending_us == (uint32_t)DYNAMIXEL_RETURN_DELAY_US,
           "sync read: first member waits only return delay");

    /* 最大长度的组应答仍然只等待配置好的 RDT。 */
    (void)memset(payload, 0, sizeof(payload));
    ASSERT(_setup_full(252U, 0U, DYNAMIXEL_BAUD_9600) == 0, "cap: init");
    const uint16_t requested_length = CPU_TO_LE16(max_len);
    (void)memcpy(&cap_sync_read_params[2], &requested_length, sizeof(requested_length));
    g_reply_data = payload;
    g_callback_status = 0;
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_SYNC_READ,
                                cap_sync_read_params, sizeof(cap_sync_read_params));
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "cap: recv");
    ASSERT(g_dxl.pending_length == (uint32_t)max_len + 11U,
           "cap: maximum payload accepted");
    ASSERT((g_dxl.pending_length >= 11U) &&
               (g_dxl.pending_length <= DYNAMIXEL_BUFFER_SIZE),
           "cap: pending wire length within bounds");
    ASSERT(g_dxl.pending_us == (uint32_t)DYNAMIXEL_RETURN_DELAY_US,
           "cap: single member waits only return delay");
    ASSERT(g_dxl.pending_us ==
               (uint32_t)DYNAMIXEL_RETURN_DELAY_US,
           "cap: back-off matches the independent model");
    ASSERT(g_dxl.pending_us <= (uint32_t)DYNAMIXEL_BACKOFF_MAX_US,
           "cap: delay stays within the configured bound");

    /* 只接受八个受支持的速率以及禁用选项。 */
    ASSERT(_setup_full(1U, 0U, (dynamixel_baud_t)9U) == EINVAL,
           "baud range: 9 rejected");
    ASSERT(_setup_full(1U, 0U, (dynamixel_baud_t)255U) == EINVAL,
           "baud range: 255 rejected");
    ASSERT(_setup_full(1U, 0U, DYNAMIXEL_BAUD_9600) == 0, "baud range: 9600 accepted");
    ASSERT(_setup_full(1U, 0U, DYNAMIXEL_BAUD_4500000) == 0,
           "baud range: 4500000 accepted");
    ASSERT(_setup_full(1U, 0U, DYNAMIXEL_BAUD_DISABLED) == 0,
           "baud range: disabled accepted");

    PASS("broadcast_backoff");
    return true;
}

/// @brief 在各受支持速率与 ID 上校验感知波特率的 Ping 延迟模型。
/// @details 现有的硬件实测验证了 57600 和 1 Mbps 下的 3 ms 保护间隔。
///          低波特率的线时间延伸目前只是软件模型，仍需硬件确认。
///          ID 0 使用 252 之后的末尾时隙。
/// @return 通过返回 true。
static bool test_backoff_placement(void)
{
    static const dynamixel_baud_t bauds[] = {
        DYNAMIXEL_BAUD_9600, DYNAMIXEL_BAUD_57600, DYNAMIXEL_BAUD_115200,
        DYNAMIXEL_BAUD_1000000, DYNAMIXEL_BAUD_2000000,
        DYNAMIXEL_BAUD_3000000, DYNAMIXEL_BAUD_4000000,
        DYNAMIXEL_BAUD_4500000};
    static const uint8_t ids[] = {0U, 1U, 2U, 5U, 6U, 20U, 100U, 252U};
    const uint32_t rdt = (uint32_t)DYNAMIXEL_RETURN_DELAY_US;
    uint8_t frame[48];
    uint32_t length;

    for (uint32_t b = 0U; b < (sizeof(bauds) / sizeof(bauds[0])); b++)
    {
        for (uint32_t i = 0U; i < (sizeof(ids) / sizeof(ids[0])); i++)
        {
            ASSERT(_setup_full(ids[i], 0U, bauds[b]) == 0, "hardware: init");
            length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                        DYNAMIXEL_INST_PING, NULL, 0U);
            ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "hardware: recv");
            ASSERT(g_dxl.pending, "hardware: reply scheduled by the ping itself");
            ASSERT(g_dxl.pending_length == 14U, "hardware: wire length is 14");
            ASSERT((uint64_t)g_dxl.pending_us ==
                       (uint64_t)_expected_backoff_us(ids[i], rdt, bauds[b]),
                   "hardware: back-off matches the independent model");
        }
    }

    /* 每个受支持的速率都必须复现出自己的时隙宽度，且其查表项
       必须与硬编码的速率相符。ID 2 在 Return Delay Time 之后
       等待一个时隙，因此可以从待定延迟中反推出时隙宽度，
       再与独立计算的线时间下限比对。速率列表在此直接写出，
       而不是从组件推导：下面的模型会读取组件自己的查表结果，
       没有这份基准，错误的表项就会与自身相互抵消，
       从而掩盖真正的错误。 */
    {
        static const uint32_t expected_bps[DYNAMIXEL_BAUD_RATE_COUNT] = {
            9600U, 57600U, 115200U, 1000000U,
            2000000U, 3000000U, 4000000U, 4500000U
        };

        for (uint32_t b = 0U; b < DYNAMIXEL_BAUD_RATE_COUNT; ++b)
        {
            const dynamixel_baud_t baud = (dynamixel_baud_t)b;
            const uint32_t bps = dynamixel_baud_rate(baud);
            const uint32_t wire_us = (140000000U - 1U) / bps + 1U;
            const uint32_t slot_us = (wire_us > DYNAMIXEL_GUARD_US)
                ? wire_us : DYNAMIXEL_GUARD_US;

            ASSERT(bps == expected_bps[b],
                   "baud table: selection maps to the expected rate");
            ASSERT(_setup_full(2U, 0U, baud) == 0, "slot width: init");
            length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                        DYNAMIXEL_INST_PING, NULL, 0U);
            ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0,
                   "slot width: recv");
            ASSERT(g_dxl.pending_us ==
                       (uint32_t)DYNAMIXEL_RETURN_DELAY_US + slot_us,
                   "slot width: matches the independent wire-time model");
        }

        ASSERT(dynamixel_baud_rate(DYNAMIXEL_BAUD_DISABLED) == 0U,
               "baud table: disabled selection has no rate");
    }

    /* 由保护间隔主导的波特率范围内的硬件黄金值（不含实测的
       18..37 us 固件抖动）：
       ID 1 @ 1 Mbps  -> 500 + 0 * 3000  （实测 521）
       ID 2 @ 1 Mbps  -> 500 + 1 * 3000  （实测 3521）
       ID 2 @ 57600   -> 500 + 1 * 3000  （实测 3683，含末尾字节）
       ID 6 @ 1 Mbps  -> 500 + 5 * 3000  （链式硬件应答 13182；
                                           绝对调度是单从机情形下的
                                           最坏情况，且总是更晚） */
    ASSERT(_setup_full(1U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "golden: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "golden: recv");
    ASSERT(g_dxl.pending_us == 500U, "golden: ID 1 at 1 Mbps is 500 us");

    ASSERT(_setup_full(2U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "golden: init 2");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "golden: recv 2");
    ASSERT(g_dxl.pending_us == 3500U, "golden: ID 2 at 1 Mbps is 3500 us");

    ASSERT(_setup_full(6U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "golden: init 6");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "golden: recv 6");
    ASSERT(g_dxl.pending_us == 15500U, "golden: ID 6 at 1 Mbps is 15500 us");

    PASS("backoff_placement");
    return true;
}

/// @brief 校验广播 Ping 应答基于前驱的重新锚定。
/// @details 一个 CRC16 有效的完整外部 Status 帧可以把 Ping 调度
///          向前推进。损坏的、非 Status 的、重复的、来自更大 ID 的
///          以及不完整的流量都得不到任何前驱信用。
/// @return 通过返回 true。
static bool test_backoff_chaining(void)
{
    uint8_t status[32];
    uint8_t frame[48];
    uint32_t status_len;
    uint32_t length;
    uint32_t before;

    /* 用 ID 2 构造一个外部 Status 帧（Ping 应答的形态）。 */
    status_len = _build_instruction(status, 2U, DYNAMIXEL_INST_STATUS,
                                     (uint8_t[]){0x00U, 0xB0U, 0x04U}, 3U);

    /* 在 ID 6 处待定时听到 ID 2，会重新锚定到 RDT + 3 个时隙。 */
    ASSERT(_setup_full(6U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "chain: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "chain: recv");
    ASSERT(g_dxl.pending_us == 15500U, "chain: absolute schedule armed");
    ASSERT(dynamixel_on_recv(&g_dxl, status, status_len) == 0, "chain: hear ID 2");
    ASSERT(g_dxl.pending, "chain: still pending after re-anchor");
    ASSERT(g_dxl.pending_us ==
               _expected_rechain_us(6U, 2U, (uint32_t)DYNAMIXEL_RETURN_DELAY_US,
                                    DYNAMIXEL_BAUD_1000000),
           "chain: re-anchored to the independent model");
    ASSERT(g_dxl.pending_us == 9500U, "chain: golden re-anchor is 9500 us");

    /* 第二个听到的帧（ID 4）会再次重新锚定；最新的帧说了算。 */
    status_len = _build_instruction(status, 4U, DYNAMIXEL_INST_STATUS,
                                     (uint8_t[]){0x00U, 0xB0U, 0x04U}, 3U);
    ASSERT(dynamixel_on_recv(&g_dxl, status, status_len) == 0, "chain: hear ID 4");
    ASSERT(g_dxl.pending_us == 3500U, "chain: golden re-anchor to ID 4 is 3500 us");
    ASSERT(dynamixel_on_step(&g_dxl, 3500U) == 0, "chain: deadline reached");
    ASSERT(g_send_count == 1U && !g_dxl.pending, "chain: transmitted after chain");

    /* 位于本从机之后的应答方不是前驱，得不到任何时隙信用。 */
    ASSERT(_setup_full(6U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "late: init");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "late: recv");
    status_len = _build_instruction(status, 9U, DYNAMIXEL_INST_STATUS,
                                    (uint8_t[]){0x00U}, 1U);
    ASSERT(dynamixel_on_recv(&g_dxl, status, status_len) == 0, "late: hear ID 9");
    ASSERT(g_dxl.pending_us == 15500U,
           "late: successor status preserves the original schedule");

    /* 损坏的外部 Status 帧得不到信用：回退延迟保持不变。 */
    ASSERT(_setup_full(6U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "crc: init");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "crc: recv");
    before = g_dxl.pending_us;
    status_len = _build_instruction(status, 2U, DYNAMIXEL_INST_STATUS,
                                    (uint8_t[]){0x00U, 0xB0U, 0x04U}, 3U);
    status[status_len - 1U] ^= 0x01U;
    ASSERT(dynamixel_on_recv(&g_dxl, status, status_len) == 0, "crc: hear corrupt");
    ASSERT(g_dxl.pending_us == before, "crc: corrupt frame earns no credit");

    /* 外部指令帧同样得不到任何信用。 */
    ASSERT(_setup_full(6U, 0U, DYNAMIXEL_BAUD_1000000) == 0, "instr: init");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "instr: recv");
    before = g_dxl.pending_us;
    status_len = _build_instruction(status, 2U, DYNAMIXEL_INST_WRITE,
                                    (uint8_t[]){0x40U, 0x00U, 0x01U}, 3U);
    ASSERT(dynamixel_on_recv(&g_dxl, status, status_len) == 0, "instr: hear write");
    ASSERT(g_dxl.pending_us == before, "instr: non-status frame earns no credit");

    /* 残缺的 Status 帧由 config.timeout 扣住，而不是靠第二个空闲定时器。 */
    ASSERT(_setup_full(2U, 10000U, DYNAMIXEL_BAUD_9600) == 0, "partial: init");
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "partial: ping");
    ASSERT(g_dxl.pending_us == 15084U, "partial: slow-baud schedule armed");
    status_len = _build_instruction(status, 1U, DYNAMIXEL_INST_STATUS,
                                     (uint8_t[]){0x00U, 0xB0U, 0x04U}, 3U);
    ASSERT(dynamixel_on_recv(&g_dxl, status, 6U) == 0, "partial: foreign frame prefix");
    ASSERT(g_dxl.index == 6U, "partial: prefix buffered");
    ASSERT(dynamixel_on_step(&g_dxl, 1000U) == 0, "partial: step while frame incomplete");
    ASSERT(g_dxl.pending && g_dxl.pending_us == 15084U,
           "partial: Ping deadline waits for configured receive timeout");
    ASSERT(g_send_count == 0U, "partial: no reply during incomplete frame");
    ASSERT(dynamixel_on_recv(&g_dxl, &status[6], status_len - 6U) == 0,
           "partial: complete the foreign frame");
    ASSERT(g_dxl.pending_us == 500U,
           "partial: complete predecessor re-anchors the Ping slot");
    ASSERT(dynamixel_on_step(&g_dxl, 499U) == 0, "partial: one us short");
    ASSERT(g_send_count == 0U, "partial: one us remains");
    ASSERT(dynamixel_on_step(&g_dxl, 1U) == 0, "partial: last microsecond");
    ASSERT(g_send_count == 1U, "partial: transmitted after predecessor");

    /* 单播的 Return Delay Time 从不受门控，也不被重新锚定。 */
    ASSERT(_setup_full(2U, 0U, DYNAMIXEL_BAUD_57600) == 0, "unicast: init");
    length = _build_instruction(frame, 2U, DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "unicast: recv");
    ASSERT(g_dxl.pending && !g_dxl.pending_broadcast, "unicast: RDT wait armed");
    status_len = _build_instruction(status, 1U, DYNAMIXEL_INST_STATUS,
                                     (uint8_t[]){0x00U, 0xB0U, 0x04U}, 3U);
    ASSERT(dynamixel_on_recv(&g_dxl, status, 6U) == 0, "unicast: partial foreign");
    ASSERT(dynamixel_on_step(&g_dxl, 500U) == 0, "unicast: RDT elapsed");
    ASSERT(g_send_count == 1U, "unicast: transmitted regardless of reception");

    /* 低波特率使用 14 字节线时隙，并在每个前驱之后重新锚定。 */
    ASSERT(_setup_full(6U, 0U, DYNAMIXEL_BAUD_9600) == 0, "slow chain: init");
    length = _build_instruction(frame, DYNAMIXEL_BROADCAST_ID,
                                DYNAMIXEL_INST_PING, NULL, 0U);
    ASSERT(dynamixel_on_recv(&g_dxl, frame, length) == 0, "slow chain: ping");
    ASSERT(g_dxl.pending_us == 73420U, "slow chain: ID 6 initial schedule");
    status_len = _build_instruction(status, 2U, DYNAMIXEL_INST_STATUS,
                                     (uint8_t[]){0x00U, 0xB0U, 0x04U}, 3U);
    ASSERT(dynamixel_on_recv(&g_dxl, status, status_len) == 0, "slow chain: hear ID 2");
    ASSERT(g_dxl.pending_us == 44252U, "slow chain: ID 2 re-anchor");
    status_len = _build_instruction(status, 4U, DYNAMIXEL_INST_STATUS,
                                     (uint8_t[]){0x00U, 0xB0U, 0x04U}, 3U);
    ASSERT(dynamixel_on_recv(&g_dxl, status, status_len) == 0, "slow chain: hear ID 4");
    ASSERT(g_dxl.pending_us == 15084U, "slow chain: ID 4 re-anchor");

    PASS("backoff_chaining");
    return true;
}

static const test_t tests[] = {
    {"create_delete", test_create_delete},
    {"golden_frame", test_golden_frame},
    {"ping_reply", test_ping_reply},
    {"unknown_instruction", test_unknown_instruction},
    {"member_resolve", test_member_resolve},
    {"fast_read", test_fast},
    {"split_boundary", test_split_boundary},
    {"recovery_boundary", test_recovery_boundary},
    {"timeout_boundary", test_timeout_boundary},
    {"stuffing_boundary", test_stuffing_boundary},
    {"reply_boundary", test_reply_boundary},
    {"null_error", test_null_error},
    {"init_reinit", test_init_reinit},
    {"validate_order", test_validate_order},
    {"broadcast_boundary", test_broadcast_boundary},
    {"broadcast_backoff", test_broadcast_backoff},
    {"backoff_placement", test_backoff_placement},
    {"backoff_chaining", test_backoff_chaining},
    {"address_boundary", test_address_boundary},
    {"foreign_skip_boundary", test_foreign_skip_boundary},
    {"resync_boundary", test_resync_boundary},
    {"guard_boundary", test_guard_boundary},
    {"reply_error", test_reply_error},
    {"reply_gate", test_reply_gate},
    {"isolation", test_isolation},
    {"reply_integration", test_reply_integration},
    {"length_boundary", test_length_boundary},
    {"stress_random_chunks", test_stress_random_chunks},
    {"stress_anomaly_injection", test_stress_anomaly_injection},
};

/// @brief 运行 dynamixel SIL 测试套件。
/// @return 全部通过返回 0；任一失败返回 1。
int main(void)
{
    uint32_t pass = 0U;
    uint32_t fail = 0U;
    uint32_t skipped = 0U;
    const uint32_t total = (uint32_t)(sizeof(tests) / sizeof(tests[0]));

    printf("=== dynamixel SIL Tests ===\n");
    for (uint32_t i = 0U; i < total; i++)
    {
        printf("  [%lu/%lu] %s ... ", (unsigned long)(i + 1U),
               (unsigned long)total, tests[i].name);
        fflush(stdout);
        if ((fail > 0U) && (strncmp(tests[i].name, "stress_", 7U) == 0))
        {
            printf("SKIP: an earlier deterministic regression failed\n");
            skipped++;
            continue;
        }
        if (tests[i].fn())
        {
            pass++;
        }
        else
        {
            fail++;
        }
    }
    printf("\n=== %lu/%lu passed", (unsigned long)pass, (unsigned long)total);
    if (fail > 0U)
    {
        printf(", %lu FAILED", (unsigned long)fail);
    }
    if (skipped > 0U)
    {
        printf(", %lu stress groups skipped", (unsigned long)skipped);
    }
    printf(" ===\n");
    return (fail > 0U) ? 1 : 0;
}
