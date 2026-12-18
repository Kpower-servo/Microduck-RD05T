[简体中文](README.md) | **English**

# servo-web · Kpower RD05T / XL330 Web Servo Debugger & Calibration Console

> **Acknowledgements & Attribution**  
> This tool is ported and adapted from `servo-web` (v0.15.7) by **[@fanhao375](https://github.com/fanhao375/microduck-replica)**, migrated from the original Feetech protocol to **DYNAMIXEL Protocol 2.0** to support **Kpower RD05T / XL330** servos. Huge thanks to the original author for open-sourcing it!  
> The 3D robot visualization model is derived from the MuJoCo model in **[Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl)** (Apache-2.0) and is strictly for live debugging display—do not export it for 3D printing. Always download RD05T-adapted structural print files from `3D-CAD/` in this repository.

Connect via USB-to-serial or run directly on a Radxa Zero 3W mainboard to control all 15 **Kpower RD05T** servos (1 Mbps, DYNAMIXEL Protocol 2.0) from your browser with real-time 3D synchronization. Built for assembly checks, zero calibration (writes EEPROM `Homing Offset`), joint direction verification, and bench testing.

---

<img src='../tool/image/调试台.png' width='780' alt='RD05T Web Servo Debugger'>

## Key Features

- **15-Axis Live Sliders & Safe Torque-On**: Grouped by left leg (`20–24`), neck/head/mouth (`30–34`), and right leg (`10–14`), with yellow markers showing actual servo positions. **Before enabling torque, goal positions automatically sync to current readings** to prevent sudden jumps after moving joints while relaxed.
- **Real-Time Telemetry (up to 50 Hz)**: Synchronized readback of position, input voltage, temperature, PWM load, and current (mA).
- **Live 3D Sync & Official Pose Comparison**: Built-in four official keyframes from `microduck_rl`—**Zero** (all `2048`), **STAND**, **SIT**, and **FOLD**—with smooth transitions, translucent 3D overlay comparison, and per-joint angular error (`actual − official`, >2° yellow, >5° red).
- **One-Click Zero Calibration & Undo**: Calibrate against `Zero 2048`, `Official Fold (head/neck straight)`, or any saved pose. Automatically computes offsets, writes them to RD05T EEPROM `Homing Offset` (address `20`), and backs up previous offsets to `calib/` for one-click undo.
- **Joint Directions & Pose Management**: `directions.json` defaults to all **`+1`** (matching official RD05T / XL330 directions). Supports saving custom poses, sequence playback, and configurable transition durations.
- **Single-Servo Tools & Register Dump**: Change individual IDs, reboot (`0x08`), read/write registers, export full control tables, and inspect raw hex bus logs.
- **Optional IMU Attitude Overlay**: Works with the `imu_to_dxl v2` bus IMU board (fixed **ID 200**, DXL 2.0) to overlay torso orientation on the same 3D model.
- **CLI Read-Only Snapshot**: Includes `readpose.py` to print online status, position, offset from `2048`, voltage, temperature, and current for all 15 servos in one command.
- **Hardware-Free Simulation Mode (`--fake`)**: Automatically switches to a virtual bus when no hardware is attached so you can preview sliders, official poses, and calibration workflows in the browser.

---

## Hardware & Protocol Prerequisites (Kpower RD05T)

Before using this tool, configure IDs, baud rate, and protection settings for all 15 servos following `tool/README.md`:

| Item | Specification / Setting |
| :--- | :--- |
| **Actuators** | Kpower RD05T × 15 (DYNAMIXEL Protocol 2.0, unified baud rate **1 Mbps**) |
| **Default Servo IDs** | Left leg `20–24` · Neck/head/mouth `30–34` · Right leg `10–14` (`directions.json` all `+1`) |
| **Bus IMU** | `imu_to_dxl v2` (fixed **ID 200**, DXL 2.0) |
| **Connection** | PC: USB-to-DYNAMIXEL TTL 3P adapter (e.g., U2D2)<br>Onboard: Radxa Zero 3W + HAT (`/dev/ttyS2`) |
| **Power Supply** | 2S Li-ion (7.4 V nominal / 8.4 V full) or ≥ 5 V DC bench supply |

### Mapped RD05T (DXL 2.0) Control Table Registers

`feetech.py` in this directory acts as an **XL330 / RD05T (DXL 2.0) protocol adapter layer**, sending standard DXL 2.0 packets via `dxl2.py` to these key registers:

| Address | Name | Size | Area | Description |
| :---: | :--- | :---: | :---: | :--- |
| `7` | `ID` | 1 B | EEPROM | Servo bus ID (`10–14` / `20–24` / `30–34`) |
| `8` | `Baud Rate` | 1 B | EEPROM | Baud rate; `3` = **1 Mbps** |
| `20` | `Homing Offset` | 4 B | EEPROM | Zero-position offset (auto-written by one-click calibration) |
| `63` | `Shutdown` | 1 B | EEPROM | Recommended **`52` (`0x34`)** to prevent false input-voltage errors on a full 2S pack |
| `64` | `Torque Enable` | 1 B | RAM | Torque switch (`0` relax / `1` enable; must be `0` before EEPROM writes) |
| `108` / `112` | `Profile Acc / Vel` | 4 B | RAM | Smooth motion acceleration / velocity profiles |
| `116` | `Goal Position` | 4 B | RAM | Target position (`2048` = neutral center) |
| `126` / `132` | `Present Current / Pos` | 2 B / 4 B | RO | Present current (mA) / present position |
| `144` / `146` | `Input Voltage / Temp` | 2 B / 1 B | RO | Input voltage (0.1 V) / temperature (°C) |

---

## Quick Start

### 1. Install Dependencies

```bash
cd servo-web
pip install -r requirements.txt
```

### 2. PC USB Direct Debugging (Windows / Linux / macOS)

```bash
python server.py --port COM5                                    # Windows (adjust COM port from Device Manager)
python server.py --port COM5 --imu-bus --imu-bus-protocol dxl2  # Include bus IMU at ID 200 (DXL 2.0)
python server.py --port /dev/ttyUSB0                            # Linux USB-to-serial
```

Open in your browser: `http://127.0.0.1:8080`

### 3. Hardware-Free Simulation Preview

```bash
python server.py --fake
```

### 4. Onboard + HAT LAN Debugging (Radxa Zero 3W)

Stop `robotd` first (it holds `/dev/ttyS2`), then start the web console:

```bash
sudo systemctl stop robotd
python3 server.py --port /dev/ttyS2 --host 0.0.0.0 --http-port 8080
```

Connect a phone or PC to the same LAN and open `http://<board-IP>:8080`. When done, press `Ctrl+C` to exit and restart `robotd`:

```bash
sudo systemctl start robotd
```

### 5. CLI Read-Only Snapshot of All 15 Servos

```bash
python readpose.py --port COM5
# Or onboard (stop robotd first):
python3 readpose.py --port /dev/ttyS2
```

---

## Recommended Zero Calibration Workflow (Official Fold Method)

> **Calibration Jig Tip**: Print the included **[Zero Calibration Stand (`tool/zero_stand_npf550_r3.step`)](../tool/zero_stand_npf550_r3.step)** (fits NP-F550 battery) beforehand to hold the chassis steady while calibrating.

1. Disable torque on all servos and place the robot firmly on a flat table matching the translucent **Official Fold** overlay in 3D:
   - Align hip yaw/roll straight and position thighs perpendicular to the torso using a square;
   - Keep feet at 90° to the shins and fold knees inward until the ankles lightly touch the thigh servos;
   - Keep neck vertical, head level facing straight forward, and mouth closed.
2. Select **`Official Fold (head/neck straight)`** as the reference, check all 15 servos, click **One-Click Calibrate**, verify each offset in the confirmation dialog, and confirm write.
3. Lift the robot, extend both legs, enable torque, and command the official **`Zero`** and **`STAND`** poses. Visually verify straight legs, left/right symmetry, and level feet; if any joint is still off by 1°–2°, fine-tune with its slider and recalibrate that joint individually.
4. Power-cycle the robot and confirm the same pose reads identically—proving offsets were persisted to EEPROM.

---

## Important Warnings

- **Avoid Serial Port Conflicts**: Always run `sudo systemctl stop robotd` before running `server.py` or `readpose.py` on the mainboard. Never connect a PC USB adapter and the HAT to the same servo bus simultaneously.
- **Change IDs One at a Time**: When changing the factory default ID (`1`), connect **only one servo** to the bus.
- **Support the Chassis Before Homing**: Clicking "All to 2048" or sending an official pose moves all torque-enabled servos immediately—always hold the robot off the table first.
- **3D Model CDN**: The frontend loads `three.js` from jsDelivr CDN, so the browser device needs internet access (the backend itself does not).
- **Mouth Servo (ID 34)**: The 3D viewer omits the beak mesh, but its slider still drives the physical servo normally.

---

## File Reference

| File / Directory | Description |
| :--- | :--- |
| `server.py` | HTTP + WebSocket backend (Starlette + Uvicorn, v0.15.7) |
| `index.html` | Single-file web UI (sliders, 3D viewer, calibration & log panels) |
| `feetech.py` | XL330 / RD05T (DXL 2.0) protocol adapter compatible with `server.py` |
| `dxl2.py` | DYNAMIXEL Protocol 2.0 packet builder, CRC-16, and parser |
| `directions.json` | 15-joint direction map (RD05T / XL330 defaults to all `+1`) |
| `readpose.py` | Read-only CLI script printing status for all 15 servos |
| `imu_bus.py` / `imu_bridge.py` / `imu_attitude.js` | Bus / adapter IMU reader and quaternion conversion |
| `model/` | Pre-generated 3D visualization assets (`model.json`, `meshes.bin`, `NOTICE.md`) |
| `build_model.py` | Script to regenerate `model/` from `microduck_rl` MuJoCo XML + STL files |
| `poses/` | Preset and user-saved pose JSON files |
| `sim_bus.py` / `selftest.py` / `test_*.py` | Protocol-level simulator and hardware-free regression tests |

---

## Acknowledgements

- Original `servo-web` author: **[@fanhao375 / microduck-replica](https://github.com/fanhao375/microduck-replica)**
- Upstream robot platform & 3D models: **[Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl)**