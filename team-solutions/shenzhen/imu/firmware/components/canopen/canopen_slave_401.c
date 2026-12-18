/// @file  canopen_slave_401.c
/// @brief 经典 CANopen CiA-401 I/O 模块剖面实现。
#include "canopen_slave_401.h"

#if CANOPEN_ENABLE_401

#include "canopen.h"

#include "../base/base.h"

#include <string.h>

#define CANOPEN_401_INDEX_DI_8     0x6000U
#define CANOPEN_401_INDEX_DO_8     0x6200U
#define CANOPEN_401_INDEX_AI_16    0x6401U
#define CANOPEN_401_INDEX_AI_TYPE  0x6402U
#define CANOPEN_401_INDEX_AO_16    0x6411U
#define CANOPEN_401_INDEX_NAME     0x6500U
#define CANOPEN_401_INDEX_MODULES  0x67FEU
#define CANOPEN_401_INDEX_DEVICE   0x67FFU

void canopen_401_init(struct canopen_401 *self,
                      const struct canopen_401_config *config)
{
    if (self == NULL || config == NULL)
    {
        return;
    }
    self->config = *config;
}

/// @brief 处理 401 对象的 OD QUERY。
static canopen_abort_code_t _canopen_401_od_query(
    struct canopen_401 *self, struct canopen_od_request *req)
{
    (void)self;

    switch (req->index)
    {
    case CANOPEN_401_INDEX_DI_8:
        if (req->subindex < 1U || req->subindex > self->config.digital_in_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 1U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_DO_8:
        if (req->subindex < 1U || req->subindex > self->config.digital_out_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 1U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_AI_16:
        if (req->subindex < 1U || req->subindex > self->config.analog_in_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_AI_TYPE:
        if (req->subindex < 1U || req->subindex > self->config.analog_in_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RO;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = false;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_AO_16:
        if (req->subindex < 1U || req->subindex > self->config.analog_out_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        req->query.info.object_code = CANOPEN_OBJECT_VAR;
        req->query.info.data_type   = CANOPEN_DATA_UNSIGNED16;
        req->query.info.access      = CANOPEN_OD_ACCESS_RW;
        req->query.info.size        = 2U;
        req->query.info.pdo_mappable = true;
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_MODULES:
    case CANOPEN_401_INDEX_DEVICE:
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

/// @brief 处理 401 对象的 OD READ。
static canopen_abort_code_t _canopen_401_od_read(
    struct canopen_401 *self, struct canopen_od_request *req)
{
    uint32_t value32 = 0U;
    uint16_t value16 = 0U;
    uint8_t  value8  = 0U;

    switch (req->index)
    {
    case CANOPEN_401_INDEX_DI_8:
        if (req->subindex < 1U || req->subindex > self->config.digital_in_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->read.capacity < 1U) return CANOPEN_ABORT_LENGTH;
        if (self->config.on_read_di != NULL)
        {
            value8 = self->config.on_read_di((uint8_t)(req->subindex - 1U));
        }
        req->read.length = 1U;
        (void)memcpy(req->read.data, &value8, 1U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_DO_8:
        if (req->subindex < 1U || req->subindex > self->config.digital_out_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->read.capacity < 1U) return CANOPEN_ABORT_LENGTH;
        value8 = 0U;
        req->read.length = 1U;
        (void)memcpy(req->read.data, &value8, 1U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_AI_16:
        if (req->subindex < 1U || req->subindex > self->config.analog_in_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->read.capacity < 2U) return CANOPEN_ABORT_LENGTH;
        if (self->config.on_read_ai != NULL)
        {
            value16 = self->config.on_read_ai((uint8_t)(req->subindex - 1U));
        }
        value16 = CPU_TO_LE16(value16);
        req->read.length = 2U;
        (void)memcpy(req->read.data, &value16, 2U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_AI_TYPE:
        if (req->subindex < 1U || req->subindex > self->config.analog_in_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->read.capacity < 2U) return CANOPEN_ABORT_LENGTH;
        value16 = CPU_TO_LE16(0x0001U); /* 电压模式 */
        req->read.length = 2U;
        (void)memcpy(req->read.data, &value16, 2U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_AO_16:
        if (req->subindex < 1U || req->subindex > self->config.analog_out_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->read.capacity < 2U) return CANOPEN_ABORT_LENGTH;
        value16 = 0U;
        value16 = CPU_TO_LE16(value16);
        req->read.length = 2U;
        (void)memcpy(req->read.data, &value16, 2U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_MODULES:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        if (req->read.capacity < 4U) return CANOPEN_ABORT_LENGTH;
        value32 = CPU_TO_LE32(4U);
        req->read.length = 4U;
        (void)memcpy(req->read.data, &value32, 4U);
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_DEVICE:
        if (req->subindex != 0U) return CANOPEN_ABORT_SUB_NOT_EXIST;
        if (req->read.capacity < 4U) return CANOPEN_ABORT_LENGTH;
        value32 = CPU_TO_LE32(0x00010191UL);
        req->read.length = 4U;
        (void)memcpy(req->read.data, &value32, 4U);
        return CANOPEN_ABORT_NONE;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

/// @brief 处理 401 对象的 OD WRITE。
static canopen_abort_code_t _canopen_401_od_write(
    struct canopen_401 *self, struct canopen_od_request *req)
{
    uint16_t value16;

    switch (req->index)
    {
    case CANOPEN_401_INDEX_DO_8:
        if (req->subindex < 1U || req->subindex > self->config.digital_out_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->write.length != 1U) return CANOPEN_ABORT_LENGTH;
        if (self->config.on_write_do != NULL)
        {
            uint8_t val = 0U;
            (void)memcpy(&val, req->write.data, 1U);
            self->config.on_write_do((uint8_t)(req->subindex - 1U), val);
        }
        return CANOPEN_ABORT_NONE;

    case CANOPEN_401_INDEX_AO_16:
        if (req->subindex < 1U || req->subindex > self->config.analog_out_count)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->write.length != 2U) return CANOPEN_ABORT_LENGTH;
        (void)memcpy(&value16, req->write.data, 2U);
        value16 = LE16_TO_CPU(value16);
        if (self->config.on_write_ao != NULL)
        {
            self->config.on_write_ao((uint8_t)(req->subindex - 1U), value16);
        }
        return CANOPEN_ABORT_NONE;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

canopen_abort_code_t canopen_401_od(struct canopen_401 *self,
                                    struct canopen_od_request *req)
{
    if (self == NULL || req == NULL)
    {
        return CANOPEN_ABORT_GENERAL;
    }

    switch (req->operation)
    {
    case CANOPEN_OD_QUERY:
        return _canopen_401_od_query(self, req);
    case CANOPEN_OD_READ:
        return _canopen_401_od_read(self, req);
    case CANOPEN_OD_WRITE:
        return _canopen_401_od_write(self, req);
    case CANOPEN_OD_ABORT:
        return CANOPEN_ABORT_NONE;
    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

#else  /* !CANOPEN_ENABLE_401 */
typedef int _canopen_dummy_401_t;
#endif /* CANOPEN_ENABLE_401 */
