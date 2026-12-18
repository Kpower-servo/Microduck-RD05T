# utservo SIL 测试报告

## 测试环境

| 项目 | 值 |
|------|-----|
| 编译器 | gcc 16.1.0 (MSYS2 UCRT64) |
| 编译选项 | `-std=c11 -Wall -Wextra -Werror -g -O0` |
| 断言模式 | `UTSERVO_ASSERT_MODE=1` (返回错误码) |
| 测试日期 | 2026-08-02 |

## 测试结果汇总

| 类别 | 测试数 | 通过 | 失败 |
|------|--------|------|------|
| 初始化 | 5 | 5 | 0 |
| 命令组包 | 4 | 4 | 0 |
| 响应解析 | 3 | 3 | 0 |
| CRC32 | 1 | 1 | 0 |
| 边界/错误 | 8 | 8 | 0 |
| 鲁棒性 | 3 | 3 | 0 |
| 集成 | 1 | 1 | 0 |
| 压力 | 1 | 1 | 0 |
| **总计** | **26** | **26** | **0** |

```
=== utservo SIL Tests ===
  [1/26] test_init_default ...   PASS
  [2/26] test_init_null_self ...   PASS
  [3/26] test_init_null_config ...   PASS
  [4/26] test_init_invalid_id ...   PASS
  [5/26] test_init_create_delete ...   PASS
  [6/26] test_build_command_ok ...   PASS
  [7/26] test_build_command_broadcast ...   PASS
  [8/26] test_build_command_min_values ...   PASS
  [9/26] test_build_command_max_values ...   PASS
  [10/26] test_parse_response_ok ...   PASS
  [11/26] test_parse_response_timeout_flag ...   PASS
  [12/26] test_parse_response_locked_mode ...   PASS
  [13/26] test_crc32_golden ...   PASS
  [14/26] test_build_command_buf_too_small ...   PASS
  [15/26] test_build_command_invalid_id ...   PASS
  [16/26] test_build_command_null ...   PASS
  [17/26] test_parse_response_buf_too_small ...   PASS
  [18/26] test_parse_response_bad_header ...   PASS
  [19/26] test_parse_response_bad_crc ...   PASS
  [20/26] test_parse_response_null ...   PASS
  [21/26] test_parse_response_voltage_boundary ...   PASS
  [22/26] test_parse_response_malformed ...   PASS
  [23/26] test_parse_response_truncated ...   PASS
  [24/26] test_parse_response_recovery ...   PASS
  [25/26] test_integration_build_crc ...   PASS
  [26/26] test_stress_random ...   PASS
=== 26/26 passed ===
```

## 测试覆盖详情

### 1. 初始化 (5)

- **test_init_default**: 有效配置初始化成功，motor_id 正确复制
- **test_init_null_self**: NULL self 返回 EINVAL
- **test_init_null_config**: NULL config 返回 EINVAL
- **test_init_invalid_id**: motor_id=16 返回 EINVAL；motor_id=15 (广播) 有效
- **test_init_create_delete**: create/delete 生命周期完整，delete 后句柄清零

### 2. 命令组包 (4)

- **test_build_command_ok**: 生成 20 字节帧，帧头/CRC 正确，未污染邻接字节
- **test_build_command_broadcast**: ID=15 广播命令正确编码
- **test_build_command_min_values**: 全零命令正常生成
- **test_build_command_max_values**: INT16_MIN/INT16_MAX/INT32_MIN 极值命令，mode 字节各字段正确保留

### 3. 响应解析 (3)

- **test_parse_response_ok**: 26 字节帧正确解析所有字段（motor_id, mode, temp, sensor, voltage, torque, speed, position, error_code, output_pos, warning）
- **test_parse_response_timeout_flag**: timeout 标志位正确检测
- **test_parse_response_locked_mode**: 锁定模式、最大电压、警告码正确解析

### 4. CRC32 (1)

- **test_crc32_golden**: 4 个黄金向量验证通过
  - 最小命令 (FE EE + 14×00): `0x79204680`
  - 全 FF (16 字节): `0xA79C3203`
  - 全零 (20 字节): `0x4E26540F`
  - "Hello World! 1234": `0x308CC57E`

### 5. 边界/错误 (8)

- **test_build_command_buf_too_small**: 缓冲区不足返回 ENOSPC
- **test_build_command_invalid_id**: motor_id>15 返回 EDOM
- **test_build_command_null**: NULL cmd/buf 返回 EINVAL
- **test_parse_response_buf_too_small**: 25 字节缓冲区返回 ENOSPC
- **test_parse_response_bad_header**: 错误帧头返回 EINVAL
- **test_parse_response_bad_crc**: CRC 破坏返回 EINVAL
- **test_parse_response_null**: NULL 参数返回 EINVAL
- **test_parse_response_voltage_boundary**: 电压 raw=0 → 0.0V, raw=255 → 127.5V

### 6. 鲁棒性 (3)

- **test_parse_response_malformed**: 10000 次随机 26 字节输入，无崩溃
- **test_parse_response_truncated**: 0 到 25 字节所有截断长度均正确拒绝
- **test_parse_response_recovery**: 畸形帧后紧跟合法帧，正确恢复解析

### 7. 集成 (1)

- **test_integration_build_crc**: 命令组包 → 帧结构验证 → CRC 自洽性验证

### 8. 压力测试 (1)

- **test_stress_random**: 1,000,000,000 次随机帧（随机长度 0-27），无崩溃、无内存损坏，测试后功能正常
- 种子: 1785685043

## 已知限制

| 项目 | 状态 |
|------|------|
| 位域布局假设 (mode 字节内 id/status/timeout 位序) | 基于手册 LE 位域约定，未经真实硬件验证 |
| CRC32 覆盖范围 (响应帧字节 2-21) | 基于手册结构体布局推导 |
| kd/kp 取值范围受限 (int16_t) | 协议固有限制，非组件缺陷 |
| 减速比换算 | 由调用方处理，组件不涉及 |

## 结论

utservo 组件 SIL 测试 **26/26 全部通过**，编译 `-Werror` 零警告。所有公共 API 均有覆盖，边界/错误路径已验证，压力测试 1B 次迭代无崩溃。组件可合并。
