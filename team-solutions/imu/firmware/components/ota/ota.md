# ota 组件

## 版本锁定

当前实现状态：**已解锁：2026-09-15 零步进契约修复，待提交后更新实现基准**

实现基准 Git 哈希：`53e2e5b0aba86ebc1f4bac17b7122bf671c53f2b`

该哈希保留为本次修改前的历史基准。本次按用户要求修改 `elapsed_us == 0`
的可观察行为，显式解锁；验证证据记录在 `SIL_REPORT.md`。后续公共接口、
状态转换、超时语义、Flash 写入契约、摘要流程或回调行为修改仍需显式说明，
重新运行全部 OTA SIL、三种 assert 模式、Arm 严格编译和公共头独立包含
检查，再更新实现基准哈希。

## 适用范围

`ota` 是与传输协议无关的固件更新状态机。调用方拥有 `struct ota`、应用区
布局、元数据存储、传输命令以及目标相关跳转流程。

## 初始化与配置

`ota_init()` 只校验独立的调用方配置对象，不读取 `self` 的任何旧字节。
`self` 首次调用前可以包含任意数据。有效配置校验后，实例先通过 `memset`
清空，再赋值配置并建立初始状态；无效配置返回 `EINVAL`，原实例不变。
配置对象不得位于 `self` 内部。

所有回调均为必需项：

| 字段 | 契约 |
|---|---|
| `app_base_addr/app_end_addr` | 非零起始地址的可直接读取闭区间，容量必须能用 `uint32_t` 表示 |
| `app_timeout` | 进入 `WAIT` 后等待跳转 APP 的微秒数；0 表示首次 `elapsed_us > 0` 的 `ota_on_step()` 尝试跳转 |
| `transfer_timeout` | `PREPARE/BURN` 的传输空闲超时，单位微秒；0 表示禁用 |
| `flash_alignment` | Flash 写入的偏移和块长度对齐要求，必须是 2 的幂；组件默认值为 4 |
| `on_flash_erase` | 同步擦除 `[addr, addr + len)`，成功返回 0 |
| `on_flash_write` | 同步写入恰好 `len` 字节，成功返回 0 |
| `on_firmware_info_read` | 填充已存镜像长度和 16 字节 MD5 |
| `on_firmware_info_write` | 元数据持久化完成后返回 `true` |
| `on_jump_app` | 完成平台反初始化、向量表/MSP 设置并跳转，正常情况下不返回 |

应用区必须能通过普通指针读取，因为初始化校验和 `ota_md5_update()` 会直接
计算该区域摘要。

## 状态机

```text
init -> WAIT   已存元数据与应用区匹配
     -> ENTER  无有效应用镜像

ENTER --firmware_size--> PREPARE --firmware_erase--> BURN
BURN  --全部字节写入 + md5_update--> CHECK
CHECK --jump_app/元数据写入--> WAIT
ENTER --jump_app/有效镜像重验--> WAIT
```

## 完整状态定义

