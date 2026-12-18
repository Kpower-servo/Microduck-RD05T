/// @file  canopen_slave.c
/// @brief 经典 CANopen CiA-301 受控设备实现。
#include "canopen_slave.h"
#include "canopen.h"

#include "../base/base.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static void _canopen_slave_error_behavior_apply(
    canopen_slave_t self, canopen_error_behavior_t behavior);

/// @brief 根据对象字典对象及其方向校验一个 PDO 映射。
static canopen_abort_code_t _canopen_pdo_mapping_query(
    canopen_slave_t self, const struct canopen_pdo_mapping *mapping,
    canopen_pdo_direction_t direction, struct canopen_od_info *info);

/// @brief 通过从站的物理发送钩子投递一帧报文。
/// @param self [in,out] 已初始化的从站，其发送回调将收到该帧。
/// @param frame [in] 同步借用且不被修改的帧。
/// @return 回调投递完成后返回 0，报文封装无效返回 EINVAL，或在 LSS 激活
/// 要求总线静默时返回 EAGAIN。
static error_t _canopen_slave_send(canopen_slave_t self,
                                   struct canopen_frame *frame)
{
    if (!_canopen_frame_envelope_valid(frame))
    {
        return EINVAL;
    }
#if CANOPEN_ENABLE_305
    if (self->lss.pending_baud)
    {
        return EAGAIN;
    }
#endif
    self->config.on_send(self, frame);
    return 0;
}

/// @brief 校验一个 SDO 服务端通道配置。
static bool _canopen_sdo_server_config_valid(
    const struct canopen_sdo_server_config *config)
{
    return _canopen_sdo_cob_id_valid(config->request_cob_id) &&
           _canopen_sdo_cob_id_valid(config->response_cob_id) &&
           config->request_cob_id != config->response_cob_id &&
           config->client_node_id <= 127U;
}

/// @brief 校验完整的对外从站配置。
static bool _canopen_slave_config_valid(
    const struct canopen_slave_config *config)
{
    if (config == NULL || config->node_id < 1U || config->node_id > 127U ||
        _canopen_identity_subindex_count(&config->identity) == 0U ||
        config->on_send == NULL ||
        config->sdo_server_count > CANOPEN_SLAVE_SDO_SERVER_MAX ||
        config->tpdo_count > CANOPEN_SLAVE_TPDO_MAX ||
        config->rpdo_count > CANOPEN_SLAVE_RPDO_MAX ||
        config->heartbeat_consumer_count > CANOPEN_HEARTBEAT_CONSUMER_MAX ||
        config->guarding_consumer_count > CANOPEN_GUARDING_CONSUMER_MAX ||
        config->emcy_consumer_count > CANOPEN_EMCY_CONSUMER_MAX ||
        (config->heartbeat_producer_ms > 0U && config->guard_time_ms > 0U) ||
        (config->communication_error_behavior !=
             CANOPEN_ERROR_BEHAVIOR_PRE_OP &&
         config->communication_error_behavior !=
             CANOPEN_ERROR_BEHAVIOR_NO_CHANGE &&
         config->communication_error_behavior !=
             CANOPEN_ERROR_BEHAVIOR_STOPPED) ||
        (config->device_error_behavior != CANOPEN_ERROR_BEHAVIOR_PRE_OP &&
         config->device_error_behavior != CANOPEN_ERROR_BEHAVIOR_NO_CHANGE &&
         config->device_error_behavior != CANOPEN_ERROR_BEHAVIOR_STOPPED))
    {
        return false;
    }
    if ((config->sdo_server_count > 0U && config->sdo_servers == NULL) ||
        (config->tpdo_count > 0U && config->tpdos == NULL) ||
        (config->rpdo_count > 0U && config->rpdos == NULL) ||
        (config->heartbeat_consumer_count > 0U &&
         config->heartbeat_consumers == NULL) ||
        (config->guarding_consumer_count > 0U &&
         config->guarding_consumers == NULL) ||
        (config->emcy_consumer_count > 0U &&
         config->emcy_consumers == NULL))
    {
        return false;
    }
    if (!_canopen_cob_id_valid(config->sync_cob_id, false) ||
        !_canopen_cob_id_valid(config->time_cob_id, true) ||
        !_canopen_cob_id_valid(config->emcy_cob_id, true) ||
        (config->emcy_cob_id & CANOPEN_COB_FLAG_RTR_DISABLED) != 0U ||
        config->sync_overflow == 1U || config->sync_overflow > 240U ||
        (config->sync_cycle_us > 0U &&
         (config->sync_cob_id & CANOPEN_SYNC_FLAG_PRODUCER) == 0U) ||
        (config->sync_cycle_us > 0U &&
         config->sync_window_us > config->sync_cycle_us))
    {
        return false;
    }
    for (uint16_t index = 0U; index < config->sdo_server_count; index++)
    {
        const struct canopen_sdo_server_config *server =
            &config->sdo_servers[index];

        if (index == 0U)
        {
            if (server->request_cob_id !=
                    CANOPEN_COB_ID_SDO_RX_BASE + config->node_id ||
                server->response_cob_id !=
                    CANOPEN_COB_ID_SDO_TX_BASE + config->node_id ||
                server->client_node_id != 0U)
            {
                return false;
            }
            continue;
        }
        if (!_canopen_sdo_server_config_valid(server) ||
            server->client_node_id == 0U)
        {
            return false;
        }
    }
    for (uint16_t index = 0U; index < config->tpdo_count; index++)
    {
        if (!_canopen_pdo_config_valid(&config->tpdos[index], true) ||
            (config->tpdos[index].sync_start_value != 0U &&
             (config->sync_overflow == 0U ||
              config->tpdos[index].sync_start_value >
                  config->sync_overflow)))
        {
            return false;
        }
        if (config->tpdos[index].mapping_count == 0U &&
            config->on_pdo == NULL)
        {
            return false;
        }
    }
    for (uint16_t index = 0U; index < config->rpdo_count; index++)
    {
        if (!_canopen_pdo_config_valid(&config->rpdos[index], false))
        {
            return false;
        }
        if (config->rpdos[index].mapping_count == 0U &&
            config->on_pdo == NULL)
        {
            return false;
        }
    }
    for (uint8_t index = 0U; index < config->heartbeat_consumer_count; index++)
    {
        const struct canopen_heartbeat_consumer_config *node =
            &config->heartbeat_consumers[index];
        if (node->node_id > 127U ||
            (node->timeout_ms > 0U && node->node_id == 0U))
        {
            return false;
        }
        for (uint8_t previous = 0U; previous < index; previous++)
        {
            if (node->timeout_ms > 0U &&
                config->heartbeat_consumers[previous].timeout_ms > 0U &&
                config->heartbeat_consumers[previous].node_id == node->node_id)
            {
                return false;
            }
        }
    }
    for (uint8_t index = 0U; index < config->guarding_consumer_count; index++)
    {
        const struct canopen_guarding_consumer_config *node =
            &config->guarding_consumers[index];
        if (node->node_id < 1U || node->node_id > 127U ||
            node->guard_time_ms == 0U || node->life_time_factor == 0U)
        {
            return false;
        }
        for (uint8_t previous = 0U; previous < index; previous++)
        {
            if (config->guarding_consumers[previous].node_id == node->node_id)
            {
                return false;
            }
        }
        for (uint8_t heartbeat = 0U;
             heartbeat < config->heartbeat_consumer_count; heartbeat++)
        {
            if (config->heartbeat_consumers[heartbeat].timeout_ms > 0U &&
                config->heartbeat_consumers[heartbeat].node_id == node->node_id)
            {
                return false;
            }
        }
    }
    for (uint8_t index = 0U; index < config->emcy_consumer_count; index++)
    {
        uint8_t node_id = config->emcy_consumers[index].node_id;
        uint32_t cob_id = config->emcy_consumers[index].cob_id;

        if (node_id < 1U || node_id > 127U ||
            !_canopen_emcy_consumer_valid(cob_id))
        {
            return false;
        }
        for (uint8_t previous = 0U; previous < index; previous++)
        {
            uint32_t previous_cob_id =
                config->emcy_consumers[previous].cob_id;
            if (config->emcy_consumers[previous].node_id == node_id)
            {
                return false;
            }
            if ((cob_id & CANOPEN_COB_FLAG_INVALID) == 0U &&
                (previous_cob_id & CANOPEN_COB_FLAG_INVALID) == 0U &&
                cob_id == previous_cob_id)
            {
                return false;
            }
        }
    }
    return true;
}

/// @brief 按小端序将一个主机标量拷贝到对象字典读缓冲区中。
static canopen_abort_code_t _canopen_od_scalar_read(
    struct canopen_od_request *request, uint64_t value, uint8_t size)
{
    uint8_t bytes[sizeof(uint64_t)];
    uint32_t remaining;
    uint32_t length;

    if (request->offset > size)
    {
        return CANOPEN_ABORT_LENGTH_HIGH;
    }
    if (size == 1U)
    {
        bytes[0] = (uint8_t)value;
    }
    else if (size == 2U)
    {
        uint16_t value16 = CPU_TO_LE16((uint16_t)value);
        (void)memcpy(bytes, &value16, sizeof(value16));
    }
    else if (size == 4U)
    {
        uint32_t value32 = CPU_TO_LE32((uint32_t)value);
        (void)memcpy(bytes, &value32, sizeof(value32));
    }
    else
    {
        uint64_t value64 = CPU_TO_LE64(value);
        (void)memcpy(bytes, &value64, sizeof(value64));
    }
    remaining = (uint32_t)size - request->offset;
    length = remaining < request->read.capacity ? remaining
                                                : request->read.capacity;
    if (length > 0U)
    {
        (void)memcpy(request->read.data, &bytes[request->offset], length);
    }
    request->read.length = length;
    request->read.first = request->offset == 0U;
    request->read.last = length == remaining;
    return CANOPEN_ABORT_NONE;
}

/// @brief 从一个对象字典写请求中读取小端序标量。
static canopen_abort_code_t _canopen_od_scalar_write(
    const struct canopen_od_request *request, uint64_t *value, uint8_t size)
{
    if (request->write.length != size || request->offset != 0U ||
        !request->write.first || !request->write.last)
    {
        return request->write.length > size ? CANOPEN_ABORT_LENGTH_HIGH
                                            : CANOPEN_ABORT_LENGTH_LOW;
    }
    if (size == 1U)
    {
        *value = *(const uint8_t *)request->write.data;
    }
    else if (size == 2U)
    {
        uint16_t value16;
        (void)memcpy(&value16, request->write.data, sizeof(value16));
        *value = LE16_TO_CPU(value16);
    }
    else if (size == 4U)
    {
        uint32_t value32;
        (void)memcpy(&value32, request->write.data, sizeof(value32));
        *value = LE32_TO_CPU(value32);
    }
    else
    {
        uint64_t value64;
        (void)memcpy(&value64, request->write.data, sizeof(value64));
        *value = LE64_TO_CPU(value64);
    }
    return CANOPEN_ABORT_NONE;
}

/// @brief 填充一个对象字典元数据结果。
static canopen_abort_code_t _canopen_od_info_set(
    struct canopen_od_request *request, canopen_object_code_t object_code,
    canopen_data_type_t data_type, canopen_od_access_t access, uint32_t size,
    bool pdo_mappable)
{
    request->query.info.object_code = object_code;
    request->query.info.data_type = data_type;
    request->query.info.access = access;
    request->query.info.size = size;
    request->query.info.pdo_mappable = pdo_mappable;
    return CANOPEN_ABORT_NONE;
}

/// @brief 按 node-ID 查找一个从站心跳或 guarding 消费者。
static struct canopen_remote_node *_canopen_slave_remote_find(
    canopen_slave_t self, uint8_t node_id)
{
    for (uint8_t index = 0U; index < self->config.heartbeat_consumer_count;
         index++)
    {
        if (self->heartbeat_nodes[index].configured &&
            self->heartbeat_nodes[index].public_state.node_id == node_id)
        {
            return &self->heartbeat_nodes[index];
        }
    }
    for (uint8_t index = 0U; index < self->config.guarding_consumer_count;
         index++)
    {
        if (self->guarding_nodes[index].configured &&
            self->guarding_nodes[index].public_state.node_id == node_id)
        {
            return &self->guarding_nodes[index];
        }
    }
    return NULL;
}

/// @brief 通知一个发生变化的从站侧远端节点状态。
static void _canopen_slave_node_notify(canopen_slave_t self,
                                       struct canopen_remote_node *node)
{
    if (self->config.on_node_state != NULL)
    {
        self->config.on_node_state(self, &node->public_state);
    }
}

/// @brief 配置从站侧的心跳与 guarding 消费者。
static void _canopen_slave_remote_init(canopen_slave_t self)
{
    for (uint8_t index = 0U; index < self->config.heartbeat_consumer_count;
         index++)
    {
        struct canopen_remote_node *node = &self->heartbeat_nodes[index];
        node->public_state.node_id =
            self->config.heartbeat_consumers[index].node_id;
        node->public_state.state = CANOPEN_NMT_STATE_INITIALIZING;
        node->public_state.mode = CANOPEN_MONITOR_HEARTBEAT;
        node->timeout_ms = self->config.heartbeat_consumers[index].timeout_ms;
        node->configured = node->timeout_ms > 0U;
    }
    for (uint8_t index = 0U; index < self->config.guarding_consumer_count;
         index++)
    {
        struct canopen_remote_node *node = &self->guarding_nodes[index];
        node->public_state.node_id =
            self->config.guarding_consumers[index].node_id;
        node->public_state.state = CANOPEN_NMT_STATE_INITIALIZING;
        node->public_state.mode = CANOPEN_MONITOR_GUARDING;
        node->guard_time_ms =
            self->config.guarding_consumers[index].guard_time_ms;
        node->life_time_factor =
            self->config.guarding_consumers[index].life_time_factor;
        node->timeout_ms = (uint32_t)node->guard_time_ms *
                           node->life_time_factor;
        node->configured = true;
    }
}

/// @brief 恢复从站的通信参数与通道状态。
static void _canopen_slave_communication_init(canopen_slave_t self)
{
    self->communication.sync_cob_id = self->config.sync_cob_id;
    self->communication.sync_cycle_us = self->config.sync_cycle_us;
    self->communication.sync_window_us = self->config.sync_window_us;
    self->communication.time_cob_id = self->config.time_cob_id;
    self->communication.emcy_cob_id = self->config.emcy_cob_id;
    self->communication.emcy_inhibit_100us =
        self->config.emcy_inhibit_100us;
    self->communication.heartbeat_producer_ms =
        self->config.heartbeat_producer_ms;
    self->communication.guard_time_ms = self->config.guard_time_ms;
    self->communication.life_time_factor = self->config.life_time_factor;
    self->communication.sync_overflow = self->config.sync_overflow;
    self->communication.communication_error_behavior =
        self->config.communication_error_behavior;
    self->communication.device_error_behavior =
        self->config.device_error_behavior;
    for (uint8_t index = 0U; index < self->config.emcy_consumer_count; index++)
    {
        self->emcy_consumers[index] = self->config.emcy_consumers[index].cob_id;
    }
    if (self->config.sdo_server_count == 0U)
    {
        self->sdo_servers[0].config.request_cob_id =
            CANOPEN_COB_ID_SDO_RX_BASE + self->node_id;
        self->sdo_servers[0].config.response_cob_id =
            CANOPEN_COB_ID_SDO_TX_BASE + self->node_id;
        self->sdo_servers[0].config.client_node_id = 0U;
    }
    else
    {
        for (uint16_t index = 0U; index < self->config.sdo_server_count;
             index++)
        {
            self->sdo_servers[index].config = self->config.sdo_servers[index];
        }
    }
    for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
    {
        self->tpdos[index].config = self->config.tpdos[index];
        self->tpdos[index].inhibit_elapsed_100us =
            self->config.tpdos[index].inhibit_time_100us;
        self->tpdos[index].active = true;
    }
    for (uint16_t index = 0U; index < self->config.rpdo_count; index++)
    {
        self->rpdos[index].config = self->config.rpdos[index];
        self->rpdos[index].active = true;
    }
}

error_t canopen_slave_init(canopen_slave_t self,
                           const struct canopen_slave_config *config)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(config != NULL, EINVAL);

    if (!_canopen_slave_config_valid(config))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    self->node_id = config->node_id;
    self->nmt_state = CANOPEN_NMT_STATE_INITIALIZING;
    self->bootup_pending = true;
    self->initialized = true;
    _canopen_slave_communication_init(self);
    _canopen_slave_remote_init(self);
    self->emcy_inhibit_elapsed_100us =
        self->communication.emcy_inhibit_100us;
    return 0;
}

