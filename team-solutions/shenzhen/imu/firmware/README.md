# PB405.01 Dynamixel IMU

PB405.01 板卡使用 AT32M412CBT7 + BMI088，通过 DYNAMIXEL Protocol 2.0 提供六轴和温度数据。控制表长度为 231 字节，借用 XL330-M288 的型号和地址布局供 DYNAMIXEL Wizard 显示。工程沿用 `robot` 的组织方式：

- `App/Hardware`：时钟、SysTick、GPIO、SPI、BMI088、USART1 和 Flash 板级驱动。
- `App/User`：`imu` 采集任务和 `dynamixel_slave` 从站业务。
- `components`：随本目录提供的协议与通用组件源码；`SIL` 为主机测试，不编入固件。

## 构建

使用 SEGGER Embedded Studio 8.30，并确保 `emBuild.exe` 可从命令行调用。在本目录运行：

```powershell
emBuild.exe -config Debug -project App IMU.emProject
emBuild.exe -config Release -project App IMU.emProject
```

生成的 HEX 分别位于 `Output/Debug/Exe/App.hex` 和 `Output/Release/Exe/App.hex`。

应用初始化入口返回 `void`。`bsp.c` 定义全局 `g_task_handler`，由 `bsp_init()` 初始化，业务模块自行注册任务。主循环仅调用：

```c
task_on_step(&g_task_handler, systick_take_us());
```

## 微秒计时

`systick_take_us()` 返回距上一次调用经过的完整微秒数，不足 1 μs 的余数保留到下次。仅由主循环调用；`systick_delay_ms()` 使用独立基线，不消费调度时间。

SysTick 关闭 `TICKINT`，使用 AHB/8 和最大 24 位重装值。AT32M412 的 SysTick 是倒计数器，只能选择 AHB 或 AHB/8，不能直接分频成 1 MHz 递增计数。180 MHz 下硬件以 22.5 MHz 倒计数，软件换算为 1 μs 精度；两次 `take_us()` 必须间隔小于 **745 ms**，可跨一次计数回绕，不能恢复多次回绕。调试暂停后应重新初始化时间基准。

## 采样与通讯

BMI088 采集任务每 1000 μs 读取三轴加速度、三轴角速度和温度。加速度配置为 ±6 g、800 Hz，陀螺仪配置为 ±2000 °/s、1000 Hz；1 kHz 的读取周期不代表加速度每次都有新样本。`g_imu` 只保存最后成功样本、错误状态和有效标记，前台协议任务直接读取。样本使用 `float acceleration[3]`、`float angular_velocity[3]` 和 `float temperature`，三轴顺序为 X、Y、Z，单位分别为 m/s²、rad/s、°C，协议输出转换为下表的整数单位。采样失败保留最后样本，下个周期继续读取；尚未成功采样时有效标记为 false。

Dynamixel Protocol 2.0 使用 USART1 半双工。`App/Hardware/uart1.c/.h` 一起配置串口和 PA11 方向 IO，方向切换宏 `SWITCH_TX`（高）和 `SWITCH_RX`（低）仅在 `uart1.c` 内部定义；发送前切 TX，等待 USART TDC 后切回 RX，不切换 USART 接收器使能。按原理图启用 USART 引脚交换：PA9 RX、PA10 TX。默认 **ID 1、57600 bps、8N1、返回延时 500 μs**。单播/广播 Ping、Read、Sync Read、Bulk Read 及 Fast Read 由现有组件与业务适配共同处理。

通信配置地址和编码兼容 DYNAMIXEL X 系列舵机；支持普通 `WRITE` 和广播 `WRITE`，其他寄存器只读。波特率写入并保存成功后立即生效，写入回复也使用新波特率；ID 和返回延时在回复完成后应用，广播写入不回复。参数保存失败返回 Result Fail，并保留原配置。

移植使用组件的操作回调：`on_read` 接收 `const struct dynamixel_read *`，`on_write` 接收 `const struct dynamixel_write *`，两个描述符统一使用 `addr`、`length` 和 `data` 字段。读回调填满指定地址和长度的数据，写回调接收已解码的地址及纯数据；回调返回 `DYNAMIXEL_ERROR_*` 协议状态，由组件构造、延时并发送应答。应用不使用 `on_message` 或 `dynamixel_echo()`。`REG_WRITE` 由写描述符的 `reg` 标记，与组写一起返回 Access Error，`on_control` 对未支持的控制指令返回 Instruction Error；业务错误仍附加传感器 Alert。发送直接绑定 `uart1_write(const void *data, uint32_t len)`，由 UART 复制数据并启动 DMA。

## DYNAMIXEL 地址表

控制表共 **231 字节**，有效地址为 **0～230（0x00～0xE6）**，地址按字节计。`dynamixel_slave.h` 中的 packed `struct dynamixel_table` 与协议地址逐字节对应；每次读取先整体清零再逐字段赋值，随后按地址复制所请求的字节区间，因此所有未列出的地址（包括原 IMU 数据区 16～64、86～87、132～135）均返回 0。多字节整数沿用 AT32M412 的小端序；六轴数据为 `int16_t` 有符号补码。`R` 表示只读，`RW` 表示可读写。只有 ID、Baud Rate 和 Return Delay Time 可写。