| 状态 | 进入条件 | 当前有效数据 | 允许的状态操作 | 正常离开条件 |
|---|---|---|---|---|
| `WAIT` | 初始化或 `ota_jump_app()` 重新读取元数据，并确认应用区 MD5 匹配 | `firmware_length`、`firmware_md5`、`timeout_count` | `ota_on_step()` 消耗 APP 等待计时；`ota_jump_app()` 重新装载等待计时；`ota_enter()` 主动进入升级 | 等待计时到期后，在调用跳转回调前进入 `ENTER` |
| `ENTER` | 无有效应用镜像、主动调用 `ota_enter()`、传输超时、擦除失败，或跳转回调意外返回 | 没有活动传输；通常长度、进度、传输计时和摘要已清除 | `ota_firmware_size()` 声明新镜像；`ota_jump_app()` 重验已有镜像；`ota_enter()` 可重复清理 | 合法镜像长度进入 `PREPARE`；已有镜像重验成功进入 `WAIT` |
| `PREPARE` | `ota_firmware_size()` 接受 `1..应用区容量` 的镜像长度 | `firmware_length`、`transfer_timeout` | `ota_firmware_erase()`；`ota_on_step()` 消耗传输计时；`ota_enter()` 中止 | 擦除成功进入 `BURN`；擦除失败或超时进入 `ENTER` |
| `BURN` | 应用区擦除成功 | `firmware_length`、`firmware_written`、`transfer_timeout` | 连续调用 `ota_firmware_write()`；完整写入后调用 `ota_md5_update()`；`ota_on_step()` 消耗传输计时；`ota_enter()` 中止 | 摘要计算成功进入 `CHECK`；传输超时进入 `ENTER` |
| `CHECK` | 全部声明字节已写入，并且 `ota_md5_update()` 计算摘要成功 | `firmware_length == firmware_written`、`firmware_md5` | 调用方校验摘要、签名、版本和防回滚条件后调用 `ota_jump_app()`；`ota_enter()` 放弃结果 | 元数据写入并重验成功进入 `WAIT`；元数据失败保留 `CHECK` |

`ota_on_step()` 在 `ENTER` 和 `CHECK` 中不改变状态。状态不允许的固件操作返回
`ENOTSUP`。`ota_enter()` 可从任何已初始化状态调用，并统一清除当前传输后进入
`ENTER`。

## 运行字段

| 字段 | 含义与有效期 |
|---|---|
| `config` | 初始化时按值复制的固定配置；直到下一次 `ota_init()` 前保持不变 |
| `initialized` | `ota_init()` 成功后为 `true`；其他运行 API 以此确认实例可用 |
| `state` | 当前五态状态机位置 |
| `timeout_count` | 仅在 `WAIT` 中有意义，剩余跳转微秒数，来源为 `config.app_timeout` |
| `transfer_timeout` | 仅在 `PREPARE/BURN` 中参与超时判断，剩余传输微秒数，来源为 `config.transfer_timeout` |
| `firmware_length` | `PREPARE/BURN/CHECK` 中表示本次声明长度；`WAIT` 中表示已验证 APP 长度 |
| `firmware_written` | `BURN` 中表示已成功提交的连续字节数；`CHECK` 中等于 `firmware_length` |
| `firmware_md5` | 仅在 `ota_md5_update()` 成功后的 `CHECK`，或已验证镜像对应的 `WAIT` 中具有已验证含义 |

`ota_md5()` 只返回实例内部缓冲区地址，不证明摘要当前有效。调用方只能在
`ota_md5_update()` 返回 0 后使用它校验本次下载镜像；下一次进入、重置、
重新初始化或重新计算会改变其内容。

## 接口状态矩阵

| 接口 | 可用前提 | 成功结果 |
|---|---|---|
| `ota_init(self, config)` | 独立且完整的外部配置 | 清空旧对象，复制配置，校验存量 APP 后进入 `WAIT` 或 `ENTER` |
| `ota_create(config)` | 与 `ota_init()` 相同 | 分配一个实例并走同一初始化路径 |
| `ota_delete(&self)` | 对象来自 `ota_create()`，且实例静止 | 释放实例并将调用方句柄置为 `NULL` |
| `ota_on_step(self, elapsed_us)` | 已初始化 | `elapsed_us == 0` 时无动作；正值在 `WAIT` 处理 APP 等待，在 `PREPARE/BURN` 处理传输超时，其他状态无动作 |
| `ota_enter(self)` | 已初始化 | 中止并清理当前传输，进入 `ENTER` |
| `ota_firmware_size(self, size)` | `ENTER` | 保存合法镜像长度并进入 `PREPARE` |
| `ota_firmware_erase(self)` | `PREPARE` | 同步擦除声明范围并进入 `BURN` |
| `ota_firmware_write(self, offset, data, len)` | `BURN`，且 offset 连续、范围和对齐合法 | 写入恰好一个数据块，推进 `firmware_written` 并重装传输计时 |
| `ota_md5_update(self)` | `BURN`，且全部声明字节已经写入 | 计算应用区摘要并进入 `CHECK` |
| `ota_md5(self)` | 已初始化 | 返回内部摘要缓冲区；摘要有效性由当前状态和前序操作决定 |
| `ota_jump_app(self)` | `CHECK`、`ENTER` 或 `WAIT` | `CHECK` 写入元数据并重验；`ENTER` 重验已有镜像；`WAIT` 重装 APP 等待计时 |

