**简体中文** | [English](README_EN.md)

# 板端运行环境与控制源码（`robot/`）

本目录包含 **Radxa Zero 3W / 3E** 主板上的全套运行代码、开机自启服务以及经过真机验证的 **Kpower RD05T** 控制参数配置。

---

## 目录结构说明

| 路径 | 说明 |
| :--- | :--- |
| **`duck_rc.py`** | 无线网页遥控台（纯 Python 标准库，支持手机/电脑浏览器访问 `:8090`） |
| **`config/etc/robot/robotd.toml`** | 主控核心运动参数（刚度 `gain`、动作缩放 `action_scale`、低通滤波、技能周期等） |
| **`config/var/lib/robot/robotd.toml`** | 策略槽位绑定（`walk` / `stand` / `ground_pick` / `kick_left` / `kick_right` / `sitstand` / `roulade`）与音频、`pet_detect` 配置 |
| **`config/etc/robot/imu_trim.json`** | IMU 水平安装零位补偿（`pitch_deg` / `roll_deg`） |
| **`config/etc/systemd/system/robotd.service.d/kd.conf`** | 腿部舵机阻尼环境变量配置（`MICRODUCK_KD=20`） |
| **`config/etc/systemd/system/duck-rc.service`** | 网页遥控台 `systemd` 开机自启服务 |
| **`microduck/`** | 板端 Rust 控制守护进程 `robotd` 与命令行工具 `robotctl` 源码（已适配 RD05T：头部 `ID >= 30` 固定 `kd = 0`，且开机保留已校准 EEPROM 零位） |

---

## 无线网页遥控台（`duck_rc.py`）

开机后 `duck-rc.service` 会自动在后台监听 **`8090`** 端口，手机或电脑连入同一局域网后，访问 **`http://<主板IP>:8090`** 或 **`http://radxa-zero3.local:8090`** 即可操控机器人：

<img src='../tool/image/遥控台.png' width='480' alt='MicroDuck RD05T 无线网页遥控台'>

### 遥控台主要功能

* **安全启停**：一键执行 **起立（Init）** → **开平衡（Enable）** → **急停（Stop）** → **卸力（Relax）**，支持电脑键盘 `WASD` / 方向键操控及空格键急停。
* **多方式移动**：支持手机触控虚拟摇杆、方向按键以及最大前进速度滑块（`0.18 ~ 0.40 m/s`）。
* **动作技能触发**：内置 **坐 / 站**、**地面拾取**（带嘴部开合联动）、**翻滚**、**左踢**、**右踢** 一键触发。
* **音效与互动**：
  * 叫声按钮支持 **短按（`Quack`）** 与 **长按持续（`Wheee`）**，同步驱动鸭嘴开合；
  * 支持开关 **站立随机叫声（3~15 秒随机触发）**；
  * 内置 `aic3104` 声卡喇叭音量调节、一键静音、试音与「保存开机默认」功能。
* **板端维护**：支持网页端一键 **重启全部舵机** 与 **先卸力再安全关机**。

---

## RD05T 实机已验证参数速查

| 配置文件 | 关键参数 | 实机验证值 | 作用说明 |
| :--- | :--- | :---: | :--- |
| `/etc/robot/robotd.toml` | `gain` | `200` | 舵机位置环刚度 `Kp`（过大会抖，过小会软腿） |
| `/etc/robot/robotd.toml` | `action_scale` | `0.75` | 策略输出动作幅度缩放 |
| `/etc/robot/robotd.toml` | `legs_lowpass` / `head_lowpass` | `0.7` / `0.9` | 腿部 / 头部指令一阶低通滤波系数 |
| `/etc/robot/robotd.toml` | `ground_pick_gain_ratio` / `period` | `1.0` / `4.0` | 地面拾取刚度倍率与动作周期（秒） |
| `robotd.service.d/kd.conf` | `MICRODUCK_KD` | `20` | 腿部舵机微分阻尼 `Kd`（头部 `ID >= 30` 代码内固定为 `0`） |
| `/etc/robot/imu_trim.json` | `pitch_deg` / `roll_deg` | `1.5` / `-1.0` | IMU 装配倾角微调（请按各自机身实际偏斜微调） |

---

## 常用板端运维命令

### 1. 查看主控与遥控服务状态

```bash
systemctl status robotd duck-rc
journalctl -u robotd -n 50 --no-pager
```

### 2. 热切换 ONNX 策略模型（无需重启服务）

```bash
# 替换行走 / 站立策略
/home/spiiling/microduck/target/release/robotctl policy load walk /home/spiiling/velstand.onnx
/home/spiiling/microduck/target/release/robotctl policy load stand /home/spiiling/velstand.onnx

# 恢复默认策略
/home/spiiling/microduck/target/release/robotctl policy reset walk
```

### 3. 调整舵机刚度 `Kp`

```bash
sudo sed -i 's/^gain *=.*/gain = 200/' /etc/robot/robotd.toml
sudo systemctl restart robotd
```

### 4. 修改 Rust 源码后重新编译 `robotd`

```bash
cd /home/spiiling/microduck
cargo build --release
sudo systemctl restart robotd
```