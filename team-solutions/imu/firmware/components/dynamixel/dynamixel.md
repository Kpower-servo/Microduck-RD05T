# dynamixel 组件

## 范围和责任

这是 DYNAMIXEL Protocol 2.0 从站协议层，负责流重组、CRC、字节填充、请求结构校验、Ping、未知指令应答、普通和 Fast Sync/Bulk 分发及应答排程。应用负责控制表、权限、寄存器取值、Status Return Level、Reg Write/Action 队列以及 Reset/Reboot/Clear/Backup 业务动作。协议层不等于某个舵机型号的完整固件。

依据：[官方 Protocol 2.0](https://emanual.robotis.com/docs/en/dxl/protocol2/) 和 [SDK 固定版本](https://github.com/ROBOTIS-GIT/DynamixelSDK/tree/e1252983b43d87ed56cb25e38a12c835e53cd933)。Ping 使用按应答包线上时间计算的本组件时隙；Sync/Bulk/Fast 只按请求成员顺序和已收到的前驱帧推进，不使用 baud 时隙。

## 接口和所有权

五个公开函数负责生命周期、接收和计时，权威注释见 `dynamixel.h`。应用在配置中提供读写回调，返回业务结果后由组件自动构造和排程应答。

| 接口 | 行为 |
|---|---|
| `dynamixel_init(self, config)` | 校验独立配置，清空任意旧对象并复制配置 |
| `dynamixel_create(config)` | 分配一个实例并使用相同初始化路径 |
| `dynamixel_delete(&self)` | 释放 create 返回的实例并清空句柄 |
| `dynamixel_on_recv(self, data, len)` | 接收任意分块总线字节；len=0 无副作用 |
| `dynamixel_on_step(self, elapsed_us)` | 推进实际经过的微秒；0 完全无副作用 |

`config` 不得指向 `self` 内部。初始化不读取旧实例、不保留旧 pending。需要改变 ID、波特率或延迟时，在实例静止时使用独立配置重新初始化，不要直接改写实例中的缓存配置。

同实例接口必须串行；调用方负责线程/ISR 间临界区。所有回调均同步执行，回调期间不允许调用同实例的 recv/step/init/delete，也不允许修改实例配置或协议状态。回调可以读取 `self->id`、`self->instruction` 和 `self->member_index` 来选择业务策略。不同实例独立。

读请求描述符本身为只读，但 `request->data` 指向组件拥有的可写输出存储，必须在回调返回前填满。读请求描述符和其输出存储只在 on_read 返回前有效。写入请求结构体及其 data 只在 on_write 返回前有效；Reg Write 如需保留到 Action，必须复制 data。on_send 的数据只在回调期间有效，异步 DMA/队列驱动必须复制。普通应答传入完整包，Fast 后继传入追加片段；驱动必须原样发送，不能补头或补 CRC。

| 回调 | 输入与职责 |
|---|---|
| `on_read(self, request)` | 接收 `const struct dynamixel_read *`；`request->addr` 为 CPU 字节序地址，`request->data` 是 `request->length` 字节的可写输出，成功时必须全部填满 |
| `on_write(self, request)` | request 含 CPU 字节序 addr、纯数据 data/length 和 reg；reg=false 表示普通、Sync/Bulk 立即写入，reg=true 表示登记到后续 Action |
| `on_control(self, instruction, data, len)` | Action、Reboot、Factory Reset、Clear、Backup；固定参数长度已检查，选项语义由应用处理 |
| `on_send(data, len)` | 发送组件生成的普通状态包或 Fast 片段；签名保持不变 |

业务回调返回 `error_t`：0 表示成功；1..255 按原始协议状态字节处理，包括 Alert 位，不映射为 errno。仅 Alert（0x80）仍是成功读取，携带全部数据。负 errno（如 `-EINVAL`）取消本次回应，但不撤销回调已经执行的业务操作；这也可用于应用的 Status Return Level 策略。大于 255 的结果违反回调契约，组件丢弃该回应。NULL 关闭对应业务，不调用、不回包；NULL on_send 只关闭发送，已启用的业务回调仍可执行。

半双工 Fast 传输期间不要把本机 TX 电气回声作为新的 RX 重复喂入；组件需要的是其它设备的真实总线字节，原始片段无法区分本机回声与下一成员数据。

## 配置与容量

| 配置 | 含义 |
|---|---|
| id | 0..252 |
| model_number / firmware_version | 自动 Ping 身份 |
| timeout | 接收不完整包的字节间超时，单位 us；0 禁用，最大 65535 |
| baud | 只用于广播 Ping 的响应时隙；取 `dynamixel_baud_t` 枚举，仅支持 8 个固定波特率；`DYNAMIXEL_BAUD_DISABLED` 表示 Ping 不追加时隙 |
| return_delay_us | 本机 RDT，适用于单播回复、组读/Fast 首成员，不做上限截断；0 使用宏默认值，默认 500 us。仅广播 Ping 的时隙基数以 `DYNAMIXEL_BACKOFF_MAX_US` 为界 |
| on_send / on_read / on_write / on_control | 可选同步回调，规则见上表 |

官方字节间间隔超过 1.5 ms 时应重新收包。UART 接入须按实际字节时间推进计时并配置 timeout；USB 聚合传输缺少逐字节时间戳时，不能声称具有物理 UART 字节间定时精度。`timeout` 是唯一的不完整接收超时；0 禁用该超时。尚未完成的 Ping 相关接收帧会暂缓待发 Ping，直到帧完成或 `timeout` 清除残片，因此 `timeout=0` 且残片永不补齐时，该待发 Ping 也会一直等待。Fast 前驱和剩余流同样只受 `config.timeout` 控制，不另算整链期限。

`DYNAMIXEL_BUFFER_SIZE` 默认 256，范围 11..65542。线上 Length 为 16 位，完整包另有 7 字节前缀。内部 RX 索引、TX 总长度为 32 位，不在 65536 边界回绕。普通请求和填充后的普通应答必须完整放入缓冲区。253 个成员的 Sync Read 请求至少 267 字节，需要增大配置。接收缓冲填满时丢弃最旧的 1 个字节腾出空间继续接收；正在组装的帧可能因此损坏，由 `timeout` 超时或后续帧头重同步恢复，不会越界或死锁。

Fast 请求必须装入缓冲区，聚合应答则流式处理，允许超过缓冲区。仅本机段需要容纳：首成员为读取长度+12，后继为读取长度+4；聚合 Length `1+Σ(读取长度+4)` 不得超过 65535。实例包含接收、发送缓冲区、成员表及 Fast 状态；没有按包 malloc 或可变长栈数组，配置容量时应计入完整实例 RAM（320 容量、32 位目标约 1.5 KB）。

## 代码结构与阅读入口

本组件采用有状态单模块结构：实例存储由调用方持有，也支持 create/delete。文件先放私有实现，最后放五个公开入口；不设置内部头文件或函数指针分发表。请求描述符是 .c 内的只读临时对象，仅记录原始请求身份及参数。组处理函数用局部变量保存本机序号、地址、长度和数据，不改写原始请求含义。

### 实例状态字段的所有权

控制代码结构时按下表定位唯一写者；除 `timeout_us` 外，任何字段都只在表列出的函数中发生变化。

| 字段组 | 唯一写者（置位/清零） | 触发条件 |
|---|---|---|
| `id / instruction / member_index / broadcast_next_index / broadcast_member_ids` | `_dynamixel_accept_request` | 每个通过完整校验的新请求整体替换 |
| `index / rx_skip` | `_dynamixel_analysis`、`_dynamixel_remove_prefix`、`dynamixel_on_recv`、`dynamixel_on_step` | 组帧推进与残片清理 |
| `timeout_us` | `_dynamixel_fast_recv`、`dynamixel_on_recv`、`dynamixel_on_step`、`_dynamixel_fast_abort` | 不完整接收的续命与到期 |
| `broadcast_base_us` | `dynamixel_init` | 初始化时截断缓存 |
| `pending / pending_broadcast / pending_length / pending_us` | `_dynamixel_schedule_reply`（置）、`_dynamixel_pending_step`（清）、`_dynamixel_accept_request` 与 `_dynamixel_fast_abort`（作废） | 应答排程的唯一计时器 |
| `fast_active / fast_waiting / fast_receiving / fast_crc / fast_total_length / fast_rx_count / fast_segment_index / fast_segment_offset / fast_received_crc` | `_dynamixel_start_fast_read`（置）、`_dynamixel_fast_recv`（推进）、`_dynamixel_fast_abort`（清）、`_dynamixel_pending_step`（发送后置 remaining） | Fast 链生命周期 |
| `fast_remaining` | `_dynamixel_pending_step`（置）、`dynamixel_on_recv`（消耗）、`_dynamixel_fast_abort`（清） | 本机段发出后的后继排空 |
| `fast_lengths` | `_dynamixel_handle_sync_read` / `_dynamixel_handle_bulk_read` | Fast 请求校验通过后填充 |
| `rx_buffer / tx_buffer` | 接收路径与应答构造路径 | 见下方调用图 |

`broadcast_next_index` 兼有两种语义，由 `member_index` 区分：组读时是请求列表中下一个待确认前驱的下标；广播 Ping 时是已听到的最大 ID 时隙序号加一。`fast_waiting` 与 `fast_receiving` 只在 Fast 链等待前驱期间同时为真；`fast_active` 是链的总开关，超时或新请求都会将其作废。

普通请求的阅读顺序是：

```text
dynamixel_on_recv
  -> _dynamixel_analysis          组帧、目标/长度校验、CRC、去填充
  -> _dynamixel_dispatch          switch 选择功能
  -> _dynamixel_handle_*          校验该功能的全部参数
  -> _dynamixel_accept_request    提交请求状态，替换旧请求
  -> on_read / on_write / on_control
                                 应用同步读写并返回协议状态
  -> _dynamixel_status_reply / _dynamixel_fast_reply
  -> _dynamixel_schedule_reply    立即发送或设置唯一待发计时
  -> dynamixel_on_step
  -> _dynamixel_pending_step      延迟到期且成员前驱满足后调用 on_send
```

`_dynamixel_dispatch()` 不解析成员列表、不计算 CRC、不初始化 Fast 链。读写处理分支各自完成校验后才提交状态；未知指令在 default 分支按既有规则处理。

上图展示业务请求路径。Ping 和未知单播指令不调用业务回调，而是提交请求后直接调用 `_dynamixel_status_reply()` 生成自动回复。

| 功能 | 处理函数 | 校验和执行边界 |
|---|---|---|
| Ping | `_dynamixel_handle_ping()` | 零参数，自动回复型号和固件版本 |
| Read | `_dynamixel_handle_read()` | 单播、四字节参数、非零长度和地址范围；解码后调用 on_read |
| Write / Reg Write | `_dynamixel_handle_write()` | 地址和非空数据、地址范围；解码后调用 on_write，request.reg 区分立即写入和登记 |
| Sync Read / Fast Sync Read | `_dynamixel_handle_sync_read()` | 公共地址/长度、全部成员唯一性、本机位置；Fast 另检查聚合与本机片段容量 |
| Bulk Read / Fast Bulk Read | `_dynamixel_handle_bulk_read()` | 每个成员独立地址/长度、完整尾部；校验后才保存 Fast 成员长度 |
| Sync Write | `_dynamixel_handle_sync_write()` | 公共地址/长度、每个 ID 和等长数据；全部合法后交付本机片段 |
| Bulk Write | `_dynamixel_handle_bulk_write()` | 每个 ID、地址、长度和数据；全部合法后交付本机片段 |
| Action / Reboot / Reset / Clear / Backup | `_dynamixel_handle_control()` | 由 switch 指定固定参数长度，业务语义交给应用 |

普通 Read/Write 不再经过组成员处理，也不在分发层声明组成员暂存数组。组请求在找到本机后仍继续检查尾部；暂存属于当前函数，拒绝请求不会取消原 pending 或调用业务回调。Bulk Read、Sync Write、Bulk Write 的局部成员数组按 RX 能容纳的最短条目数确定编译期容量，上限 253；极小配置保留一个数组元素，报文仍由接收容量和格式校验拒绝。普通 Bulk Read 不填充 Fast 长度表；公开实例中的成员表容量和写请求元数据保持不变。

### 一份延迟计时，按功能选择时序

Ping 在自己的处理函数选择延迟；共享读执行路径 `_dynamixel_read()` 选择单播、普通组读或 Fast 首段/后继段延迟；写和控制操作使用本机 RDT。组包函数通过参数接收 `delay_us`，不再二次按指令分发，完成编码后都交给 `_dynamixel_schedule_reply()`。该函数是唯一设置 `pending=true` 的位置，`_dynamixel_pending_step()` 是唯一推进待发倒计时的位置。

| 回复类型 | 延迟选择 | 发送条件 |
|---|---|---|
| 普通单播 | 本机 `return_delay_us` | 零延迟同步发送，否则等 step |
| 广播 Ping | RDT + 本机 ID 时隙序号 × 时隙宽度；时隙宽度按波特率查表得到，取 `max(DYNAMIXEL_GUARD_US, 14 字节状态包的 8N1 线上时间)`；`DYNAMIXEL_BAUD_DISABLED` 时为零 | 到期后发送；收到更早 ID 的完整有效状态帧时，按剩余 ID 时隙重锚。接收中的 Ping 相关帧完成或超时前暂缓发送 |
| Sync/Bulk Read 首成员 | 本机 RDT | 到期后发送；不按 baud 增加间隔 |
| Sync/Bulk Read 后继成员 | 零额外延迟 | 仅在请求列表中紧邻的前驱响应到达后释放，再由 `on_step` 发送 |
| Fast 首成员 | 本机 RDT | 到期后发送 |
| Fast 后继成员 | 零额外延迟 | 校验完所有前驱段后释放，再由 `on_step` 发送 |

延迟在同步业务回调返回、应答构造完成后装入唯一计时器；应用不再稍后提交应答。普通与 Fast 读回调都直接填入已校验容量的 TX 参数区；普通应答随后从尾向头就地插入填充字节，Fast 应答无需字节填充。回调返回后待发数据留在 TX，后续前驱接收不会改写它。协议错误时 Fast 数据区仍按请求长度清零。Ping 的前序状态帧会按 ID 时隙重锚；Sync/Bulk 只在顺序中的前驱 ID 到达时释放；Fast 只在前驱段 CRC 校验完成后释放。所有不完整接收状态共用 `config.timeout`，不设置额外空闲间隔或 Fast 整链计时。

公开包前缀、请求和状态包的 MEMORY VIEW 定义在 `dynamixel_define.h`；Fast 段及固定读写/Ping 参数视图仅在 `dynamixel.c` 内定义。各视图均使用 packed 布局和紧随定义的尺寸/偏移断言，多字节字段显式小端转换；CRC 尾部不定义 view，按 `DYNAMIXEL_FRAME_CRC_SIZE` 用小端 `memcpy` 读写。CRC 保留一个带运行初值的函数，以及传入零初值的宏；表为文件级 `static const`。

## 接收校验

普通包为 `FF FF FD 00 ID LengthLE16 Instruction Parameters CRC16`。CRC 多项式 0x8005、初值 0，覆盖填充后的线上内容。先校验 CRC，再从 **Instruction 开始** 去填充；ID/Length 不参与填充。遇到 `FF FF FD` 必须有附加 FD，否则相关请求被拒绝。

包头保存在文件私有 `static const` 数组中；`memchr` 跳过非候选字节，`memcmp` 校验四字节包头。去填充同样先用 `memchr` 定位候选 `FF`，再用 `memcmp` 确认 `FF FF FD`；检查第四字节确实为 `FD` 后，用 `memmove` 将保留的数据段向前压紧。未填充的包不执行搬移，每段数据最多搬移一次，避免每删除一个字节就搬动整个尾部。包尾单独的 `FF` 或 `FF FF` 原样保留，缺少填充字节的完整标记被拒绝。该流程只处理 Instruction 和 Parameters，不扫描 CRC。

完整校验先于请求关联更新、取消旧 pending 和业务回调：

| 指令 | 参数结构 |
|---|---|
| Ping / Action / Reboot | 0 字节 |
| Read | 地址 LE16+非零长度 LE16，恰好 4 字节，禁止广播 |
| Write / Reg Write | 地址 LE16+至少 1 字节数据 |
| Factory Reset | 1 字节选项 |
| Clear / Control Table Backup | 5 字节，具体选项和业务由应用判断 |
| Sync Read / Fast Sync Read | 公共地址、非零长度、非空 ID 列表 |
| Sync Write | 公共地址、非零长度、若干 ID+等长数据 |
| Bulk Read / Fast Bulk Read | 若干 ID+地址 LE16+非零长度 LE16 |
| Bulk Write | 若干 ID+地址 LE16+非零长度 LE16+数据 |

所有 Sync/Bulk 的 Packet ID 必须是 FE；成员 ID 在 0..252 内且不重复。整个列表单遍检查，包括本机之后的尾部。截断、重复、地址加长度超过 65536 都整包拒绝，保留此前合法请求的 pending。列表没有本机则不交付、不回应。重复成员的拒绝不伪造官方未规定的错误码。on_recv 返回 0 表示字节已处理，不表示每个包都被接受，也不直接返回业务回调的状态。

普通外国单播及无关状态包保留快速路径：结构可容纳且整包齐全后按声明长度跳过，不做无用 CRC/去填充。损坏的外国 Length 因而可能掩盖后续包，需要主机超时重试。能推进广播等待的前序状态会校验 CRC；Fast 前缀及各段全部验证。普通 CRC 错误逐字节重同步；timeout 精确到期时最终扫描不完整候选并丢弃残片，以恢复伪头之后的完整合法包。

## 应用分发及普通应答

Ping 自动返回 Model Number LE16+Firmware Version 共 3 字节，不调用业务回调。未知单播自动返回 Instruction Error 0x02，未知广播不回包。

普通组读按请求成员顺序排程，每台设备返回独立状态包。读回调收到归一化的 `struct dynamixel_read` 请求，写回调收到归一化的 `struct dynamixel_write` 请求；应用不需要重新解析协议参数或遍历成员。`self->member_index` 为组列表序号，普通请求为 `DYNAMIXEL_NOT_A_MEMBER`。

每次已接受的请求最多产生一个自动应答，新合法请求替换旧请求和待发回应，拒绝的包保留原状态。写类广播、广播控制均不回应。读成功或仅 Alert 时应答长度等于请求长度；协议错误只返回状态，不带普通读数据。应用应返回协议错误或负 errno，不能返回短数据冒充成功。

普通读的原始应答若超过本机容量，回调前直接生成 DATA_LIMIT；回调成功后若字节填充使应答超容量或 16 位线上 Length，则改发无数据的 DATA_LIMIT。Fast 的本机片段和聚合容量在功能校验阶段检查，不满足时整包拒绝。需要支持更长读取时应配置足够缓冲区。

TX 先用宽整数检查原始长度和填充数，全部通过后才写 TX 存储。无填充时直接 memcpy，有填充时前向复制并插入，避免先复制再倒序搬移整个包。

## Fast Sync Read / Fast Bulk Read

Fast 请求布局与相应普通读一致，应答由所有成员形成一个**不做字节填充**的聚合状态包：

```text
首成员：FF FF FD 00 FE LengthLE16 55 Error ID Data CRC16
后继：                            Error ID Data CRC16
```

每段 CRC 从全局包头累计到本段数据末尾，包含此前成员的 CRC 字节。流式接收校验前缀、聚合 Length、每个成员 ID、数据长度和各段累计 CRC；所有前驱合法结束后才允许发送本机段。错误 CRC、错误成员或超时不会产生孤立后缀。

本机发完后按剩余聚合长度排空后继数据；非成员也按 FE 状态包声明长度流式跳过。原始数据中即使嵌入 CRC 合法的普通指令，也不会被重新解释执行。已确认包头的坏链同样排空剩余内容或等待接收超时恢复。

应用使用同一个 on_read 通过 `request->data` 填充精确的 `request->length` 字节。成功或仅 Alert 时传输填好的数据；实际协议错误由组件将固定数据区填零，不读取尚未初始化的输出。中间段不会因错误而缩短，原始 error 字节保留。回调缺省、返回负值或发送关闭时结束本机链状态；总线上到来的 FE 聚合状态仍按完整包长排空，下一有效请求可以恢复。

首成员等 RDT 后发送前缀和自己的段；后继只等前驱段校验完成，不再追加本机 RDT。`DYNAMIXEL_BAUD_DISABLED` 也不能绕过前驱检查。整条接收链只受 `config.timeout` 约束；timeout=0 时不设 Fast 专用期限。超时清除该链资格，下一合法请求可恢复。

## 时间与效率

elapsed_us=0 不发送、不清状态。步进在接收超时等事件边界拆分时间；待发回应只在未完成接收帧不再阻塞时扣减，超时重扫中新建的应答不消费出生之前的时间。没有新增输入时，等长粗/细步进得到一致的剩余状态；实际发送精度受调用频率限制。

调用方应先 on_step(elapsed_us) 推进旧状态，再把本次新采集字节交给 on_recv。先接收新请求、再扣此前经过的时间，会错误缩短新应答的 RDT；仅接收 elapsed 的 API 无法恢复真实到包时间。

普通单播按本机 RDT 等待。Sync/Bulk 按请求中的成员顺序发送：首成员等 RDT，后续成员只等直接前驱的完整状态帧；Fast 后续成员等待直接前驱段验证。只有广播 Ping 使用 baud 计算固定的 14 字节、8N1 线上时间时隙；Ping 按 ID 递增排程，ID 0 位于 ID 252 后。ID 0 排程是本组件定义，未经真机验证。已验证前序状态可以重锚，重复或更早状态不会把进度倒退。

保留既有硬件记录的来源：Model 0x04B0 / FW 0x34，100 MHz 逻辑分析仪，9600/57600/1 Mbps、ID 组合 1,2 与 2,6、RDT 0/250/500 us，共 7 组 12 个点。旧记录中 ID1/RDT500 的初始应答为 521 us，ID2 为 3521 us，ID6 听到 ID2 后的间隔为 9520 us（模型值 9500 us），观察到约 18..37 us 固件抖动。这是之前的广播 Ping 证据，本轮没有重新连接硬件测量，也不将这些点外推为 Fast 或全部 Sync/Bulk 的认证。

当广播 Ping 等待期间 RX 中已有未完成的帧时，组件先等该帧完整校验，或由 `config.timeout` 清除残片，再继续 Ping 倒计时。它不另外计算两字节空闲间隔。必须及时交付全部总线流量；丢字节、设备间不同 RDT、收发器方向切换及主机调度仍需真实总线验证。

波特率只影响广播 Ping。波特率集合是封闭的 8 项，枚举值即控制表波特率编码，组件内部以枚举值直接作为查表下标，运行期无除法、无反查。应用经 `dynamixel_baud_rate()` 得到 bps 并配置 UART。其它回复不读取 baud。Ping 排程每次读取实例中已复制的 `config.baud`，不缓存旧的时隙；组件没有独立 setter，支持的切换方式是调用方先静止实例并调整 UART，再用新的独立配置重新初始化组件。Ping 的时隙乘加在 64 位中比较后按上限截断，接近自定义计时器上限时饱和到 `DYNAMIXEL_BACKOFF_MAX_US`，不会发生 32 位回绕。接收超时只使用 `config.timeout`，Ping 时隙不缓存。CRC 查表，成员重复检查使用 32 字节位图，Fast 数据只累计 CRC、不缓存整条聚合应答。位图下标计算 `id >> 3U` / `id & 7U` 属于二次幂索引算术而非协议字段提取，不经 base.h 宏；SIL 报告已记录等价汇编证据，此边界为本模块的既定约定。

普通无填充请求直接借用 RX 存储完成同步回调，无需复制消息；需要去填充时在 RX 内压缩（仅删除填充字节，写位置不会越过读位置），不占用第二块工作缓冲区。普通读回调直接把数据写入 TX 参数区，应答在 TX 内就地填充。连续多包处理后统一搬移残片，避免每包反复搬动后续完整包。

无符号二次幂运算直接使用移位或掩码：成员位图采用 `id >> 3U` 和 `id & 7U`，单字节预算采用右移 1 位，`uint16_t` 成员长度数组的复制字节数采用左移 1 位。非二次幂运算和编译期常量计算保持原表达式。最后两处移位改写前后的 Cortex-M4/-O2 汇编完全一致，说明编译器已完成相同优化，本次不宣称这些源码改写带来额外速度提升。

## 兼容变化与迁移

本轮删除 `struct dynamixel` 中的全部布局兼容死字段（`message_buffer`、`has_request`、`reply_allowed`、`reply_enable`、`broadcast_member_count`、`rx_idle_us`、`rx_idle_gap_us`、`ping_delay_us`、`byte_time_us`、`fast_timeout_us`），单实例缩小约 344 B（320 容量）。这些字段在操作回调重构时已无任何运行时访问；该重构当时已声明结构布局不兼容、全部调用方必须整体重新编译，因此不再保留占位。组读与 Fast 首成员的延迟基数改为不截断的 `return_delay_us`，与单播一致；`broadcast_base_us` 仅作为广播 Ping 时隙的饱和基数。这是结构布局与边界配置下的时序变更，调用方必须整体重新编译。

此前一轮（用户要求删除 `dynamixel_echo`，将 `config.on_message` 替换为操作回调）也是明确的源代码和结构布局不兼容变更。

| 原契约 | 新契约与迁移 |
|---|---|
| on_message 接收 `struct dynamixel_message` 并自行 switch | 注册 `on_read(self, const struct dynamixel_read *)` / `on_write(self, const struct dynamixel_write *)`；控制指令使用 on_control，写回调 request.reg 区分 Reg Write |
| 普通 Write 参数含两字节地址，组写参数为本机片段 | 所有写回调收到 `struct dynamixel_write`：CPU 字节序 `addr`、纯数据 `data/length`，以及区分登记写入的 `reg` |
| 应用可在回调内或稍后调用 dynamixel_echo | 在同步回调返回状态；组件立即完成应答构造，统一计时发送，不支持异步补交 |
| `on_read(self, address, data, len)` | `on_read(self, const struct dynamixel_read *request)`；通过 `request->addr` 读取地址，通过可写的 `request->data` 填充 `request->length` 字节。描述符和缓冲区仅在回调期间有效 |
| 普通成功读取可自行指定响应长度 | 必须填满请求的 len；错误不发送普通读数据，Fast 错误固定填零 |
| has_request / reply_allowed / reply_enable | 手工 echo 门控已移除；兼容布局字段不再参与自动应答 |
| 公开 `struct dynamixel_message` | 删除通用消息对象；协议解析描述符保持 .c 私有，应用通过公开的 `struct dynamixel_read` / `struct dynamixel_write` 接收操作请求，并可读取 self 的请求元数据 |

受影响文件包括 IMU 的 `App/User/dynamixel_slave.c`、SIL 主测试、协议边界、Fast 测试、SDK 桥和性能夹具。调用方迁移需保留 IMU 读表、普通通信配置写入、传感器 Alert、组写/Reg Write 拒绝以及控制指令拒绝策略；通信配置须在旧 ID 的回复发送完成后重新初始化，以保留既有波特率切换顺序。组件内调用方已使用 `addr/length`；组件外 `App/User/dynamixel_slave.c` 仍引用旧字段 `address/len`，受目录写权限限制，应用迁移和整机编译尚未完成。

按用户后续要求运行完整 SIL、SDK 联调、边界矩阵和压力测试；最新已验证源码及结果见 `SIL_REPORT.md`，历史记录不替代当前修订的运行证据。板级时序与组件外调用方仍需单独验证。

## 官方 SDK 联调

`SIL/build_and_test.ps1` 是完整入口，包含独立边界、三种断言、UBSan、官方 SDK 和两类各十亿输入压力。只运行 SDK 联调可使用：

```powershell
# 在 dynamixel 组件目录下运行，需要 Python 3 与 pyserial。
python ./SIL/test_sdk.py --cc gcc
```

脚本把固定提交的 SDK 原始文件放在系统临时缓存，使用实际 Python GroupSync/GroupBulk 和 C++ GroupFastSync/GroupFastBulk 类生成请求与解析应答；C 桥仅模拟三设备控制表、字节传输和时间，调用真实 dynamixel.c。官方 SDK 源码不打补丁。

该固定版本 Python `txPacket()` 忽略 `addStuffing()` 返回的新列表，会发出未正确填充的写请求。回归明确验证组件拒绝此非法包，并用官方 C++ Sync/Bulk Write 验证有效填充写包。普通 Python 读回包含填充的数据也通过；不能把 Python 上游缺陷解释成组件应该容忍的协议格式。
