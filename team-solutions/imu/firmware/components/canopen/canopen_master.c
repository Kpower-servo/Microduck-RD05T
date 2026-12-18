/// @file  canopen_master.c
/// @brief 经典 CANopen CiA-301 管理器实现。
#include "canopen_master.h"
#include "canopen.h"

#include "../base/base.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static error_t _canopen_master_send(canopen_master_t self,
                                    const struct canopen_frame *frame)
{
    if (!_canopen_frame_envelope_valid(frame))
    {
        return EINVAL;
    }
    self->config.on_send(self, frame);
    return 0;
}

/// @brief 校验一个 SDO 客户端通道配置。
static bool _canopen_sdo_client_config_valid(
    const struct canopen_sdo_client_config *config)
{
    uint32_t request_cob_id;
    uint32_t response_cob_id;
    bool default_pair;

    if (config->server_node_id < 1U || config->server_node_id > 127U)
    {
        return false;
    }
    request_cob_id = config->request_cob_id & ~CANOPEN_COB_FLAG_INVALID;
    response_cob_id = config->response_cob_id & ~CANOPEN_COB_FLAG_INVALID;
    default_pair =
        request_cob_id == CANOPEN_COB_ID_SDO_RX_BASE + config->server_node_id &&
        response_cob_id == CANOPEN_COB_ID_SDO_TX_BASE + config->server_node_id;
    if (default_pair)
    {
        return true;
    }
    return _canopen_sdo_cob_id_valid(config->request_cob_id) &&
           _canopen_sdo_cob_id_valid(config->response_cob_id) &&
           config->request_cob_id != config->response_cob_id;
}

