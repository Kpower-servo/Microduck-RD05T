[简体中文](README.md) | **English**

# Chapter 2: Servo ID Configuration & Tools (`tool/`)

This directory contains pre-assembly tools and reference assets for the **RD05T-based Microduck**, along with a step-by-step guide to assigning IDs to all 15 RD05T servos using **ROBOTIS DYNAMIXEL Wizard 2.0**.

## Directory Contents

| File / Directory | Description |
| :--- | :--- |
| **`microduck_rd05t_3d_id.html`** | Interactive 3D assembly & servo ID viewer ([Open Live 3D Preview](https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html), or download and open locally to inspect the 3D positions and IDs of all 15 RD05T servos and IMU `200`) |
| **`RD05T-Servo/`** | Official Kpower RD05T datasheet (PDF) and 3D mechanical model (`.stp`) for custom integration and mechanical modifications |
| **`image/`** | Step-by-step DYNAMIXEL Wizard 2.0 configuration screenshots (`步骤一.png` – `步骤三.png`) |
| **`zero_stand_npf550_r3.step`** | **Zero-calibration stand (fits NP-F550 battery)** — 3D-print ahead of time to hold the chassis steady during zero calibration |

---

## 1. Prerequisites & Tools

- **Servos**: Kpower RD05T serial bus servo × 15 (DYNAMIXEL Protocol 2.0 compatible; factory default ID is `1`, default baud rate is `57,600 bps`. **Must be configured one servo at a time.**)
- **Debug Hardware**: USB-to-DYNAMIXEL TTL 3P adapter (e.g., U2D2 / U2D2 Power Hub or compatible TTL bus board), ≥ 5 V or 2S (7.4 V) DC power supply, USB data cable, and 3P servo cable.
- **Software**: Official ROBOTIS **DYNAMIXEL Wizard 2.0** (Windows / macOS / Linux).
  - Official download & guide: [DYNAMIXEL Wizard 2.0 Manual](https://docs.robotis.com/docs/software/dynamixel_wizard_2_0/introduction/)
- **Supplies**: Adhesive labels or a marker—label each servo immediately after assigning its ID to avoid mix-ups during assembly.

---

## 2. Step-by-Step Servo ID Setup

> Steps 1–3 are done once (power and serial setup). Steps 4–8 repeat for each of the 15 servos individually.

1. **Connect Power**: Supply ≥ 5 V (7.4 V 2S recommended) DC power to the DYNAMIXEL TTL adapter board. Double-check polarity and do not over-voltage.
2. **Connect to PC**: Plug the adapter into your computer via a USB data cable and confirm the corresponding `COM` port appears in Device Manager.
3. **Configure Scan Settings**: Open DYNAMIXEL Wizard 2.0 and go to **`Options` → `Scan`**:
   - Check **`Protocol 2.0`**
   - Check the matching **`COM` port**
   - Check both **`57600 bps`** and **`1000000 bps` (1 Mbps)** (so both factory-default and already-configured servos are found)
   - Click `OK` to save.

   <p align="center"><img src="image/步骤一.png" width="720" /></p>

4. **Connect a Single Servo (Loop Start)**: Attach **one** RD05T servo using a 3P cable. **Never connect more than one unconfigured servo at a time**—multiple default ID `1` servos on the same bus will cause collisions.
5. **Scan**: Click **`Scan`** in the top-left corner and wait until the servo (default ID `1`) is detected, then stop the scan.
6. **Confirm Torque Is Off**: Select the detected servo and verify **`Torque Enable` (address `64`)** is **OFF** in the Control Table (EEPROM parameters can only be written while torque is disabled).
7. **Set ID, Baud Rate, and Shutdown Protection**:
   - In **`Dashboard`** (or Control Table), change **`ID` (address `7`)** to the target ID (e.g., `10`), set **`Baud Rate (Bus)` (address `8`)** to **`1 Mbps` (value `3`)**, and click **`Save`**.

   <p align="center"><img src="image/步骤二.png" width="720" /></p>

   - Switch to **`Control Table`**, locate **`Shutdown` (address `63`)**, change its decimal value to **`52`** (hex `0x34`, clearing `Bit 0 Input voltage error` so a fully charged 2S pack does not trigger false over-voltage shutdown), and save.

   <p align="center"><img src="image/步骤三.png" width="720" /></p>

   - Immediately apply an **ID label** on a visible side of the servo housing.
8. **Move to the Next Servo (Loop End)**: Disconnect the finished servo, return to Step 4 with the next RD05T, and repeat Steps 4–7 until all 15 servos are configured.

### Key EEPROM Parameters Summary

| Parameter | Address | Target Value | Notes |
| :--- | :---: | :--- | :--- |
| **ID** | `7` | `10–14` / `20–24` / `30–34` | Follow the full mapping table below |
| **Baud Rate** | `8` | `3` (`1,000,000 bps` / 1 Mbps) | Unified bus baud rate for the entire robot |
| **Shutdown** | `63` | `52` (`0x34`) | Prevents false input-voltage shutdown on a full 2S battery |
| **Torque Enable** | `64` | `OFF` (`0`) | Must be OFF before modifying EEPROM registers |

---

> **Safety Note on `Shutdown = 52` (`0x34`)**: Decimal `52` keeps Overheating (`Bit 2`, `0x04`), Electrical Shock (`Bit 4`, `0x10`), and Overload (`Bit 5`, `0x20`) protections enabled. It only disables `Bit 0` (Input Voltage Error) to accommodate a full 2S pack at 8.4 V (above the default 7.0 V threshold). **Never connect a 3S (11.1 V+) battery or reverse polarity.**

## 3. Complete 15-Servo ID Mapping Table

<a href='https://kpower-servo.github.io/Microduck-RD05T/tool/microduck_rd05t_3d_id.html'><img src='image/编号图.png' width='380' alt='Click to open live 3D servo ID preview'></a>

> Click the image above to open the interactive 3D servo ID viewer.

> Keep **`microduck_rd05t_3d_id.html`** open during assembly to verify each servo's 3D orientation and location.

| Section | ID | Joint Name | Code Key |
| :--- | :---: | :--- | :--- |
| Right Leg | `10` | Right hip yaw | `right_hip_yaw` |
| Right Leg | `11` | Right hip roll | `right_hip_roll` |
| Right Leg | `12` | Right hip pitch | `right_hip_pitch` |
| Right Leg | `13` | Right knee pitch | `right_knee` |
| Right Leg | `14` | Right ankle pitch | `right_ankle` |
| Left Leg | `20` | Left hip yaw | `left_hip_yaw` |
| Left Leg | `21` | Left hip roll | `left_hip_roll` |
| Left Leg | `22` | Left hip pitch | `left_hip_pitch` |
| Left Leg | `23` | Left knee pitch | `left_knee` |
| Left Leg | `24` | Left ankle pitch | `left_ankle` |
| Neck/Head/Mouth | `30` | Neck pitch | `neck_pitch` |
| Neck/Head/Mouth | `31` | Head pitch | `head_pitch` |
| Neck/Head/Mouth | `32` | Head yaw | `head_yaw` |
| Neck/Head/Mouth | `33` | Head roll | `head_roll` |
| Neck/Head/Mouth | `34` | Beak / mouth | `mouth` |

> **Important**: The bus IMU board **permanently uses ID `200`**. Do not assign ID `200` to any servo, or the bus will collide and orientation feedback will fail.

---

## 4. Pre-Assembly Checks & Common Pitfalls

- **Never hot-plug servos under power**: Always power off before plugging or unplugging 3P cables. Hot-plugging TTL lines can arc and damage the servo or adapter.
- **Never attach two unconfigured servos together**: All servos ship with ID `1`—configure strictly one at a time.
- **Run a full-bus scan after finishing**: Daisy-chain all configured servos together and run a single **`Scan`** at `1 Mbps` in DYNAMIXEL Wizard 2.0 to verify `10–14`, `20–24`, and `30–34` are all online with no missing or duplicate IDs.
- **Mechanical neutral**: This step only sets ID, baud rate, and Shutdown. Move all servos to center (`Goal Position = 2048`) before installing horns/links; final zero offsets are calibrated after full assembly.

> **Zero Calibration Tip**: After assembly, 3D-print **[zero_stand_npf550_r3.step](zero_stand_npf550_r3.step)** in this directory and use it with **[servo-web](../servo-web/README_EN.md)** to hold the robot steady during zero calibration.