## 计时边界

- `ota_on_step(self, elapsed_us)` 的 `elapsed_us` 是自上次调用经过的微秒数；
- `elapsed_us == 0`：已初始化实例的所有状态均不改变，计时器、传输进度和
  回调均无动作；重复零步同样如此。NULL 和未初始化对象仍按原契约报错；
- `app_timeout == 0`：首次 `elapsed_us > 0` 的 `ota_on_step()` 调用跳转
  回调，不额外增加等待时间；仅有零步调用不会跳转；
- `app_timeout == N` 且 `N > 0`：`WAIT` 累计 `elapsed_us` 达到 `N` 微秒后跳转；
- `transfer_timeout == 0`：禁用传输空闲超时；
- `transfer_timeout == N` 且 `N > 0`：`PREPARE/BURN` 累计 `elapsed_us` 达到
  `N` 微秒且期间无成功擦除或写入时中止传输；
- `ota_firmware_size()`、擦除成功和每次写入成功都会把剩余传输超时重置为
  `config.transfer_timeout`。

正步长达到或超过剩余等待时间时只触发一次跳转或超时清理，包括
`elapsed_us == UINT32_MAX`。跳转回调意外返回后保持 `ENTER`，后续正步或
零步均不自动重试。若要再次尝试，调用方必须通过 `ota_jump_app()` 重验镜像
并重新进入 `WAIT`。

兼容性变化：旧实现的 `app_timeout == 0` 会在下一次零步调用中跳转；现改为
首次正步调用才跳转。函数签名、对象布局及正超时边界保持兼容；依赖
`ota_on_step(self, 0)` 主动触发跳转的调用方应改为持续提供真实经过的微秒数，
不要伪造时间增量。

## 失败后的状态

| 失败位置 | 返回值 | 状态和数据结果 |
|---|---|---|
| 配置或初始化参数无效 | `EINVAL` | 不清空、不修改原实例 |
| 镜像长度、offset、长度或对齐无效 | `EINVAL` | 不调用 Flash 回调，不推进状态或进度 |
| 当前状态不允许该操作 | `ENOTSUP` | 状态不变 |
| 擦除回调失败 | `ENODEV` | 清除本次传输并进入 `ENTER` |
| 写入回调失败 | `ENODEV` | 保留 `BURN` 和原 `firmware_written`，允许相同 offset 精确重试 |
| 镜像尚未完整写入 | `ENODEV` | 保留 `BURN` |
| MD5 计算失败 | 对应摘要错误 | 保留 `BURN`，不提交 `CHECK` |
| 元数据写入失败 | `ENODEV` | 保留 `CHECK` 和已计算摘要，允许重试 |
| `ENTER` 中没有可重验的有效 APP | `ENODEV` | 保持 `ENTER` |
| `on_jump_app` 意外返回 | `ENODEV` | 保持 `ENTER`，不自动再次跳转 |

`on_jump_app` 的合规契约是不返回。若该回调违规返回，组件只保证返回 `ENODEV`
并保持 `ENTER`；调用方不得继续把缓冲区中可能保留的旧长度或摘要当作本次升级
结果。调用 `ota_enter()` 或重新初始化可以建立明确的全新升级入口状态。

`ENTER` 状态下请求 `ota_jump_app()` 会重新读取元数据并校验应用区；只有有效
镜像进入 `WAIT` 时返回 `0`，无有效镜像时保持 `ENTER` 并返回 `ENODEV`。