/// @brief 校验完整的对外管理器配置。
static bool _canopen_master_config_valid(
    const struct canopen_master_config *config)
{
    if (config == NULL || config->on_send == NULL ||
        config->sdo_client_count > CANOPEN_MASTER_SDO_CLIENT_MAX ||
        config->rpdo_count > CANOPEN_MASTER_RPDO_MAX ||
        config->tpdo_count > CANOPEN_MASTER_TPDO_MAX ||
        config->heartbeat_consumer_count > CANOPEN_HEARTBEAT_CONSUMER_MAX ||
        config->guarding_consumer_count > CANOPEN_GUARDING_CONSUMER_MAX ||
        config->emcy_consumer_count > CANOPEN_EMCY_CONSUMER_MAX ||
        config->sync_overflow == 1U || config->sync_overflow > 240U)
    {
        return false;
    }
    if ((config->sdo_client_count > 0U && config->sdo_clients == NULL) ||
        (config->sdo_client_count > 0U &&
         config->on_sdo_complete == NULL) ||
        (config->rpdo_count > 0U && config->rpdos == NULL) ||
        (config->tpdo_count > 0U && config->tpdos == NULL) ||
        ((config->rpdo_count > 0U || config->tpdo_count > 0U) &&
         config->on_pdo == NULL) ||
        (config->heartbeat_consumer_count > 0U &&
         config->heartbeat_consumers == NULL) ||
        (config->guarding_consumer_count > 0U &&
         config->guarding_consumers == NULL) ||
        (config->emcy_consumer_count > 0U &&
         config->emcy_consumers == NULL) ||
        !_canopen_cob_id_valid(config->sync_cob_id, false) ||
        !_canopen_cob_id_valid(config->time_cob_id, true) ||
        (config->sync_cycle_us > 0U &&
         (config->sync_cob_id & CANOPEN_SYNC_FLAG_PRODUCER) == 0U) ||
        (config->sync_cycle_us > 0U &&
         config->sync_window_us > config->sync_cycle_us))
    {
        return false;
    }
    for (uint16_t index = 0U; index < config->sdo_client_count; index++)
    {
        if (!_canopen_sdo_client_config_valid(&config->sdo_clients[index]))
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

/// @brief 按 node-ID 查找一个管理器心跳或 guarding 消费者。
static struct canopen_remote_node *_canopen_master_remote_find(
    canopen_master_t self, uint8_t node_id)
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

/// @brief 通知一个发生变化的管理器侧远端节点状态。
static void _canopen_master_node_notify(canopen_master_t self,
                                        struct canopen_remote_node *node)
{
    if (self->config.on_node_state != NULL)
    {
        self->config.on_node_state(self, &node->public_state);
    }
}

/// @brief 配置管理器侧的心跳与 guarding 消费者。
static void _canopen_master_remote_init(canopen_master_t self)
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

/// @brief 配置管理器的 SDO 与 PDO 通道状态。
static void _canopen_master_channels_init(canopen_master_t self)
{
    for (uint16_t index = 0U; index < self->config.sdo_client_count; index++)
    {
        self->sdo_clients[index].config = self->config.sdo_clients[index];
    }
    for (uint16_t index = 0U; index < self->config.rpdo_count; index++)
    {
        self->rpdos[index].config = self->config.rpdos[index];
        self->rpdos[index].active = true;
    }
    for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
    {
        self->tpdos[index].config = self->config.tpdos[index];
        self->tpdos[index].active = true;
    }
}

error_t canopen_master_init(canopen_master_t self,
                            const struct canopen_master_config *config)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(config != NULL, EINVAL);

    if (!_canopen_master_config_valid(config))
    {
        return EINVAL;
    }

    (void)memset(self, 0, sizeof(*self));
    self->config = *config;
    self->initialized = true;
    _canopen_master_channels_init(self);
    _canopen_master_remote_init(self);
    return 0;
}

canopen_master_t canopen_master_create(
    const struct canopen_master_config *config)
{
    CANOPEN_ASSERT(config != NULL, NULL);

    canopen_master_t self;

    self = (canopen_master_t)malloc(sizeof(*self));
    if (self == NULL)
    {
        return NULL;
    }
    if (canopen_master_init(self, config) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

error_t canopen_master_delete(canopen_master_t *self)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(*self != NULL, EINVAL);

    free(*self);
    *self = NULL;
    return 0;
}

bool canopen_master_node_state_get(canopen_master_t self, uint8_t node_id,
                                   struct canopen_remote_node_state *state)
{
    struct canopen_remote_node *node;

    if (self == NULL || state == NULL || !self->initialized)
    {
        return false;
    }
    node = _canopen_master_remote_find(self, node_id);
    if (node == NULL)
    {
        return false;
    }
    *state = node->public_state;
    return true;
}

/// @brief 清除一个 SDO 客户端事务，同时保留其通道。
static void _canopen_sdo_client_reset(struct canopen_sdo_client *client)
{
    (void)memset(&client->state, 0,
                 sizeof(*client) - offsetof(struct canopen_sdo_client, state));
}

/// @brief 在已配置通道上发送一个 SDO 客户端请求。
static error_t _canopen_sdo_client_send(canopen_master_t self,
                                        struct canopen_sdo_client *client,
                                        const union canopen_payload *payload)
{
    struct canopen_frame frame;

    _canopen_frame_init(&frame, client->config.request_cob_id,
                        CANOPEN_CAN_DATA_SIZE, 0U);
    frame.payload = *payload;
    return _canopen_master_send(self, &frame);
}

/// @brief 在释放槽位之后完成一个 SDO 客户端事务。
static void _canopen_sdo_client_complete(canopen_master_t self,
                                         struct canopen_sdo_client *client,
                                         uint8_t channel, error_t error,
                                         canopen_abort_code_t abort_code)
{
    struct canopen_sdo_result result = {
        .channel = channel,
        .node_id = client->config.server_node_id,
        .index = client->index,
        .subindex = client->subindex,
        .direction = client->direction,
        .mode = client->mode,
        .data = client->data,
        .transferred = client->transferred,
        .error = error,
        .abort_code = abort_code};

    _canopen_sdo_client_reset(client);
    if (self->config.on_sdo_complete != NULL)
    {
        self->config.on_sdo_complete(self, &result);
    }
}

/// @brief 发出一个 SDO 客户端中止请求。
static void _canopen_sdo_client_abort_send(
    canopen_master_t self, struct canopen_sdo_client *client,
    canopen_abort_code_t code)
{
    union canopen_payload payload = {0};
    uint32_t abort_le = CPU_TO_LE32((uint32_t)code);

    U8_SET_FIELD(payload.sdo.command, 0U, 3U, CANOPEN_SDO_CCS_ABORT);
    payload.sdo.index_le = CPU_TO_LE16(client->index);
    payload.sdo.subindex = client->subindex;
    (void)memcpy(payload.sdo.data, &abort_le, sizeof(abort_le));
    (void)_canopen_sdo_client_send(self, client, &payload);
}

/// @brief 发送下一个分段式 SDO 上传请求。
static void _canopen_sdo_client_upload_segment_request(
    canopen_master_t self, struct canopen_sdo_client *client)
{
    union canopen_payload payload = {0};

    U8_SET_FIELD(payload.sdo_segment.command, 0U, 3U,
                 CANOPEN_SDO_CCS_UPLOAD_SEGMENT);
    U8_SET_FIELD(payload.sdo_segment.command, 3U, 1U, client->toggle);
    (void)_canopen_sdo_client_send(self, client, &payload);
}

/// @brief 发送下一个分段式 SDO 下载数据帧。
static void _canopen_sdo_client_download_segment_send(
    canopen_master_t self, struct canopen_sdo_client *client)
{
    union canopen_payload payload = {0};
    uint32_t remaining = client->total_size - client->transferred;
    uint32_t length = remaining < 7U ? remaining : 7U;
    bool last = length == remaining;

    U8_SET_FIELD(payload.sdo_segment.command, 0U, 3U,
                 CANOPEN_SDO_CCS_DOWNLOAD_SEGMENT);
    U8_SET_FIELD(payload.sdo_segment.command, 3U, 1U, client->toggle);
    U8_SET_FIELD(payload.sdo_segment.command, 4U, 3U,
                 7U - (uint8_t)length);
    U8_SET_FIELD(payload.sdo_segment.command, 7U, 1U, last ? 1U : 0U);
    if (length > 0U)
    {
        (void)memcpy(payload.sdo_segment.data,
                     &((const uint8_t *)client->data)[client->transferred],
                     length);
    }
    client->last_segment_length = (uint8_t)length;
    client->transferred += length;
    (void)_canopen_sdo_client_send(self, client, &payload);
}

/// @brief 从调用方拥有的数据发送一个块下载窗口。
static void _canopen_sdo_client_block_download_window(
    canopen_master_t self, struct canopen_sdo_client *client)
{
    uint32_t window_start;
    uint32_t window;

    if (!client->block_retransmit)
    {
        client->block_start_offset = client->transferred;
        client->sequence = 0U;
    }
    else
    {
        client->block_retransmit = false;
        client->sequence = client->acknowledged_sequence;
    }
    client->block_window++;
    window_start = client->block_start_offset;
    window = client->block_window;
    if (client->total_size == 0U)
    {
        union canopen_payload payload = {0};
        client->sequence = 1U;
        client->last_segment_length = 0U;
        client->state = CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END;
        U8_SET_FIELD(payload.bytes[0], 1U, 7U, client->sequence);
        U8_SET_FIELD(payload.bytes[0], 0U, 1U, 1U);
        (void)_canopen_sdo_client_send(self, client, &payload);
        return;
    }
    while (client->sequence < client->block_size &&
           client->transferred < client->total_size)
    {
        union canopen_payload payload = {0};
        uint32_t remaining = client->total_size - client->transferred;
        uint32_t length = remaining < 7U ? remaining : 7U;
        bool last = length == remaining;
        bool window_complete;

        client->sequence++;
        U8_SET_FIELD(payload.bytes[0], 1U, 7U, client->sequence);
        U8_SET_FIELD(payload.bytes[0], 0U, 1U, last ? 1U : 0U);
        (void)memcpy(&payload.bytes[1],
                     &((const uint8_t *)client->data)[client->transferred],
                     length);
        if (client->crc_enabled)
        {
            client->crc = _canopen_crc16(
                client->crc,
                &((const uint8_t *)client->data)[client->transferred],
                length);
        }
        client->last_segment_length = (uint8_t)length;
        client->transferred += length;
        window_complete = client->sequence == client->block_size || last;
        client->state = last ? CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END
                             : CANOPEN_SDO_STATE_DOWNLOAD_BLOCK;
        (void)_canopen_sdo_client_send(self, client, &payload);
        if (client->block_window != window ||
            client->block_start_offset != window_start || !client->active)
        {
            return;
        }
        if (window_complete)
        {
            return;
        }
    }
}

/// @brief 发送一个块下载结束请求。
static void _canopen_sdo_client_block_download_end_send(
    canopen_master_t self, struct canopen_sdo_client *client)
{
    union canopen_payload payload = {0};
    uint8_t unused = 7U - client->last_segment_length;
    uint16_t crc_le = CPU_TO_LE16(client->crc);

    U8_SET_FIELD(payload.bytes[0], 0U, 3U,
                 CANOPEN_SDO_CCS_BLOCK_DOWNLOAD);
    U8_SET_FIELD(payload.bytes[0], 3U, 3U, unused);
    U8_SET_FIELD(payload.bytes[0], 7U, 1U, 1U);
    (void)memcpy(&payload.bytes[1], &crc_le, sizeof(crc_le));
    (void)_canopen_sdo_client_send(self, client, &payload);
}

/// @brief 启动一个已配置的 SDO 客户端传输。
static error_t _canopen_master_sdo_start(
    canopen_master_t self, const struct canopen_sdo_transfer *transfer,
    canopen_sdo_direction_t direction)
{
    struct canopen_sdo_client *client;
    union canopen_payload payload = {0};
    uint32_t size_le;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (transfer->channel >= self->config.sdo_client_count ||
        (transfer->data == NULL && transfer->size > 0U) ||
        transfer->mode > CANOPEN_SDO_MODE_BLOCK ||
        (transfer->protocol_switch_threshold > 0U &&
         (direction != CANOPEN_SDO_UPLOAD ||
          transfer->mode != CANOPEN_SDO_MODE_BLOCK)))
    {
        return EINVAL;
    }
    client = &self->sdo_clients[transfer->channel];
    if ((client->config.request_cob_id & CANOPEN_COB_FLAG_INVALID) != 0U ||
        (client->config.response_cob_id & CANOPEN_COB_FLAG_INVALID) != 0U)
    {
        return ENODEV;
    }
    if (client->active)
    {
        return EBUSY;
    }
    client->state = direction == CANOPEN_SDO_UPLOAD
                        ? CANOPEN_SDO_STATE_UPLOAD_INIT
                        : CANOPEN_SDO_STATE_DOWNLOAD_INIT;
    client->direction = direction;
    client->mode = transfer->mode;
    client->index = transfer->index;
    client->subindex = transfer->subindex;
    client->data = transfer->data;
    client->capacity = transfer->size;
    client->total_size = transfer->size;
    client->timeout_ms = transfer->timeout_ms == 0U
                             ? CANOPEN_SDO_TIMEOUT_MS
                             : transfer->timeout_ms;
    client->crc_enabled = transfer->crc_enabled;
    client->active = true;

    payload.sdo.index_le = CPU_TO_LE16(transfer->index);
    payload.sdo.subindex = transfer->subindex;
    if (direction == CANOPEN_SDO_UPLOAD)
    {
        if (transfer->mode == CANOPEN_SDO_MODE_BLOCK)
        {
            U8_SET_FIELD(payload.sdo.command, 0U, 3U,
                         CANOPEN_SDO_CCS_BLOCK_UPLOAD);
            U8_SET_FIELD(payload.sdo.command, 5U, 1U,
                         transfer->crc_enabled ? 1U : 0U);
            payload.sdo.data[0] = CANOPEN_SDO_BLOCK_SIZE_MAX;
            payload.sdo.data[1] = transfer->protocol_switch_threshold;
            client->block_size = CANOPEN_SDO_BLOCK_SIZE_MAX;
            client->mode = CANOPEN_SDO_MODE_BLOCK;
        }
        else
        {
            U8_SET_FIELD(payload.sdo.command, 0U, 3U,
                         CANOPEN_SDO_CCS_UPLOAD_INIT);
        }
    }
    else if ((transfer->mode == CANOPEN_SDO_MODE_AUTO ||
              transfer->mode == CANOPEN_SDO_MODE_EXPEDITED) &&
             transfer->size <= 4U)
    {
        U8_SET_FIELD(payload.sdo.command, 0U, 3U,
                     CANOPEN_SDO_CCS_DOWNLOAD_INIT);
        U8_SET_FIELD(payload.sdo.command, 4U, 2U,
                     4U - (uint8_t)transfer->size);
        U8_SET_FIELD(payload.sdo.command, 6U, 1U, 1U);
        U8_SET_FIELD(payload.sdo.command, 7U, 1U, 1U);
        if (transfer->size > 0U)
        {
            (void)memcpy(payload.sdo.data, transfer->data, transfer->size);
        }
        client->mode = CANOPEN_SDO_MODE_EXPEDITED;
    }
    else if (transfer->mode == CANOPEN_SDO_MODE_BLOCK)
    {
        U8_SET_FIELD(payload.sdo.command, 0U, 3U,
                     CANOPEN_SDO_CCS_BLOCK_DOWNLOAD);
        U8_SET_FIELD(payload.sdo.command, 5U, 1U,
                     transfer->crc_enabled ? 1U : 0U);
        U8_SET_FIELD(payload.sdo.command, 6U, 1U, 1U);
        size_le = CPU_TO_LE32(transfer->size);
        (void)memcpy(payload.sdo.data, &size_le, sizeof(size_le));
        client->mode = CANOPEN_SDO_MODE_BLOCK;
    }
    else
    {
        U8_SET_FIELD(payload.sdo.command, 0U, 3U,
                     CANOPEN_SDO_CCS_DOWNLOAD_INIT);
        U8_SET_FIELD(payload.sdo.command, 7U, 1U, 1U);
        size_le = CPU_TO_LE32(transfer->size);
        (void)memcpy(payload.sdo.data, &size_le, sizeof(size_le));
        client->mode = CANOPEN_SDO_MODE_SEGMENTED;
    }
    return _canopen_sdo_client_send(self, client, &payload);
}

error_t canopen_master_sdo_upload(
    canopen_master_t self, const struct canopen_sdo_transfer *transfer)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(transfer != NULL, EINVAL);

    return _canopen_master_sdo_start(self, transfer, CANOPEN_SDO_UPLOAD);
}

error_t canopen_master_sdo_download(
    canopen_master_t self, const struct canopen_sdo_transfer *transfer)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(transfer != NULL, EINVAL);

    return _canopen_master_sdo_start(self, transfer, CANOPEN_SDO_DOWNLOAD);
}

