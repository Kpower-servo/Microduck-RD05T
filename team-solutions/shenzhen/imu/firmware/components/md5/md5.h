/// @file  md5.h
/// @brief MD5 摘要接口。
#ifndef _MD5_H_
#define _MD5_H_

#include "md5_define.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C"
{
#endif

/// @brief 计算输入缓冲区的 MD5 摘要。
/// @param md5_out [out] 输出缓冲区，容量须能容纳 16 字节摘要。
/// @param data [in] 输入数据缓冲区；仅当 len 为 0 时才允许为 NULL。
/// @param len [in] 输入长度，单位为字节。
/// @return 成功返回 0，指针无效时返回 `EINVAL`。
error_t md5(void *md5_out, const void *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* _MD5_H_ */