canopen_slave_t canopen_slave_create(
    const struct canopen_slave_config *config)
{
    CANOPEN_ASSERT(config != NULL, NULL);

    canopen_slave_t self;

    self = (canopen_slave_t)malloc(sizeof(*self));
    if (self == NULL)
    {
        return NULL;
    }
    if (canopen_slave_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t canopen_slave_delete(canopen_slave_t *self)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

canopen_nmt_state_t canopen_slave_nmt_state_get(canopen_slave_t self)
{
    if (self == NULL || !self->initialized)
    {
        return CANOPEN_NMT_STATE_INITIALIZING;
    }
    return self->nmt_state;
}

bool canopen_slave_node_state_get(canopen_slave_t self, uint8_t node_id,
                                  struct canopen_remote_node_state *state)
{
    struct canopen_remote_node *node;

    if (self == NULL || state == NULL || !self->initialized)
    {
        return false;
    }
    node = _canopen_slave_remote_find(self, node_id);
    if (node == NULL)
    {
        return false;
    }
    *state = node->public_state;
    return true;
}

#pragma pack(push, 1)
struct _canopen_heartbeat_consumer_wire
{
    uint16_t timeout_le;
    uint8_t reserved;
    uint8_t node_id;
};

struct _canopen_mapping_wire
{
    uint8_t bit_length;
    uint8_t subindex;
    uint16_t index_le;
};

struct _canopen_error_history_wire
{
    uint16_t error_code_le;
    uint8_t error_register;
    uint8_t manufacturer;
};
#pragma pack(pop)

_Static_assert(sizeof(struct _canopen_heartbeat_consumer_wire) == 4U,
               "Heartbeat consumer value must occupy four bytes");
_Static_assert(offsetof(struct _canopen_heartbeat_consumer_wire, node_id) == 3U,
               "Heartbeat consumer node-ID must occupy byte three");
_Static_assert(sizeof(struct _canopen_mapping_wire) == 4U,
               "PDO mapping value must occupy four bytes");
_Static_assert(offsetof(struct _canopen_mapping_wire, index_le) == 2U,
               "PDO mapping index must start at byte two");
_Static_assert(sizeof(struct _canopen_error_history_wire) == 4U,
               "Pre-defined error field must occupy four bytes");
_Static_assert(offsetof(struct _canopen_error_history_wire,
                        error_register) == 2U,
               "Pre-defined error register must occupy byte two");
_Static_assert(offsetof(struct _canopen_error_history_wire,
                        manufacturer) == 3U,
               "Pre-defined manufacturer byte must occupy byte three");

/// @brief 按流式对象字典约定读取一个有界字符串。
static canopen_abort_code_t _canopen_od_string_read(
    struct canopen_od_request *request, const char *value)
{
    uint32_t size;
    uint32_t remaining;
    uint32_t length;

    if (value == NULL)
    {
        value = "";
    }
    size = (uint32_t)strlen(value);
    if (request->offset > size)
    {
        return CANOPEN_ABORT_LENGTH_HIGH;
    }
    remaining = size - request->offset;
    length = remaining < request->read.capacity ? remaining
                                                : request->read.capacity;
    if (length > 0U)
    {
        (void)memcpy(request->read.data, &value[request->offset], length);
    }
    request->read.length = length;
    request->read.first = request->offset == 0U;
    request->read.last = length == remaining;
    return CANOPEN_ABORT_NONE;
}

/// @brief 查询一个 CiA-301 通信剖面对象字典对象。
static canopen_dispatch_t _canopen_core_od_query(
    canopen_slave_t self, struct canopen_od_request *request,
    canopen_abort_code_t *abort_code)
{
    uint16_t sdo_count = self->config.sdo_server_count == 0U
                             ? 1U
                             : self->config.sdo_server_count;

    if (request->index == CANOPEN_OD_INDEX_DEVICE_TYPE)
    {
        if (request->subindex != 0U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request, CANOPEN_OBJECT_VAR, CANOPEN_DATA_UNSIGNED32,
            CANOPEN_OD_ACCESS_RO, 4U, false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_ERROR_REGISTER)
    {
        if (request->subindex != 0U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request, CANOPEN_OBJECT_VAR, CANOPEN_DATA_UNSIGNED8,
            CANOPEN_OD_ACCESS_RO, 1U, true);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_ERROR_HISTORY)
    {
        if (request->subindex > CANOPEN_EMCY_HISTORY_MAX)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_ARRAY
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 0U ? CANOPEN_DATA_UNSIGNED8
                                    : CANOPEN_DATA_UNSIGNED32,
            request->subindex == 0U ? CANOPEN_OD_ACCESS_RW
                                    : CANOPEN_OD_ACCESS_RO,
            request->subindex == 0U ? 1U : 4U, false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_SYNC_COB_ID ||
        request->index == CANOPEN_OD_INDEX_COMM_CYCLE_US ||
        request->index == CANOPEN_OD_INDEX_SYNC_WINDOW_US ||
        request->index == CANOPEN_OD_INDEX_TIME_COB_ID ||
        request->index == CANOPEN_OD_INDEX_HIGH_RES_TIMESTAMP ||
        request->index == CANOPEN_OD_INDEX_EMCY_COB_ID)
    {
        if (request->subindex != 0U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request, CANOPEN_OBJECT_VAR, CANOPEN_DATA_UNSIGNED32,
            request->index == CANOPEN_OD_INDEX_HIGH_RES_TIMESTAMP
                ? CANOPEN_OD_ACCESS_RO
                : CANOPEN_OD_ACCESS_RW,
            4U,
            request->index == CANOPEN_OD_INDEX_HIGH_RES_TIMESTAMP);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_DEVICE_NAME ||
        request->index == CANOPEN_OD_INDEX_HARDWARE_VERSION ||
        request->index == CANOPEN_OD_INDEX_SOFTWARE_VERSION)
    {
        const char *value = request->index == CANOPEN_OD_INDEX_DEVICE_NAME
                                ? self->config.device_name
                                : (request->index ==
                                           CANOPEN_OD_INDEX_HARDWARE_VERSION
                                       ? self->config.hardware_version
                                       : self->config.software_version);
        if (request->subindex != 0U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request, CANOPEN_OBJECT_VAR, CANOPEN_DATA_VISIBLE_STRING,
            CANOPEN_OD_ACCESS_RO,
            value == NULL ? 0U : (uint32_t)strlen(value), false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_GUARD_TIME ||
        request->index == CANOPEN_OD_INDEX_EMCY_INHIBIT ||
        request->index == CANOPEN_OD_INDEX_HEARTBEAT_PRODUCER)
    {
        if (request->subindex != 0U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request, CANOPEN_OBJECT_VAR, CANOPEN_DATA_UNSIGNED16,
            CANOPEN_OD_ACCESS_RW, 2U, false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_LIFE_TIME_FACTOR ||
        request->index == CANOPEN_OD_INDEX_SYNC_OVERFLOW)
    {
        if (request->subindex != 0U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request, CANOPEN_OBJECT_VAR, CANOPEN_DATA_UNSIGNED8,
            CANOPEN_OD_ACCESS_RW, 1U, false);
        return CANOPEN_DISPATCH_HANDLED;
    }

    if (request->index == CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER)
    {
        if (request->subindex > self->config.heartbeat_consumer_count)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_ARRAY
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 0U ? CANOPEN_DATA_UNSIGNED8
                                    : CANOPEN_DATA_UNSIGNED32,
            request->subindex == 0U ? CANOPEN_OD_ACCESS_RO
                                    : CANOPEN_OD_ACCESS_RW,
            request->subindex == 0U ? 1U : 4U, false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_EMCY_CONSUMER &&
        self->config.emcy_consumer_count > 0U)
    {
        if (request->subindex > self->config.emcy_consumer_count)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_ARRAY
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 0U ? CANOPEN_DATA_UNSIGNED8
                                    : CANOPEN_DATA_UNSIGNED32,
            request->subindex == 0U ? CANOPEN_OD_ACCESS_RO
                                    : CANOPEN_OD_ACCESS_RW,
            request->subindex == 0U ? 1U : 4U, false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_ERROR_BEHAVIOR)
    {
        if (request->subindex > 2U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_ARRAY
                                    : CANOPEN_OBJECT_VAR,
            CANOPEN_DATA_UNSIGNED8,
            request->subindex == 0U ? CANOPEN_OD_ACCESS_RO
                                    : CANOPEN_OD_ACCESS_RW,
            1U, false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index == CANOPEN_OD_INDEX_IDENTITY)
    {
        uint8_t highest_subindex =
            _canopen_identity_subindex_count(&self->config.identity);

        if (request->subindex > highest_subindex)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_RECORD
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 0U ? CANOPEN_DATA_UNSIGNED8
                                    : CANOPEN_DATA_UNSIGNED32,
            CANOPEN_OD_ACCESS_RO, request->subindex == 0U ? 1U : 4U,
            false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index >= CANOPEN_OD_INDEX_SDO_SERVER_BASE &&
        request->index < CANOPEN_OD_INDEX_SDO_SERVER_BASE + sdo_count)
    {
        uint16_t channel = request->index - CANOPEN_OD_INDEX_SDO_SERVER_BASE;
        uint8_t highest_subindex = channel == 0U ? 2U : 3U;

        if (request->subindex > highest_subindex)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_RECORD
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 0U || request->subindex == 3U
                ? CANOPEN_DATA_UNSIGNED8
                : CANOPEN_DATA_UNSIGNED32,
            request->subindex == 0U || channel == 0U
                ? CANOPEN_OD_ACCESS_RO
                : CANOPEN_OD_ACCESS_RW,
            request->subindex == 0U || request->subindex == 3U ? 1U : 4U,
            false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index >= CANOPEN_OD_INDEX_RPDO_COMM_BASE &&
        request->index < CANOPEN_OD_INDEX_RPDO_COMM_BASE +
                             self->config.rpdo_count)
    {
        if (request->subindex > 2U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_RECORD
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 2U ? CANOPEN_DATA_UNSIGNED8
                                    : (request->subindex == 0U
                                           ? CANOPEN_DATA_UNSIGNED8
                                           : CANOPEN_DATA_UNSIGNED32),
            request->subindex == 0U ? CANOPEN_OD_ACCESS_RO
                                    : CANOPEN_OD_ACCESS_RW,
            request->subindex == 0U || request->subindex == 2U ? 1U : 4U,
            false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if (request->index >= CANOPEN_OD_INDEX_TPDO_COMM_BASE &&
        request->index < CANOPEN_OD_INDEX_TPDO_COMM_BASE +
                             self->config.tpdo_count)
    {
        if (request->subindex > 6U || request->subindex == 4U)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_RECORD
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 0U || request->subindex == 2U ||
                    request->subindex == 6U
                ? CANOPEN_DATA_UNSIGNED8
                : (request->subindex == 3U || request->subindex == 5U
                       ? CANOPEN_DATA_UNSIGNED16
                       : CANOPEN_DATA_UNSIGNED32),
            request->subindex == 0U ? CANOPEN_OD_ACCESS_RO
                                    : CANOPEN_OD_ACCESS_RW,
            request->subindex == 0U || request->subindex == 2U ||
                    request->subindex == 6U
                ? 1U
                : (request->subindex == 3U || request->subindex == 5U ? 2U
                                                                      : 4U),
            false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    if ((request->index >= CANOPEN_OD_INDEX_RPDO_MAP_BASE &&
         request->index < CANOPEN_OD_INDEX_RPDO_MAP_BASE +
                              self->config.rpdo_count) ||
        (request->index >= CANOPEN_OD_INDEX_TPDO_MAP_BASE &&
         request->index < CANOPEN_OD_INDEX_TPDO_MAP_BASE +
                              self->config.tpdo_count))
    {
        if (request->subindex > CANOPEN_PDO_MAPPING_MAX)
        {
            *abort_code = CANOPEN_ABORT_SUB_NOT_EXIST;
            return CANOPEN_DISPATCH_REJECTED;
        }
        *abort_code = _canopen_od_info_set(
            request,
            request->subindex == 0U ? CANOPEN_OBJECT_RECORD
                                    : CANOPEN_OBJECT_VAR,
            request->subindex == 0U ? CANOPEN_DATA_UNSIGNED8
                                    : CANOPEN_DATA_UNSIGNED32,
            CANOPEN_OD_ACCESS_RW, request->subindex == 0U ? 1U : 4U,
            false);
        return CANOPEN_DISPATCH_HANDLED;
    }
    return CANOPEN_DISPATCH_UNCLAIMED;
}

/// @brief 读取一个 CiA-301 通信剖面对象字典对象。
static canopen_abort_code_t _canopen_core_od_read(
    canopen_slave_t self, struct canopen_od_request *request)
{
    uint16_t sdo_count = self->config.sdo_server_count == 0U
                             ? 1U
                             : self->config.sdo_server_count;

    switch (request->index)
    {
    case CANOPEN_OD_INDEX_DEVICE_TYPE:
        return _canopen_od_scalar_read(request, self->config.device_type, 4U);
    case CANOPEN_OD_INDEX_ERROR_REGISTER:
        return _canopen_od_scalar_read(request, self->error_register, 1U);
    case CANOPEN_OD_INDEX_ERROR_HISTORY:
        if (request->subindex == 0U)
        {
            return _canopen_od_scalar_read(request, self->emcy_history_count,
                                           1U);
        }
        if (request->subindex > self->emcy_history_count)
        {
            return CANOPEN_ABORT_NO_DATA;
        }
        return _canopen_od_scalar_read(
            request, self->emcy_history[request->subindex - 1U], 4U);
    case CANOPEN_OD_INDEX_SYNC_COB_ID:
        return _canopen_od_scalar_read(request,
                                       self->communication.sync_cob_id, 4U);
    case CANOPEN_OD_INDEX_COMM_CYCLE_US:
        return _canopen_od_scalar_read(
            request, self->communication.sync_cycle_us, 4U);
    case CANOPEN_OD_INDEX_SYNC_WINDOW_US:
        return _canopen_od_scalar_read(
            request, self->communication.sync_window_us, 4U);
    case CANOPEN_OD_INDEX_DEVICE_NAME:
        return _canopen_od_string_read(request, self->config.device_name);
    case CANOPEN_OD_INDEX_HARDWARE_VERSION:
        return _canopen_od_string_read(request,
                                       self->config.hardware_version);
    case CANOPEN_OD_INDEX_SOFTWARE_VERSION:
        return _canopen_od_string_read(request,
                                       self->config.software_version);
    case CANOPEN_OD_INDEX_GUARD_TIME:
        return _canopen_od_scalar_read(
            request, self->communication.guard_time_ms, 2U);
    case CANOPEN_OD_INDEX_LIFE_TIME_FACTOR:
        return _canopen_od_scalar_read(
            request, self->communication.life_time_factor, 1U);

    case CANOPEN_OD_INDEX_TIME_COB_ID:
        return _canopen_od_scalar_read(request,
                                       self->communication.time_cob_id, 4U);
    case CANOPEN_OD_INDEX_HIGH_RES_TIMESTAMP:
        return _canopen_od_scalar_read(
            request, self->high_resolution_timestamp_us, 4U);
    case CANOPEN_OD_INDEX_EMCY_COB_ID:
        return _canopen_od_scalar_read(request,
                                       self->communication.emcy_cob_id, 4U);
    case CANOPEN_OD_INDEX_EMCY_INHIBIT:
        return _canopen_od_scalar_read(request,
                                       self->communication.emcy_inhibit_100us,
                                       2U);
    case CANOPEN_OD_INDEX_HEARTBEAT_PRODUCER:
        return _canopen_od_scalar_read(
            request, self->communication.heartbeat_producer_ms, 2U);
    case CANOPEN_OD_INDEX_SYNC_OVERFLOW:
        return _canopen_od_scalar_read(
            request, self->communication.sync_overflow, 1U);
    default:
        break;
    }
    if (request->index == CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER)
    {
        if (request->subindex == 0U)
        {
            return _canopen_od_scalar_read(
                request, self->config.heartbeat_consumer_count, 1U);
        }
        else
        {
            struct _canopen_heartbeat_consumer_wire value = {0};
            const struct canopen_remote_node *node =
                &self->heartbeat_nodes[request->subindex - 1U];
            uint32_t offset = request->offset;
            uint32_t remaining;
            uint32_t length;

            value.timeout_le = CPU_TO_LE16((uint16_t)node->timeout_ms);
            value.node_id = node->public_state.node_id;
            if (offset > sizeof(value))
            {
                return CANOPEN_ABORT_LENGTH_HIGH;
            }
            remaining = (uint32_t)sizeof(value) - offset;
            length = remaining < request->read.capacity
                         ? remaining
                         : request->read.capacity;
            if (length > 0U)
            {
                (void)memcpy(request->read.data,
                             &((const uint8_t *)&value)[offset], length);
            }
            request->read.length = length;
            request->read.first = offset == 0U;
            request->read.last = length == remaining;
            return CANOPEN_ABORT_NONE;
        }
    }
    if (request->index == CANOPEN_OD_INDEX_EMCY_CONSUMER)
    {
        uint32_t value = request->subindex == 0U
                             ? self->config.emcy_consumer_count
                             : self->emcy_consumers[request->subindex - 1U];
        return _canopen_od_scalar_read(
            request, value, request->subindex == 0U ? 1U : 4U);
    }
    if (request->index == CANOPEN_OD_INDEX_ERROR_BEHAVIOR)
    {
        uint8_t value = 2U;

        if (request->subindex == 1U)
        {
            value = (uint8_t)self->communication
                        .communication_error_behavior;
        }
        else if (request->subindex == 2U)
        {
            value = (uint8_t)self->communication.device_error_behavior;
        }
        return _canopen_od_scalar_read(request, value, 1U);
    }
    if (request->index == CANOPEN_OD_INDEX_IDENTITY)
    {
        uint32_t value =
            _canopen_identity_subindex_count(&self->config.identity);
        if (request->subindex == 1U)
        {
            value = self->config.identity.vendor_id;
        }
        else if (request->subindex == 2U)
        {
            value = self->config.identity.product_code;
        }
        else if (request->subindex == 3U)
        {
            value = self->config.identity.revision_number;
        }
        else if (request->subindex == 4U)
        {
            value = self->config.identity.serial_number;
        }
        return _canopen_od_scalar_read(request, value,
                                       request->subindex == 0U ? 1U : 4U);
    }
    if (request->index >= CANOPEN_OD_INDEX_SDO_SERVER_BASE &&
        request->index < CANOPEN_OD_INDEX_SDO_SERVER_BASE + sdo_count)
    {
        uint16_t channel = request->index - CANOPEN_OD_INDEX_SDO_SERVER_BASE;
        const struct canopen_sdo_server_config *config =
            &self->sdo_servers[channel].config;
        uint32_t value = channel == 0U ? 2U : 3U;
        if (request->subindex == 1U)
        {
            value = config->request_cob_id;
        }
        else if (request->subindex == 2U)
        {
            value = config->response_cob_id;
        }
        else if (request->subindex == 3U)
        {
            value = config->client_node_id;
        }
        return _canopen_od_scalar_read(request, value,
                                       request->subindex == 0U ||
                                               request->subindex == 3U
                                           ? 1U
                                           : 4U);
    }
    if ((request->index >= CANOPEN_OD_INDEX_RPDO_COMM_BASE &&
         request->index < CANOPEN_OD_INDEX_RPDO_COMM_BASE +
                              self->config.rpdo_count) ||
        (request->index >= CANOPEN_OD_INDEX_TPDO_COMM_BASE &&
         request->index < CANOPEN_OD_INDEX_TPDO_COMM_BASE +
                              self->config.tpdo_count))
    {
        bool transmit = request->index >= CANOPEN_OD_INDEX_TPDO_COMM_BASE;
        struct canopen_pdo_channel *pdo =
            transmit ? &self->tpdos[request->index -
                                     CANOPEN_OD_INDEX_TPDO_COMM_BASE]
                     : &self->rpdos[request->index -
                                     CANOPEN_OD_INDEX_RPDO_COMM_BASE];
        uint32_t value = transmit ? 6U : 2U;
        uint8_t size = 1U;

        if (request->subindex == 1U)
        {
            value = pdo->config.cob_id;
            size = 4U;
        }
        else if (request->subindex == 2U)
        {
            value = pdo->config.transmission_type;
        }
        else if (request->subindex == 3U)
        {
            value = pdo->config.inhibit_time_100us;
            size = 2U;
        }
        else if (request->subindex == 5U)
        {
            value = pdo->config.event_timer_ms;
            size = 2U;
        }
        else if (request->subindex == 6U)
        {
            value = pdo->config.sync_start_value;
        }
        return _canopen_od_scalar_read(request, value, size);
    }
    if ((request->index >= CANOPEN_OD_INDEX_RPDO_MAP_BASE &&
         request->index < CANOPEN_OD_INDEX_RPDO_MAP_BASE +
                              self->config.rpdo_count) ||
        (request->index >= CANOPEN_OD_INDEX_TPDO_MAP_BASE &&
         request->index < CANOPEN_OD_INDEX_TPDO_MAP_BASE +
                              self->config.tpdo_count))
    {
        bool transmit = request->index >= CANOPEN_OD_INDEX_TPDO_MAP_BASE;
        const struct canopen_pdo_channel *pdo =
            transmit ? &self->tpdos[request->index -
                                     CANOPEN_OD_INDEX_TPDO_MAP_BASE]
                     : &self->rpdos[request->index -
                                     CANOPEN_OD_INDEX_RPDO_MAP_BASE];
        if (request->subindex == 0U)
        {
            return _canopen_od_scalar_read(request, pdo->config.mapping_count,
                                           1U);
        }
        else
        {
            struct _canopen_mapping_wire value = {0};
            const struct canopen_pdo_mapping *mapping =
                &pdo->config.mapping[request->subindex - 1U];
            value.bit_length = mapping->bit_length;
            value.subindex = mapping->subindex;
            value.index_le = CPU_TO_LE16(mapping->index);
            if (request->offset != 0U ||
                request->read.capacity < sizeof(value))
            {
                return CANOPEN_ABORT_LENGTH_LOW;
            }
            (void)memcpy(request->read.data, &value, sizeof(value));
            request->read.length = sizeof(value);
            request->read.first = true;
            request->read.last = true;
            return CANOPEN_ABORT_NONE;
        }
    }
    return CANOPEN_ABORT_NOT_EXIST;
}

/// @brief 写入一个 CiA-301 通信剖面对象字典对象。
static canopen_abort_code_t _canopen_core_od_write(
    canopen_slave_t self, struct canopen_od_request *request)
{
    uint64_t value;
    canopen_abort_code_t abort_code;
    uint16_t sdo_count = self->config.sdo_server_count == 0U
                             ? 1U
                             : self->config.sdo_server_count;

    if (request->index == CANOPEN_OD_INDEX_ERROR_HISTORY)
    {
        abort_code = _canopen_od_scalar_write(request, &value, 1U);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (value != 0U)
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        self->emcy_history_count = 0U;
        (void)memset(self->emcy_history, 0, sizeof(self->emcy_history));
        return CANOPEN_ABORT_NONE;
    }
    if (request->index == CANOPEN_OD_INDEX_SYNC_COB_ID ||
        request->index == CANOPEN_OD_INDEX_COMM_CYCLE_US ||
        request->index == CANOPEN_OD_INDEX_SYNC_WINDOW_US ||
        request->index == CANOPEN_OD_INDEX_TIME_COB_ID ||
        request->index == CANOPEN_OD_INDEX_EMCY_COB_ID)
    {
        abort_code = _canopen_od_scalar_write(request, &value, 4U);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (request->index == CANOPEN_OD_INDEX_SYNC_COB_ID &&
            !_canopen_cob_id_valid((uint32_t)value, false))
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if ((request->index == CANOPEN_OD_INDEX_TIME_COB_ID ||
             request->index == CANOPEN_OD_INDEX_EMCY_COB_ID) &&
            !_canopen_cob_id_valid((uint32_t)value, true))
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (request->index == CANOPEN_OD_INDEX_EMCY_COB_ID &&
            ((uint32_t)value & CANOPEN_COB_FLAG_RTR_DISABLED) != 0U)
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (request->index == CANOPEN_OD_INDEX_SYNC_COB_ID &&
            (self->communication.sync_cob_id &
             CANOPEN_SYNC_FLAG_PRODUCER) != 0U &&
            ((self->communication.sync_cob_id ^ (uint32_t)value) &
             (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) != 0U)
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (request->index == CANOPEN_OD_INDEX_TIME_COB_ID &&
            (self->communication.time_cob_id &
             (CANOPEN_TIME_FLAG_CONSUMER | CANOPEN_TIME_FLAG_PRODUCER)) != 0U &&
            ((self->communication.time_cob_id ^ (uint32_t)value) &
             (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) != 0U)
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (request->index == CANOPEN_OD_INDEX_EMCY_COB_ID &&
            (self->communication.emcy_cob_id &
             CANOPEN_COB_FLAG_INVALID) == 0U &&
            ((self->communication.emcy_cob_id ^ (uint32_t)value) &
             (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) != 0U)
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (request->index == CANOPEN_OD_INDEX_SYNC_COB_ID)
        {
            self->communication.sync_cob_id = (uint32_t)value;
        }
        else if (request->index == CANOPEN_OD_INDEX_COMM_CYCLE_US)
        {
            self->communication.sync_cycle_us = (uint32_t)value;
        }
        else if (request->index == CANOPEN_OD_INDEX_SYNC_WINDOW_US)
        {
            self->communication.sync_window_us = (uint32_t)value;
        }
        else if (request->index == CANOPEN_OD_INDEX_TIME_COB_ID)
        {
            self->communication.time_cob_id = (uint32_t)value;
        }
        else
        {
            self->communication.emcy_cob_id = (uint32_t)value;
        }
        return CANOPEN_ABORT_NONE;
    }
    if (request->index == CANOPEN_OD_INDEX_GUARD_TIME ||
        request->index == CANOPEN_OD_INDEX_EMCY_INHIBIT ||
        request->index == CANOPEN_OD_INDEX_HEARTBEAT_PRODUCER)
    {
        abort_code = _canopen_od_scalar_write(request, &value, 2U);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (request->index == CANOPEN_OD_INDEX_GUARD_TIME)
        {
            if (value > 0U &&
                self->communication.heartbeat_producer_ms > 0U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            self->communication.guard_time_ms = (uint16_t)value;
            self->life_guard_elapsed_ms = 0U;
            self->life_guard_active = false;
            self->life_guard_error = false;
        }
        else if (request->index == CANOPEN_OD_INDEX_EMCY_INHIBIT)
        {
            self->communication.emcy_inhibit_100us = (uint16_t)value;
        }
        else
        {
            if (value > 0U && self->communication.guard_time_ms > 0U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            self->communication.heartbeat_producer_ms = (uint16_t)value;
            self->heartbeat_elapsed_ms = 0U;
        }
        return CANOPEN_ABORT_NONE;
    }
    if (request->index == CANOPEN_OD_INDEX_LIFE_TIME_FACTOR ||
        request->index == CANOPEN_OD_INDEX_SYNC_OVERFLOW)
    {
        abort_code = _canopen_od_scalar_write(request, &value, 1U);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (request->index == CANOPEN_OD_INDEX_SYNC_OVERFLOW &&
            (value == 1U || value > 240U))
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (request->index == CANOPEN_OD_INDEX_LIFE_TIME_FACTOR)
        {
            self->communication.life_time_factor = (uint8_t)value;
            self->life_guard_elapsed_ms = 0U;
            self->life_guard_active = false;
            self->life_guard_error = false;
        }
        else
        {
            self->communication.sync_overflow = (uint8_t)value;
        }
        return CANOPEN_ABORT_NONE;
    }

    if (request->index == CANOPEN_OD_INDEX_HEARTBEAT_CONSUMER)
    {
        struct _canopen_heartbeat_consumer_wire consumer;
        struct canopen_remote_node *node;
        uint16_t timeout_ms;

        if (request->write.length != sizeof(consumer) ||
            request->offset != 0U || !request->write.first ||
            !request->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        (void)memcpy(&consumer, request->write.data, sizeof(consumer));
        timeout_ms = LE16_TO_CPU(consumer.timeout_le);
        if (consumer.reserved != 0U || consumer.node_id > 127U ||
            (timeout_ms > 0U && consumer.node_id == 0U))
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (timeout_ms > 0U)
        {
            for (uint8_t index = 0U;
                 index < self->config.heartbeat_consumer_count; index++)
            {
                const struct canopen_remote_node *other =
                    &self->heartbeat_nodes[index];
                if (other !=
                        &self->heartbeat_nodes[request->subindex - 1U] &&
                    other->configured &&
                    other->public_state.node_id == consumer.node_id)
                {
                    return CANOPEN_ABORT_INVALID_VALUE;
                }
            }
            for (uint8_t index = 0U;
                 index < self->config.guarding_consumer_count; index++)
            {
                const struct canopen_remote_node *other =
                    &self->guarding_nodes[index];
                if (other->configured &&
                    other->public_state.node_id == consumer.node_id)
                {
                    return CANOPEN_ABORT_INVALID_VALUE;
                }
            }
        }
        node = &self->heartbeat_nodes[request->subindex - 1U];
        node->public_state.node_id = consumer.node_id;
        node->public_state.state = CANOPEN_NMT_STATE_INITIALIZING;
        node->public_state.mode = CANOPEN_MONITOR_HEARTBEAT;
        node->timeout_ms = timeout_ms;
        node->elapsed_ms = 0U;
        node->guard_request_elapsed_ms = 0U;
        node->public_state.alive = false;
        node->public_state.booted = false;
        node->configured = timeout_ms > 0U;
        return CANOPEN_ABORT_NONE;
    }
    if (request->index == CANOPEN_OD_INDEX_EMCY_CONSUMER)
    {
        uint32_t current = self->emcy_consumers[request->subindex - 1U];

        abort_code = _canopen_od_scalar_write(request, &value, 4U);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (!_canopen_emcy_consumer_valid((uint32_t)value))
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if ((current & CANOPEN_COB_FLAG_INVALID) == 0U &&
            ((current ^ (uint32_t)value) &
             (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) != 0U)
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (((uint32_t)value & CANOPEN_COB_FLAG_INVALID) == 0U)
        {
            for (uint8_t index = 0U; index < self->config.emcy_consumer_count;
                 index++)
            {
                if (index != request->subindex - 1U &&
                    self->emcy_consumers[index] == (uint32_t)value)
                {
                    return CANOPEN_ABORT_INVALID_VALUE;
                }
            }
        }
        self->emcy_consumers[request->subindex - 1U] = (uint32_t)value;
        return CANOPEN_ABORT_NONE;
    }
    if (request->index == CANOPEN_OD_INDEX_ERROR_BEHAVIOR)
    {
        abort_code = _canopen_od_scalar_write(request, &value, 1U);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (value > CANOPEN_ERROR_BEHAVIOR_STOPPED)
        {
            return CANOPEN_ABORT_INVALID_VALUE;
        }
        if (request->subindex == 1U)
        {
            self->communication.communication_error_behavior =
                (canopen_error_behavior_t)value;
        }
        else
        {
            self->communication.device_error_behavior =
                (canopen_error_behavior_t)value;
        }
        return CANOPEN_ABORT_NONE;
    }
    if (request->index >= CANOPEN_OD_INDEX_SDO_SERVER_BASE &&
        request->index < CANOPEN_OD_INDEX_SDO_SERVER_BASE + sdo_count)
    {
        uint16_t channel = request->index - CANOPEN_OD_INDEX_SDO_SERVER_BASE;
        struct canopen_sdo_server *server = &self->sdo_servers[channel];
        bool channel_valid =
            (server->config.request_cob_id & CANOPEN_COB_FLAG_INVALID) == 0U &&
            (server->config.response_cob_id & CANOPEN_COB_FLAG_INVALID) == 0U;
        uint8_t size = request->subindex == 3U ? 1U : 4U;

        abort_code = _canopen_od_scalar_write(request, &value, size);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (server->active)
        {
            return CANOPEN_ABORT_DEVICE_STATE;
        }
        if (request->subindex == 1U)
        {
            uint32_t request_cob_id = (uint32_t)value;

            if (!_canopen_sdo_cob_id_valid(request_cob_id))
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            if (channel_valid &&
                ((server->config.request_cob_id ^ request_cob_id) &
                 (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) != 0U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            if ((request_cob_id & CANOPEN_COB_FLAG_INVALID) == 0U &&
                (server->config.response_cob_id &
                 CANOPEN_COB_FLAG_INVALID) == 0U &&
                ((request_cob_id ^ server->config.response_cob_id) &
                 (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) == 0U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            server->config.request_cob_id = request_cob_id;
        }
        else if (request->subindex == 2U)
        {
            uint32_t response_cob_id = (uint32_t)value;

            if (!_canopen_sdo_cob_id_valid(response_cob_id))
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            if (channel_valid &&
                ((server->config.response_cob_id ^ response_cob_id) &
                 (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) != 0U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            if ((response_cob_id & CANOPEN_COB_FLAG_INVALID) == 0U &&
                (server->config.request_cob_id &
                 CANOPEN_COB_FLAG_INVALID) == 0U &&
                ((response_cob_id ^ server->config.request_cob_id) &
                 (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) == 0U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            server->config.response_cob_id = response_cob_id;
        }
        else
        {
            if (value < 1U || value > 127U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            server->config.client_node_id = (uint8_t)value;
        }
        return CANOPEN_ABORT_NONE;
    }
    if ((request->index >= CANOPEN_OD_INDEX_RPDO_COMM_BASE &&
         request->index < CANOPEN_OD_INDEX_RPDO_COMM_BASE +
                              self->config.rpdo_count) ||
        (request->index >= CANOPEN_OD_INDEX_TPDO_COMM_BASE &&
         request->index < CANOPEN_OD_INDEX_TPDO_COMM_BASE +
                              self->config.tpdo_count))
    {
        bool transmit = request->index >= CANOPEN_OD_INDEX_TPDO_COMM_BASE;
        struct canopen_pdo_channel *pdo =
            transmit ? &self->tpdos[request->index -
                                     CANOPEN_OD_INDEX_TPDO_COMM_BASE]
                     : &self->rpdos[request->index -
                                     CANOPEN_OD_INDEX_RPDO_COMM_BASE];
        uint8_t size = request->subindex == 1U
                           ? 4U
                           : (transmit && (request->subindex == 3U ||
                                           request->subindex == 5U)
                                  ? 2U
                                  : 1U);
        abort_code = _canopen_od_scalar_write(request, &value, size);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (request->subindex != 1U &&
            (pdo->config.cob_id & CANOPEN_COB_FLAG_INVALID) == 0U)
        {
            return CANOPEN_ABORT_DEVICE_STATE;
        }
        if (request->subindex == 1U)
        {
            if (!_canopen_cob_id_valid((uint32_t)value, true))
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            if ((pdo->config.cob_id & CANOPEN_COB_FLAG_INVALID) == 0U &&
                ((pdo->config.cob_id ^ (uint32_t)value) &
                 (CANOPEN_COB_FLAG_EXTENDED | CANOPEN_COB_VALUE_MASK)) != 0U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            pdo->config.cob_id = (uint32_t)value;
            if (transmit)
            {
                pdo->sync_sample_ready = false;
                pdo->data_length = 0U;
            }
        }
        else if (request->subindex == 2U)
        {
            uint8_t transmission_type = (uint8_t)value;
            if ((transmission_type > 240U && transmission_type < 252U) ||
                (!transmit && (transmission_type == 252U ||
                               transmission_type == 253U)))
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            pdo->config.transmission_type = (uint8_t)value;
            if (transmit)
            {
                pdo->sync_sample_ready = false;
                pdo->data_length = 0U;
            }
        }
        else if (request->subindex == 3U)
        {
            pdo->config.inhibit_time_100us = (uint16_t)value;
        }
        else if (request->subindex == 5U)
        {
            pdo->config.event_timer_ms = (uint16_t)value;
        }
        else
        {
            if (value != 0U &&
                (self->communication.sync_overflow == 0U ||
                 value > self->communication.sync_overflow ||
                 pdo->config.transmission_type == 0U ||
                 pdo->config.transmission_type > 240U))
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            pdo->config.sync_start_value = (uint8_t)value;
        }
        return CANOPEN_ABORT_NONE;
    }
    if ((request->index >= CANOPEN_OD_INDEX_RPDO_MAP_BASE &&
         request->index < CANOPEN_OD_INDEX_RPDO_MAP_BASE +
                              self->config.rpdo_count) ||
        (request->index >= CANOPEN_OD_INDEX_TPDO_MAP_BASE &&
         request->index < CANOPEN_OD_INDEX_TPDO_MAP_BASE +
                              self->config.tpdo_count))
    {
        bool transmit = request->index >= CANOPEN_OD_INDEX_TPDO_MAP_BASE;
        struct canopen_pdo_channel *pdo =
            transmit ? &self->tpdos[request->index -
                                     CANOPEN_OD_INDEX_TPDO_MAP_BASE]
                     : &self->rpdos[request->index -
                                     CANOPEN_OD_INDEX_RPDO_MAP_BASE];
        if ((pdo->config.cob_id & CANOPEN_COB_FLAG_INVALID) == 0U)
        {
            return CANOPEN_ABORT_DEVICE_STATE;
        }
        if (request->subindex == 0U)
        {
            uint32_t total_bits = 0U;
            abort_code = _canopen_od_scalar_write(request, &value, 1U);
            if (abort_code != CANOPEN_ABORT_NONE)
            {
                return abort_code;
            }
            if (value > CANOPEN_PDO_MAPPING_MAX)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            for (uint8_t index = 0U; index < (uint8_t)value; index++)
            {
                struct canopen_od_info info;
                canopen_abort_code_t query_abort = _canopen_pdo_mapping_query(
                    self, &pdo->config.mapping[index],
                    transmit ? CANOPEN_PDO_PRODUCE : CANOPEN_PDO_CONSUME,
                    &info);

                if (query_abort != CANOPEN_ABORT_NONE)
                {
                    return query_abort;
                }
                total_bits += pdo->config.mapping[index].bit_length;
                if (total_bits > 64U)
                {
                    return CANOPEN_ABORT_MAPPING_LENGTH;
                }
            }
            pdo->config.mapping_count = (uint8_t)value;
            return CANOPEN_ABORT_NONE;
        }
        else
        {
            struct _canopen_mapping_wire mapping;
            if (pdo->config.mapping_count != 0U)
            {
                return CANOPEN_ABORT_DEVICE_STATE;
            }
            if (request->write.length != sizeof(mapping) ||
                request->offset != 0U || !request->write.first ||
                !request->write.last)
            {
                return CANOPEN_ABORT_LENGTH;
            }
            (void)memcpy(&mapping, request->write.data, sizeof(mapping));
            if (mapping.bit_length == 0U || mapping.bit_length > 64U)
            {
                return CANOPEN_ABORT_INVALID_VALUE;
            }
            pdo->config.mapping[request->subindex - 1U].index =
                LE16_TO_CPU(mapping.index_le);
            pdo->config.mapping[request->subindex - 1U].subindex =
                mapping.subindex;
            pdo->config.mapping[request->subindex - 1U].bit_length =
                mapping.bit_length;
            return CANOPEN_ABORT_NONE;
        }
    }
    return CANOPEN_ABORT_NOT_EXIST;
}

/// @brief 将一个对象字典请求经由核心对象与应用钩子进行路由。
static canopen_abort_code_t _canopen_slave_od_dispatch(
    canopen_slave_t self, struct canopen_od_request *request)
{
    canopen_abort_code_t abort_code = CANOPEN_ABORT_NONE;
    canopen_dispatch_t result;

    if (request->operation == CANOPEN_OD_QUERY)
    {
        result = _canopen_core_od_query(self, request, &abort_code);
        if (result != CANOPEN_DISPATCH_UNCLAIMED)
        {
            return abort_code;
        }
    }
    else
    {
        struct canopen_od_request query = {
            .operation = CANOPEN_OD_QUERY,
            .index = request->index,
            .subindex = request->subindex};
        result = _canopen_core_od_query(self, &query, &abort_code);
        if (result == CANOPEN_DISPATCH_REJECTED)
        {
            return abort_code;
        }
        if (result == CANOPEN_DISPATCH_HANDLED)
        {
            if (request->operation == CANOPEN_OD_READ &&
                query.query.info.access == CANOPEN_OD_ACCESS_WO)
            {
                return CANOPEN_ABORT_WRITE_ONLY;
            }
            if (request->operation == CANOPEN_OD_WRITE &&
                query.query.info.access == CANOPEN_OD_ACCESS_RO)
            {
                return CANOPEN_ABORT_READ_ONLY;
            }
            if (request->operation == CANOPEN_OD_READ)
            {
                return _canopen_core_od_read(self, request);
            }
            if (request->operation == CANOPEN_OD_WRITE)
            {
                return _canopen_core_od_write(self, request);
            }
            return CANOPEN_ABORT_NONE;
        }
    }
    if (self->config.on_od == NULL)
    {
        return CANOPEN_ABORT_NOT_EXIST;
    }
    return self->config.on_od(self, request);
}

error_t canopen_slave_od_read(canopen_slave_t self, uint16_t index,
                              uint8_t subindex, void *data, uint32_t *len)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(len != NULL, EINVAL);
    CANOPEN_ASSERT(data != NULL || *len == 0U, EINVAL);

    struct canopen_od_request query = {
        .operation = CANOPEN_OD_QUERY, .index = index, .subindex = subindex};
    struct canopen_od_request read;
    canopen_abort_code_t abort_code;

    if (!self->initialized)
    {
        return ENODEV;
    }
    abort_code = _canopen_slave_od_dispatch(self, &query);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        return _canopen_abort_to_errno(abort_code);
    }
    if (query.query.info.access == CANOPEN_OD_ACCESS_WO)
    {
        return EPERM;
    }
    read = (struct canopen_od_request){
        .operation = CANOPEN_OD_READ,
        .index = index,
        .subindex = subindex,
        .offset = 0U,
        .read = {.data = data, .capacity = *len}};
    abort_code = _canopen_slave_od_dispatch(self, &read);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        return _canopen_abort_to_errno(abort_code);
    }
    if (!read.read.last)
    {
        return ENOBUFS;
    }
    *len = read.read.length;
    return 0;
}

error_t canopen_slave_od_write(canopen_slave_t self, uint16_t index,
                               uint8_t subindex, const void *data,
                               uint32_t len)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(data != NULL || len == 0U, EINVAL);

    struct canopen_od_request query = {
        .operation = CANOPEN_OD_QUERY, .index = index, .subindex = subindex};
    struct canopen_od_request write;
    canopen_abort_code_t abort_code;

    if (!self->initialized)
    {
        return ENODEV;
    }
    abort_code = _canopen_slave_od_dispatch(self, &query);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        return _canopen_abort_to_errno(abort_code);
    }
    if (query.query.info.access == CANOPEN_OD_ACCESS_RO)
    {
        return EPERM;
    }
    if (query.query.info.size != len &&
        query.query.info.data_type != CANOPEN_DATA_DOMAIN)
    {
        return EINVAL;
    }
    write = (struct canopen_od_request){
        .operation = CANOPEN_OD_WRITE,
        .index = index,
        .subindex = subindex,
        .offset = 0U,
        .write = {.data = data,
                  .length = len,
                  .total_size = len,
                  .first = true,
                  .last = true}};
    abort_code = _canopen_slave_od_dispatch(self, &write);
    return _canopen_abort_to_errno(abort_code);
}

/// @brief 清除一个 SDO 服务端事务，同时保留其通道。
static void _canopen_sdo_server_reset(struct canopen_sdo_server *server)
{
    (void)memset(&server->state, 0,
                 sizeof(*server) - offsetof(struct canopen_sdo_server, state));
}

/// @brief 在已配置通道上发送一个 SDO 服务端响应。
static error_t _canopen_sdo_server_send(canopen_slave_t self,
                                        struct canopen_sdo_server *server,
                                        const union canopen_payload *payload)
{
    struct canopen_frame frame;

    _canopen_frame_init(&frame, server->config.response_cob_id,
                        CANOPEN_CAN_DATA_SIZE, 0U);
    frame.payload = *payload;
    return _canopen_slave_send(self, &frame);
}

/// @brief 通知对象字典钩子：一次流式 SDO 访问已被中止。
static void _canopen_sdo_od_abort(canopen_slave_t self,
                                  struct canopen_sdo_server *server,
                                  canopen_abort_code_t code)
{
    struct canopen_od_request request = {
        .operation = CANOPEN_OD_ABORT,
        .index = server->index,
        .subindex = server->subindex,
        .offset = server->transferred,
        .abort = {.code = code}};

    if (server->active)
    {
        (void)_canopen_slave_od_dispatch(self, &request);
    }
}

/// @brief 发出一个 SDO 中止响应并释放该事务。
static void _canopen_sdo_server_abort(canopen_slave_t self,
                                      struct canopen_sdo_server *server,
                                      uint16_t index, uint8_t subindex,
                                      canopen_abort_code_t code)
{
    union canopen_payload payload = {0};
    uint32_t abort_le = CPU_TO_LE32((uint32_t)code);

    U8_SET_FIELD(payload.sdo.command, 0U, 3U, CANOPEN_SDO_SCS_ABORT);
    payload.sdo.index_le = CPU_TO_LE16(index);
    payload.sdo.subindex = subindex;
    (void)memcpy(payload.sdo.data, &abort_le, sizeof(abort_le));
    _canopen_sdo_od_abort(self, server, code);
    _canopen_sdo_server_reset(server);
    (void)_canopen_sdo_server_send(self, server, &payload);
}

/// @brief 查询一个对象字典对象的 SDO 传输方向。
static canopen_abort_code_t _canopen_sdo_server_query(
    canopen_slave_t self, uint16_t index, uint8_t subindex,
    canopen_sdo_direction_t direction, struct canopen_od_info *info)
{
    struct canopen_od_request request = {
        .operation = CANOPEN_OD_QUERY, .index = index, .subindex = subindex};
    canopen_abort_code_t abort_code =
        _canopen_slave_od_dispatch(self, &request);

    if (abort_code != CANOPEN_ABORT_NONE)
    {
        return abort_code;
    }
    if (direction == CANOPEN_SDO_UPLOAD &&
        request.query.info.access == CANOPEN_OD_ACCESS_WO)
    {
        return CANOPEN_ABORT_WRITE_ONLY;
    }
    if (direction == CANOPEN_SDO_DOWNLOAD &&
        request.query.info.access == CANOPEN_OD_ACCESS_RO)
    {
        return CANOPEN_ABORT_READ_ONLY;
    }
    *info = request.query.info;
    return CANOPEN_ABORT_NONE;
}

/// @brief 从对象字典读取一个 SDO 上传数据块。
static canopen_abort_code_t _canopen_sdo_server_read(
    canopen_slave_t self, struct canopen_sdo_server *server, void *data,
    uint32_t capacity, uint32_t *length, bool *last)
{
    struct canopen_od_request request = {
        .operation = CANOPEN_OD_READ,
        .index = server->index,
        .subindex = server->subindex,
        .offset = server->transferred,
        .read = {.data = data, .capacity = capacity}};
    canopen_abort_code_t abort_code =
        _canopen_slave_od_dispatch(self, &request);

    if (abort_code == CANOPEN_ABORT_NONE)
    {
        *length = request.read.length;
        *last = request.read.last;
    }
    return abort_code;
}

/// @brief 向对象字典写入一个 SDO 下载数据块。
static canopen_abort_code_t _canopen_sdo_server_write(
    canopen_slave_t self, struct canopen_sdo_server *server, const void *data,
    uint32_t length, bool first, bool last)
{
    struct canopen_od_request request = {
        .operation = CANOPEN_OD_WRITE,
        .index = server->index,
        .subindex = server->subindex,
        .offset = server->transferred,
        .write = {.data = data,
                  .length = length,
                  .total_size = server->total_size,
                  .first = first,
                  .last = last}};
    return _canopen_slave_od_dispatch(self, &request);
}

/// @brief 为块上传 CRC 恢复重新计算一个已确认的对象字典区间。
static canopen_abort_code_t _canopen_sdo_server_crc_range(
    canopen_slave_t self, struct canopen_sdo_server *server,
    uint32_t offset, uint32_t length, uint16_t initial_crc,
    uint16_t *result_crc)
{
    uint8_t data[8];
    uint32_t processed = 0U;
    uint16_t crc = initial_crc;

    while (processed < length)
    {
        uint32_t remaining = length - processed;
        uint32_t capacity = remaining < sizeof(data) ? remaining
                                                     : sizeof(data);
        struct canopen_od_request request = {
            .operation = CANOPEN_OD_READ,
            .index = server->index,
            .subindex = server->subindex,
            .offset = offset + processed,
            .read = {.data = data, .capacity = capacity}};
        canopen_abort_code_t abort_code =
            _canopen_slave_od_dispatch(self, &request);

        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return abort_code;
        }
        if (request.read.length != capacity)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        crc = _canopen_crc16(crc, data, capacity);
        processed += capacity;
    }
    *result_crc = crc;
    return CANOPEN_ABORT_NONE;
}

/// @brief 使用加速或分段传输启动一次已查询的 SDO 上传。
static void _canopen_sdo_server_upload_start(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request, const struct canopen_od_info *info)
{
    union canopen_payload response = {0};
    canopen_abort_code_t abort_code;

    response.sdo.index_le = request->sdo.index_le;
    response.sdo.subindex = server->subindex;
    U8_SET_FIELD(response.sdo.command, 0U, 3U,
                 CANOPEN_SDO_SCS_UPLOAD_INIT);
    if (info->size <= 4U && info->data_type != CANOPEN_DATA_DOMAIN)
    {
        struct canopen_od_request read = {
            .operation = CANOPEN_OD_READ,
            .index = server->index,
            .subindex = server->subindex,
            .offset = 0U,
            .read = {.data = response.sdo.data, .capacity = info->size}};
        abort_code = _canopen_slave_od_dispatch(self, &read);
        if (abort_code != CANOPEN_ABORT_NONE || !read.read.last ||
            read.read.length != info->size)
        {
            _canopen_sdo_server_abort(
                self, server, server->index, server->subindex,
                abort_code == CANOPEN_ABORT_NONE ? CANOPEN_ABORT_LENGTH
                                                  : abort_code);
            return;
        }
        U8_SET_FIELD(response.sdo.command, 4U, 2U,
                     4U - (uint8_t)info->size);
        U8_SET_FIELD(response.sdo.command, 6U, 1U, 1U);
        U8_SET_FIELD(response.sdo.command, 7U, 1U, 1U);
        (void)_canopen_sdo_server_send(self, server, &response);
        return;
    }

    server->state = CANOPEN_SDO_STATE_UPLOAD_SEGMENT;
    server->direction = CANOPEN_SDO_UPLOAD;
    server->mode = CANOPEN_SDO_MODE_SEGMENTED;
    server->total_size = info->size;
    server->size_indicated = true;
    server->active = true;
    U8_SET_FIELD(response.sdo.command, 7U, 1U, 1U);
    {
        uint32_t size_le = CPU_TO_LE32(info->size);
        (void)memcpy(response.sdo.data, &size_le, sizeof(size_le));
    }
    (void)_canopen_sdo_server_send(self, server, &response);
}

/// @brief 启动一次 SDO 上传并选择加速或分段传输。
static void _canopen_sdo_server_upload_init(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    struct canopen_od_info info;
    canopen_abort_code_t abort_code;

    if (request->sdo.command != 0x40U)
    {
        _canopen_sdo_server_abort(
            self, server, LE16_TO_CPU(request->sdo.index_le),
            request->sdo.subindex, CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    server->index = LE16_TO_CPU(request->sdo.index_le);
    server->subindex = request->sdo.subindex;
    abort_code = _canopen_sdo_server_query(
        self, server->index, server->subindex, CANOPEN_SDO_UPLOAD, &info);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, abort_code);
        return;
    }
    _canopen_sdo_server_upload_start(self, server, request, &info);
}

/// @brief 启动一次加速或分段式 SDO 下载。
static void _canopen_sdo_server_download_init(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    struct canopen_od_info info;
    union canopen_payload response = {0};
    canopen_abort_code_t abort_code;
    bool expedited = CANOPEN_SDO_EXPEDITED(request->sdo.command) != 0U;
    bool size_indicated =
        CANOPEN_SDO_SIZE_INDICATED(request->sdo.command) != 0U;
    uint8_t unused = CANOPEN_SDO_INIT_UNUSED(request->sdo.command);

    server->index = LE16_TO_CPU(request->sdo.index_le);
    server->subindex = request->sdo.subindex;
    abort_code = _canopen_sdo_server_query(
        self, server->index, server->subindex, CANOPEN_SDO_DOWNLOAD, &info);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, abort_code);
        return;
    }
    if (unused != 0U && (!expedited || !size_indicated))
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex,
                                  CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    U8_SET_FIELD(response.sdo.command, 0U, 3U,
                 CANOPEN_SDO_SCS_DOWNLOAD_INIT);
    response.sdo.index_le = request->sdo.index_le;
    response.sdo.subindex = server->subindex;
    if (expedited)
    {
        uint32_t length = size_indicated ? 4U - unused : 4U;
        if (info.data_type != CANOPEN_DATA_DOMAIN && info.size != length)
        {
            _canopen_sdo_server_abort(
                self, server, server->index, server->subindex,
                info.size < length ? CANOPEN_ABORT_LENGTH_HIGH
                                   : CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
        server->total_size = length;
        abort_code = _canopen_sdo_server_write(
            self, server, request->sdo.data, length, true, true);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            _canopen_sdo_server_abort(self, server, server->index,
                                      server->subindex, abort_code);
            return;
        }
        (void)_canopen_sdo_server_send(self, server, &response);
        return;
    }

    server->state = CANOPEN_SDO_STATE_DOWNLOAD_SEGMENT;
    server->direction = CANOPEN_SDO_DOWNLOAD;
    server->mode = CANOPEN_SDO_MODE_SEGMENTED;
    server->size_indicated = size_indicated;
    server->active = true;
    if (size_indicated)
    {
        uint32_t size_le;
        (void)memcpy(&size_le, request->sdo.data, sizeof(size_le));
        server->total_size = LE32_TO_CPU(size_le);
        if (info.data_type != CANOPEN_DATA_DOMAIN &&
            info.size != server->total_size)
        {
            _canopen_sdo_server_abort(
                self, server, server->index, server->subindex,
                info.size < server->total_size ? CANOPEN_ABORT_LENGTH_HIGH
                                               : CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
    }
    else
    {
        server->total_size = info.size;
    }
    (void)_canopen_sdo_server_send(self, server, &response);
}

/// @brief 处理一帧分段式 SDO 下载数据。
static void _canopen_sdo_server_download_segment(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    union canopen_payload response = {0};
    canopen_abort_code_t abort_code;
    uint8_t toggle = CANOPEN_SDO_SEGMENT_TOGGLE(request->sdo_segment.command);
    uint8_t unused = CANOPEN_SDO_SEGMENT_UNUSED(request->sdo_segment.command);
    bool last = CANOPEN_SDO_SEGMENT_LAST(request->sdo_segment.command) != 0U;
    uint32_t length = 7U - unused;
    uint32_t remaining;
    bool small_value = server->total_size <= sizeof(server->buffer);

    if (toggle != server->toggle || (!last && unused != 0U))
    {
        _canopen_sdo_server_abort(
            self, server, server->index, server->subindex,
            toggle != server->toggle ? CANOPEN_ABORT_TOGGLE_BIT
                                     : CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    if (server->transferred > server->total_size)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, CANOPEN_ABORT_LENGTH);
        return;
    }
    remaining = server->total_size - server->transferred;
    if (length > remaining || (last && length != remaining) ||
        (!last && length == remaining))
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, CANOPEN_ABORT_LENGTH);
        return;
    }
    if (small_value)
    {
        (void)memcpy(&server->buffer[server->transferred],
                     request->sdo_segment.data, length);
        if (last)
        {
            abort_code = _canopen_sdo_server_write(
                self, server, server->buffer, server->transferred + length,
                true, true);
            if (abort_code != CANOPEN_ABORT_NONE)
            {
                _canopen_sdo_server_abort(self, server, server->index,
                                          server->subindex, abort_code);
                return;
            }
        }
    }
    else
    {
        abort_code = _canopen_sdo_server_write(
            self, server, request->sdo_segment.data, length,
            server->transferred == 0U, last);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            _canopen_sdo_server_abort(self, server, server->index,
                                      server->subindex, abort_code);
            return;
        }
    }
    server->transferred += length;
    U8_SET_FIELD(response.sdo_segment.command, 0U, 3U,
                 CANOPEN_SDO_SCS_DOWNLOAD_SEGMENT);
    U8_SET_FIELD(response.sdo_segment.command, 3U, 1U, server->toggle);
    server->toggle ^= 1U;
    server->timeout_count = 0U;
    if (last)
    {
        _canopen_sdo_server_reset(server);
    }
    (void)_canopen_sdo_server_send(self, server, &response);
}

/// @brief 处理一个分段式 SDO 上传请求。
static void _canopen_sdo_server_upload_segment(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    union canopen_payload response = {0};
    canopen_abort_code_t abort_code;
    uint8_t toggle = CANOPEN_SDO_SEGMENT_TOGGLE(request->sdo_segment.command);
    uint32_t length = 0U;
    bool last = false;

    if (toggle != server->toggle ||
        U8_GET_FIELD(request->sdo_segment.command, 4U, 4U) != 0U)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex,
                                  toggle != server->toggle
                                      ? CANOPEN_ABORT_TOGGLE_BIT
                                      : CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    abort_code = _canopen_sdo_server_read(
        self, server, response.sdo_segment.data,
        sizeof(response.sdo_segment.data), &length, &last);
    if (abort_code != CANOPEN_ABORT_NONE || length > 7U ||
        (!last && length != 7U))
    {
        _canopen_sdo_server_abort(
            self, server, server->index, server->subindex,
            abort_code == CANOPEN_ABORT_NONE ? CANOPEN_ABORT_LENGTH
                                              : abort_code);
        return;
    }
    U8_SET_FIELD(response.sdo_segment.command, 0U, 3U,
                 CANOPEN_SDO_SCS_UPLOAD_SEGMENT);
    U8_SET_FIELD(response.sdo_segment.command, 3U, 1U, server->toggle);
    U8_SET_FIELD(response.sdo_segment.command, 4U, 3U,
                 7U - (uint8_t)length);
    U8_SET_FIELD(response.sdo_segment.command, 7U, 1U, last ? 1U : 0U);
    server->transferred += length;
    server->toggle ^= 1U;
    server->timeout_count = 0U;
    if (last)
    {
        _canopen_sdo_server_reset(server);
    }
    (void)_canopen_sdo_server_send(self, server, &response);
}

/// @brief 启动一次块传输 SDO 下载。
static void _canopen_sdo_server_block_download_init(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    struct canopen_od_info info;
    union canopen_payload response = {0};
    canopen_abort_code_t abort_code;
    uint32_t size_le;

    if (U8_GET_FIELD(request->sdo.command, 3U, 2U) != 0U ||
        U8_GET_FIELD(request->sdo.command, 7U, 1U) != 0U)
    {
        _canopen_sdo_server_abort(
            self, server, LE16_TO_CPU(request->sdo.index_le),
            request->sdo.subindex, CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    server->index = LE16_TO_CPU(request->sdo.index_le);
    server->subindex = request->sdo.subindex;
    abort_code = _canopen_sdo_server_query(
        self, server->index, server->subindex, CANOPEN_SDO_DOWNLOAD, &info);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, abort_code);
        return;
    }
    server->crc_enabled = CANOPEN_SDO_BLOCK_CRC(request->sdo.command) != 0U;
    server->size_indicated =
        CANOPEN_SDO_BLOCK_SIZE(request->sdo.command) != 0U;
    server->total_size = info.size;
    if (server->size_indicated)
    {
        (void)memcpy(&size_le, request->sdo.data, sizeof(size_le));
        server->total_size = LE32_TO_CPU(size_le);
        if (info.data_type != CANOPEN_DATA_DOMAIN &&
            info.size != server->total_size)
        {
            _canopen_sdo_server_abort(
                self, server, server->index, server->subindex,
                info.size < server->total_size ? CANOPEN_ABORT_LENGTH_HIGH
                                               : CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
    }
    server->state = CANOPEN_SDO_STATE_DOWNLOAD_BLOCK;
    server->direction = CANOPEN_SDO_DOWNLOAD;
    server->mode = CANOPEN_SDO_MODE_BLOCK;
    server->block_size = CANOPEN_SDO_BLOCK_SIZE_MAX;
    server->active = true;
    U8_SET_FIELD(response.sdo.command, 0U, 3U,
                 CANOPEN_SDO_SCS_BLOCK_DOWNLOAD);
    U8_SET_FIELD(response.sdo.command, 5U, 1U,
                 server->crc_enabled ? 1U : 0U);
    response.sdo.index_le = request->sdo.index_le;
    response.sdo.subindex = server->subindex;
    response.sdo.data[0] = server->block_size;
    (void)_canopen_sdo_server_send(self, server, &response);
}

/// @brief 接收一个块下载数据段。
static void _canopen_sdo_server_block_download_segment(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    uint8_t sequence = U8_GET_FIELD(request->bytes[0], 1U, 7U);
    bool last = U8_GET_FIELD(request->bytes[0], 0U, 1U) != 0U;
    canopen_abort_code_t abort_code;
    uint32_t remaining;

    if (sequence == 0U || sequence > server->block_size)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex,
                                  CANOPEN_ABORT_INVALID_SEQUENCE);
        return;
    }
    if (sequence != (uint8_t)(server->sequence + 1U))
    {
        union canopen_payload response = {0};
        uint8_t acknowledged = server->sequence;
        U8_SET_FIELD(response.bytes[0], 0U, 3U,
                     CANOPEN_SDO_SCS_BLOCK_DOWNLOAD);
        U8_SET_FIELD(response.bytes[0], 6U, 2U,
                     CANOPEN_SDO_BLOCK_SUB_RESPONSE);
        response.bytes[1] = acknowledged;
        response.bytes[2] = server->block_size;
        server->timeout_count = 0U;
        (void)_canopen_sdo_server_send(self, server, &response);
        return;
    }
    if (server->transferred > server->total_size)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, CANOPEN_ABORT_LENGTH);
        return;
    }
    remaining = server->total_size - server->transferred;
    if ((last && remaining > 7U) || (!last && remaining <= 7U))
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, CANOPEN_ABORT_LENGTH);
        return;
    }
    server->sequence = sequence;
    if (last)
    {
        (void)memcpy(server->buffer, &request->bytes[1], 7U);
        server->last_segment_length = 7U;
        server->state = CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END;
    }
    else
    {
        abort_code = _canopen_sdo_server_write(
            self, server, &request->bytes[1], 7U,
            server->transferred == 0U, false);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            _canopen_sdo_server_abort(self, server, server->index,
                                      server->subindex, abort_code);
            return;
        }
        if (server->crc_enabled)
        {
            server->crc = _canopen_crc16(server->crc, &request->bytes[1], 7U);
        }
        server->transferred += 7U;
    }
    if (sequence == server->block_size || last)
    {
        union canopen_payload response = {0};
        U8_SET_FIELD(response.bytes[0], 0U, 3U,
                     CANOPEN_SDO_SCS_BLOCK_DOWNLOAD);
        U8_SET_FIELD(response.bytes[0], 6U, 2U,
                     CANOPEN_SDO_BLOCK_SUB_RESPONSE);
        response.bytes[1] = sequence;
        response.bytes[2] = server->block_size;
        server->sequence = 0U;
        (void)_canopen_sdo_server_send(self, server, &response);
    }
    server->timeout_count = 0U;
}

/// @brief 在 CRC 校验通过后完成一次块传输 SDO 下载。
static void _canopen_sdo_server_block_download_end(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    union canopen_payload response = {0};
    canopen_abort_code_t abort_code;
    uint8_t unused = CANOPEN_SDO_BLOCK_END_UNUSED(request->bytes[0]);
    uint32_t length = 7U - unused;
    uint16_t remote_crc;

    if (CANOPEN_SDO_BLOCK_SUBCOMMAND(request->bytes[0]) !=
        CANOPEN_SDO_BLOCK_SUB_END)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex,
                                  CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    if (server->transferred > server->total_size ||
        length != server->total_size - server->transferred)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, CANOPEN_ABORT_LENGTH);
        return;
    }
    if (server->crc_enabled)
    {
        server->crc = _canopen_crc16(server->crc, server->buffer, length);
        (void)memcpy(&remote_crc, &request->bytes[1], sizeof(remote_crc));
        remote_crc = LE16_TO_CPU(remote_crc);
        if (remote_crc != server->crc)
        {
            _canopen_sdo_server_abort(self, server, server->index,
                                      server->subindex, CANOPEN_ABORT_CRC);
            return;
        }
    }
    abort_code = _canopen_sdo_server_write(
        self, server, server->buffer, length, server->transferred == 0U,
        true);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, abort_code);
        return;
    }
    U8_SET_FIELD(response.bytes[0], 0U, 3U,
                 CANOPEN_SDO_SCS_BLOCK_DOWNLOAD);
    U8_SET_FIELD(response.bytes[0], 6U, 2U,
                 CANOPEN_SDO_BLOCK_SUB_END);
    _canopen_sdo_server_reset(server);
    (void)_canopen_sdo_server_send(self, server, &response);
}

/// @brief 从对象字典流中发送下一个块上传窗口。
static void _canopen_sdo_server_block_upload_window(
    canopen_slave_t self, struct canopen_sdo_server *server)
{
    uint32_t window_start;
    uint32_t window;

    if (!server->block_retransmit)
    {
        server->block_start_offset = server->transferred;
        server->block_start_crc = server->crc;
        server->sequence = 0U;
    }
    else
    {
        server->block_retransmit = false;
        server->sequence = server->acknowledged_sequence;
    }
    server->block_window++;
    window_start = server->block_start_offset;
    window = server->block_window;
    while (server->sequence < server->block_size)
    {
        union canopen_payload response = {0};
        canopen_abort_code_t abort_code;
        uint32_t length = 0U;
        bool last = false;

        abort_code = _canopen_sdo_server_read(
            self, server, &response.bytes[1], 7U, &length, &last);
        if (abort_code != CANOPEN_ABORT_NONE || length > 7U ||
            (!last && length != 7U))
        {
            _canopen_sdo_server_abort(
                self, server, server->index, server->subindex,
                abort_code == CANOPEN_ABORT_NONE ? CANOPEN_ABORT_LENGTH
                                                  : abort_code);
            return;
        }
        server->sequence++;
        U8_SET_FIELD(response.bytes[0], 1U, 7U, server->sequence);
        U8_SET_FIELD(response.bytes[0], 0U, 1U, last ? 1U : 0U);
        if (server->crc_enabled)
        {
            server->crc = _canopen_crc16(server->crc, &response.bytes[1],
                                         length);
        }
        server->transferred += length;
        server->last_segment_length = (uint8_t)length;
        if (last)
        {
            server->state = CANOPEN_SDO_STATE_UPLOAD_BLOCK_END;
        }
        else if (server->sequence == server->block_size)
        {
            server->state = CANOPEN_SDO_STATE_UPLOAD_BLOCK_ACK;
        }
        (void)_canopen_sdo_server_send(self, server, &response);
        if (server->block_window != window ||
            server->block_start_offset != window_start || !server->active)
        {
            return;
        }
        if (last || server->sequence == server->block_size)
        {
            return;
        }
    }
}

/// @brief 启动一次块传输 SDO 上传。
static void _canopen_sdo_server_block_upload_init(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    struct canopen_od_info info;
    union canopen_payload response = {0};
    canopen_abort_code_t abort_code;
    uint8_t requested_block_size = request->sdo.data[0];
    uint8_t protocol_switch_threshold = request->sdo.data[1];

    if (CANOPEN_SDO_BLOCK_SUBCOMMAND(request->sdo.command) !=
            CANOPEN_SDO_BLOCK_SUB_INIT ||
        U8_GET_FIELD(request->sdo.command, 3U, 2U) != 0U)
    {
        _canopen_sdo_server_abort(
            self, server, LE16_TO_CPU(request->sdo.index_le),
            request->sdo.subindex, CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    server->index = LE16_TO_CPU(request->sdo.index_le);
    server->subindex = request->sdo.subindex;
    abort_code = _canopen_sdo_server_query(
        self, server->index, server->subindex, CANOPEN_SDO_UPLOAD, &info);
    if (abort_code != CANOPEN_ABORT_NONE)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex, abort_code);
        return;
    }
    if (requested_block_size == 0U ||
        requested_block_size > CANOPEN_SDO_BLOCK_SIZE_MAX)
    {
        _canopen_sdo_server_abort(self, server, server->index,
                                  server->subindex,
                                  CANOPEN_ABORT_INVALID_BLOCK_SIZE);
        return;
    }
    if (protocol_switch_threshold > 0U &&
        info.size <= protocol_switch_threshold)
    {
        _canopen_sdo_server_upload_start(self, server, request, &info);
        return;
    }
    server->state = CANOPEN_SDO_STATE_UPLOAD_BLOCK;
    server->direction = CANOPEN_SDO_UPLOAD;
    server->mode = CANOPEN_SDO_MODE_BLOCK;
    server->block_size = requested_block_size;
    server->crc_enabled = CANOPEN_SDO_BLOCK_CRC(request->sdo.command) != 0U;
    server->size_indicated = true;
    server->total_size = info.size;
    server->active = true;
    U8_SET_FIELD(response.sdo.command, 0U, 3U,
                 CANOPEN_SDO_SCS_BLOCK_UPLOAD);
    U8_SET_FIELD(response.sdo.command, 5U, 1U,
                 server->crc_enabled ? 1U : 0U);
    U8_SET_FIELD(response.sdo.command, 6U, 1U, 1U);
    response.sdo.index_le = request->sdo.index_le;
    response.sdo.subindex = server->subindex;
    {
        uint32_t size_le = CPU_TO_LE32(info.size);
        (void)memcpy(response.sdo.data, &size_le, sizeof(size_le));
    }
    (void)_canopen_sdo_server_send(self, server, &response);
}

/// @brief 处理块上传启动与确认命令。
static void _canopen_sdo_server_block_upload_control(
    canopen_slave_t self, struct canopen_sdo_server *server,
    const union canopen_payload *request)
{
    uint8_t subcommand = CANOPEN_SDO_BLOCK_SUBCOMMAND(request->bytes[0]);

    if (subcommand == CANOPEN_SDO_BLOCK_SUB_START &&
        server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK)
    {
        _canopen_sdo_server_block_upload_window(self, server);
        return;
    }
    if (subcommand == CANOPEN_SDO_BLOCK_SUB_RESPONSE &&
        (server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK ||
         server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK_ACK ||
         server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK_END))
    {
        uint8_t acknowledged = request->bytes[1];
        uint8_t next_block_size = request->bytes[2];
        bool completed_window =
            server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK_END;

        if (acknowledged > server->sequence || next_block_size == 0U ||
            next_block_size > CANOPEN_SDO_BLOCK_SIZE_MAX)
        {
            _canopen_sdo_server_abort(self, server, server->index,
                                      server->subindex,
                                      CANOPEN_ABORT_INVALID_SEQUENCE);
            return;
        }
        if (acknowledged < server->sequence)
        {
            canopen_abort_code_t abort_code;
            uint16_t crc;
            abort_code = _canopen_sdo_server_crc_range(
                self, server, server->block_start_offset,
                (uint32_t)acknowledged * 7U, server->block_start_crc, &crc);
            if (abort_code != CANOPEN_ABORT_NONE)
            {
                _canopen_sdo_server_abort(self, server, server->index,
                                           server->subindex, abort_code);
                return;
            }
            server->transferred = server->block_start_offset +
                                  (uint32_t)acknowledged * 7U;
            server->crc = crc;
            server->acknowledged_sequence = acknowledged;
            server->block_retransmit = true;
            completed_window = false;
        }
        server->block_size = next_block_size;
        server->timeout_count = 0U;
        if (completed_window)
        {
            union canopen_payload response = {0};
            uint8_t unused = 7U - server->last_segment_length;
            uint16_t crc_le = CPU_TO_LE16(server->crc);
            U8_SET_FIELD(response.bytes[0], 0U, 3U,
                         CANOPEN_SDO_SCS_BLOCK_UPLOAD);
            U8_SET_FIELD(response.bytes[0], 3U, 3U, unused);
            U8_SET_FIELD(response.bytes[0], 7U, 1U, 1U);
            (void)memcpy(&response.bytes[1], &crc_le, sizeof(crc_le));
            (void)_canopen_sdo_server_send(self, server, &response);
            return;
        }
        _canopen_sdo_server_block_upload_window(self, server);
        return;
    }
    if (subcommand == CANOPEN_SDO_BLOCK_SUB_END &&
        server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK_END)
    {
        _canopen_sdo_server_reset(server);
        return;
    }
    _canopen_sdo_server_abort(self, server, server->index, server->subindex,
                              CANOPEN_ABORT_INVALID_COMMAND);
}

/// @brief 将一个格式完全匹配的 SDO 请求路由到服务端通道。
static void _canopen_sdo_server_recv(canopen_slave_t self,
                                     struct canopen_sdo_server *server,
                                     const struct canopen_frame *frame)
{
    uint8_t command = frame->payload.bytes[0];
    uint8_t command_class = CANOPEN_SDO_COMMAND_CLASS(command);

    if (frame->rtr != 0U || frame->dlc != CANOPEN_CAN_DATA_SIZE)
    {
        return;
    }
    if (command == CANOPEN_SDO_ABORT_COMMAND)
    {
        if (server->active)
        {
            uint32_t abort_le;
            if (LE16_TO_CPU(frame->payload.sdo.index_le) != server->index ||
                frame->payload.sdo.subindex != server->subindex)
            {
                return;
            }
            (void)memcpy(&abort_le, frame->payload.sdo.data,
                         sizeof(abort_le));
            _canopen_sdo_od_abort(
                self, server,
                (canopen_abort_code_t)LE32_TO_CPU(abort_le));
            _canopen_sdo_server_reset(server);
        }
        return;
    }
    if (!server->active)
    {
        if (command_class == CANOPEN_SDO_CCS_UPLOAD_INIT)
        {
            _canopen_sdo_server_upload_init(self, server, &frame->payload);
            return;
        }
        if (command_class == CANOPEN_SDO_CCS_DOWNLOAD_INIT)
        {
            _canopen_sdo_server_download_init(self, server, &frame->payload);
            return;
        }
        if (command_class == CANOPEN_SDO_CCS_BLOCK_DOWNLOAD)
        {
            _canopen_sdo_server_block_download_init(self, server,
                                                     &frame->payload);
            return;
        }
        if (command_class == CANOPEN_SDO_CCS_BLOCK_UPLOAD)
        {
            _canopen_sdo_server_block_upload_init(self, server,
                                                   &frame->payload);
            return;
        }
        _canopen_sdo_server_abort(self, server,
                                  LE16_TO_CPU(frame->payload.sdo.index_le),
                                  frame->payload.sdo.subindex,
                                  CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    if (server->state == CANOPEN_SDO_STATE_DOWNLOAD_SEGMENT &&
        command_class == CANOPEN_SDO_CCS_DOWNLOAD_SEGMENT)
    {
        _canopen_sdo_server_download_segment(self, server, &frame->payload);
        return;
    }
    if (server->state == CANOPEN_SDO_STATE_UPLOAD_SEGMENT &&
        command_class == CANOPEN_SDO_CCS_UPLOAD_SEGMENT)
    {
        _canopen_sdo_server_upload_segment(self, server, &frame->payload);
        return;
    }
    if (server->state == CANOPEN_SDO_STATE_DOWNLOAD_BLOCK)
    {
        _canopen_sdo_server_block_download_segment(self, server,
                                                    &frame->payload);
        return;
    }
    if (server->state == CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END &&
        command_class == CANOPEN_SDO_CCS_BLOCK_DOWNLOAD)
    {
        _canopen_sdo_server_block_download_end(self, server,
                                               &frame->payload);
        return;
    }
    if ((server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK ||
         server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK_ACK ||
         server->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK_END) &&
        command_class == CANOPEN_SDO_CCS_BLOCK_UPLOAD)
    {
        _canopen_sdo_server_block_upload_control(self, server,
                                                 &frame->payload);
        return;
    }
    _canopen_sdo_server_abort(self, server, server->index, server->subindex,
                              CANOPEN_ABORT_INVALID_COMMAND);
}

static canopen_abort_code_t _canopen_pdo_mapping_query(
    canopen_slave_t self, const struct canopen_pdo_mapping *mapping,
    canopen_pdo_direction_t direction, struct canopen_od_info *info)
{
    struct canopen_od_request request = {
        .operation = CANOPEN_OD_QUERY,
        .index = mapping->index,
        .subindex = mapping->subindex};
    canopen_abort_code_t abort_code =
        _canopen_slave_od_dispatch(self, &request);

    if (abort_code != CANOPEN_ABORT_NONE)
    {
        return abort_code;
    }
    if (!request.query.info.pdo_mappable || request.query.info.size > 8U)
    {
        return CANOPEN_ABORT_NOT_MAPPABLE;
    }
    if (request.query.info.data_type == CANOPEN_DATA_BOOLEAN)
    {
        if (mapping->bit_length != 1U)
        {
            return CANOPEN_ABORT_MAPPING_LENGTH;
        }
    }
    else if (request.query.info.size * 8U != mapping->bit_length)
    {
        return CANOPEN_ABORT_MAPPING_LENGTH;
    }
    if (direction == CANOPEN_PDO_PRODUCE &&
        request.query.info.access == CANOPEN_OD_ACCESS_WO)
    {
        return CANOPEN_ABORT_WRITE_ONLY;
    }
    if (direction == CANOPEN_PDO_CONSUME &&
        request.query.info.access == CANOPEN_OD_ACCESS_RO)
    {
        return CANOPEN_ABORT_READ_ONLY;
    }
    *info = request.query.info;
    return CANOPEN_ABORT_NONE;
}

/// @brief 根据对象字典映射或应用钩子构造一个从站 TPDO 负载。
static error_t _canopen_slave_pdo_produce(
    canopen_slave_t self, struct canopen_pdo_channel *pdo,
    uint16_t pdo_number, uint8_t *data, uint8_t *length)
{
    uint32_t destination_bit = 0U;

    (void)memset(data, 0, CANOPEN_CAN_DATA_SIZE);
    if (pdo->config.mapping_count == 0U)
    {
        struct canopen_pdo_message message = {
            .direction = CANOPEN_PDO_PRODUCE,
            .pdo_number = pdo_number,
            .cob_id = pdo->config.cob_id,
            .transmission_type = pdo->config.transmission_type,
            .sync_counter = self->sync_counter,
            .produce = {.data = data,
                        .capacity = CANOPEN_CAN_DATA_SIZE,
                        .length = 0U}};
        error_t error;

        if (self->config.on_pdo == NULL)
        {
            return ENOENT;
        }
        error = self->config.on_pdo(self, &message);
        if (error != 0)
        {
            return error;
        }
        if (message.produce.length > CANOPEN_CAN_DATA_SIZE)
        {
            return EMSGSIZE;
        }
        *length = message.produce.length;
        return 0;
    }
    for (uint8_t index = 0U; index < pdo->config.mapping_count; index++)
    {
        const struct canopen_pdo_mapping *mapping =
            &pdo->config.mapping[index];
        struct canopen_od_info info;
        struct canopen_od_request request;
        canopen_abort_code_t abort_code = _canopen_pdo_mapping_query(
            self, mapping, CANOPEN_PDO_PRODUCE, &info);
        uint8_t object[8] = {0};

        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return _canopen_abort_to_errno(abort_code);
        }
        request = (struct canopen_od_request){
            .operation = CANOPEN_OD_READ,
            .index = mapping->index,
            .subindex = mapping->subindex,
            .offset = 0U,
            .read = {.data = object, .capacity = info.size}};
        abort_code = _canopen_slave_od_dispatch(self, &request);
        if (abort_code != CANOPEN_ABORT_NONE || !request.read.last ||
            request.read.length != info.size)
        {
            return _canopen_abort_to_errno(
                abort_code == CANOPEN_ABORT_NONE ? CANOPEN_ABORT_LENGTH
                                                  : abort_code);
        }
        _canopen_pdo_bits_copy(data, destination_bit, object, 0U,
                               mapping->bit_length);
        destination_bit += mapping->bit_length;
    }
    *length = (uint8_t)((destination_bit + 7U) / 8U);
    return 0;
}

/// @brief 将一个已校验的从站 RPDO 负载提交到所映射的对象字典对象中。
static error_t _canopen_slave_pdo_consume(
    canopen_slave_t self, struct canopen_pdo_channel *pdo,
    uint16_t pdo_number, const uint8_t *data, uint8_t length)
{
    uint32_t source_bit = 0U;
    uint32_t mapped_bits = _canopen_pdo_mapped_bits(pdo);

    if (pdo->config.mapping_count == 0U)
    {
        struct canopen_pdo_message message = {
            .direction = CANOPEN_PDO_CONSUME,
            .pdo_number = pdo_number,
            .cob_id = pdo->config.cob_id,
            .transmission_type = pdo->config.transmission_type,
            .sync_counter = self->sync_counter,
            .consume = {.data = data, .length = length}};
        if (self->config.on_pdo == NULL)
        {
            return 0;
        }
        return self->config.on_pdo(self, &message);
    }
    if (length != (uint8_t)((mapped_bits + 7U) / 8U))
    {
        return EMSGSIZE;
    }
    for (uint8_t index = 0U; index < pdo->config.mapping_count; index++)
    {
        const struct canopen_pdo_mapping *mapping =
            &pdo->config.mapping[index];
        struct canopen_od_info info;
        canopen_abort_code_t abort_code = _canopen_pdo_mapping_query(
            self, mapping, CANOPEN_PDO_CONSUME, &info);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return _canopen_abort_to_errno(abort_code);
        }
        source_bit += mapping->bit_length;
    }
    source_bit = 0U;
    for (uint8_t index = 0U; index < pdo->config.mapping_count; index++)
    {
        const struct canopen_pdo_mapping *mapping =
            &pdo->config.mapping[index];
        struct canopen_od_info info;
        struct canopen_od_request request;
        canopen_abort_code_t abort_code = _canopen_pdo_mapping_query(
            self, mapping, CANOPEN_PDO_CONSUME, &info);
        uint8_t object[8] = {0};

        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return _canopen_abort_to_errno(abort_code);
        }
        _canopen_pdo_bits_copy(object, 0U, data, source_bit,
                               mapping->bit_length);
        request = (struct canopen_od_request){
            .operation = CANOPEN_OD_WRITE,
            .index = mapping->index,
            .subindex = mapping->subindex,
            .offset = 0U,
            .write = {.data = object,
                      .length = info.size,
                      .total_size = info.size,
                      .first = true,
                      .last = true}};
        abort_code = _canopen_slave_od_dispatch(self, &request);
        if (abort_code != CANOPEN_ABORT_NONE)
        {
            return _canopen_abort_to_errno(abort_code);
        }
        source_bit += mapping->bit_length;
    }
    if (self->config.on_pdo != NULL)
    {
        struct canopen_pdo_message message = {
            .direction = CANOPEN_PDO_CONSUME,
            .pdo_number = pdo_number,
            .cob_id = pdo->config.cob_id,
            .transmission_type = pdo->config.transmission_type,
            .sync_counter = self->sync_counter,
            .consume = {.data = data, .length = length}};
        return self->config.on_pdo(self, &message);
    }
    return 0;
}

/// @brief 采样一个同步 RTR TPDO 但不发送。
static error_t _canopen_slave_tpdo_sample(canopen_slave_t self,
                                          struct canopen_pdo_channel *pdo,
                                          uint16_t pdo_number)
{
    uint8_t length = 0U;
    error_t error;

    if ((pdo->config.cob_id & CANOPEN_COB_FLAG_INVALID) != 0U)
    {
        pdo->sync_sample_ready = false;
        return ENODEV;
    }
    error = _canopen_slave_pdo_produce(
        self, pdo, pdo_number, pdo->data, &length);
    if (error != 0)
    {
        pdo->sync_sample_ready = false;
        return error;
    }
    pdo->data_length = length;
    pdo->sync_sample_ready = true;
    return 0;
}

/// @brief 在禁止时间校验通过后立即发送一个从站 TPDO。
static error_t _canopen_slave_tpdo_send(canopen_slave_t self,
                                        struct canopen_pdo_channel *pdo,
                                        uint16_t pdo_number)
{
    struct canopen_frame frame;
    uint8_t length = 0U;
    error_t error;

    if ((pdo->config.cob_id & CANOPEN_COB_FLAG_INVALID) != 0U)
    {
        return ENODEV;
    }
    if (pdo->inhibit_elapsed_100us < pdo->config.inhibit_time_100us)
    {
        return EAGAIN;
    }
    _canopen_frame_init(&frame, pdo->config.cob_id, 0U, 0U);
    if (pdo->config.transmission_type == 252U)
    {
        if (!pdo->sync_sample_ready)
        {
            return EAGAIN;
        }
        length = pdo->data_length;
        (void)memcpy(frame.payload.bytes, pdo->data, length);
    }
    else
    {
        error = _canopen_slave_pdo_produce(
            self, pdo, pdo_number, frame.payload.bytes, &length);
        if (error != 0)
        {
            return error;
        }
    }
    frame.dlc = length;
    error = _canopen_slave_send(self, &frame);
    if (error == 0 && self->nmt_state != CANOPEN_NMT_STATE_INITIALIZING)
    {
        pdo->inhibit_elapsed_100us = 0U;
        pdo->event_elapsed_ms = 0U;
        pdo->event_pending = false;
        pdo->sync_window_pending = false;
    }
    return error;
}

error_t canopen_slave_tpdo_request(canopen_slave_t self,
                                   uint16_t pdo_number)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    struct canopen_pdo_channel *pdo;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (pdo_number == 0U || pdo_number > self->config.tpdo_count)
    {
        return EINVAL;
    }
    if (self->nmt_state != CANOPEN_NMT_STATE_OPERATIONAL)
    {
        return EPERM;
    }
    pdo = &self->tpdos[pdo_number - 1U];
    if (pdo->config.transmission_type == 0U)
    {
        pdo->event_pending = true;
        return 0;
    }
    if (pdo->config.transmission_type <= 253U)
    {
        return EPERM;
    }
    return _canopen_slave_tpdo_send(self, pdo, pdo_number);
}

/// @brief 将一个 EMCY 取值提交到本地错误对象。
static void _canopen_slave_emcy_commit(canopen_slave_t self,
                                       const struct canopen_emcy *emcy)
{
    self->error_register = emcy->error_register;
#if CANOPEN_EMCY_HISTORY_MAX > 0U
    if (emcy->error_code != 0U)
    {
        struct _canopen_error_history_wire history = {
            .error_code_le = CPU_TO_LE16(emcy->error_code),
            .error_register = emcy->error_register,
            .manufacturer = emcy->vendor[0]};
        uint32_t history_le;

        (void)memcpy(&history_le, &history, sizeof(history_le));
        if (self->emcy_history_count < CANOPEN_EMCY_HISTORY_MAX)
        {
            self->emcy_history_count++;
        }
        for (uint8_t index = self->emcy_history_count; index > 1U; index--)
        {
            self->emcy_history[index - 1U] = self->emcy_history[index - 2U];
        }
        self->emcy_history[0] = LE32_TO_CPU(history_le);
    }
#endif
}

/// @brief 发出一个已提交的 EMCY 帧。
static error_t _canopen_slave_emcy_emit(canopen_slave_t self,
                                        const struct canopen_emcy *emcy)
{
    struct canopen_frame frame;
    error_t error;

    _canopen_frame_init(&frame, self->communication.emcy_cob_id, 8U, 0U);
    frame.payload.emcy.error_code_le = CPU_TO_LE16(emcy->error_code);
    frame.payload.emcy.error_register = emcy->error_register;
    (void)memcpy(frame.payload.emcy.vendor, emcy->vendor,
                 sizeof(emcy->vendor));
    error = _canopen_slave_send(self, &frame);
    if (error == 0)
    {
        self->emcy_inhibit_elapsed_100us = 0U;
    }
    return error;
}

/// @brief 提交一个 EMCY，并立即发出或保留至下一个合法时刻。
static error_t _canopen_slave_emcy_submit(canopen_slave_t self,
                                          const struct canopen_emcy *emcy)
{
    error_t error;

    if ((self->communication.emcy_cob_id & CANOPEN_COB_FLAG_INVALID) != 0U)
    {
        return ENODEV;
    }
    _canopen_slave_emcy_commit(self, emcy);
    if (self->nmt_state == CANOPEN_NMT_STATE_INITIALIZING ||
        self->nmt_state == CANOPEN_NMT_STATE_STOPPED ||
        self->emcy_inhibit_elapsed_100us <
            self->communication.emcy_inhibit_100us)
    {
        self->pending_emcy.value = *emcy;
        self->pending_emcy.pending = true;
        return 0;
    }
    error = _canopen_slave_emcy_emit(self, emcy);
    if (error != 0)
    {
        self->pending_emcy.value = *emcy;
        self->pending_emcy.pending = true;
        return error;
    }
    self->pending_emcy.pending = false;
    return 0;
}

/// @brief 在 EMCY 服务可用时发出最近一次延后的 EMCY。
static void _canopen_slave_emcy_flush(canopen_slave_t self)
{
    if (!self->pending_emcy.pending ||
        self->nmt_state == CANOPEN_NMT_STATE_INITIALIZING ||
        self->nmt_state == CANOPEN_NMT_STATE_STOPPED ||
        self->emcy_inhibit_elapsed_100us <
            self->communication.emcy_inhibit_100us)
    {
        return;
    }
    if (_canopen_slave_emcy_emit(self, &self->pending_emcy.value) == 0)
    {
        self->pending_emcy.pending = false;
    }
}

/// @brief 上报一个通信剖面协议错误。
static void _canopen_slave_protocol_error(canopen_slave_t self,
                                          uint16_t error_code)
{
    struct canopen_emcy emcy = {.error_code = error_code};

    U8_SET_FIELD(self->error_register, 7U, 1U, 1U);
    U8_SET_FIELD(self->error_register, 3U, 1U, 1U);
    emcy.error_register = self->error_register;
    (void)_canopen_slave_emcy_submit(self, &emcy);
    _canopen_slave_error_behavior_apply(
        self, self->communication.communication_error_behavior);
}

/// @brief 处理一帧为从站通道选中的 RPDO 报文。
static void _canopen_slave_rpdo_recv(canopen_slave_t self,
                                     struct canopen_pdo_channel *pdo,
                                     uint16_t pdo_number,
                                     const struct canopen_frame *frame)
{
    uint32_t mapped_bits;
    uint8_t expected;
    uint8_t length;
    bool length_high;

    if (frame->rtr != 0U ||
        self->nmt_state != CANOPEN_NMT_STATE_OPERATIONAL)
    {
        return;
    }
    mapped_bits = _canopen_pdo_mapped_bits(pdo);
    expected = pdo->config.mapping_count == 0U
                   ? frame->dlc
                   : (uint8_t)((mapped_bits + 7U) / 8U);
    if (frame->dlc < expected)
    {
        _canopen_slave_protocol_error(self,
                                      CANOPEN_EMCY_ERROR_PDO_LENGTH_LOW);
        return;
    }
    length_high = frame->dlc > expected;
    length = length_high ? expected : frame->dlc;
    if (pdo->config.transmission_type <= 240U)
    {
        if (self->communication.sync_window_us > 0U &&
            !self->sync_window_open)
        {
            _canopen_slave_protocol_error(self, CANOPEN_EMCY_ERROR_PROTOCOL);
            return;
        }
        (void)memcpy(pdo->data, frame->payload.bytes, length);
        pdo->data_length = length;
        pdo->received_pending = true;
        if (length_high)
        {
            _canopen_slave_protocol_error(
                self, CANOPEN_EMCY_ERROR_PDO_LENGTH_HIGH);
        }
        return;
    }
    (void)_canopen_slave_pdo_consume(
        self, pdo, pdo_number, frame->payload.bytes, length);
    if (length_high)
    {
        _canopen_slave_protocol_error(self,
                                      CANOPEN_EMCY_ERROR_PDO_LENGTH_HIGH);
    }
}

/// @brief 提交上一份 RPDO 采样并开启当前 SYNC 窗口。
/// @param self [in,out] 已初始化的从站，其上一份采样将被消费。
/// @param counter [in] 本次 SYNC 的已校验计数器；无计数器时为零。
static void _canopen_slave_sync_prepare(canopen_slave_t self, uint8_t counter)
{
    self->sync_counter = counter;
    if (self->nmt_state != CANOPEN_NMT_STATE_OPERATIONAL)
    {
        return;
    }
    for (uint16_t index = 0U; index < self->config.rpdo_count; index++)
    {
        struct canopen_pdo_channel *pdo = &self->rpdos[index];
        if (pdo->received_pending)
        {
            (void)_canopen_slave_pdo_consume(
                self, pdo, index + 1U, pdo->data, pdo->data_length);
            pdo->received_pending = false;
        }
    }
    self->sync_window_elapsed_us = 0U;
    self->sync_window_open = true;
}

/// @brief 在 SYNC 窗口开启后产生 TPDO 并通知应用。
/// @param self [in,out] 已初始化且当前窗口已确立的从站。
/// @param counter [in] 本次 SYNC 的已校验计数器；无计数器时为零。
/// @param counter_wrapped [in] 生产者计数器在本周期是否发生回绕。
static void _canopen_slave_sync_process(canopen_slave_t self,
                                        uint8_t counter,
                                        bool counter_wrapped)
{
    if (self->nmt_state == CANOPEN_NMT_STATE_OPERATIONAL)
    {
        for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
        {
            struct canopen_pdo_channel *pdo = &self->tpdos[index];
            if (pdo->config.transmission_type == 252U)
            {
                (void)_canopen_slave_tpdo_sample(self, pdo, index + 1U);
                continue;
            }
            if (_canopen_pdo_sync_due(pdo, counter, counter_wrapped))
            {
                if (_canopen_slave_tpdo_send(self, pdo, index + 1U) != 0)
                {
                    pdo->sync_window_pending = true;
                }
            }
        }
    }
    if (self->config.on_sync != NULL)
    {
        self->config.on_sync(self, counter);
    }
}

/// @brief 在进入非通信状态之前终止活动的从站服务。
static void _canopen_slave_services_stop(canopen_slave_t self)
{
    uint16_t sdo_count = self->config.sdo_server_count == 0U
                             ? 1U
                             : self->config.sdo_server_count;

    for (uint16_t index = 0U; index < sdo_count; index++)
    {
        struct canopen_sdo_server *server = &self->sdo_servers[index];

        if (!server->active)
        {
            continue;
        }
        _canopen_sdo_od_abort(self, server, CANOPEN_ABORT_DEVICE_STATE);
        _canopen_sdo_server_reset(server);
    }
    for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
    {
        self->tpdos[index].event_pending = false;
        self->tpdos[index].sync_sample_ready = false;
        self->tpdos[index].sync_window_pending = false;
    }
    for (uint16_t index = 0U; index < self->config.rpdo_count; index++)
    {
        self->rpdos[index].received_pending = false;
        self->rpdos[index].data_length = 0U;
    }
    self->sync_window_elapsed_us = 0U;
    self->sync_window_open = false;
}

/// @brief 重置从站通信运行时状态，但不改动配置。
static void _canopen_slave_communication_reset(canopen_slave_t self)
{
    (void)memset(self->sdo_servers, 0, sizeof(self->sdo_servers));
    (void)memset(self->tpdos, 0, sizeof(self->tpdos));
    (void)memset(self->rpdos, 0, sizeof(self->rpdos));
    (void)memset(self->heartbeat_nodes, 0, sizeof(self->heartbeat_nodes));
    (void)memset(self->guarding_nodes, 0, sizeof(self->guarding_nodes));
    (void)memset(self->emcy_consumers, 0, sizeof(self->emcy_consumers));
    (void)memset(&self->pending_emcy, 0, sizeof(self->pending_emcy));
    self->sync_counter = 0U;
    self->guarding_toggle = 0U;
    self->elapsed_ms_remainder_us = 0U;
    self->elapsed_100us_remainder_us = 0U;
    self->heartbeat_elapsed_ms = 0U;
    self->life_guard_elapsed_ms = 0U;
    self->sync_elapsed_us = 0U;
    self->sync_window_elapsed_us = 0U;
    self->emcy_inhibit_elapsed_100us = 0U;
    self->sync_window_open = false;
    self->life_guard_active = false;
    self->life_guard_error = false;
    _canopen_slave_communication_init(self);
    _canopen_slave_remote_init(self);
    self->emcy_inhibit_elapsed_100us =
        self->communication.emcy_inhibit_100us;
}

/// @brief 提交一个受控设备 NMT 状态并通知应用。
static void _canopen_slave_nmt_commit(canopen_slave_t self,
                                      canopen_nmt_state_t state)
{
    canopen_nmt_state_t previous = self->nmt_state;

    self->nmt_state = state;
    if (state == CANOPEN_NMT_STATE_STOPPED &&
        previous != CANOPEN_NMT_STATE_STOPPED)
    {
        _canopen_slave_services_stop(self);
    }
    if (previous == CANOPEN_NMT_STATE_STOPPED &&
        state != CANOPEN_NMT_STATE_STOPPED)
    {
        _canopen_slave_emcy_flush(self);
    }
    if (self->config.on_nmt != NULL)
    {
        self->config.on_nmt(self, state);
    }
}

static void _canopen_slave_error_behavior_apply(
    canopen_slave_t self, canopen_error_behavior_t behavior)
{
    if (behavior == CANOPEN_ERROR_BEHAVIOR_NO_CHANGE ||
        self->nmt_state == CANOPEN_NMT_STATE_INITIALIZING)
    {
        return;
    }
    if (behavior == CANOPEN_ERROR_BEHAVIOR_PRE_OP)
    {
        if (self->nmt_state != CANOPEN_NMT_STATE_OPERATIONAL)
        {
            return;
        }
        _canopen_slave_nmt_commit(self, CANOPEN_NMT_STATE_PRE_OP);
        return;
    }
    if (self->nmt_state != CANOPEN_NMT_STATE_STOPPED)
    {
        _canopen_slave_nmt_commit(self, CANOPEN_NMT_STATE_STOPPED);
    }
}

/// @brief 处理一帧格式完全匹配的 NMT 命令报文。
static void _canopen_slave_nmt_recv(canopen_slave_t self,
                                    const struct canopen_frame *frame)
{
    uint8_t target;
    canopen_nmt_command_t command;

    if (frame->ide != 0U || frame->rtr != 0U ||
        frame->id != CANOPEN_COB_ID_NMT || frame->dlc != 2U)
    {
        return;
    }
    target = frame->payload.nmt.node_id;
    if (target != 0U && target != self->node_id)
    {
        return;
    }
    command = (canopen_nmt_command_t)frame->payload.nmt.command;
    if (command == CANOPEN_NMT_CMD_START)
    {
        _canopen_slave_nmt_commit(self, CANOPEN_NMT_STATE_OPERATIONAL);
        return;
    }
    if (command == CANOPEN_NMT_CMD_STOP)
    {
        _canopen_slave_nmt_commit(self, CANOPEN_NMT_STATE_STOPPED);
        return;
    }
    if (command == CANOPEN_NMT_CMD_PRE_OP)
    {
        _canopen_slave_nmt_commit(self, CANOPEN_NMT_STATE_PRE_OP);
        return;
    }
    if (command == CANOPEN_NMT_CMD_RESET_NODE ||
        command == CANOPEN_NMT_CMD_RESET_COMM)
    {
        bool communication_only = command == CANOPEN_NMT_CMD_RESET_COMM;
        self->nmt_state = CANOPEN_NMT_STATE_INITIALIZING;
        _canopen_slave_services_stop(self);
        _canopen_slave_communication_reset(self);
        self->bootup_pending = true;
        if (self->config.on_reset != NULL)
        {
            self->config.on_reset(self, communication_only);
        }
    }
}

/// @brief 发出从站的启动报文或心跳状态。
static error_t _canopen_slave_heartbeat_send(canopen_slave_t self,
                                             bool bootup)
{
    struct canopen_frame frame;

    _canopen_frame_init(&frame,
                        CANOPEN_COB_ID_HEARTBEAT_BASE + self->node_id, 1U,
                        0U);
    frame.payload.heartbeat.state =
        bootup ? 0U : (uint8_t)self->nmt_state;
    return _canopen_slave_send(self, &frame);
}

/// @brief 为从站监控处理一个心跳或 guarding 响应。
static void _canopen_slave_error_control_recv(
    canopen_slave_t self, const struct canopen_frame *frame)
{
    uint8_t node_id;
    struct canopen_remote_node *node;
    uint8_t state_value;
    bool guarding;

    if (frame->ide != 0U || frame->rtr != 0U || frame->dlc != 1U ||
        frame->id <= CANOPEN_COB_ID_HEARTBEAT_BASE ||
        frame->id > CANOPEN_COB_ID_HEARTBEAT_BASE + 127U)
    {
        return;
    }
    node_id = (uint8_t)(frame->id - CANOPEN_COB_ID_HEARTBEAT_BASE);
    node = _canopen_slave_remote_find(self, node_id);
    if (node == NULL)
    {
        return;
    }
    guarding = node->public_state.mode == CANOPEN_MONITOR_GUARDING;
    if (guarding)
    {
        uint8_t toggle = U8_GET_FIELD(frame->payload.heartbeat.state, 0U, 1U);
        if (!node->guarding_request_pending ||
            toggle != node->expected_toggle)
        {
            return;
        }
        node->expected_toggle ^= 1U;
        node->guarding_request_pending = false;
        state_value = U8_GET_FIELD(frame->payload.heartbeat.state, 1U, 7U);
    }
    else
    {
        state_value = frame->payload.heartbeat.state;
        if (state_value == CANOPEN_NMT_STATE_INITIALIZING)
        {
            bool was_alive = node->public_state.alive;

            node->elapsed_ms = 0U;
            node->guard_request_elapsed_ms = 0U;
            node->public_state.alive = false;
            node->public_state.booted = true;
            node->public_state.state = CANOPEN_NMT_STATE_INITIALIZING;
            _canopen_slave_node_notify(self, node);
            if (was_alive)
            {
                _canopen_slave_protocol_error(
                    self, CANOPEN_EMCY_ERROR_HEARTBEAT);
            }
            return;
        }
    }
    if (state_value != CANOPEN_NMT_STATE_INITIALIZING &&
        state_value != CANOPEN_NMT_STATE_STOPPED &&
        state_value != CANOPEN_NMT_STATE_OPERATIONAL &&
        state_value != CANOPEN_NMT_STATE_PRE_OP)
    {
        return;
    }
    node->elapsed_ms = 0U;
    node->guard_request_elapsed_ms = 0U;
    node->public_state.alive = true;
    node->public_state.booted = node->public_state.booted || state_value == 0U;
    node->public_state.state = (canopen_nmt_state_t)state_value;
    _canopen_slave_node_notify(self, node);
}

/// @brief 响应一个节点保护 RTR 请求。
static void _canopen_slave_guarding_request_recv(
    canopen_slave_t self, const struct canopen_frame *frame)
{
    struct canopen_frame response;

    if (frame->ide != 0U || frame->rtr == 0U || frame->dlc != 0U ||
        frame->id != CANOPEN_COB_ID_HEARTBEAT_BASE + self->node_id ||
        self->communication.heartbeat_producer_ms > 0U ||
        self->communication.guard_time_ms == 0U)
    {
        return;
    }
    _canopen_frame_init(&response,
                        CANOPEN_COB_ID_HEARTBEAT_BASE + self->node_id, 1U,
                        0U);
    U8_SET_FIELD(response.payload.heartbeat.state, 0U, 1U,
                 self->guarding_toggle);
    U8_SET_FIELD(response.payload.heartbeat.state, 1U, 7U,
                 (uint8_t)self->nmt_state);
    self->guarding_toggle ^= 1U;
    self->life_guard_elapsed_ms = 0U;
    self->life_guard_active = true;
    self->life_guard_error = false;
    (void)_canopen_slave_send(self, &response);
}

/// @brief 为从站处理一帧格式完全匹配的 SYNC 报文。
/// @param self [in,out] 接收当前 SYNC 事件的已初始化从站。
/// @param frame [in] 借用的 CAN 帧，其报文封装已完成校验。
static void _canopen_slave_sync_recv(canopen_slave_t self,
                                     const struct canopen_frame *frame)
{
    uint8_t counter = 0U;
    uint8_t expected_dlc =
        self->communication.sync_overflow == 0U ? 0U : 1U;

    if (!_canopen_sync_cob_id_matches(self->communication.sync_cob_id, frame) ||
        frame->rtr != 0U)
    {
        return;
    }
    if (frame->dlc != expected_dlc)
    {
        _canopen_slave_protocol_error(self, CANOPEN_EMCY_ERROR_SYNC_LENGTH);
        return;
    }
    if (expected_dlc == 1U)
    {
        counter = frame->payload.sync.counter;
        if (counter == 0U || counter > self->communication.sync_overflow)
        {
            return;
        }
    }
    const bool counter_wrapped = counter != 0U && self->sync_counter > counter;
    _canopen_slave_sync_prepare(self, counter);
    _canopen_slave_sync_process(self, counter, counter_wrapped);
}

/// @brief 为从站处理一帧格式完全匹配的 TIME 报文。
static void _canopen_slave_time_recv(canopen_slave_t self,
                                     const struct canopen_frame *frame)
{
    uint64_t timestamp_ms;

    if (!_canopen_time_cob_id_matches(self->communication.time_cob_id,
                                      frame) ||
        !_canopen_time_decode(frame, &timestamp_ms))
    {
        return;
    }
    self->time_of_day_ms = timestamp_ms;
    if (self->config.on_time != NULL)
    {
        self->config.on_time(self, timestamp_ms);
    }
}

/// @brief 查找一个从站 EMCY 消费者表项所代表的 node-ID。
static uint8_t _canopen_slave_emcy_node_id(
    canopen_slave_t self, const struct canopen_frame *frame)
{
    for (uint8_t index = 0U; index < self->config.emcy_consumer_count; index++)
    {
        if (_canopen_cob_id_matches(self->emcy_consumers[index], frame))
        {
            return self->config.emcy_consumers[index].node_id;
        }
    }
    return 0U;
}

/// @brief 为从站解码并通知一个 EMCY 消费者报文。
static void _canopen_slave_emcy_recv(canopen_slave_t self, uint8_t node_id,
                                     const struct canopen_frame *frame)
{
    struct canopen_emcy emcy;

    if (frame->rtr != 0U || frame->dlc != 8U)
    {
        return;
    }
    emcy.error_code = LE16_TO_CPU(frame->payload.emcy.error_code_le);
    emcy.error_register = frame->payload.emcy.error_register;
    (void)memcpy(emcy.vendor, frame->payload.emcy.vendor,
                 sizeof(emcy.vendor));
    if (self->config.on_emcy != NULL)
    {
        self->config.on_emcy(self, node_id, &emcy);
    }
}

error_t canopen_slave_recv(canopen_slave_t self,
                           const struct canopen_frame *frame)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(frame != NULL, EINVAL);

    uint16_t sdo_count;
    uint8_t emcy_node_id;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (!_canopen_frame_envelope_valid(frame))
    {
        return EINVAL;
    }
#if CANOPEN_ENABLE_305
    if (self->lss.pending_baud)
    {
        return 0;
    }
#endif
    if (frame->ide == 0U && frame->id == CANOPEN_COB_ID_NMT)
    {
        _canopen_slave_nmt_recv(self, frame);
        return 0;
    }
    if (self->nmt_state == CANOPEN_NMT_STATE_INITIALIZING)
    {
        return 0;
    }
    if (frame->ide == 0U && frame->rtr != 0U &&
        frame->id == CANOPEN_COB_ID_HEARTBEAT_BASE + self->node_id)
    {
        _canopen_slave_guarding_request_recv(self, frame);
        return 0;
    }
    if (self->nmt_state == CANOPEN_NMT_STATE_STOPPED)
    {
        _canopen_slave_error_control_recv(self, frame);
        return 0;
    }
    if (_canopen_sync_cob_id_matches(self->communication.sync_cob_id, frame))
    {
        _canopen_slave_sync_recv(self, frame);
        return 0;
    }
    if (_canopen_time_cob_id_matches(self->communication.time_cob_id, frame))
    {
        _canopen_slave_time_recv(self, frame);
        return 0;
    }
    emcy_node_id = _canopen_slave_emcy_node_id(self, frame);
    if (emcy_node_id != 0U)
    {
        _canopen_slave_emcy_recv(self, emcy_node_id, frame);
        return 0;
    }
#if CANOPEN_ENABLE_305
    if (_canopen_lss_slave_recv(&self->lss, frame))
    {
        struct canopen_frame response;

        if (_canopen_lss_slave_send(&self->lss, &response))
        {
            (void)_canopen_slave_send(self, &response);
        }
        return 0;
    }
#endif
#if CANOPEN_ENABLE_304
    if (_canopen_safety_recv(&self->safety, frame))
    {
        return 0;
    }
#endif
    if (self->nmt_state == CANOPEN_NMT_STATE_PRE_OP ||
        self->nmt_state == CANOPEN_NMT_STATE_OPERATIONAL)
    {
        sdo_count = self->config.sdo_server_count == 0U
                        ? 1U
                        : self->config.sdo_server_count;
        for (uint16_t index = 0U; index < sdo_count; index++)
        {
            if (_canopen_cob_id_matches(
                    self->sdo_servers[index].config.request_cob_id, frame))
            {
                _canopen_sdo_server_recv(self, &self->sdo_servers[index],
                                         frame);
                return 0;
            }
        }
    }
    _canopen_slave_error_control_recv(self, frame);
    if (self->nmt_state != CANOPEN_NMT_STATE_OPERATIONAL)
    {
        return 0;
    }
    for (uint16_t index = 0U; index < self->config.rpdo_count; index++)
    {
        if (_canopen_cob_id_matches(self->rpdos[index].config.cob_id, frame))
        {
            _canopen_slave_rpdo_recv(self, &self->rpdos[index], index + 1U,
                                     frame);
            return 0;
        }
    }
    for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
    {
        struct canopen_pdo_channel *pdo = &self->tpdos[index];
        if (_canopen_cob_id_matches(pdo->config.cob_id, frame) &&
            frame->rtr != 0U && frame->dlc == 0U &&
            (pdo->config.cob_id & CANOPEN_COB_FLAG_RTR_DISABLED) == 0U)
        {
            if (pdo->config.transmission_type == 252U ||
                pdo->config.transmission_type == 253U)
            {
                (void)_canopen_slave_tpdo_send(self, pdo, index + 1U);
            }
            return 0;
        }
    }
    return 0;
}

error_t canopen_slave_on_busoff(canopen_slave_t self)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    if (!self->initialized)
    {
        return ENODEV;
    }
    _canopen_slave_services_stop(self);
    U8_SET_FIELD(self->error_register, 7U, 1U, 1U);
    U8_SET_FIELD(self->error_register, 3U, 1U, 1U);
    _canopen_slave_error_behavior_apply(
        self, self->communication.communication_error_behavior);
    return 0;
}

/// @brief 发出一帧 SYNC 并应用本地生产者事件。
/// @param self [in,out] 配置了 SYNC 生产者的已初始化从站。
/// @return 成功返回 0，不可用返回 EPERM，发送失败
/// 或 LSS 激活要求总线静默时返回 ENODEV。
static error_t _canopen_slave_sync_emit(canopen_slave_t self)
{
    struct canopen_frame frame;
    uint8_t dlc = self->communication.sync_overflow == 0U ? 0U : 1U;
    uint8_t previous_counter = self->sync_counter;
    bool counter_wrapped = false;

    if (self->nmt_state == CANOPEN_NMT_STATE_INITIALIZING ||
        self->nmt_state == CANOPEN_NMT_STATE_STOPPED)
    {
        return EPERM;
    }
    if ((self->communication.sync_cob_id & CANOPEN_SYNC_FLAG_PRODUCER) == 0U)
    {
        return EPERM;
    }
#if CANOPEN_ENABLE_305
    if (self->lss.pending_baud)
    {
        return ENODEV;
    }
#endif
    _canopen_frame_init(&frame, self->communication.sync_cob_id, dlc, 0U);
    if (dlc == 1U)
    {
        self->sync_counter++;
        if (self->sync_counter == 0U ||
            self->sync_counter > self->communication.sync_overflow)
        {
            self->sync_counter = 1U;
        }
        counter_wrapped = previous_counter > self->sync_counter;
        frame.payload.sync.counter = self->sync_counter;
    }
    /* 在同步对端投递之前先开启接收窗口。由发送钩子
       收到的 RPDO 属于下一次 SYNC，并保持挂起状态。 */
    _canopen_slave_sync_prepare(self, frame.payload.sync.counter);
    if (_canopen_slave_send(self, &frame) != 0)
    {
        self->sync_window_open = false;
        return ENODEV;
    }
    if (self->nmt_state == CANOPEN_NMT_STATE_INITIALIZING ||
        self->nmt_state == CANOPEN_NMT_STATE_STOPPED)
    {
        return 0;
    }
    /* dlc==0 的 SYNC：计数器为 0（该帧已由 _canopen_frame_init 清零）。 */
    _canopen_slave_sync_process(self, frame.payload.sync.counter,
                                counter_wrapped);
    return 0;
}

error_t canopen_slave_sync_send(canopen_slave_t self)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    if (!self->initialized)
    {
        return ENODEV;
    }
    return _canopen_slave_sync_emit(self);
}

error_t canopen_slave_time_send(canopen_slave_t self,
                                uint64_t timestamp_ms)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    struct canopen_frame frame;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (self->nmt_state == CANOPEN_NMT_STATE_INITIALIZING ||
        self->nmt_state == CANOPEN_NMT_STATE_STOPPED)
    {
        return EPERM;
    }
    if ((self->communication.time_cob_id & CANOPEN_TIME_FLAG_PRODUCER) == 0U)
    {
        return EPERM;
    }
    _canopen_frame_init(&frame, self->communication.time_cob_id, 6U, 0U);
    if (!_canopen_time_encode(&frame.payload, timestamp_ms))
    {
        return EINVAL;
    }
    self->time_of_day_ms = timestamp_ms;
    return _canopen_slave_send(self, &frame);
}

error_t canopen_slave_emcy_report(canopen_slave_t self,
                                  const struct canopen_emcy *emcy)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(emcy != NULL, EINVAL);

    error_t error;

    if (!self->initialized)
    {
        return ENODEV;
    }
    error = _canopen_slave_emcy_submit(self, emcy);
    if (emcy->error_code == 0U)
    {
        return error;
    }
    if (U8_GET_FIELD(emcy->error_register, 3U, 1U) != 0U)
    {
        _canopen_slave_error_behavior_apply(
            self, self->communication.communication_error_behavior);
    }
    if (U8_GET_FIELD(emcy->error_register, 2U, 1U) != 0U ||
        U8_GET_FIELD(emcy->error_register, 0U, 1U) != 0U)
    {
        _canopen_slave_error_behavior_apply(
            self, self->communication.device_error_behavior);
    }
    return error;
}

error_t canopen_slave_emcy_reset(canopen_slave_t self)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    struct canopen_emcy emcy = {0};

    if (!self->initialized)
    {
        return ENODEV;
    }
    return canopen_slave_emcy_report(self, &emcy);
}

/// @brief 推进一个从站侧远端节点监控。
static void _canopen_slave_remote_poll(canopen_slave_t self,
                                       struct canopen_remote_node *node,
                                       uint32_t elapsed_ms)
{
    bool was_alive = node->public_state.alive;

    node->elapsed_ms = _canopen_elapsed_add(node->elapsed_ms, elapsed_ms);
    if (node->elapsed_ms >= node->timeout_ms)
    {
        node->public_state.alive = false;
    }
    if (was_alive != node->public_state.alive)
    {
        if (!node->public_state.alive)
        {
            _canopen_slave_protocol_error(self,
                                          CANOPEN_EMCY_ERROR_HEARTBEAT);
        }
        _canopen_slave_node_notify(self, node);
    }
}

/// @brief 从一个从站消费者发送节点保护 RTR 请求。
static void _canopen_slave_guarding_poll(canopen_slave_t self,
                                         struct canopen_remote_node *node,
                                         uint32_t elapsed_ms)
{
    _canopen_slave_remote_poll(self, node, elapsed_ms);
    node->guard_request_elapsed_ms = _canopen_elapsed_add(
        node->guard_request_elapsed_ms, elapsed_ms);
    if (node->guard_request_elapsed_ms < node->guard_time_ms)
    {
        return;
    }
    node->guard_request_elapsed_ms %= node->guard_time_ms;
    {
        struct canopen_frame frame;
        _canopen_frame_init(
            &frame, CANOPEN_COB_ID_HEARTBEAT_BASE +
                        node->public_state.node_id,
            0U, 1U);
        node->guarding_request_pending = true;
        (void)_canopen_slave_send(self, &frame);
    }
}

error_t canopen_slave_poll(canopen_slave_t self, uint32_t elapsed_us)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    uint32_t elapsed_ms;
    uint32_t elapsed_100us;
    uint16_t sdo_count;

    if (!self->initialized)
    {
        return ENODEV;
    }
#if CANOPEN_ENABLE_305
    /* 该区间归波特率切换所有。即使切换在此刻完成，
       也不得把其耗时计入刚刚恢复的通信。 */
    if (self->lss.pending_baud)
    {
#if CANOPEN_ENABLE_304
        /* 总线静默不得暂停安全监督。待发送的 SRDO
           帧仅在正常通信恢复之后才被排空。 */
        _canopen_safety_poll(&self->safety, elapsed_us);
#endif
        _canopen_lss_slave_poll(&self->lss, elapsed_us);
        return 0;
    }
#endif
    elapsed_ms = elapsed_us / 1000U;
    self->elapsed_ms_remainder_us = (uint16_t)(
        self->elapsed_ms_remainder_us + elapsed_us % 1000U);
    if (self->elapsed_ms_remainder_us >= 1000U)
    {
        self->elapsed_ms_remainder_us -= 1000U;
        elapsed_ms++;
    }
    elapsed_100us = elapsed_us / 100U;
    self->elapsed_100us_remainder_us = (uint8_t)(
        self->elapsed_100us_remainder_us + elapsed_us % 100U);
    if (self->elapsed_100us_remainder_us >= 100U)
    {
        self->elapsed_100us_remainder_us -= 100U;
        elapsed_100us++;
    }
    self->high_resolution_timestamp_us += elapsed_us;
    self->emcy_inhibit_elapsed_100us = _canopen_elapsed_add(
        self->emcy_inhibit_elapsed_100us, elapsed_100us);
    /* 在任何回调或新的 SYNC 能够开启另一个窗口之前，
       先让已有窗口过期。新窗口从实际发送时刻开始。 */
    if (self->sync_window_open &&
        self->communication.sync_window_us > 0U)
    {
        self->sync_window_elapsed_us = _canopen_elapsed_add(
            self->sync_window_elapsed_us, elapsed_us);
        if (self->sync_window_elapsed_us >=
            self->communication.sync_window_us)
        {
            bool missed_tpdo = false;

            self->sync_window_open = false;
            for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
            {
                struct canopen_pdo_channel *pdo = &self->tpdos[index];

                if (pdo->sync_window_pending)
                {
                    if (pdo->config.transmission_type == 0U)
                    {
                        pdo->event_pending = false;
                    }
                    pdo->sync_window_pending = false;
                    missed_tpdo = true;
                }
            }
            if (missed_tpdo)
            {
                _canopen_slave_protocol_error(self,
                                              CANOPEN_EMCY_ERROR_PROTOCOL);
            }
        }
    }
#if CANOPEN_ENABLE_304
    _canopen_safety_poll(&self->safety, elapsed_us);
#endif
    if (self->bootup_pending)
    {
        self->bootup_pending = false;
        self->nmt_state = CANOPEN_NMT_STATE_PRE_OP;
        if (_canopen_slave_heartbeat_send(self, true) == 0)
        {
            if (self->nmt_state == CANOPEN_NMT_STATE_PRE_OP &&
                self->config.on_nmt != NULL)
            {
                self->config.on_nmt(self, CANOPEN_NMT_STATE_PRE_OP);
            }
        }
        else
        {
            self->nmt_state = CANOPEN_NMT_STATE_INITIALIZING;
            self->bootup_pending = true;
        }
    }
    else if (self->communication.heartbeat_producer_ms > 0U)
    {
        self->heartbeat_elapsed_ms = _canopen_elapsed_add(
            self->heartbeat_elapsed_ms, elapsed_ms);
        if (self->heartbeat_elapsed_ms >=
            self->communication.heartbeat_producer_ms)
        {
            self->heartbeat_elapsed_ms = 0U;
            (void)_canopen_slave_heartbeat_send(self, false);
        }
    }
    _canopen_slave_emcy_flush(self);
    if (self->life_guard_active &&
        self->communication.guard_time_ms > 0U &&
        self->communication.life_time_factor > 0U)
    {
        uint32_t lifetime = (uint32_t)self->communication.guard_time_ms *
                            self->communication.life_time_factor;
        self->life_guard_elapsed_ms = _canopen_elapsed_add(
            self->life_guard_elapsed_ms, elapsed_ms);
        if (self->life_guard_elapsed_ms >= lifetime &&
            !self->life_guard_error)
        {
            self->life_guard_error = true;
            _canopen_slave_protocol_error(self,
                                          CANOPEN_EMCY_ERROR_HEARTBEAT);
        }
    }
    sdo_count = self->config.sdo_server_count == 0U
                    ? 1U
                    : self->config.sdo_server_count;
    for (uint16_t index = 0U; index < sdo_count; index++)
    {
        struct canopen_sdo_server *server = &self->sdo_servers[index];
        if (!server->active)
        {
            continue;
        }
        server->timeout_count = _canopen_elapsed_add(server->timeout_count,
                                                     elapsed_ms);
        if (server->timeout_count >= CANOPEN_SDO_TIMEOUT_MS)
        {
            _canopen_sdo_server_abort(self, server, server->index,
                                      server->subindex,
                                      CANOPEN_ABORT_SDO_TIMEOUT);
        }
    }
    for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
    {
        struct canopen_pdo_channel *pdo = &self->tpdos[index];
        pdo->inhibit_elapsed_100us = _canopen_elapsed_add(
            pdo->inhibit_elapsed_100us, elapsed_100us);
        pdo->event_elapsed_ms = _canopen_elapsed_add(pdo->event_elapsed_ms,
                                                     elapsed_ms);
        if (self->nmt_state == CANOPEN_NMT_STATE_OPERATIONAL &&
            pdo->config.event_timer_ms > 0U &&
            pdo->event_elapsed_ms >= pdo->config.event_timer_ms &&
            pdo->config.transmission_type >= 254U)
        {
            (void)_canopen_slave_tpdo_send(self, pdo, index + 1U);
        }
    }
    if (self->communication.sync_cycle_us > 0U)
    {
        const uint32_t cycle_us = self->communication.sync_cycle_us;

        /* 保留周期余量，同时避免加法饱和溢出。 */
        if (self->sync_elapsed_us >= cycle_us)
        {
            self->sync_elapsed_us %= cycle_us;
        }
        if (elapsed_us >= cycle_us - self->sync_elapsed_us)
        {
            const uint32_t to_boundary = cycle_us - self->sync_elapsed_us;
            const uint32_t after_boundary = elapsed_us - to_boundary;

            self->sync_elapsed_us = after_boundary % cycle_us;
            (void)_canopen_slave_sync_emit(self);
        }
        else
        {
            self->sync_elapsed_us += elapsed_us;
        }
    }
    for (uint8_t index = 0U; index < self->config.heartbeat_consumer_count;
         index++)
    {
        if (!self->heartbeat_nodes[index].configured)
        {
            continue;
        }
        _canopen_slave_remote_poll(self, &self->heartbeat_nodes[index],
                                   elapsed_ms);
    }
    for (uint8_t index = 0U; index < self->config.guarding_consumer_count;
         index++)
    {
        _canopen_slave_guarding_poll(self, &self->guarding_nodes[index],
                                      elapsed_ms);
    }
#if CANOPEN_ENABLE_304
    /* 将到期的 SRDO 帧对作为独立帧排空，保留普通 CAN
       帧，避免在发送钩子中覆盖心跳或 SYNC。 */
    for (uint8_t index = 0U; index < 2U &&
         (self->safety.tx_pending_1 || self->safety.tx_pending_2); index++)
    {
        struct canopen_frame safety_frame;

        _canopen_safety_send(&self->safety, &safety_frame);
        (void)_canopen_slave_send(self, &safety_frame);
    }
#endif
    return 0;
}