error_t canopen_master_sdo_abort(canopen_master_t self, uint8_t channel,
                                 canopen_abort_code_t code)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    struct canopen_sdo_client *client;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (channel >= self->config.sdo_client_count ||
        code == CANOPEN_ABORT_NONE)
    {
        return EINVAL;
    }
    client = &self->sdo_clients[channel];
    if (!client->active)
    {
        return ENOENT;
    }
    _canopen_sdo_client_abort_send(self, client, code);
    _canopen_sdo_client_complete(self, client, channel, EINVAL, code);
    return 0;
}

/// @brief 将一个 SDO 响应的标识与其事务进行校验。
static bool _canopen_sdo_client_identity_valid(
    const struct canopen_sdo_client *client,
    const union canopen_payload *payload)
{
    return LE16_TO_CPU(payload->sdo.index_le) == client->index &&
           payload->sdo.subindex == client->subindex;
}

/// @brief 处理一个普通 SDO upload-init 响应。
static void _canopen_sdo_client_upload_init_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    bool expedited = CANOPEN_SDO_EXPEDITED(payload->sdo.command) != 0U;
    bool size_indicated =
        CANOPEN_SDO_SIZE_INDICATED(payload->sdo.command) != 0U;

    if (!_canopen_sdo_client_identity_valid(client, payload))
    {
        return;
    }
    if (expedited)
    {
        uint8_t unused = CANOPEN_SDO_INIT_UNUSED(payload->sdo.command);
        uint32_t length = size_indicated ? 4U - unused : 4U;
        if (!size_indicated && unused != 0U)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_INVALID_COMMAND);
            _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                         CANOPEN_ABORT_INVALID_COMMAND);
            return;
        }
        if (length > client->capacity)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH_LOW);
            _canopen_sdo_client_complete(self, client, channel, ENOBUFS,
                                         CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
        if (length > 0U)
        {
            (void)memcpy(client->data, payload->sdo.data, length);
        }
        client->transferred = length;
        client->mode = CANOPEN_SDO_MODE_EXPEDITED;
        _canopen_sdo_client_complete(self, client, channel, 0,
                                     CANOPEN_ABORT_NONE);
        return;
    }
    if (CANOPEN_SDO_INIT_UNUSED(payload->sdo.command) != 0U)
    {
        _canopen_sdo_client_abort_send(self, client,
                                       CANOPEN_ABORT_INVALID_COMMAND);
        _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                     CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    client->mode = CANOPEN_SDO_MODE_SEGMENTED;
    client->state = CANOPEN_SDO_STATE_UPLOAD_SEGMENT;
    client->size_indicated = size_indicated;
    if (size_indicated)
    {
        uint32_t size_le;
        (void)memcpy(&size_le, payload->sdo.data, sizeof(size_le));
        client->total_size = LE32_TO_CPU(size_le);
        if (client->total_size > client->capacity)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH_LOW);
            _canopen_sdo_client_complete(self, client, channel, ENOBUFS,
                                         CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
    }
    _canopen_sdo_client_upload_segment_request(self, client);
}