`ota_enter()` 中止当前传输并回到 `ENTER`，用于已有有效 APP 时主动进入升级
模式，也可用于放弃未完成的升级。`PREPARE` 或 `BURN` 状态的传输超时执行
同样清理。`ota_firmware_size()`、擦除成功和每次写入成功都会从
`config.transfer_timeout` 重新装载当前剩余超时；每次 `ota_on_step()` 按
`elapsed_us` 递减剩余超时。

固定超时只在 `struct ota_config` 中配置。`ota_init()`、`ota_create()` 和
`ota_jump_app()` 不接收额外 timeout 参数，也不提供运行期 timeout setter。

无效重初始化在清空实例前返回，保持旧实例可用；两个独立外部有效配置可以连续
初始化同一对象，第二次初始化必须建立全新的运行状态。

## 写入契约

- 固件长度范围为 `1..应用区容量`；
- `offset` 必须等于已提交字节数，并且按 `flash_alignment` 对齐；
- 非末包长度必须是 `flash_alignment` 倍数，末包可以不足；
- 数据包必须完整位于声明镜像和应用区内，不进行静默裁剪；
- 回调失败不推进进度，成功写入重新装载传输超时；
- 全部声明字节提交前，`ota_md5_update()` 返回 `ENODEV`。

擦除失败会清除长度、进度、计时和摘要并返回 `ENTER`。写入失败保留当前偏移，
允许精确重试。元数据失败保留 `CHECK`，允许再次持久化。

## 调用顺序

```text
ota_init
-> ota_enter                 已有有效 APP 且需要开始升级时调用
-> ota_firmware_size
-> ota_firmware_erase
-> ota_firmware_write        按连续 offset 重复调用
-> ota_md5_update
-> 调用方比较摘要并完成签名、版本和防回滚校验
-> ota_jump_app
-> 周期调用 ota_on_step
-> on_jump_app
```

## 回调与重入

回调同步执行。回调期间不得重入同一实例的运行期 API，也不得对同一实例调用
`ota_init()`、`ota_delete()` 或其他生命周期操作；组件不为这些调用方违约
增加处理标志或代际防护。不同实例相互独立；无关任务或 ISR 并发访问同一
实例需要调用方串行化。

`ota_md5()` 返回实例内部摘要地址，在下一次重置或更新前有效。写入数据只需
在 `ota_firmware_write()` 调用期间保持有效。若跳转回调意外返回，
`ota_on_step()` 返回 `ENODEV`、进入 `ENTER`，且不会自动重试。

## 安全边界

MD5 只能检测非对抗性意外损坏，不能证明固件真实性。产品在
`ota_jump_app()` 前必须完成可信签名、版本/防回滚策略和启动地址校验。
签名、密钥管理、包认证、向量表验证和安全启动认证不属于本组件。

## 有意排除

- **传输进度持久化**：不保存 `firmware_written` 到非易失存储。BURN 阶段掉电后
  进度归零，需从头重传。排除原因：目标芯片存储空间不足以支持进度快照；
  调用方若需断点续传应在传输协议层自行实现。

## 错误码

- `EINVAL`：指针、配置、范围、顺序、对齐或长度无效；
- `ENODEV`：实例尚未初始化；
- `ENOTSUP`：当前状态不支持该操作；
- `ENODEV`：镜像尚未完整提交；
- `ENODEV`：Flash、元数据或跳转流程失败。

## 动态对象

`ota_create(config)` 只为 `struct ota` 分配内存，并调用同一个
`ota_init()` 建立完整状态；分配或初始化失败时返回 `NULL`。配置按值复制，
Flash 区域和回调目标仍归调用方所有。`ota_delete()` 只接受
`ota_create()` 返回的对象，成功后释放对象并将句柄置为 `NULL`，不会释放或
擦除借用的 Flash。删除只能在实例静止且无回调、无并发访问时执行；该前提
由调用方保证。
