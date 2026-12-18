[简体中文](README.md) | **English**

# Onboard Runtime Environment & Control Source (`robot/`)

This directory contains the complete runtime code, systemd startup services, and hardware-verified **Kpower RD05T** control parameters for the **Radxa Zero 3W / 3E** mainboard.

---

## Directory Structure

| Path | Description |
| :--- | :--- |
| **`duck_rc.py`** | Wireless web remote console (pure Python standard library; accessible via mobile/desktop browser on port `:8090`) |
| **`config/etc/robot/robotd.toml`** | Core motion parameters (stiffness `gain`, `action_scale`, low-pass filtering, skill periods, etc.) |
| **`config/var/lib/robot/robotd.toml`** | Policy slot bindings (`walk` / `stand` / `ground_pick` / `kick_left` / `kick_right` / `sitstand` / `roulade`), audio, and `pet_detect` settings |
| **`config/etc/robot/imu_trim.json`** | IMU mounting level trim (`pitch_deg` / `roll_deg`) |
| **`config/etc/systemd/system/robotd.service.d/kd.conf`** | Leg servo damping environment variable (`MICRODUCK_KD=20`) |
| **`config/etc/systemd/system/duck-rc.service`** | `systemd` auto-start service for the web remote console |
| **`microduck/`** | Source code for the onboard Rust control daemon `robotd` and CLI tool `robotctl` (adapted for RD05T: head joints `ID >= 30` fixed at `kd = 0`, preserving calibrated EEPROM homing offsets on boot) |

---

## Wireless Web Remote Console (`duck_rc.py`)

After boot, `duck-rc.service` listens on port **`8090`**. Connect a phone or PC to the same LAN and open **`http://<board-IP>:8090`** or **`http://radxa-zero3.local:8090`** to control the robot:

<img src='../tool/image/遥控台.png' width='480' alt='MicroDuck RD05T Wireless Web Remote Console'>

### Key Features

- **Safe Start / Stop**: One-click sequence for **Init (Stand)** → **Enable (Balance)** → **Stop** → **Relax**, plus desktop keyboard control (`WASD` / arrow keys, `Space` for emergency stop).
- **Multiple Drive Modes**: Mobile touch virtual joystick, directional buttons, and max forward speed slider (`0.18 – 0.40 m/s`).
- **Action Triggers**: One-click triggers for **Sit / Stand**, **Ground Pick** (with synchronized beak open/close), **Roulade**, **Left Kick**, and **Right Kick**.
- **Audio & Interaction**:
  - Sound button supports **short press (`Quack`)** and **hold (`Wheee`)**, synchronized with mouth actuation;
  - Toggle for **random idle quacks while standing (3–15 s intervals)**;
  - Built-in `aic3104` speaker volume slider, one-click mute, test sound, and **Save Boot Default**.
- **Onboard Maintenance**: One-click **Reboot All Servos** and **Relax & Safe Shutdown** from the browser.

---

## Verified RD05T Hardware Parameters

| Config File | Key Parameter | Verified Value | Description |
| :--- | :--- | :---: | :--- |
| `/etc/robot/robotd.toml` | `gain` | `200` | Position-loop stiffness `Kp` (too high oscillates; too low goes limp) |
| `/etc/robot/robotd.toml` | `action_scale` | `0.75` | Policy output action magnitude scaling |
| `/etc/robot/robotd.toml` | `legs_lowpass` / `head_lowpass` | `0.7` / `0.9` | First-order low-pass filter coefficients for legs / head |
| `/etc/robot/robotd.toml` | `ground_pick_gain_ratio` / `period` | `1.0` / `4.0` | Stiffness multiplier and duration (seconds) for ground pick |
| `robotd.service.d/kd.conf` | `MICRODUCK_KD` | `20` | Leg servo derivative damping `Kd` (head `ID >= 30` hardcoded to `0`) |
| `/etc/robot/imu_trim.json` | `pitch_deg` / `roll_deg` | `1.5` / `-1.0` | IMU mounting tilt offset (adjust per your physical build) |

---

## Common Onboard Maintenance Commands

### 1. Check Control & Remote Console Service Status

```bash
systemctl status robotd duck-rc
journalctl -u robotd -n 50 --no-pager
```

### 2. Hot-Swap ONNX Policy Models (No Restart Required)

```bash
# Replace walk / stand policy
/home/spiiling/microduck/target/release/robotctl policy load walk /home/spiiling/velstand.onnx
/home/spiiling/microduck/target/release/robotctl policy load stand /home/spiiling/velstand.onnx

# Restore default policy
/home/spiiling/microduck/target/release/robotctl policy reset walk
```

### 3. Adjust Servo Stiffness `Kp`

```bash
sudo sed -i 's/^gain *=.*/gain = 200/' /etc/robot/robotd.toml
sudo systemctl restart robotd
```

### 4. Rebuild `robotd` After Modifying Rust Source

```bash
cd /home/spiiling/microduck
cargo build --release
sudo systemctl restart robotd
```