/// @brief 处理一个分段式 SDO 上传响应。
static void _canopen_sdo_client_upload_segment_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    uint8_t toggle = CANOPEN_SDO_SEGMENT_TOGGLE(payload->sdo_segment.command);
    uint8_t unused = CANOPEN_SDO_SEGMENT_UNUSED(payload->sdo_segment.command);
    bool last = CANOPEN_SDO_SEGMENT_LAST(payload->sdo_segment.command) != 0U;
    uint32_t length = 7U - unused;

    if (toggle != client->toggle || (!last && unused != 0U))
    {
        canopen_abort_code_t code = toggle != client->toggle
                                        ? CANOPEN_ABORT_TOGGLE_BIT
                                        : CANOPEN_ABORT_INVALID_COMMAND;
        _canopen_sdo_client_abort_send(self, client, code);
        _canopen_sdo_client_complete(self, client, channel, EINVAL, code);
        return;
    }
    if (length > (client->capacity - client->transferred) ||
        (client->size_indicated &&
         length > (client->total_size - client->transferred)))
    {
        _canopen_sdo_client_abort_send(self, client,
                                       CANOPEN_ABORT_LENGTH_LOW);
        _canopen_sdo_client_complete(self, client, channel, ENOBUFS,
                                     CANOPEN_ABORT_LENGTH_LOW);
        return;
    }
    if (length > 0U)
    {
        (void)memcpy(&((uint8_t *)client->data)[client->transferred],
                     payload->sdo_segment.data, length);
    }
    client->transferred += length;
    client->toggle ^= 1U;
    client->timeout_count = 0U;
    if (last)
    {
        if (client->size_indicated &&
            client->transferred != client->total_size)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH);
            _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                         CANOPEN_ABORT_LENGTH);
            return;
        }
        _canopen_sdo_client_complete(self, client, channel, 0,
                                     CANOPEN_ABORT_NONE);
        return;
    }
    _canopen_sdo_client_upload_segment_request(self, client);
}

/// @brief 处理一个普通 SDO download-init 响应。
static void _canopen_sdo_client_download_init_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    if (!_canopen_sdo_client_identity_valid(client, payload))
    {
        return;
    }
    if (payload->sdo.command != 0x60U)
    {
        _canopen_sdo_client_abort_send(self, client,
                                       CANOPEN_ABORT_INVALID_COMMAND);
        _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                     CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    if (client->mode == CANOPEN_SDO_MODE_EXPEDITED)
    {
        client->transferred = client->total_size;
        _canopen_sdo_client_complete(self, client, channel, 0,
                                     CANOPEN_ABORT_NONE);
        return;
    }
    client->state = CANOPEN_SDO_STATE_DOWNLOAD_SEGMENT;
    client->toggle = 0U;
    client->transferred = 0U;
    _canopen_sdo_client_download_segment_send(self, client);
}

/// @brief 处理一个分段式 SDO 下载确认。
static void _canopen_sdo_client_download_segment_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    uint8_t toggle = CANOPEN_SDO_SEGMENT_TOGGLE(payload->sdo_segment.command);

    if (toggle != client->toggle ||
        U8_GET_FIELD(payload->sdo_segment.command, 4U, 4U) != 0U)
    {
        canopen_abort_code_t code = toggle != client->toggle
                                        ? CANOPEN_ABORT_TOGGLE_BIT
                                        : CANOPEN_ABORT_INVALID_COMMAND;
        _canopen_sdo_client_abort_send(self, client, code);
        _canopen_sdo_client_complete(self, client, channel, EINVAL, code);
        return;
    }
    client->toggle ^= 1U;
    client->timeout_count = 0U;
    if (client->transferred == client->total_size)
    {
        _canopen_sdo_client_complete(self, client, channel, 0,
                                     CANOPEN_ABORT_NONE);
        return;
    }
    _canopen_sdo_client_download_segment_send(self, client);
}