设备有意使用 XL330-M288 的型号编号 `1200 / 0x04B0` 以便 Wizard 显示；六个 Gain 字段承载 IMU 数据，字段名称仍由 Wizard 的 XL330 定义决定，显示值须按本设备的单位换算。

| 十进制地址 | 十六进制地址 | 字节数 | 类型 | 权限 | 参数、单位或取值 |
|---:|---:|---:|---|:---:|---|
| 0 | 0x00 | 2 | uint16_t | R | Model Number，`0x04B0`（XL330-M288），线上字节为 `B0 04` |
| 6 | 0x06 | 1 | uint8_t | R | Firmware Version，当前为 1 |
| 7 | 0x07 | 1 | uint8_t | RW | ID，0～252；默认 1 |
| 8 | 0x08 | 1 | uint8_t | RW | Baud Rate，编码 0～7，见下表；默认 1（57600 bps） |
| 9 | 0x09 | 1 | uint8_t | RW | Return Delay Time，0～254，每单位 2 μs；默认 250（500 μs） |
| 13 | 0x0D | 1 | uint8_t | R | Protocol Type，固定为 2 |
| 65 | 0x41 | 1 | uint8_t | R | LED 预留，未实装，固定为 0 |
| 70 | 0x46 | 1 | uint8_t | R | Hardware Error Status，bit 3 = BMI088 传感器故障，其余位为 0 |
| 76 | 0x4C | 2 | int16_t | R | 加速度 X，0.0002 g/LSB（Wizard: Velocity I Gain） |
| 78 | 0x4E | 2 | int16_t | R | 加速度 Y，0.0002 g/LSB（Velocity P Gain） |
| 80 | 0x50 | 2 | int16_t | R | 加速度 Z，0.0002 g/LSB（Position D Gain） |
| 82 | 0x52 | 2 | int16_t | R | 角速度 X，0.001 rad/s/LSB（Position I Gain） |
| 84 | 0x54 | 2 | int16_t | R | 角速度 Y，0.001 rad/s/LSB（Position P Gain） |
| 88 | 0x58 | 2 | int16_t | R | 角速度 Z，0.001 rad/s/LSB（Feedforward 2nd Gain） |
| 120 | 0x78 | 2 | uint16_t | R | Realtime Tick，1 ms/LSB，0～32767 循环；协议任务启动时归零 |
| 146 | 0x92 | 1 | uint8_t | R | Present Temperature，1 °C/LSB，四舍五入并限幅到 0～255 |

### 六轴单位与解码

两个字节先按小端序组合，按有符号 16 位解码：无符号值 >= 32768 时减 65536。再按轴类型换算：

| 数据 | 物理量换算 | 协议可表示范围 |
|---|---|---|
| 加速度 | `raw × 0.0002` g；乘 `9.80665` 得到 m/s² | −6.5536～6.5534 g，覆盖当前 ±6 g 量程 |
| 角速度 | `raw × 0.001` rad/s | −32.768～32.767 rad/s，约 ±1877 °/s |

例如加速度 `88 13` 表示 5000，即 1 g；`78 EC` 表示 −5000，即 −1 g。Wizard 若将负值显示成大正数，也按上述有符号规则解码。

固件将加速度 m/s² 乘以 `5000 / 9.80665`、角速度 rad/s 乘以 `1000` 后编码。轴值四舍五入到最近整数（半单位远离零），超限钳位到 −32768～32767。陀螺仪硬件量程仍为 ±2000 °/s（约 ±34.907 rad/s），超过协议范围的部分会限幅。

### 通信配置

配置默认值只在 Flash 两区都无效时使用；正常启动恢复上次保存的值。地址 7～9 对应三字节 `struct dynamixel_settings`，支持单个寄存器或连续寄存器 `WRITE`。写入按地址逐字节校验并填入局部副本，任一寄存器非法即整体拒绝，全部通过后才一次保存，因此无效请求不会部分修改配置。Flash 中的 `g_save` 格式保持不变。`REG_WRITE`、`SYNC_WRITE`、`BULK_WRITE` 尚不支持配置修改。

| 波特率编码（地址 8） | bps |
|---:|---:|
| 0 | 9600 |
| 1 | 57600 |
| 2 | 115200 |
| 3 | 1000000 |
| 4 | 2000000 |
| 5 | 3000000 |
| 6 | 4000000 |
| 7 | 4500000 |

波特率集合封闭在这 8 项，枚举 `dynamixel_baud_t` 定义在 `components/dynamixel/dynamixel_define.h`，其数值与上表的地址 8 编码逐位一致，因此控制表写入的编码值可直接作为枚举使用，无需换算。枚举是波特率的唯一表示：组件内部以枚举值直接作为常量表下标，得到广播 Ping 时隙宽度；运行期不做与波特率相关的除法、比较或反向推导。`DYNAMIXEL_BAUD_DISABLED` 表示不启用基于波特率的广播 Ping 时隙，不对应控制表编码。

