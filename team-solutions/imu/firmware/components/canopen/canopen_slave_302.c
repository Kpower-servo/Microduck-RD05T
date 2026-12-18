/// @file  canopen_slave_302.c
/// @brief 经典 CANopen CiA-302-3 OTA 引导加载器实现。
#include "canopen_slave_302.h"

#if CANOPEN_ENABLE_302

#include "canopen.h"

#include "../base/base.h"

#include <string.h>

/// @brief 处理 CiA-302-3 对象的 OD QUERY。
static canopen_abort_code_t _canopen_302_od_query(
    struct canopen_302 *self, struct canopen_od_request *req)
{
    switch (req->index)
    {
    case 0x1F50U: /* 程序数据（DOMAIN） */
        if (req->subindex == 0U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_RECORD;
            req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
            req->query.info.access      = CANOPEN_OD_ACCESS_RO;
            req->query.info.size        = 1U;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        if (req->subindex == 1U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_DOMAIN;
            req->query.info.data_type   = CANOPEN_DATA_DOMAIN;
            req->query.info.access      = CANOPEN_OD_ACCESS_WO;
            req->query.info.size        = self->program_size;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        return CANOPEN_ABORT_SUB_NOT_EXIST;

    case 0x1F51U: /* 程序控制 */
        if (req->subindex == 0U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_RECORD;
            req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
            req->query.info.access      = CANOPEN_OD_ACCESS_RO;
            req->query.info.size        = 1U;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        if (req->subindex == 1U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_VAR;
            req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
            req->query.info.access      = CANOPEN_OD_ACCESS_RW;
            req->query.info.size        = 1U;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        return CANOPEN_ABORT_SUB_NOT_EXIST;

    case 0x1F56U: /* 软件标识 */
        if (req->subindex == 0U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_ARRAY;
            req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
            req->query.info.access      = CANOPEN_OD_ACCESS_RO;
            req->query.info.size        = 1U;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        if (req->subindex == 1U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_VAR;
            req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
            req->query.info.access      = CANOPEN_OD_ACCESS_RO;
            req->query.info.size        = 4U;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        return CANOPEN_ABORT_SUB_NOT_EXIST;

    case 0x1F57U: /* Flash 状态 */
        if (req->subindex == 0U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_ARRAY;
            req->query.info.data_type   = CANOPEN_DATA_UNSIGNED8;
            req->query.info.access      = CANOPEN_OD_ACCESS_RO;
            req->query.info.size        = 1U;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        if (req->subindex == 1U)
        {
            req->query.info.object_code = CANOPEN_OBJECT_VAR;
            req->query.info.data_type   = CANOPEN_DATA_UNSIGNED32;
            req->query.info.access      = CANOPEN_OD_ACCESS_RO;
            req->query.info.size        = 4U;
            req->query.info.pdo_mappable = false;
            return CANOPEN_ABORT_NONE;
        }
        return CANOPEN_ABORT_SUB_NOT_EXIST;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

/// @brief 处理 CiA-302-3 对象的 OD READ。
static canopen_abort_code_t _canopen_302_od_read(
    struct canopen_302 *self, struct canopen_od_request *req)
{
    uint8_t buf[8];
    uint32_t size;
    uint32_t remaining;
    uint32_t length;

    switch (req->index)
    {
    case 0x1F50U: /* 程序数据 —— 记录数 */
        if (req->subindex == 0U)
        {
            if (self->config.on_write != NULL)
            {
                buf[0] = 1U;
            }
            else
            {
                buf[0] = 0U;
            }
            size = 1U;
            break;
        }
        return CANOPEN_ABORT_UNSUPPORTED_ACCESS;

    case 0x1F51U: /* 程序控制 */
        if (req->subindex == 0U)
        {
            buf[0] = 1U;
            size = 1U;
            break;
        }
        if (req->subindex == 1U)
        {
            buf[0] = (uint8_t)self->state;
            size = 1U;
            break;
        }
        return CANOPEN_ABORT_SUB_NOT_EXIST;

    case 0x1F56U: /* 软件标识 */
        if (req->subindex == 0U)
        {
            buf[0] = 1U;
            size = 1U;
            break;
        }
        if (req->subindex == 1U)
        {
            uint32_t id_le = CPU_TO_LE32(self->software_id);
            (void)memcpy(buf, &id_le, sizeof(id_le));
            size = 4U;
            break;
        }
        return CANOPEN_ABORT_SUB_NOT_EXIST;

    case 0x1F57U: /* Flash 状态 */
        if (req->subindex == 0U)
        {
            buf[0] = 1U;
            size = 1U;
            break;
        }
        if (req->subindex == 1U)
        {
            /* 0 = 成功 */
            (void)memset(buf, 0, sizeof(uint32_t));
            size = 4U;
            break;
        }
        return CANOPEN_ABORT_SUB_NOT_EXIST;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }

    if (req->offset > size)
    {
        return CANOPEN_ABORT_LENGTH_HIGH;
    }
    remaining = size - req->offset;
    length = remaining < req->read.capacity ? remaining : req->read.capacity;
    if (length > 0U)
    {
        (void)memcpy(req->read.data, &buf[req->offset], length);
    }
    req->read.length = length;
    req->read.first  = req->offset == 0U;
    req->read.last   = length == remaining;
    return CANOPEN_ABORT_NONE;
}

/// @brief 处理 CiA-302-3 对象的 OD WRITE。
static canopen_abort_code_t _canopen_302_od_write(
    struct canopen_302 *self, struct canopen_od_request *req)
{
    switch (req->index)
    {
    case 0x1F50U: /* 程序数据（仅子索引 1） */
        if (req->subindex != 1U)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (self->config.on_write == NULL)
        {
            return CANOPEN_ABORT_UNSUPPORTED_ACCESS;
        }
        if (req->write.length == 0U)
        {
            return CANOPEN_ABORT_NONE;
        }
        {
            error_t err = self->config.on_write(
                (const uint8_t *)req->write.data,
                self->write_offset,
                req->write.length,
                req->write.last);
            if (err != 0)
            {
                return CANOPEN_ABORT_GENERAL;
            }
            self->write_offset += req->write.length;
        }
        return CANOPEN_ABORT_NONE;

    case 0x1F51U: /* 程序控制 */
        if (req->subindex != 1U)
        {
            return CANOPEN_ABORT_SUB_NOT_EXIST;
        }
        if (req->write.length != 1U || req->offset != 0U ||
            !req->write.first || !req->write.last)
        {
            return CANOPEN_ABORT_LENGTH;
        }
        {
            uint8_t cmd = *(const uint8_t *)req->write.data;
            switch (cmd)
            {
            case CANOPEN_302_PROGRAM_STOPPED:
                self->state        = CANOPEN_302_PROGRAM_STOPPED;
                self->write_offset = 0U;
                if (self->config.on_start != NULL)
                {
                    self->config.on_start();
                }
                break;
            case CANOPEN_302_PROGRAM_STARTED:
                self->state        = CANOPEN_302_PROGRAM_STARTED;
                self->write_offset = 0U;
                break;
            case CANOPEN_302_PROGRAM_CLEARED:
                self->state        = CANOPEN_302_PROGRAM_CLEARED;
                self->write_offset = 0U;
                if (self->config.on_clear != NULL)
                {
                    self->config.on_clear();
                }
                break;
            case CANOPEN_302_PROGRAM_FLASHING:
                self->state        = CANOPEN_302_PROGRAM_FLASHING;
                self->write_offset = 0U;
                if (self->config.on_verify != NULL)
                {
                    bool ok = false;
                    self->config.on_verify(&ok);
                }
                break;
            default:
                return CANOPEN_ABORT_INVALID_VALUE;
            }
        }
        return CANOPEN_ABORT_NONE;

    default:
        return CANOPEN_ABORT_NOT_EXIST;
    }
}

/* ---- 公开 API ---- */

void canopen_302_init(struct canopen_302 *self,
                      const struct canopen_302_config *config)
{
    if (self == NULL || config == NULL)
    {
        return;
    }
    (void)memset(self, 0, sizeof(*self));
    self->state        = CANOPEN_302_PROGRAM_STOPPED;
    self->program_size = config->program_size;
    self->software_id  = config->software_id;
    self->config       = *config;
}

canopen_abort_code_t canopen_302_od(struct canopen_302 *self,
                                    struct canopen_od_request *req)
{
    if (self == NULL || req == NULL)
    {
        return CANOPEN_ABORT_GENERAL;
    }

    if (req->operation == CANOPEN_OD_QUERY)
    {
        return _canopen_302_od_query(self, req);
    }
    if (req->operation == CANOPEN_OD_READ)
    {
        return _canopen_302_od_read(self, req);
    }
    if (req->operation == CANOPEN_OD_WRITE)
    {
        return _canopen_302_od_write(self, req);
    }
    return CANOPEN_ABORT_NOT_EXIST;
}

#else
typedef int _canopen_dummy_302_t;
#endif /* CANOPEN_ENABLE_302 */