/// @brief 处理一个块下载控制响应。
static void _canopen_sdo_client_block_download_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    uint8_t subcommand = CANOPEN_SDO_BLOCK_SUBCOMMAND(payload->bytes[0]);

    if (client->state == CANOPEN_SDO_STATE_DOWNLOAD_INIT &&
        subcommand == CANOPEN_SDO_BLOCK_SUB_INIT)
    {
        if (!_canopen_sdo_client_identity_valid(client, payload))
        {
            return;
        }
        if (U8_GET_FIELD(payload->bytes[0], 3U, 2U) != 0U ||
            payload->sdo.data[0] == 0U ||
            payload->sdo.data[0] > CANOPEN_SDO_BLOCK_SIZE_MAX)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_INVALID_COMMAND);
            _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                         CANOPEN_ABORT_INVALID_COMMAND);
            return;
        }
        client->block_size = payload->sdo.data[0];
        client->state = CANOPEN_SDO_STATE_DOWNLOAD_BLOCK;
        client->transferred = 0U;
        _canopen_sdo_client_block_download_window(self, client);
        return;
    }
    if ((client->state == CANOPEN_SDO_STATE_DOWNLOAD_BLOCK ||
         client->state == CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END) &&
        subcommand == CANOPEN_SDO_BLOCK_SUB_RESPONSE)
    {
        uint8_t acknowledged = payload->bytes[1];
        uint8_t next_block_size = payload->bytes[2];
        bool last_window =
            client->state == CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END;

        if (acknowledged > client->sequence || next_block_size == 0U ||
            next_block_size > CANOPEN_SDO_BLOCK_SIZE_MAX)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_INVALID_SEQUENCE);
            _canopen_sdo_client_complete(
                self, client, channel, EINVAL,
                CANOPEN_ABORT_INVALID_SEQUENCE);
            return;
        }
        if (acknowledged < client->sequence)
        {
            client->transferred = client->block_start_offset +
                                  (uint32_t)acknowledged * 7U;
            client->crc = client->crc_enabled
                              ? _canopen_crc16(
                                    0U, (const uint8_t *)client->data,
                                    client->transferred)
                              : 0U;
            client->acknowledged_sequence = acknowledged;
            client->block_retransmit = true;
            last_window = false;
        }
        client->block_size = next_block_size;
        client->timeout_count = 0U;
        if (last_window)
        {
            _canopen_sdo_client_block_download_end_send(self, client);
            return;
        }
        _canopen_sdo_client_block_download_window(self, client);
        return;
    }
    if (client->state == CANOPEN_SDO_STATE_DOWNLOAD_BLOCK_END &&
        subcommand == CANOPEN_SDO_BLOCK_SUB_END)
    {
        _canopen_sdo_client_complete(self, client, channel, 0,
                                     CANOPEN_ABORT_NONE);
        return;
    }
}

/// @brief 处理一个块上传启动响应。
static void _canopen_sdo_client_block_upload_init_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    union canopen_payload start = {0};

    if (!_canopen_sdo_client_identity_valid(client, payload))
    {
        return;
    }
    if (U8_GET_FIELD(payload->sdo.command, 3U, 2U) != 0U ||
        U8_GET_FIELD(payload->sdo.command, 7U, 1U) != 0U)
    {
        _canopen_sdo_client_abort_send(self, client,
                                       CANOPEN_ABORT_INVALID_COMMAND);
        _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                     CANOPEN_ABORT_INVALID_COMMAND);
        return;
    }
    client->crc_enabled = CANOPEN_SDO_BLOCK_CRC(payload->sdo.command) != 0U;
    client->size_indicated =
        CANOPEN_SDO_BLOCK_SIZE(payload->sdo.command) != 0U;
    if (client->size_indicated)
    {
        uint32_t size_le;
        (void)memcpy(&size_le, payload->sdo.data, sizeof(size_le));
        client->total_size = LE32_TO_CPU(size_le);
        if (client->total_size > client->capacity)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH_LOW);
            _canopen_sdo_client_complete(self, client, channel, ENOBUFS,
                                         CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
    }
    client->state = CANOPEN_SDO_STATE_UPLOAD_BLOCK;
    client->sequence = 0U;
    U8_SET_FIELD(start.bytes[0], 0U, 3U,
                 CANOPEN_SDO_CCS_BLOCK_UPLOAD);
    U8_SET_FIELD(start.bytes[0], 6U, 2U, CANOPEN_SDO_BLOCK_SUB_START);
    (void)_canopen_sdo_client_send(self, client, &start);
}

/// @brief 接收一个块上传数据段。
static void _canopen_sdo_client_block_upload_segment_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    uint8_t sequence = U8_GET_FIELD(payload->bytes[0], 1U, 7U);
    bool last = U8_GET_FIELD(payload->bytes[0], 0U, 1U) != 0U;
    uint32_t length = 7U;

    if (sequence == 0U || sequence > client->block_size)
    {
        _canopen_sdo_client_abort_send(self, client,
                                       CANOPEN_ABORT_INVALID_SEQUENCE);
        _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                     CANOPEN_ABORT_INVALID_SEQUENCE);
        return;
    }
    if (sequence != (uint8_t)(client->sequence + 1U))
    {
        union canopen_payload acknowledge = {0};
        uint8_t acknowledged = client->sequence;
        U8_SET_FIELD(acknowledge.bytes[0], 0U, 3U,
                     CANOPEN_SDO_CCS_BLOCK_UPLOAD);
        U8_SET_FIELD(acknowledge.bytes[0], 6U, 2U,
                     CANOPEN_SDO_BLOCK_SUB_RESPONSE);
        acknowledge.bytes[1] = acknowledged;
        acknowledge.bytes[2] = client->block_size;
        client->timeout_count = 0U;
        (void)_canopen_sdo_client_send(self, client, &acknowledge);
        return;
    }
    if (client->size_indicated)
    {
        uint32_t remaining;
        if (client->transferred > client->total_size)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH);
            _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                         CANOPEN_ABORT_LENGTH);
            return;
        }
        remaining = client->total_size - client->transferred;
        if ((last && remaining > 7U) || (!last && remaining <= 7U))
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH);
            _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                         CANOPEN_ABORT_LENGTH);
            return;
        }
        if (last)
        {
            length = remaining;
        }
    }
    if (!last || client->size_indicated)
    {
        if (length > client->capacity - client->transferred)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH_LOW);
            _canopen_sdo_client_complete(self, client, channel, ENOBUFS,
                                         CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
        if (length > 0U)
        {
            (void)memcpy(&((uint8_t *)client->data)[client->transferred],
                         &payload->bytes[1], length);
        }
        client->transferred += length;
    }
    else
    {
        (void)memcpy(client->buffer, &payload->bytes[1], 7U);
    }
    client->last_segment_length = (uint8_t)length;
    client->sequence = sequence;
    client->timeout_count = 0U;
    if (sequence == client->block_size || last)
    {
        union canopen_payload acknowledge = {0};
        U8_SET_FIELD(acknowledge.bytes[0], 0U, 3U,
                     CANOPEN_SDO_CCS_BLOCK_UPLOAD);
        U8_SET_FIELD(acknowledge.bytes[0], 6U, 2U,
                     CANOPEN_SDO_BLOCK_SUB_RESPONSE);
        acknowledge.bytes[1] = sequence;
        acknowledge.bytes[2] = client->block_size;
        client->sequence = 0U;
        if (last)
        {
            client->state = CANOPEN_SDO_STATE_UPLOAD_BLOCK_END;
        }
        (void)_canopen_sdo_client_send(self, client, &acknowledge);
    }
}

