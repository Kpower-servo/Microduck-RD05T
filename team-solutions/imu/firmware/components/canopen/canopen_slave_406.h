/// @file  canopen_slave_406.h
/// @brief 经典 CANopen CiA-406 编码器剖面。
#ifndef _CANOPEN_SLAVE_406_H_
#define _CANOPEN_SLAVE_406_H_

#include "canopen_define.h"

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief CiA-406 编码器配置。
struct canopen_406_config
{
    uint32_t encoder_type;    ///< 0=增量式，1=单圈绝对值，2=多圈绝对值
    uint32_t resolution;
    uint32_t max_revolution;
    int32_t (*on_read_position)(void);
    int32_t (*on_read_velocity)(void);
    void (*on_set_preset)(int32_t value);
};

/// @brief CiA-406 编码器实例。
struct canopen_406
{
    struct canopen_406_config config;
};

/// @brief 初始化一个 CiA-406 编码器实例。
/// @param self 由调用方拥有的存储空间。
/// @param config 同步消费的独立配置。
void canopen_406_init(struct canopen_406 *self,
                      const struct canopen_406_config *config);

/// @brief CiA-406 对象字典回调 —— 处理 0x6003、0x6004、0x6500..0x6505、0x6509。
/// @param self 已初始化的 406 实例。
/// @param req 同步消费的对象字典请求。
/// @return 成功返回 CANOPEN_ABORT_NONE，无法识别的对象返回 CANOPEN_ABORT_NOT_EXIST。
canopen_abort_code_t canopen_406_od(struct canopen_406 *self,
                                    struct canopen_od_request *req);

#ifdef __cplusplus
}
#endif

#endif /* _CANOPEN_SLAVE_406_H_ */