`g_save.baud` 保存的就是这个编码，Flash 布局不变。上电时直接作为枚举使用；配置物理 UART 时经 `dynamixel_baud_rate()` 由枚举查得 bps，这是 bps 数值唯一的出口。

### 故障状态与 Tick

一次读取捕获同一份样本。没有有效样本时六轴和温度均为 0；采样失败后保留最后成功样本。地址 70 的 bit 3（XL330 的 Motor Encoder Error，在本设备上解释为测量传感器故障）在尚无样本、识别失败、SPI 失败或其他 BMI088 错误时置位，成功采样后清除。没有电机、电压等检测，因此其余故障位均为 0，也不模拟舵机的关力矩动作。

业务回复的 Error 字段在传感器故障时附加 `0x80`（Alert），低 7 位仍表示指令执行结果；有效 READ 即使有故障也返回完整数据。读只读零区不会触发 Data Range Error。PING 仍由组件自动回复型号和版本，不经过业务回调，其 Error 不附加传感器 Alert；故障状态以读取地址 70 为准。非法写入、无效通信参数和超出控制表范围的请求仍有对应协议错误。

Realtime Tick 独立累计任务的微秒间隔并保留不足 1 ms 的余数，在 32768 ms 回零；不依赖采样成功，也不随调度器的 32 位微秒计数回绕而跳变。

### 读取示例

`READ`（指令码 `0x02`）的参数为“小端起始地址 + 小端读取长度”：

| 读取内容 | 起始地址 | 字节数 | 参数（十六进制） |
|---|---:|---:|---|
| 全部控制表 | 0 | 231 | `00 00 E7 00` |
| 六轴数据，含两字节预留区 | 76 | 14 | `4C 00 0E 00` |
| Realtime Tick | 120 | 2 | `78 00 02 00` |
| 温度 | 146 | 1 | `92 00 01 00` |
| 故障状态 | 70 | 1 | `46 00 01 00` |

六轴回复的数据区偏移依次为：0/2/4 = 加速度 X/Y/Z，6/8/12 = 角速度 X/Y/Z；偏移 10～11（地址 86～87）固定为 0。这些仅是指令参数，完整报文还需协议头、ID、长度、指令码和 CRC。

读取地址 132、长度 4 时返回四个零字节，可响应 Wizard 对 Present Position 的轮询。补零仅适用于控制表内部未使用的地址，跨出地址 0～230 的读取返回 Data Range Error。若普通读取长度加 11 字节状态包开销超过组件的 320 字节缓冲，组件会在业务回调前直接返回 Data Limit Error，此回复不附加传感器 Alert。Fast 读取还须满足组件规定的本机片段和整链容量限制。

## 参数保存

`bsp.c/.h` 中的 `g_save` 保存 ID、波特率和返回延时。`bsp_load()` 读取校验有效且序号最新的一份；两份都无效时使用上述默认值。`bsp_save()` 保存当前 `g_save`，返回 0 表示成功。启动先载入参数，再按保存的波特率初始化 UART。

`bsp.c` 直接持有并调用 `nvstore` 组件，`App/Hardware/flash.c/.h` 只提供硬件擦除、编程回调 `flash_erase()` 和 `flash_write()`。AT32M412CBT7 最后两页各 1 KiB，起始地址分别为 `0x0801F800`、`0x0801FC00`；链接器已将这两页排除在程序区域之外。写入优先选校验失败的区域，否则覆盖较旧区域；先写数据，再提交序号和 CRC 尾部，保留另一份有效备份。相同参数重复写入不擦写 Flash。

内存区域在 `IMU.emProject` 的 `linker_section_placements_segments` 中配置，由 `Setup/SEGGER_Flash.icf` 使用：应用 Flash 为 `0x08000000` 起始、长度 `0x0001F800`（126 KiB）；RAM 为 `0x20000000` 起始、长度 `0x00004000`（16 KiB）。芯片共 128 KiB Flash，其中最后 2 KiB 用于上述参数备份。

## 串口 DMA 与缓冲

USART1 使用 DMA1 Channel1/DMAMUX1 循环接收 1024 字节，Channel2/DMAMUX2 普通模式发送，不启用串口或 DMA 中断。`uart1_write()` 复制 1～1024 字节后启动 DMA，立即返回；发送期间重复调用不会覆盖正在发送的数据。`uart1_read()` 在发送期间直接返回 0，不修改接收缓冲或方向 IO；确认 DMA 和 USART TDC 都完成后切回 RX，恢复读取。协议任务每轮调用读取来完成方向切换。必须在接收缓冲区覆盖前读取（1 Mbps 下小于 10.24 ms）；不要在运行中的任务内加入长阻塞等待。

工程的协议缓冲配置为 `DYNAMIXEL_BUFFER_SIZE=320U`，用于容纳完整 231 字节控制表回复及最坏情况下的协议字节填充；它与 UART 的 1024 字节 DMA 缓冲独立。