/// @brief 处理一个块上传结束响应。
static void _canopen_sdo_client_block_upload_end_recv(
    canopen_master_t self, struct canopen_sdo_client *client,
    uint8_t channel, const union canopen_payload *payload)
{
    union canopen_payload response = {0};
    uint8_t unused = CANOPEN_SDO_BLOCK_END_UNUSED(payload->bytes[0]);
    uint16_t remote_crc;

    if (client->size_indicated)
    {
        if (unused != 7U - client->last_segment_length ||
            client->transferred != client->total_size)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH);
            _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                         CANOPEN_ABORT_LENGTH);
            return;
        }
    }
    else
    {
        uint32_t length = 7U - unused;
        if (length > client->capacity - client->transferred)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_LENGTH_LOW);
            _canopen_sdo_client_complete(self, client, channel, ENOBUFS,
                                         CANOPEN_ABORT_LENGTH_LOW);
            return;
        }
        if (length > 0U)
        {
            (void)memcpy(&((uint8_t *)client->data)[client->transferred],
                         client->buffer, length);
        }
        client->transferred += length;
    }
    if (client->crc_enabled)
    {
        client->crc = _canopen_crc16(0U, (const uint8_t *)client->data,
                                     client->transferred);
        (void)memcpy(&remote_crc, &payload->bytes[1], sizeof(remote_crc));
        if (LE16_TO_CPU(remote_crc) != client->crc)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_CRC);
            _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                         CANOPEN_ABORT_CRC);
            return;
        }
    }
    U8_SET_FIELD(response.bytes[0], 0U, 3U,
                 CANOPEN_SDO_CCS_BLOCK_UPLOAD);
    U8_SET_FIELD(response.bytes[0], 6U, 2U, CANOPEN_SDO_BLOCK_SUB_END);
    (void)_canopen_sdo_client_send(self, client, &response);
    _canopen_sdo_client_complete(self, client, channel, 0,
                                 CANOPEN_ABORT_NONE);
}

/// @brief 将一个已关联的 SDO 响应路由到其活动的客户端通道。
static void _canopen_sdo_client_recv(canopen_master_t self, uint8_t channel,
                                     const struct canopen_frame *frame)
{
    struct canopen_sdo_client *client = &self->sdo_clients[channel];
    uint8_t command = frame->payload.bytes[0];
    uint8_t command_class = CANOPEN_SDO_COMMAND_CLASS(command);

    if (frame->rtr != 0U || frame->dlc != CANOPEN_CAN_DATA_SIZE ||
        !client->active)
    {
        return;
    }
    if (command == CANOPEN_SDO_ABORT_COMMAND)
    {
        uint32_t abort_le;
        if (!_canopen_sdo_client_identity_valid(client, &frame->payload))
        {
            return;
        }
        (void)memcpy(&abort_le, frame->payload.sdo.data, sizeof(abort_le));
        _canopen_sdo_client_complete(
            self, client, channel, EINVAL,
            (canopen_abort_code_t)LE32_TO_CPU(abort_le));
        return;
    }
    if (client->direction == CANOPEN_SDO_UPLOAD)
    {
        if (client->mode == CANOPEN_SDO_MODE_BLOCK &&
            client->state == CANOPEN_SDO_STATE_UPLOAD_INIT &&
            command_class == CANOPEN_SDO_SCS_BLOCK_UPLOAD)
        {
            _canopen_sdo_client_block_upload_init_recv(
                self, client, channel, &frame->payload);
            return;
        }
        if (client->state == CANOPEN_SDO_STATE_UPLOAD_INIT &&
            command_class == CANOPEN_SDO_SCS_UPLOAD_INIT)
        {
            _canopen_sdo_client_upload_init_recv(self, client, channel,
                                                 &frame->payload);
            return;
        }
        if (client->state == CANOPEN_SDO_STATE_UPLOAD_SEGMENT &&
            command_class == CANOPEN_SDO_SCS_UPLOAD_SEGMENT)
        {
            _canopen_sdo_client_upload_segment_recv(self, client, channel,
                                                    &frame->payload);
            return;
        }
        if (client->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK)
        {
            _canopen_sdo_client_block_upload_segment_recv(
                self, client, channel, &frame->payload);
            return;
        }
        if (client->state == CANOPEN_SDO_STATE_UPLOAD_BLOCK_END &&
            command_class == CANOPEN_SDO_SCS_BLOCK_UPLOAD &&
            CANOPEN_SDO_BLOCK_SUBCOMMAND(command) ==
                CANOPEN_SDO_BLOCK_SUB_END)
        {
            _canopen_sdo_client_block_upload_end_recv(
                self, client, channel, &frame->payload);
            return;
        }
    }
    else
    {
        if (client->mode == CANOPEN_SDO_MODE_BLOCK &&
            command_class == CANOPEN_SDO_SCS_BLOCK_DOWNLOAD)
        {
            _canopen_sdo_client_block_download_recv(
                self, client, channel, &frame->payload);
            return;
        }
        if (client->state == CANOPEN_SDO_STATE_DOWNLOAD_INIT &&
            command_class == CANOPEN_SDO_SCS_DOWNLOAD_INIT)
        {
            _canopen_sdo_client_download_init_recv(self, client, channel,
                                                   &frame->payload);
            return;
        }
        if (client->state == CANOPEN_SDO_STATE_DOWNLOAD_SEGMENT &&
            command_class == CANOPEN_SDO_SCS_DOWNLOAD_SEGMENT)
        {
            _canopen_sdo_client_download_segment_recv(
                self, client, channel, &frame->payload);
            return;
        }
    }
    _canopen_sdo_client_abort_send(self, client,
                                   CANOPEN_ABORT_INVALID_COMMAND);
    _canopen_sdo_client_complete(self, client, channel, EINVAL,
                                 CANOPEN_ABORT_INVALID_COMMAND);
}

