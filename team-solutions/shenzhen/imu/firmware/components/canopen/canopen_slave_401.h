/// @file  canopen_slave_401.h
/// @brief 经典 CANopen CiA-401 I/O 模块剖面。
#ifndef _CANOPEN_SLAVE_401_H_
#define _CANOPEN_SLAVE_401_H_

#include "canopen_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief CiA-401 I/O 模块配置。
struct canopen_401_config
{
    uint8_t digital_in_count;
    uint8_t digital_out_count;
    uint8_t analog_in_count;
    uint8_t analog_out_count;
    uint16_t analog_resolution;
    uint8_t (*on_read_di)(uint8_t port);
    void (*on_write_do)(uint8_t port, uint8_t value);
    uint16_t (*on_read_ai)(uint8_t channel);
    void (*on_write_ao)(uint8_t channel, uint16_t value);
};

/// @brief CiA-401 I/O 模块实例。
struct canopen_401
{
    struct canopen_401_config config;
};

/// @brief 初始化一个 CiA-401 I/O 模块实例。
/// @param self 由调用方拥有的存储空间。
/// @param config 同步消费的独立配置。
void canopen_401_init(struct canopen_401 *self,
                      const struct canopen_401_config *config);

/// @brief CiA-401 对象字典回调 —— 处理 0x6000、0x6200、0x6401、0x6411。
/// @param self 已初始化的 401 实例。
/// @param req 同步消费的对象字典请求。
/// @return 成功返回 CANOPEN_ABORT_NONE，无法识别的对象返回 CANOPEN_ABORT_NOT_EXIST。
canopen_abort_code_t canopen_401_od(struct canopen_401 *self,
                                    struct canopen_od_request *req);

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_SLAVE_401_H_ */
