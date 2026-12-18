/// @file  modbus.c
/// @brief Modbus 从站节点管理实现。
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "modbus.h"
#include "base.h"

error_t modbus_exception_to_errno(uint8_t exception)
{
    switch ((modbus_exception_t)exception)
    {
    case MODBUS_EXCEPTION_ILLEGAL_FUNCTION:
        return ENOTSUP;
    case MODBUS_EXCEPTION_ILLEGAL_DATA_ADDRESS:
        return EFAULT;
    case MODBUS_EXCEPTION_ILLEGAL_DATA_VALUE:
        return EINVAL;
    case MODBUS_EXCEPTION_SLAVE_DEVICE_FAILURE:
        return ENODEV;
    case MODBUS_EXCEPTION_ACKNOWLEDGE:
    case MODBUS_EXCEPTION_SLAVE_DEVICE_BUSY:
        return EBUSY;
    case MODBUS_EXCEPTION_MEMORY_PARITY_ERROR:
        return EFAULT;
    case MODBUS_EXCEPTION_GATEWAY_PATH_UNAVAILABLE:
    case MODBUS_EXCEPTION_GATEWAY_TARGET_FAILED:
        return ENODEV;
    default:
        return EINVAL;
    }
}

bool modbus_coil_padding_is_zero(const uint8_t *data, uint16_t quantity)
{
    const uint32_t used_bits = (uint32_t)quantity % 8U;
    uint8_t final_byte;

    if (used_bits == 0U)
    {
        return true;
    }

    final_byte = data[((uint32_t)quantity - 1U) / 8U];
    for (uint32_t bit = used_bits; bit < 8U; bit++)
    {
        if (U8_GET_FIELD(final_byte, 7U - bit, 1U) != 0U)
        {
            return false;
        }
    }
    return true;
}

error_t modbus_slave_root_init(modbus_slave_root_t self,
                               modbus_exception_t (*on_read)(struct modbus_message *),
                               modbus_exception_t (*on_write)(const struct modbus_message *))
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    (void)modbus_slave_node_init(&self->slave, 0, on_read, on_write);
    self->slave.owner = self;
    return 0;
}

modbus_slave_root_t modbus_slave_root_create(
    modbus_exception_t (*on_read)(struct modbus_message *),
    modbus_exception_t (*on_write)(const struct modbus_message *))
{
    modbus_slave_root_t self =
        (modbus_slave_root_t)malloc(sizeof(struct modbus_slave_root));

    if (self == NULL)
    {
        return NULL;
    }
    if (modbus_slave_root_init(self, on_read, on_write) != 0)
    {
        free(self);
        return NULL;
    }
    return self;
}

/// @brief 释放动态子节点并摘除调用方持有的子节点。
/// @param self [in,out] 根节点，其链接的子节点将被释放或摘除。
static void _modbus_slave_root_release_nodes(modbus_slave_root_t self)
{
    modbus_slave_t node = self->slave.next;

    self->slave.next = NULL;
    while (node != NULL)
    {
        modbus_slave_t next = node->next;
        const bool dynamically_allocated = node->dynamically_allocated;

        node->next = NULL;
        node->owner = NULL;
        if (dynamically_allocated)
        {
            free(node);
        }
        node = next;
    }
}

error_t modbus_slave_root_stop(modbus_slave_root_t self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    _modbus_slave_root_release_nodes(self);
    return 0;
}

error_t modbus_slave_root_delete(modbus_slave_root_t *self)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(*self != NULL, EINVAL);

    (void)modbus_slave_root_stop(*self);
    free(*self);
    *self = NULL;
    return 0;
}

error_t modbus_slave_node_init(modbus_slave_t self,
                               uint8_t id,
                               modbus_exception_t (*on_read)(struct modbus_message *),
                               modbus_exception_t (*on_write)(const struct modbus_message *))
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    self->id = id;
    self->next = NULL;
    self->owner = NULL;
    self->dynamically_allocated = false;
    self->on_read = on_read;
    self->on_write = on_write;
    return 0;
}

