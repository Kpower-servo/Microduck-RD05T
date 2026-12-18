/// @file  modbus.h
/// @brief Modbus 从站节点管理接口。
#ifndef _MODBUS_H_
#define _MODBUS_H_

#include "modbus_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 初始化 Modbus 从站根节点。
/// @details 对已挂有子节点的根节点重新初始化时，会丢弃这些链接关系但不释放
///          动态分配的节点；必须先逐一摘除所有非根节点。
/// @param self [out] 调用方持有的根节点存储空间；其中原有数据内容可以任意。
/// @param on_read [in] 默认同步读回调；传 NULL 表示禁用默认读操作。
/// @param on_write [in] 默认同步写回调；传 NULL 表示禁用默认写操作。
/// @return 成功返回 0，根节点对象为 NULL 时返回 `EINVAL`。
error_t modbus_slave_root_init(modbus_slave_root_t self,
                               modbus_exception_t (*on_read)(struct modbus_message *),
                               modbus_exception_t (*on_write)(const struct modbus_message *));

/// @brief 分配并初始化一个 Modbus 从站根节点。
/// @param on_read [in] 默认同步读回调；传 NULL 表示禁用默认读操作。
/// @param on_write [in] 默认同步写回调；传 NULL 表示禁用默认写操作。
/// @return 成功返回分配到的根节点指针，分配或初始化失败时返回 NULL。
modbus_slave_root_t modbus_slave_root_create(
    modbus_exception_t (*on_read)(struct modbus_message *),
    modbus_exception_t (*on_write)(const struct modbus_message *));

/// @brief 释放全部子节点，使根节点处于可复用状态。
/// @param self [in,out] 已静止的根节点：其动态节点被释放，其调用方持有的节点被摘除。
/// @return 成功返回 0，根节点为 NULL 时返回 `EINVAL`。
error_t modbus_slave_root_stop(modbus_slave_root_t self);

/// @brief 释放动态分配的 Modbus 从站根节点。
/// @details 只有 `modbus_slave_root_create` 返回的根节点才允许删除。
///          动态子节点被释放，静态子节点被摘除。
/// @param self [in,out] 所持有根节点指针的地址；成功后置为 NULL。
/// @return 成功返回 0，输入无效时返回 `EINVAL`。
error_t modbus_slave_root_delete(modbus_slave_root_t *self);

/// @brief 初始化一个从站节点对象。
/// @details 该节点当前不得已链接到某个根节点。
/// @param self [out] 调用方持有的、尚未链接的节点存储空间；其中原有数据内容可以任意。
/// @param id [in] 从站 ID。
/// @param on_read [in] 同步读回调；传 NULL 表示禁用该节点的读操作。
/// @param on_write [in] 同步写回调；传 NULL 表示禁用该节点的写操作。
/// @return 成功返回 0，节点对象为 NULL 时返回 `EINVAL`。
error_t modbus_slave_node_init(modbus_slave_t self,
                               uint8_t id,
                               modbus_exception_t (*on_read)(struct modbus_message *),
                               modbus_exception_t (*on_write)(const struct modbus_message *));

/// @brief 分配一个新的从站节点并追加到列表末尾。
/// @details 当 @p id 为 0 且列表中已存在根节点时，将就地更新根节点的回调并
///          返回该根节点，而不再进行新的分配。
/// @param self [in,out] 持有该列表链接的根节点对象。
/// @param id [in] 从站 ID。
/// @param on_read [in] 同步读回调；传 NULL 表示禁用该节点的读操作。
/// @param on_write [in] 同步写回调；传 NULL 表示禁用该节点的写操作。
/// @return 新建节点、同 ID 的既有动态节点或根节点（已就地更新），输入无效、
///         分配失败或出现静态重复节点时返回 NULL。
modbus_slave_t modbus_slave_node_create(modbus_slave_root_t self,
                                        uint8_t id,
                                        modbus_exception_t (*on_read)(struct modbus_message *),
                                        modbus_exception_t (*on_write)(const struct modbus_message *));

/// @brief 将一个已存在的从站节点加入根节点列表。
/// @param self [in,out] 根节点对象。
/// @param node [in,out] 调用方持有的节点，其链接字段会被更新。
/// @return 成功返回 0，输入无效时返回 `EINVAL`，ID 已存在或节点归属已存在时返回 `EEXIST`。
error_t modbus_slave_add_node(modbus_slave_root_t self, modbus_slave_t node);

/// @brief 从列表中移除某个从站节点，但不释放其内存。
/// @details 被移除的非根节点的 `owner` 和 `next` 会被清零。静态内存仍由调用方
///          负责，被移除的动态分配节点也仍由调用方负责释放或复用。
/// @param self [in,out] 根节点对象。
/// @param id [in] 从站 ID。
/// @return 成功或 ID 不存在时返回 0，参数为 NULL 时返回 `EINVAL`。
error_t modbus_slave_remove_node(modbus_slave_root_t self, uint8_t id);

/// @brief 从列表中移除并释放某个从站节点。
/// @param self [in,out] 根节点对象。
/// @param id [in] 从站 ID。
/// @return 成功或 ID 不存在时返回 0，参数为 NULL 时返回 `EINVAL`，匹配的
///         非根节点属于调用方持有的静态存储时返回 `EPERM`。
error_t modbus_slave_delete_node(modbus_slave_root_t self, uint8_t id);

/// @brief 按 ID 查找从站节点。
/// @param self [in] 根节点对象。
/// @param id [in] 从站 ID。
/// @return 找到时返回节点指针，否则返回 NULL。
modbus_slave_t modbus_slave_find_node(modbus_slave_root_t self, uint8_t id);

/// @brief 将一个已校验的 Modbus 异常字节映射为 errno。
/// @param exception [in] 从已关联的响应中收到的异常字节。
/// @return 映射得到的 `errno.h` 值，保留字节返回 `EINVAL`。
error_t modbus_exception_to_errno(uint8_t exception);

/// @brief 校验最后一个打包线圈字节中未使用的高位是否为零。
/// @param data [in] 打包后的线圈字节，至少包含 `quantity` 个位。
/// @param quantity [in] 非零的协议线圈位数量。
/// @return 最后一个字节中所有未使用的高位均为零时返回 true。
bool modbus_coil_padding_is_zero(const uint8_t *data, uint16_t quantity);

#include "modbus_rtu_master.h"
#include "modbus_rtu_slave.h"
#include "modbus_tcp_master.h"
#include "modbus_tcp_slave.h"

#ifdef __cplusplus
}
#endif

#endif /* _MODBUS_H_ */
