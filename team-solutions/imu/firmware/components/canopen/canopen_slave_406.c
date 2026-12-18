/// @file  canopen_slave_406.c
/// @brief 经典 CANopen CiA-406 编码器剖面实现。
#include "canopen_slave_406.h"

#if CANOPEN_ENABLE_406

#include "canopen.h"

#include "../base/base.h"

#include <string.h>

#define CANOPEN_406_INDEX_PRESET       0x6003U
#define CANOPEN_406_INDEX_POSITION     0x6004U
#define CANOPEN_406_INDEX_PARAMETERS   0x6500U
#define CANOPEN_406_INDEX_TYPE         0x6501U
#define CANOPEN_406_INDEX_RESOLUTION   0x6502U
#define CANOPEN_406_INDEX_LINEAR_STEP  0x6505U
#define CANOPEN_406_INDEX_REVOLUTIONS  0x6509U

void canopen_406_init(struct canopen_406 *self,
                      const struct canopen_406_config *config)
{
    if (self == NULL || config == NULL)
    {
        return;
    }
    self->config = *config;
}

/// @brief 处理 CiA-406 编码器对象的 OD QUERY。
static canopen_abort_code_t _canopen_406_od_query(
    struct canopen_406 *self, struct canopen_od_request *req)
{
    (void)self;

    switch (req->index)
    {
    case CANOPEN_406_INDEX_PRESET:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_POSITION:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_INTEGER32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_PARAMETERS:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = false;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_TYPE:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = false;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_RESOLUTION:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = false;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_LINEAR_STEP:
    case CANOPEN_406_INDEX_REVOLUTIONS:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 4U;
        req->query.info.pdo_mappable = false;
        return CANOPEN_ABORT_NONE;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

/// @brief 处理 CiA-406 编码器对象的 OD READ。
static canopen_abort_code_t _canopen_406_od_read(
    struct canopen_406 *self, struct canopen_od_request *req)
{
    int32_t  val32;
    uint16_t val16;
    uint32_t valu32;

    switch (req->index)
    {
    case CANOPEN_406_INDEX_POSITION:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        if (req->read.capacity < 4U) return CANOPEN_ABORT_LENGTH;
        val32 = (self->config.on_read_position != NULL)
                    ? self->config.on_read_position() : 0;
        val32 = CPU_TO_LE32(val32);
        req->read.length = 4U;
        (void)memcpy(req->read.data, &val32, 4U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_TYPE:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        if (req->read.capacity < 2U) return CANOPEN_ABORT_LENGTH;
        val16 = CPU_TO_LE16((uint16_t)self->config.encoder_type);
        req->read.length = 2U;
        (void)memcpy(req->read.data, &val16, 2U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_RESOLUTION:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        if (req->read.capacity < 4U) return CANOPEN_ABORT_LENGTH;
        valu32 = CPU_TO_LE32(self->config.resolution);
        req->read.length = 4U;
        (void)memcpy(req->read.data, &valu32, 4U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_406_INDEX_REVOLUTIONS:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        if (req->read.capacity < 4U) return CANOPEN_ABORT_LENGTH;
        valu32 = CPU_TO_LE32(self->config.max_revolution);
        req->read.length = 4U;
        (void)memcpy(req->read.data, &valu32, 4U);
        return CANOPEN_ABORT_NONE;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

/// @brief 处理 CiA-406 编码器对象的 OD WRITE。
static canopen_abort_code_t _canopen_406_od_write(
    struct canopen_406 *self, struct canopen_od_request *req)
{
    int32_t val32;

    switch (req->index)
    {
    case CANOPEN_406_INDEX_PRESET:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        if (req->write.length != 4U) return CANOPEN_ABORT_LENGTH;
        (void)memcpy(&val32, req->write.data, 4U);
        val32 = LE32_TO_CPU(val32);
        if (self->config.on_set_preset != NULL)
        {
            self->config.on_set_preset(val32);
        }
        return CANOPEN_ABORT_NONE;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

canopen_abort_code_t canopen_406_od(struct canopen_406 *self,
                                    struct canopen_od_request *req)
{
    if (self == NULL || req == NULL)
    {
        return CANOPEN_ABORT_NOT_EXIST;
    }

    switch (req->operation)
    {
    case CANOPEN_OD_QUERY:
        return _canopen_406_od_query(self, req);
    case CANOPEN_OD_READ:
        return _canopen_406_od_read(self, req);
    case CANOPEN_OD_WRITE:
        return _canopen_406_od_write(self, req);
    case CANOPEN_OD_ABORT:
        return CANOPEN_ABORT_NONE;
    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

#else
typedef int _canopen_dummy_406_t;
#endif /* CANOPEN_ENABLE_406 */