/// @brief 通过应用钩子发送一个管理器 RPDO。
static error_t _canopen_master_rpdo_send(canopen_master_t self,
                                         struct canopen_pdo_channel *pdo,
                                         uint16_t pdo_number)
{
    struct canopen_frame frame;
    struct canopen_pdo_message message;
    error_t error;

    if ((pdo->config.cob_id & CANOPEN_COB_FLAG_INVALID) != 0U)
    {
        return ENODEV;
    }
    if (self->config.on_pdo == NULL)
    {
        return ENOENT;
    }
    _canopen_frame_init(&frame, pdo->config.cob_id, 0U, 0U);
    message = (struct canopen_pdo_message){
        .direction = CANOPEN_PDO_PRODUCE,
        .pdo_number = pdo_number,
        .cob_id = pdo->config.cob_id,
        .transmission_type = pdo->config.transmission_type,
        .sync_counter = self->sync_counter,
        .produce = {.data = frame.payload.bytes,
                    .capacity = CANOPEN_CAN_DATA_SIZE,
                    .length = 0U}};
    error = self->config.on_pdo(self, &message);
    if (error != 0)
    {
        return error;
    }
    if (message.produce.length > CANOPEN_CAN_DATA_SIZE)
    {
        return EMSGSIZE;
    }
    frame.dlc = message.produce.length;
    return _canopen_master_send(self, &frame);
}

error_t canopen_master_rpdo_request(canopen_master_t self,
                                    uint16_t pdo_number)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (pdo_number == 0U || pdo_number > self->config.rpdo_count)
    {
        return EINVAL;
    }
    return _canopen_master_rpdo_send(self, &self->rpdos[pdo_number - 1U],
                                     pdo_number);
}

/// @brief 处理一帧为管理器通道选中的 TPDO 报文。
static void _canopen_master_tpdo_recv(canopen_master_t self,
                                      struct canopen_pdo_channel *pdo,
                                      uint16_t pdo_number,
                                      const struct canopen_frame *frame)
{
    struct canopen_pdo_message message;
    uint32_t mapped_bits;
    uint8_t expected;

    if (frame->rtr != 0U || self->config.on_pdo == NULL)
    {
        return;
    }
    mapped_bits = _canopen_pdo_mapped_bits(pdo);
    expected = pdo->config.mapping_count == 0U
                   ? frame->dlc
                   : (uint8_t)((mapped_bits + 7U) / 8U);
    if (frame->dlc < expected)
    {
        return;
    }
    if (pdo->config.transmission_type <= 240U ||
        pdo->config.transmission_type == 252U)
    {
        if (self->config.sync_window_us > 0U && !self->sync_window_open)
        {
            return;
        }
    }
    message = (struct canopen_pdo_message){
        .direction = CANOPEN_PDO_CONSUME,
        .pdo_number = pdo_number,
        .cob_id = pdo->config.cob_id,
        .transmission_type = pdo->config.transmission_type,
        .sync_counter = self->sync_counter,
        .consume = {.data = frame->payload.bytes, .length = expected}};
    (void)self->config.on_pdo(self, &message);
}

/// @brief 将一个 SYNC 事件应用到管理器回调。
static void _canopen_master_sync_process(canopen_master_t self,
                                         uint8_t counter)
{
    self->sync_window_elapsed_us = 0U;
    self->sync_window_open = true;
    self->sync_counter = counter;
    if (self->config.on_sync != NULL)
    {
        self->config.on_sync(self, counter);
    }
}

/// @brief 为管理器监控处理一个心跳或 guarding 响应。
static void _canopen_master_error_control_recv(
    canopen_master_t self, const struct canopen_frame *frame)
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
    node = _canopen_master_remote_find(self, node_id);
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
            node->elapsed_ms = 0U;
            node->guard_request_elapsed_ms = 0U;
            node->public_state.alive = false;
            node->public_state.booted = true;
            node->public_state.state = CANOPEN_NMT_STATE_INITIALIZING;
            _canopen_master_node_notify(self, node);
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
    _canopen_master_node_notify(self, node);
}

/// @brief 为管理器处理一帧格式完全匹配的 SYNC 报文。
static void _canopen_master_sync_recv(canopen_master_t self,
                                      const struct canopen_frame *frame)
{
    uint8_t expected_dlc = self->config.sync_overflow == 0U ? 0U : 1U;
    uint8_t counter = expected_dlc == 1U ? frame->payload.sync.counter : 0U;

    if (!_canopen_sync_cob_id_matches(self->config.sync_cob_id, frame) ||
        frame->rtr != 0U || frame->dlc != expected_dlc ||
        (expected_dlc == 1U &&
         (counter == 0U || counter > self->config.sync_overflow)))
    {
        return;
    }
    _canopen_master_sync_process(self, counter);
}

/// @brief 为管理器处理一帧格式完全匹配的 TIME 报文。
static void _canopen_master_time_recv(canopen_master_t self,
                                      const struct canopen_frame *frame)
{
    uint64_t timestamp_ms;

    if (!_canopen_time_cob_id_matches(self->config.time_cob_id, frame) ||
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

/// @brief 查找一个管理器 EMCY 消费者表项所代表的 node-ID。
static uint8_t _canopen_master_emcy_node_id(
    canopen_master_t self, const struct canopen_frame *frame)
{
    for (uint8_t index = 0U; index < self->config.emcy_consumer_count; index++)
    {
        if (_canopen_cob_id_matches(self->config.emcy_consumers[index].cob_id,
                                    frame))
        {
            return self->config.emcy_consumers[index].node_id;
        }
    }
    return 0U;
}

/// @brief 为管理器解码并通知一个 EMCY 消费者报文。
static void _canopen_master_emcy_recv(canopen_master_t self, uint8_t node_id,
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

error_t canopen_master_recv(canopen_master_t self,
                            const struct canopen_frame *frame)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);
    CANOPEN_ASSERT(frame != NULL, EINVAL);

    uint8_t emcy_node_id;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (!_canopen_frame_envelope_valid(frame))
    {
        return EINVAL;
    }
    if (_canopen_sync_cob_id_matches(self->config.sync_cob_id, frame))
    {
        _canopen_master_sync_recv(self, frame);
        return 0;
    }
    if (_canopen_time_cob_id_matches(self->config.time_cob_id, frame))
    {
        _canopen_master_time_recv(self, frame);
        return 0;
    }
    emcy_node_id = _canopen_master_emcy_node_id(self, frame);
    if (emcy_node_id != 0U)
    {
        _canopen_master_emcy_recv(self, emcy_node_id, frame);
        return 0;
    }
    for (uint16_t index = 0U; index < self->config.sdo_client_count; index++)
    {
        if (_canopen_cob_id_matches(
                self->sdo_clients[index].config.response_cob_id, frame))
        {
            _canopen_sdo_client_recv(self, (uint8_t)index, frame);
            return 0;
        }
    }
    _canopen_master_error_control_recv(self, frame);
    for (uint16_t index = 0U; index < self->config.tpdo_count; index++)
    {
        if (_canopen_cob_id_matches(self->tpdos[index].config.cob_id, frame))
        {
            _canopen_master_tpdo_recv(self, &self->tpdos[index], index + 1U,
                                      frame);
            return 0;
        }
    }
    return 0;
}

error_t canopen_master_on_busoff(canopen_master_t self)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    if (!self->initialized)
    {
        return ENODEV;
    }
    self->sync_window_elapsed_us = 0U;
    self->sync_window_open = false;
    for (uint16_t index = 0U; index < self->config.sdo_client_count; index++)
    {
        struct canopen_sdo_client *client = &self->sdo_clients[index];

        client->busoff_pending = client->active;
    }
    for (uint16_t index = 0U; index < self->config.sdo_client_count; index++)
    {
        struct canopen_sdo_client *client = &self->sdo_clients[index];

        if (!client->busoff_pending)
        {
            continue;
        }
        _canopen_sdo_client_complete(self, client, (uint8_t)index, ENODEV,
                                     CANOPEN_ABORT_NONE);
    }
    return 0;
}

