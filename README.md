<p align='center'><a href='https://detail.1688.com/offer/1082673781982.html?share_token=o0RLLmU19wKkrei5WBmiU+RFfEZdcRNrF8Rrfq1pX4U4hvS0oxgAIQ%3D%3D&__share_id=a092f6a0-2f7a-47e4-a696-14d94d5996c9&rpg-cnt=share.offerDetail&offerId=1082673781982&__zhi_token=TuR0GUJ30Nuan&spm=a262eq.8992535%2F20261205.5103953.0&forcePC=1796465236498'><img src='tool/image/主题图.jpg' width='100%' alt='Microduck-RD05T · Kpower RD05T 15-DOF Bipedal Robot'></a></p>

<p align='center'><b>中文</b> | <a href='README_EN.md'>English</a></p>

<h1 align="center">Microduck-RD05T</h1>

基于 [Pollen Robotics Microduck](https://github.com/pollen-robotics/microduck_rl) 开源项目适配 **Kpower RD05T**（15 自由度串口总线舵机）的双足机器人复刻指南、BAM 辨识参数与强化学习（RL）训练工程。

> **免责与来源说明**：机械几何与基础 RL 框架来自 Pollen Robotics，执行器建模来自 Rhoban / BAM；本项目补充了 Kpower RD05T 舵机适配、V55 BAM 辨识参数、中文全流程复刻教程及真机验证配置。

---

## 核心硬件与总线规格

| 项目 | 规格 / 配置 |
| :--- | :--- |
| **执行器** | Kpower RD05T 串口总线舵机 × 15（DYNAMIXEL Protocol 2.0，统一波特率 **1 Mbps**） |
| **姿态传感器** | `imu_to_dxl v2` 总线姿态板 × 1（固定占用 **ID 200**，严禁舵机重号） |
| **主控板** | Radxa Zero 3W / 3E（RK3566）+ 总线扩展板（HAT，含 TLV320AIC3104 音频编解码） |
| **电源** | NP-F550 2S 锂电池（标称 7.4V / 满电 8.4V）+ 3 路分线板 |
| **选配传感** | MIPI CSI 广角摄像头、dToF 测距（VL53L5X V2）、麦克风与喇叭 |

### 15 颗舵机 ID 分配表

| 部位 | ID 编号 | 对应关节（按 ID 顺序） |
| :--- | :--- | :--- |
| **右腿** | `10 ~ 14` | 右髋偏航 (`right_hip_yaw`) · 右髋侧摆 (`right_hip_roll`) · 右髋俯仰 (`right_hip_pitch`) · 右膝 (`right_knee`) · 右踝 (`right_ankle`) |
| **左腿** | `20 ~ 24` | 左髋偏航 (`left_hip_yaw`) · 左髋侧摆 (`left_hip_roll`) · 左髋俯仰 (`left_hip_pitch`) · 左膝 (`left_knee`) · 左踝 (`left_ankle`) |
| **头颈嘴** | `30 ~ 34` | 颈部俯仰 (`neck_pitch`) · 头部俯仰 (`head_pitch`) · 头部偏航 (`head_yaw`) · 头部侧倾 (`head_roll`) · 鸭嘴开合 (`mouth`) |

---

> **交互式 3D 舵机 ID 查看器**：[点击在线 3D 预览](https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html)（可 360° 核对 15 颗 RD05T 与 IMU 200 位置）

<table><tr><td align='center'><a href='https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html'><img src='tool/image/编号图.png' height='420' alt='点击进入 3D 舵机 ID 在线预览'></a><br><sub>点击图片进入 3D 舵机 ID 在线预览</sub></td><td align='center'><img src='tool/image/演示视频.gif' height='420' alt='RD05T Microduck 真机演示'><br><sub>RD05T Microduck 真机演示</sub></td></tr></table>

## 复刻教程目录

建议严格按以下顺序施工，避免装机后返工：

1. **[第一章：BOM 物料清单](BOM/README.md)** — 电子件（15 颗 RD05T、Radxa Zero 3W、IMU、HAT、分线板）、3D 打印与五金轴承（6700K / ET2216）、调试工具清单。
2. **[第二章：舵机编号](tool/README.md)** — 使用 **DYNAMIXEL Wizard 2.0** 逐颗修改 ID（`10–14` / `20–24` / `30–34`）、统一 1 Mbps 波特率与 `Shutdown = 52` 防超压设置。
3. **[第三章：Microduck 组装](3D-CAD/README.md)** — RD05T 适配版 3D 打印件清单、舵机回中位（`2048`）、躯干与 IMU 刚性固定、单腿模块化装配与合壳前全总线通电自检。
4. **第四章：烧录镜像与无屏配网** — 使用 `balenaEtcher` 写卡、开机连接 `MicroDuck-Setup` 热点访问 `http://192.168.4.1:8088/connect` 配网、`radxa-zero3.local` 查 IP 与 SSH 登录。
5. **[第五章：零位标定与真机调试](servo-web/README.md)** — 使用 **[servo-web 网页调试台](servo-web/README.md)** 完成一键折叠零位校准，并通过 **[板端运行环境与遥控台](robot/README.md)** 进行实机调参、IMU trim 与无线网页遥控。
6. **[第六章：动作模型训练（可选）](training/)** — 基于 **[RD05T V55 BAM 辨识参数](RD05T-BAM/README.md)** 在本地 / 云端 GPU 训练行走、地面拾取、坐/站、翻滚与左/右踢球策略（预训练模型见 **[ONNX 模型库](ONNX/README.md)**）。

## 舵机网页调试与零位校准台（servo-web）

配套提供基于 [@fanhao375/microduck-replica](https://github.com/fanhao375/microduck-replica) 适配 **Kpower RD05T（DXL 2.0）** 的网页调试台，支持 15 轴实时滑块、50 Hz 状态回读、3D 鸭子同步跟随、官方姿势对比与一键折叠零位校准：

<a href='servo-web/README.md'><img src='tool/image/调试台.png' width='780' alt='RD05T 舵机网页调试台'></a>

> 完整启动命令与校准步骤见 **[servo-web 使用说明](servo-web/README.md)**。

## 仓库目录结构

```text
Microduck-RD05T/
├── 3D-CAD/          # RD05T 适配版 3D 打印件（28 个 STL）与装配说明
├── BOM/             # 电子件、轴承五金与 3D 打印物料清单及实拍配图
├── ONNX/            # 真机已验证的 RL 策略模型（行走、拾取、坐/站、翻滚、左右踢球）
├── RD05T-BAM/       # Kpower RD05T 台架原始采样数据与 V55 BAM 拟合参数
├── robot/           # Radxa Zero 3W 板端控制源码、实机配置与网页遥控台 (duck_rc.py)
├── servo-web/       # RD05T / XL330 网页调试与一键零位校准台
├── team-solutions/  # 独立参考方案：PB405.01 IMU 硬件/固件与配套控制软件
├── tool/            # 舵机编号教程、在线 3D ID 查看器、RD05T 规格书与零位标定支架
├── training/        # RL 训练工程（mjlab + RD05T V55 BAM 参数）
├── README.md        # 仓库主页与复刻总导航（中文）
└── README_EN.md     # 仓库主页与复刻总导航（English）
```

> **并列参考方案**：[PB405.01 IMU 硬件/固件与独立软件参考方案](team-solutions/README.md)（独立配置，请勿与主线 RD05T 混用）。

## RL 训练快速开始

> **前提**：仓库路径**不要包含中文或空格**（如 `D:\dev\Microduck-RD05T`），所有命令均在 `training/` 根目录执行。

### 1. 安装依赖

```powershell
cd training
uv sync
```

*(国内网络可提前设置镜像：`$env:HF_ENDPOINT='https://hf-mirror.com'; $env:UV_INDEX_URL='https://pypi.tuna.tsinghua.edu.cn/simple'`)*

### 2. 启动训练（以地面拾取为例）

**Windows（PowerShell，直接调用虚拟环境 Python 绕过 `uv trampoline` 路径问题）：**

```powershell
$env:MICRODUCK_ACTUATOR_PROFILE = 'rd05t_m3'
$env:MICRODUCK_BAM_PARAMS = (Resolve-Path '.\src\mjlab_microduck\actuator\RD05T_BAM_V55.json').Path
$env:WANDB_MODE = 'offline'
.\.venv\Scripts\python.exe -m mjlab_microduck.train_cli Mjlab-GroundPick-Flat-MicroDuck --env.scene.num-envs 2048 --agent.max-iterations 3000 --agent.run-name rd05t_gp
```

**常用动作任务 ID：**

| 动作功能 | 任务 ID (`task_id`) | 建议轮数 | 板子部署槽位 |
| :--- | :--- | ---: | :--- |
| 行走 + 站立 | `Mjlab-VelStand-Flat-MicroDuck` | 3000 ~ 5000 | `walk` / `stand` |
| 地面拾取 | `Mjlab-GroundPick-Flat-MicroDuck` | 3000 | `ground_pick` |
| 坐下 / 起身 | `Mjlab-SitStand-Flat-MicroDuck` | 4000 ~ 8000 | `sitstand` |
| 前滚翻 | `Mjlab-Roulade-Flat-MicroDuck` | 6000 ~ 10000 | `roulade` |
| 左踢 / 右踢球 | `Mjlab-BallKick-Flat-MicroDuck` | 4000 ~ 6000 | `kick_left` / `kick_right` |

> **BAM `actuator` 字段说明**：本地较新环境可直接保留 `"actuator": "rd05t"`；若部分云端或旧版 `bam` 报 `KeyError: 'rd05t'`，将该字段改为 `"xl330"` 即可，不影响其余物理辨识参数。

---

## 硬件与软件兼容性

| 部件 / 模块 | 状态 | 说明 |
| :--- | :---: | :--- |
| **Kpower RD05T** | 已验证 | DYNAMIXEL Protocol 2.0，1 Mbps（ID `10–14` / `20–24` / `30–34`） |
| **Radxa Zero 3W** | 已验证 | RK3566，`/dev/ttyS2`，含 `robotd` 与 `duck-rc` |
| **Radxa Zero 3E** | 待独立验证 | 同 RK3566 架构，无线配网脚本未在 3E 独立实测 |
| **imu_to_dxl v2** | 已验证 | 总线固定 ID `200`，DXL 2.0 协议 |
| **ONNX 策略库** | 已验证 | 基于 `RD05T_BAM_2026-11-20-V55.json` 训练 |

## 致谢与协议

- 原版机器人设计与训练框架：[pollen-robotics/microduck_rl](https://github.com/pollen-robotics/microduck_rl)
- 执行器建模框架：**Rhoban / BAM**
- `servo-web` 原作者与结构参考：[@fanhao375/microduck-replica](https://github.com/fanhao375/microduck-replica)
- 贡献者致谢：[@smilesmile_121](https://gitee.com/smilesmile_121)、[@he-xiaojie666](https://gitee.com/he-xiaojie666)
- [@xmi603371-sketch](https://github.com/xmi603371-sketch)（RD05T 真机适配与调试、控制/工具适配、文档与维护）
- 遵循仓库内 `LICENSE` 与 [training/LICENSE-MODELS.md](training/LICENSE-MODELS.md) 开源协议。