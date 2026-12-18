# PB405.01 IMU 与独立软件参考方案

本目录收录 PB405.01 IMU 板、配套固件，以及一套独立的 Microduck 控制和训练软件。它是与主线并列的参考实现，**不替换或改写主线 RD05T 的 CAD、BOM、教程、servo-web、BAM 参数或 ONNX 策略**。

> **不要混用配置。** 主线机器人使用 15 颗 RD05T（ID `10–14`、`20–24`、`30–34`）和 IMU ID `200`。本目录中的固件默认 IMU ID `1`、57600 bps；配套软件文档描述的硬件变体使用 IMU ID `16`。协议版本相同不代表控制表、ID、波特率、数据窗口或关节布局兼容。接线或上电前应先按实际硬件核对并配置。

## 架构

```text
PB405.01 硬件（AT32M412CBT7 + BMI088）
        │ SPI 采样 / 姿态处理
        ▼
IMU 固件（DYNAMIXEL Protocol 2.0 从站，半双工 USART1）
        │ 共享串行总线
        ▼
Microduck 控制软件（Rust 工作区）
        ▲
        │ MuJoCo / mjlab / PPO 训练及策略导出
microduck_rl
```

### IMU 硬件与固件

- `imu/hardware/`：PB405.01 KiCad 原理图和 PCB、BOM、原理图 PDF、Gerber 文件及配套 PDF。
- `imu/firmware/`：AT32M412CBT7 + BMI088 固件、SEGGER Embedded Studio 工程和随包提供的组件源码。
- 固件 README 记录了默认 IMU ID `1`、57600 bps，以及 DYNAMIXEL 控制表和数据布局。固件支持配置 ID 与波特率；具体总线设置应以所用板卡的实际配置为准。

### 控制与训练软件

- `software/microduck_kp/`：Rust 机器人运行时、控制工具、服务、部署资料和测试。
- `software/microduck_rl/`：基于 MuJoCo/mjlab、PPO 和 XL330/BAM 建模的训练代码、配置及机器人模型资源。仅保留源码和配置；训练运行目录、日志、检查点与导出策略未纳入。

## 与主线 RD05T 方案的差异

| 项目 | 主线 `Microduck-RD05T` | 本目录参考方案 |
|---|---|---|
| 舵机与关节 | 15 颗 RD05T；右腿 `10–14`、左腿 `20–24`、头颈嘴 `30–34` | 软件说明记录的变体使用 ID `1–13`；另有文档出现 `1–14`，关节安装状态也不同，须先核实实机 |
| IMU | `imu_to_dxl v2`，固定 ID `200` | PB405.01 + BMI088；固件默认 ID `1`、57600 bps，软件文档描述 ID `16` |
| IMU 读取 | 主线采用自己的 ID 200 读取和数据解码约定 | PB405.01 使用自己的控制表；配套软件还描述了 `0x4C` 起始的数据窗口。即使都使用 Protocol 2.0，也不能视为线协议兼容 |
| 控制软件 | 仓库 `robot/` 内的 RD05T 板端 Rust 工程、配置和网页遥控台 | 独立的 `microduck_kp` Rust 工作区及不同部署配置 |
| 强化学习 | 主线 RD05T V55 BAM 参数与既有 ONNX 策略 | `microduck_rl` 的 XL330/BAM 训练模型与配置；不得替代主线 RD05T BAM/ONNX 文件 |

软件包内不同部署文档对舵机 ID、IMU ID 和串口设备路径存在差异。因此，上表是对随包资料的概括，不代表这些参数已在同一台硬件上验证。请先确认板卡版本、实际舵机数量、总线 ID、波特率、数据布局和串口，再连接或运行策略。

## 使用与构建

### IMU 固件

需要 SEGGER Embedded Studio 8.30，并将 `emBuild.exe` 加入命令搜索路径。在固件目录执行：

```powershell
emBuild.exe -config Debug -project App IMU.emProject
emBuild.exe -config Release -project App IMU.emProject
```

IDE 工程引用的组件源码已随目录提供；编译输出位于 `Output/`，由本目录 `.gitignore` 排除。下载固件前，先核实目标芯片、串口电平与半双工方向控制、总线 ID 和波特率。

### Rust 控制软件

按 `software/microduck_kp/README.md` 和 `CONTRIBUTING.md` 安装 Rust 工具链及目标平台依赖。在工作区根目录可按随包部署说明构建：

```bash
cargo build --release -p robotd -p robotctl
```

该命令只说明项目提供的构建入口；本仓库整合过程没有对目标板进行编译或实机验证。部署前应确认 `robotd` 配置中的总线端口、舵机 ID、IMU 布局和策略槽位都与当前硬件匹配。

### 强化学习训练

训练需要 CUDA GPU 和 `uv`。在 `software/microduck_rl/` 中按项目说明准备依赖：

```bash
uv sync
uv run train Mjlab-Velocity-Flat-MicroDuck --env.scene.num-envs 4096
```

训练输出、W&B 运行记录、检查点和 ONNX 导出模型不属于源码快照；`.gitignore` 会排除常见生成物。

## 许可与来源

- `software/microduck_kp/` 和 `software/microduck_rl/` 保留各自的 Apache-2.0 `LICENSE`；各目录内的第三方依赖仍按其自身许可处理。
- AT32 相关许可见 `imu/firmware/Library/AT32_LICENSE.txt`。固件 `components/` 来自 [wei_qin_qin/components](https://gitee.com/wei_qin_qin/components) 的随包源码快照；该子树未发现统一的根级许可证。对外发布前，请确认其各组件的再分发授权及 PCB/固件资料授权。
- `imu/hardware/` 中的 KiCad、BOM、Gerber 和 PDF 应按硬件资料权利人的授权使用。

## 贡献者与致谢

感谢以下两位贡献者的开发与分享：

- IMU 硬件与固件：[@smilesmile_121](https://gitee.com/smilesmile_121)
- 控制与训练软件：[@he-xiaojie666](https://gitee.com/he-xiaojie666)