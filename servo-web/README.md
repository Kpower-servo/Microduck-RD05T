**简体中文** | [English](README_EN.md)

# servo-web · Kpower RD05T / XL330 舵机网页调试与校准台

> **致谢与来源说明**  
> 本工具基于开源作者 **[@fanhao375](https://github.com/fanhao375/microduck-replica)** 开发的 `servo-web`（v0.15.7）移植与适配，由原飞特协议改为 **DYNAMIXEL Protocol 2.0** 协议以支持 **Kpower RD05T / XL330** 舵机，特此感谢原作者的开源工作！  
> 页面中的 3D 机器人可视化模型基于 **[Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl)**（Apache-2.0 协议）的 MuJoCo 模型，仅用于调试显示，切勿导出作为打印件；RD05T 适配版结构件请统一从本仓库 `3D-CAD/` 目录获取。

接上串口或直接运行在 Radxa Zero 3W 主板上，浏览器里拖滑块即可控制 15 颗 **Kpower RD05T**（1 Mbps，DYNAMIXEL Protocol 2.0）舵机，3D 鸭子实时同步跟随。适用于装机核对、零位标定（写入 EEPROM `Homing Offset`）、关节方向检查与台架测试。

---

<img src='../tool/image/调试台.png' width='780' alt='RD05T 舵机网页调试台'>

## 核心功能

* **15 轴实时滑块与安全上力**：按左腿（`20–24`）、头颈嘴（`30–34`）、右腿（`10–14`）分组；黄线显示舵机当前实际位置。**开启扭矩前自动将目标位置对齐当前读数**，避免卸力摆动关节后一上力就猛冲。
* **实时状态回读（最高 50 Hz）**：同步回读位置、输入电压、温度、PWM 负载与当前电流（mA）。
* **3D 实时跟随与官方姿势对比**：内置 `microduck_rl` 的四个官方关键帧——**零位**（全 `2048`）、**站（STAND）**、**坐（SIT）**、**折叠（FOLD）**，支持平滑过渡及 3D 半透明叠加对比，逐关节列出「实际 − 官方」的角度偏差（>2° 黄、>5° 红）。
* **一键零位校准与撤销**：支持以「零位 2048」「官方折叠（头颈摆正）」或已保存姿态为基准，自动计算偏差并写入 RD05T 的 EEPROM `Homing Offset`（地址 `20`），同时自动备份原偏移到 `calib/` 支持一键撤销。
* **关节方向与姿态管理**：`directions.json` 默认已配置为 RD05T / XL330 官方方向**全 `+1`**；支持自定义姿态保存、序列回放与平滑过渡时间调节。
* **单颗调试与寄存器导出**：支持单颗改 ID、重启（`0x08`）、读写寄存器与导出完整控制表，并记录原始十六进制通信日志。
* **可选 IMU 姿态联动**：支持搭配 `imu_to_dxl v2` 总线姿态板（固定 **ID 200**，DXL 2.0 协议）在同一个 3D 模型中叠加显示躯干姿态。
* **命令行只读姿态快照**：附带 `readpose.py`，一行命令打印总线上 15 颗舵机的在线状态、位置、偏离 2048 步数、电压、温度与电流。
* **无硬件模拟模式（`--fake`）**：未接实体舵机时自动进入虚拟总线，可在浏览器里预演滑块、官方姿势与校准流程。

---

## 硬件与协议前提（Kpower RD05T）

使用前建议先按 `tool/README.md` 完成 15 颗舵机的编号、波特率与保护设置：

| 项目 | 规格 / 配置 |
| :--- | :--- |
| **执行器** | Kpower RD05T × 15（DYNAMIXEL Protocol 2.0，统一波特率 **1 Mbps**） |
| **默认舵机 ID** | 左腿 `20–24` · 头颈嘴 `30–34` · 右腿 `10–14`（`directions.json` 全 `+1`） |
| **总线 IMU** | `imu_to_dxl v2`（固定占用 **ID 200**，DXL 2.0 协议） |
| **通信方式** | 电脑端：USB 转 DYNAMIXEL TTL 3P 调试板（如 U2D2）<br>板端：Radxa Zero 3W + HAT（`/dev/ttyS2`） |
| **供电** | 2S 锂电池（7.4V / 满电 8.4V）或 ≥ 5V 直流电源 |

### 适配层映射的 RD05T（DXL 2.0）控制表地址

本目录中的 `feetech.py` 已改造为 **XL330 / RD05T（DXL 2.0）协议适配层**，直接通过 `dxl2.py` 收发标准 DXL 2.0 数据包，主要操作以下寄存器：

| 地址 | 名称 | 长度 | 区域 | 说明 |
| :---: | :--- | :---: | :---: | :--- |
| `7` | `ID` | 1 B | EEPROM | 舵机编号（`10–14` / `20–24` / `30–34`） |
| `8` | `Baud Rate` | 1 B | EEPROM | 波特率，`3` = **1 Mbps** |
| `20` | `Homing Offset` | 4 B | EEPROM | 零位偏移补偿（一键校准自动写入） |
| `63` | `Shutdown` | 1 B | EEPROM | 建议设为 **`52`（`0x34`）**，避免 2S 满电误触发输入电压报错 |
| `64` | `Torque Enable` | 1 B | RAM | 扭矩开关（`0` 卸力 / `1` 上力；写 EEPROM 前必须关闭） |
| `108` / `112` | `Profile Acc / Vel` | 4 B | RAM | 平滑过渡加速度 / 速度 |
| `116` | `Goal Position` | 4 B | RAM | 目标位置（`2048` 为中位） |
| `126` / `132` | `Present Current / Pos` | 2 B / 4 B | 只读 | 当前电流（mA）/ 当前实际位置 |
| `144` / `146` | `Input Voltage / Temp` | 2 B / 1 B | 只读 | 输入电压（0.1V）/ 温度（℃） |

---

## 快速启动

### 1. 安装依赖

```bash
cd servo-web
pip install -r requirements.txt
```

### 2. 电脑 USB 直连调试（Windows / Linux / macOS）

```bash
python server.py --port COM5                                    # Windows（按设备管理器实际 COM 口修改）
python server.py --port COM5 --imu-bus --imu-bus-protocol dxl2  # 同时读取总线上的 ID 200（DXL 2.0）IMU
python server.py --port /dev/ttyUSB0                            # Linux USB 转串口
```

浏览器打开：`http://127.0.0.1:8080`

### 3. 无硬件模拟预览

```bash
python server.py --fake
```

### 4. 主板 + HAT 局域网调试（Radxa Zero 3W）

先停止占用 `/dev/ttyS2` 的主控服务 `robotd`，再启动网页调试台：

```bash
sudo systemctl stop robotd
python3 server.py --port /dev/ttyS2 --host 0.0.0.0 --http-port 8080
```

手机或电脑连入同一局域网后，浏览器打开 `http://<主板IP>:8080` 即可调试。调试完成后按 `Ctrl+C` 退出，并恢复主控服务：

```bash
sudo systemctl start robotd
```

### 5. 命令行快速读取 15 颗舵机姿态（只读，不写寄存器）

```bash
python readpose.py --port COM5
# 或在主板上（需先停止 robotd）：
python3 readpose.py --port /dev/ttyS2
```

---

## 推荐零位校准流程（官方折叠法）

> **辅助标定支架提示**：复刻玩家在标定时可预先 3D 打印本仓库提供的 **[零位标定支架（tool/zero_stand_npf550_r3.step）](../tool/zero_stand_npf550_r3.step)**（已适配 NP-F550 电池），用于在标定时稳固夹持机身进行辅助零位校准。

1. 全部关闭扭矩，将机器人按 3D 界面叠加的「校准用折叠」姿态稳稳趴在平桌上：
   * 髋 yaw / roll 摆正，大腿用直角尺摆至与躯干垂直；
   * 脚板与小腿呈 90° 直角，膝盖向内折至脚踝刚好轻触大腿舵机；
   * 脖子竖直、头部平视朝正前、嘴部闭合。
2. 校准基准选择 **「官方折叠（头颈摆正）」**，勾选 15 颗舵机，点击 **「一键校准」**，在确认框中核对每颗偏差后确认写入。
3. 托起机器人展开双腿，开启扭矩并点击官方姿势 **「零位」** 与 **「站」**，目视复核双腿伸直、左右对称、脚底平齐；若个别关节仍差 1°～2°，用滑块微调后单独校准该颗即可。
4. 断电重新上电，确认相同姿态下位置读数不变，说明偏移已成功写入 EEPROM。

---

## 注意事项

* **严禁串口抢占**：主板上运行 `server.py` 或 `readpose.py` 前必须先 `sudo systemctl stop robotd`；切勿同时用电脑 USB 调试板和主板 HAT 接在同一条总线上。
* **改 ID 务必单颗连接**：修改出厂默认 ID（`1`）时，总线上每次只能接一颗舵机。
* **批量回中位先托住机身**：「全部回 2048」或发送官方姿势时，扭矩开启的舵机会立即动作，整机测试务必先托起机身。
* **3D 模型加载**：网页前端从 jsDelivr CDN 加载 `three.js`，打开页面的电脑/手机需能联网（后端服务本身不需要）。
* **嘴部舵机（ID 34）**：3D 模型不含鸭嘴网格，但滑块可正常驱动实体舵机。

---

## 目录文件说明

| 文件 / 目录 | 说明 |
| :--- | :--- |
| `server.py` | HTTP + WebSocket 后端服务（Starlette + Uvicorn，v0.15.7） |
| `index.html` | 单文件前端网页（滑块、3D 跟随、校准与日志面板） |
| `feetech.py` | XL330 / RD05T（DXL 2.0）协议适配层，对外兼容 `server.py` 接口 |
| `dxl2.py` | DYNAMIXEL Protocol 2.0 组包、CRC16 与解包模块 |
| `directions.json` | 15 颗关节方向表（RD05T / XL330 默认全 `+1`） |
| `readpose.py` | 命令行只读工具，快速打印 15 颗舵机当前状态表 |
| `imu_bus.py` / `imu_bridge.py` / `imu_attitude.js` | 总线 / 调试器 IMU 姿态读取与四元数换算 |
| `model/` | 预生成的 3D 可视化模型（`model.json`、`meshes.bin`、`NOTICE.md`） |
| `build_model.py` | 从 `microduck_rl` 的 MuJoCo XML + STL 重新生成 `model/` 的脚本 |
| `poses/` | 预设与保存的姿态 JSON |
| `sim_bus.py` / `selftest.py` / `test_*.py` | 协议级模拟器与无硬件回归测试 |

---

## 致谢

* 原版 `servo-web` 作者：**[@fanhao375 / microduck-replica](https://github.com/fanhao375/microduck-replica)**
* 上游机器人本体与 3D 模型：**[Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl)**



