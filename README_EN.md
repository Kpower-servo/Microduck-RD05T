<p align='center'><a href='https://detail.1688.com/offer/1082673781982.html?share_token=o0RLLmU19wKkrei5WBmiU+RFfEZdcRNrF8Rrfq1pX4U4hvS0oxgAIQ%3D%3D&__share_id=a092f6a0-2f7a-47e4-a696-14d94d5996c9&rpg-cnt=share.offerDetail&offerId=1082673781982&__zhi_token=TuR0GUJ30Nuan&spm=a262eq.8992535%2F20261205.5103953.0&forcePC=1796465236498'><img src='tool/image/主题图.jpg' width='100%' alt='Microduck-RD05T · Kpower RD05T 15-DOF Bipedal Robot'></a></p>

<p align='center'><a href='README.md'>中文</a> | <b>English</b></p>

<h1 align="center">Microduck-RD05T</h1>

An open-source bipedal robot replication guide, **BAM** actuator identification dataset, and reinforcement learning (RL) training suite adapted for **Kpower RD05T** (15-DOF serial bus servos), based on [Pollen Robotics Microduck](https://github.com/pollen-robotics/microduck_rl).

> **Credits & Attribution**: Mechanical geometry and the base RL framework originate from Pollen Robotics, and actuator modeling is based on Rhoban / BAM. This repository provides Kpower RD05T servo adaptation, V55 BAM identified parameters, end-to-end build guides, calibration tools, and hardware-verified deployment configs.

---

## Core Hardware & Bus Specifications

| Component | Specification / Configuration |
| :--- | :--- |
| **Actuators** | Kpower RD05T serial bus servo × 15 (DYNAMIXEL Protocol 2.0, unified baud rate **1 Mbps**) |
| **IMU Sensor** | `imu_to_dxl v2` bus IMU board × 1 (fixed **ID 200**; do not assign ID 200 to any servo) |
| **Main Controller** | Radxa Zero 3W / 3E (RK3566) + bus expansion HAT (with TLV320AIC3104 audio codec) |
| **Power Supply** | NP-F550 2S Li-ion battery (7.4V nominal / 8.4V full) + 3-way power distribution board |
| **Optional Sensors** | MIPI CSI wide-angle camera, dToF range sensor (VL53L5X V2), microphone, and speaker |

### 15-Servo ID Mapping

| Section | Servo IDs | Joints (in ID order) |
| :--- | :--- | :--- |
| **Right Leg** | `10 ~ 14` | `right_hip_yaw` · `right_hip_roll` · `right_hip_pitch` · `right_knee` · `right_ankle` |
| **Left Leg** | `20 ~ 24` | `left_hip_yaw` · `left_hip_roll` · `left_hip_pitch` · `left_knee` · `left_ankle` |
| **Head / Neck / Mouth** | `30 ~ 34` | `neck_pitch` · `head_pitch` · `head_yaw` · `head_roll` · `mouth` |

---

> **Interactive 3D Servo ID Viewer**: [Open Live 3D Preview](https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html) (rotate and zoom 360° to verify all 15 RD05T servos and IMU 200 placement)

<table><tr><td align='center'><a href='https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html'><img src='tool/image/编号图.png' height='420' alt='Click to open 3D Servo ID Preview'></a><br><sub>Click image to open Live 3D Servo ID Viewer</sub></td><td align='center'><img src='tool/image/演示视频.gif' height='420' alt='RD05T Microduck Hardware Demo'><br><sub>RD05T Microduck Hardware Demo</sub></td></tr></table>

## Replication Guide

Follow these chapters in order to avoid rework during assembly:

1. **[Chapter 1: Bill of Materials (BOM)](BOM/README_EN.md)** — Electronics (15× RD05T, Radxa Zero 3W, IMU, HAT, power distribution board), 3D-printed parts, bearings/fasteners (`6700K` / `ET2216`), and bench tools.
2. **[Chapter 2: Servo ID Setup](tool/README_EN.md)** — Configure each servo's ID (`10–14` / `20–24` / `30–34`), 1 Mbps baud rate, and `Shutdown = 52` over-voltage protection via **DYNAMIXEL Wizard 2.0**.
3. **[Chapter 3: Mechanical Assembly](3D-CAD/README_EN.md)** — RD05T-adapted 3D-printed parts list, centering servos to `2048`, rigid torso & IMU mounting, modular leg assembly, and pre-closure bus self-check.
4. **Chapter 4: OS Flashing & Headless Wi-Fi Setup** — Flash the SD image with `balenaEtcher`, connect to the `MicroDuck-Setup` hotspot, configure Wi-Fi at `http://192.168.4.1:8088/connect`, and SSH via `radxa-zero3.local`.
5. **[Chapter 5: Zero Calibration & On-Robot Tuning](servo-web/README_EN.md)** — Run one-click fold zero calibration with **[servo-web](servo-web/README_EN.md)**, then tune real-robot parameters, IMU trim, and wireless Web RC in **[robot/](robot/README_EN.md)**.
6. **[Chapter 6: RL Policy Training (Optional)](training/)** — Train walking, ground pick, sit/stand, roulade, and left/right ball-kick policies on local or cloud GPUs using **[RD05T V55 BAM parameters](RD05T-BAM/README_EN.md)** (pretrained models available in **[ONNX/](ONNX/README_EN.md)**).

## Web Servo Bench & Zero-Calibration Tool (`servo-web`)

Adapted from [@fanhao375/microduck-replica](https://github.com/fanhao375/microduck-replica) for **Kpower RD05T (DYNAMIXEL Protocol 2.0)**, featuring 15-axis live sliders, 50 Hz telemetry readback, real-time 3D posture tracking, official keyframe overlay, and one-click fold zero calibration (writing EEPROM `Homing Offset`):

<a href='servo-web/README_EN.md'><img src='tool/image/调试台.png' width='780' alt='RD05T Web Servo Calibration Bench'></a>

> See **[servo-web/README_EN.md](servo-web/README_EN.md)** for startup commands, register maps, and step-by-step calibration instructions.

## Repository Structure

```text
Microduck-RD05T/
├── 3D-CAD/          # RD05T-adapted 3D-printed parts (28 STLs) and assembly notes
├── BOM/             # Full electronics, hardware, and 3D-printing BOM with photos
├── ONNX/            # Hardware-validated RL policies (walk, pick, sit/stand, roulade, kick)
├── RD05T-BAM/       # Kpower RD05T benchtop raw sampling datasets & V55 BAM fitted params
├── robot/           # Radxa Zero 3W runtime source, tuned configs, and Web RC (duck_rc.py)
├── servo-web/       # Web-based RD05T / XL330 debugging & one-click zero-calibration bench
├── team-solutions/  # Parallel reference solution: PB405.01 IMU hardware/firmware & control software
├── tool/            # Servo ID guide, live 3D ID viewer, RD05T datasheet & zero-calib jig
├── training/        # Clean RL training workspace (mjlab + RD05T V55 BAM parameters)
├── README.md        # Chinese homepage & navigation
└── README_EN.md     # English homepage & navigation
```

> **Parallel Reference Solution**: [PB405.01 IMU Hardware/Firmware & Standalone Software](team-solutions/README.md) (uses a separate bus/ID configuration—do not mix with the mainline RD05T setup).

## RL Training Quick Start

> **Prerequisite**: Keep the repository path **free of non-ASCII characters and spaces** (e.g. `D:\dev\Microduck-RD05T`), and run all commands from inside `training/`.

### 1. Install Dependencies

```powershell
cd training
uv sync
```

*(Optional mirrors for mainland China: `$env:HF_ENDPOINT='https://hf-mirror.com'; $env:UV_INDEX_URL='https://pypi.tuna.tsinghua.edu.cn/simple'`)*

### 2. Start Training (Example: Ground Pick)

**Windows (PowerShell — invoke the venv Python directly to avoid `uv trampoline` path issues):**

```powershell
$env:MICRODUCK_ACTUATOR_PROFILE = 'rd05t_m3'
$env:MICRODUCK_BAM_PARAMS = (Resolve-Path '.\src\mjlab_microduck\actuator\RD05T_BAM_V55.json').Path
$env:WANDB_MODE = 'offline'
.\.venv\Scripts\python.exe -m mjlab_microduck.train_cli Mjlab-GroundPick-Flat-MicroDuck --env.scene.num-envs 2048 --agent.max-iterations 3000 --agent.run-name rd05t_gp
```

**Common RL Task IDs:**

| Skill / Behavior | Task ID (`task_id`) | Recommended Iters | On-Robot Slot |
| :--- | :--- | ---: | :--- |
| Walk + Stand | `Mjlab-VelStand-Flat-MicroDuck` | 3000 ~ 5000 | `walk` / `stand` |
| Ground Pick | `Mjlab-GroundPick-Flat-MicroDuck` | 3000 | `ground_pick` |
| Sit / Stand | `Mjlab-SitStand-Flat-MicroDuck` | 4000 ~ 8000 | `sitstand` |
| Forward Roll (Roulade) | `Mjlab-Roulade-Flat-MicroDuck` | 6000 ~ 10000 | `roulade` |
| Left / Right Ball Kick | `Mjlab-BallKick-Flat-MicroDuck` | 4000 ~ 6000 | `kick_left` / `kick_right` |

> **Note on BAM `actuator` field**: Newer local setups work directly with `"actuator": "rd05t"`. If a cloud environment or older `bam` package raises `KeyError: 'rd05t'`, simply change that field to `"xl330"` while keeping all fitted physics parameters unchanged.

---

## Hardware & Software Compatibility

| Component / Module | Status | Notes |
| :--- | :---: | :--- |
| **Kpower RD05T** | Verified | DYNAMIXEL Protocol 2.0, 1 Mbps (IDs `10–14` / `20–24` / `30–34`) |
| **Radxa Zero 3W** | Verified | RK3566, `/dev/ttyS2`, tested with `robotd` & `duck-rc` |
| **Radxa Zero 3E** | Unverified | Same RK3566 SoC; Wi-Fi provisioning not independently tested |
| **imu_to_dxl v2** | Verified | Fixed bus ID `200`, DXL 2.0 protocol |
| **ONNX Policies** | Verified | Trained with `RD05T_BAM_2026-11-20-V55.json` |

## Acknowledgements & License

- Base robot design and RL framework: [pollen-robotics/microduck_rl](https://github.com/pollen-robotics/microduck_rl)
- Actuator dynamics modeling framework: **Rhoban / BAM**
- Web servo calibration bench upstream: [@fanhao375/microduck-replica](https://github.com/fanhao375/microduck-replica)
- Contributors: [@smilesmile_121](https://gitee.com/smilesmile_121) , [@he-xiaojie666](https://gitee.com/he-xiaojie666) , 
- [@xmi603371-sketch](https://github.com/xmi603371-sketch)
- Released under the `LICENSE` and [training/LICENSE-MODELS.md](training/LICENSE-MODELS.md) terms in this repository.