error_t canopen_master_nmt_send(canopen_master_t self, uint8_t node_id,
                                canopen_nmt_command_t command)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    struct canopen_frame frame;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if (node_id > 127U ||
        (command != CANOPEN_NMT_CMD_START &&
         command != CANOPEN_NMT_CMD_STOP &&
         command != CANOPEN_NMT_CMD_PRE_OP &&
         command != CANOPEN_NMT_CMD_RESET_NODE &&
         command != CANOPEN_NMT_CMD_RESET_COMM))
    {
        return EINVAL;
    }
    _canopen_frame_init(&frame, CANOPEN_COB_ID_NMT, 2U, 0U);
    frame.payload.nmt.command = (uint8_t)command;
    frame.payload.nmt.node_id = node_id;
    return _canopen_master_send(self, &frame);
}

error_t canopen_master_sync_send(canopen_master_t self)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    struct canopen_frame frame;
    uint8_t dlc;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if ((self->config.sync_cob_id & CANOPEN_SYNC_FLAG_PRODUCER) == 0U)
    {
        return EPERM;
    }
    dlc = self->config.sync_overflow == 0U ? 0U : 1U;
    _canopen_frame_init(&frame, self->config.sync_cob_id, dlc, 0U);
    if (dlc == 1U)
    {
        self->sync_counter++;
        if (self->sync_counter == 0U ||
            self->sync_counter > self->config.sync_overflow)
        {
            self->sync_counter = 1U;
        }
        frame.payload.sync.counter = self->sync_counter;
    }
    self->sync_window_elapsed_us = 0U;
    self->sync_window_open = true;
    if (_canopen_master_send(self, &frame) != 0)
    {
        self->sync_window_open = false;
        return ENODEV;
    }
    _canopen_master_sync_process(self, frame.payload.sync.counter);
    return 0;
}

error_t canopen_master_time_send(canopen_master_t self,
                                 uint64_t timestamp_ms)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    struct canopen_frame frame;

    if (!self->initialized)
    {
        return ENODEV;
    }
    if ((self->config.time_cob_id & CANOPEN_TIME_FLAG_PRODUCER) == 0U)
    {
        return EPERM;
    }
    _canopen_frame_init(&frame, self->config.time_cob_id, 6U, 0U);
    if (!_canopen_time_encode(&frame.payload, timestamp_ms))
    {
        return EINVAL;
    }
    self->time_of_day_ms = timestamp_ms;
    return _canopen_master_send(self, &frame);
}

/// @brief 推进一个管理器侧远端节点监控。
static void _canopen_master_remote_poll(canopen_master_t self,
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
        _canopen_master_node_notify(self, node);
    }
}

/// @brief 从一个管理器消费者发送节点保护 RTR 请求。
static void _canopen_master_guarding_poll(canopen_master_t self,
                                          struct canopen_remote_node *node,
                                          uint32_t elapsed_ms)
{
    _canopen_master_remote_poll(self, node, elapsed_ms);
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
        (void)_canopen_master_send(self, &frame);
    }
}

error_t canopen_master_poll(canopen_master_t self, uint32_t elapsed_us)
{
    CANOPEN_ASSERT(self != NULL, EINVAL);

    uint32_t elapsed_ms;

    if (!self->initialized)
    {
        return ENODEV;
    }
    elapsed_ms = elapsed_us / 1000U;
    self->elapsed_ms_remainder_us = (uint16_t)(
        self->elapsed_ms_remainder_us + elapsed_us % 1000U);
    if (self->elapsed_ms_remainder_us >= 1000U)
    {
        self->elapsed_ms_remainder_us -= 1000U;
        elapsed_ms++;
    }
    /* 先让已有窗口老化，之后回调才能开启新的窗口。本次 poll
       发出的 SYNC 从实际发送时刻开始计算其窗口。 */
    if (self->sync_window_open && self->config.sync_window_us > 0U)
    {
        self->sync_window_elapsed_us = _canopen_elapsed_add(
            self->sync_window_elapsed_us, elapsed_us);
        if (self->sync_window_elapsed_us >= self->config.sync_window_us)
        {
            self->sync_window_open = false;
        }
    }
    for (uint16_t index = 0U; index < self->config.sdo_client_count; index++)
    {
        struct canopen_sdo_client *client = &self->sdo_clients[index];
        if (!client->active)
        {
            continue;
        }
        client->timeout_count = _canopen_elapsed_add(client->timeout_count,
                                                     elapsed_ms);
        if (client->timeout_count >= client->timeout_ms)
        {
            _canopen_sdo_client_abort_send(self, client,
                                           CANOPEN_ABORT_SDO_TIMEOUT);
            _canopen_sdo_client_complete(
                self, client, (uint8_t)index, ETIMEDOUT,
                CANOPEN_ABORT_SDO_TIMEOUT);
        }
    }
    for (uint8_t index = 0U; index < self->config.heartbeat_consumer_count;
         index++)
    {
        if (!self->heartbeat_nodes[index].configured)
        {
            continue;
        }
        _canopen_master_remote_poll(self, &self->heartbeat_nodes[index],
                                    elapsed_ms);
    }
    for (uint8_t index = 0U; index < self->config.guarding_consumer_count;
         index++)
    {
        _canopen_master_guarding_poll(self, &self->guarding_nodes[index],
                                      elapsed_ms);
    }
    if (self->config.sync_cycle_us > 0U)
    {
        const uint32_t cycle_us = self->config.sync_cycle_us;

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
            (void)canopen_master_sync_send(self);
        }
        else
        {
            self->sync_elapsed_us += elapsed_us;
        }
    }
    return 0;
}