modbus_slave_t modbus_slave_node_create(modbus_slave_root_t self,
                                        uint8_t id,
                                        modbus_exception_t (*on_read)(struct modbus_message *),
                                        modbus_exception_t (*on_write)(const struct modbus_message *))
{
    modbus_slave_t slave;
    modbus_slave_t pointer;

    if (self == NULL)
    {
        return NULL;
    }
    pointer = &self->slave;
    while (pointer != NULL)
    {
        if (pointer->id == id)
        {
            if (!pointer->dynamically_allocated &&
                (pointer != &self->slave))
            {
                return NULL;
            }
            pointer->on_read = on_read;
            pointer->on_write = on_write;
            return pointer;
        }
        if (pointer->next == NULL)
        {
            break;
        }
        pointer = pointer->next;
    }
    slave = (modbus_slave_t)malloc(sizeof(struct modbus_slave));
    if (slave == NULL)
    {
        return NULL;
    }
    (void)modbus_slave_node_init(slave, id, on_read, on_write);
    slave->dynamically_allocated = true;
    slave->owner = self;
    pointer->next = slave;

    return slave;
}

error_t modbus_slave_add_node(modbus_slave_root_t self, modbus_slave_t node)
{
    MODBUS_ASSERT(self != NULL, EINVAL);
    MODBUS_ASSERT(node != NULL, EINVAL);

    modbus_slave_t pointer;

    if (node->owner != NULL)
    {
        return EEXIST;
    }

    pointer = &self->slave;
    while ((pointer->id != node->id) && (pointer->next != NULL))
    {
        pointer = pointer->next;
    }
    if (pointer->id == node->id)
    {
        return EEXIST;
    }

    node->next = NULL;
    node->owner = self;
    pointer->next = node;
    return 0;
}

modbus_slave_t modbus_slave_find_node(modbus_slave_root_t self, uint8_t id)
{
    modbus_slave_t pointer;

    if (self == NULL)
    {
        return NULL;
    }
    if (self->slave.owner != self)
    {
        return NULL;
    }

    for (pointer = &self->slave; pointer != NULL; pointer = pointer->next)
    {
        if (pointer->id == id)
        {
            return pointer;
        }
    }

    return NULL;
}

error_t modbus_slave_remove_node(modbus_slave_root_t self, uint8_t id)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    modbus_slave_t pointer;
    modbus_slave_t removed;

    if (id == 0U)
    {
        self->slave.id = 0U;
        self->slave.on_read = NULL;
        self->slave.on_write = NULL;
        return 0;
    }

    pointer = &self->slave;
    if (pointer->id == id)
    {
        pointer->id = 0U;
        pointer->on_read = NULL;
        pointer->on_write = NULL;
        return 0;
    }

    while (pointer->next != NULL)
    {
        if (pointer->next->id != id)
        {
            pointer = pointer->next;
            continue;
        }
        removed = pointer->next;
        pointer->next = removed->next;
        removed->next = NULL;
        removed->owner = NULL;
        return 0;
    }

    return 0;
}

error_t modbus_slave_delete_node(modbus_slave_root_t self, uint8_t id)
{
    MODBUS_ASSERT(self != NULL, EINVAL);

    modbus_slave_t garbage;
    modbus_slave_t pointer;

    pointer = &self->slave;
    if (pointer->id == id)
    {
        pointer->id = 0;
        pointer->on_read = NULL;
        pointer->on_write = NULL;
        return 0;
    }

    while (pointer->next != NULL)
    {
        if (pointer->next->id != id)
        {
            pointer = pointer->next;
            continue;
        }
        garbage = pointer->next;
        if (!garbage->dynamically_allocated)
        {
            return EPERM;
        }
        pointer->next = garbage->next;
        garbage->next = NULL;
        garbage->owner = NULL;
        free(garbage);
        return 0;
    }

    return 0;
}
