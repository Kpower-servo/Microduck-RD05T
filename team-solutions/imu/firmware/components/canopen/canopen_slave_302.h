/// @file  canopen_slave_302.h
/// @brief 经典 CANopen CiA-302-3 OTA 引导加载器接口。
#ifndef _CANOPEN_SLAVE_302_H_
#define _CANOPEN_SLAVE_302_H_

#include "canopen_config.h"

#ifdef __cplusplus
extern "C"
{
#endif

#if CANOPEN_ENABLE_302

#include "canopen_define.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// CiA-302-3 规定的程序控制状态。
typedef enum canopen_302_program_state
{
    CANOPEN_302_PROGRAM_STOPPED  = 0x00U,
    CANOPEN_302_PROGRAM_STARTED  = 0x01U,
    CANOPEN_302_PROGRAM_CLEARED  = 0x03U,
    CANOPEN_302_PROGRAM_FLASHING = 0x80U,
} canopen_302_program_state_t;

/// @brief CiA-302-3 引导加载器配置。
struct canopen_302_config
{
    uint32_t program_size;      ///< 固件最大长度，单位字节
    uint32_t software_id;       ///< 当前固件版本/标识
    void (*on_start)(void);     ///< 在应用应当开始运行时被调用
    void (*on_clear)(void);     ///< 用于擦除 flash 时被调用
    error_t (*on_write)(const uint8_t *data, uint32_t offset,
                        uint32_t len, bool last); ///< 写入一个数据块
    void (*on_verify)(bool *ok); ///< 烧写完成后被调用以进行校验
};

/// @brief CiA-302-3 引导加载器运行时上下文。
struct canopen_302
{
    canopen_302_program_state_t state;
    uint32_t write_offset;       ///< 当前写入位置，单位字节
    uint32_t program_size;       ///< 来自 config
    uint32_t software_id;        ///< 来自 config
    struct canopen_302_config config;
};

/// @brief 初始化一个 CiA-302-3 引导加载器实例。
/// @param self [out] 由调用方拥有的存储空间，在实例存活期间保持有效。
/// @param config [in] 同步消费的引导加载器配置。
void canopen_302_init(struct canopen_302 *self,
                      const struct canopen_302_config *config);

/// @brief 通过 CiA-302-3 对象字典路由一个对象字典请求。
/// @param self [in,out] 已初始化的引导加载器实例。
/// @param req [in,out] 对象字典请求；操作与数据被同步消费/返回。
/// @return 成功返回 CANOPEN_ABORT_NONE，未被占用的对象返回 CANOPEN_ABORT_NOT_EXIST，或返回具体的中止码。
canopen_abort_code_t canopen_302_od(struct canopen_302 *self,
                                    struct canopen_od_request *req);

#endif /* CANOPEN_ENABLE_302 */

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_SLAVE_302_H_ */
