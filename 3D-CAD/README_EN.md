[简体中文](README.md) | **English**

# 3D-CAD (3D-Printable Structural Parts for RD05T)

This directory contains the 3D-printable structural parts for the Microduck bipedal robot adapted for **Kpower RD05T** servos (compatible with XL330-M288-T mounting dimensions). The geometry is refined from open-source community replica models and verified through physical assembly and reinforcement learning tests.

> **Acknowledgements**: Thanks to [@fanhao375](https://github.com/fanhao375) and the [microduck-replica](https://github.com/fanhao375/microduck-replica) repository for the reference models and structural foundation.

---

## 1. Printing & Hardware Notes

Based on practical experience from *Chapter 1: BOM* and *Chapter 3: Microduck Assembly*, please keep the following points in mind before printing and assembling:

1. **Print Strength**: Load-bearing structural parts (torso, thigh roots, feet) take the robot's full weight and footstep impact loads. Print with the recommended layer height, wall thickness, and infill—**do not reduce the infill density arbitrarily**.
2. **Bearings & Fasteners**:
   - `6700K` bearings (15×10×3 mm) × 3
   - `ET2216` bearing (22×16×4 mm) × 1 (head support)
   - `M2×5` self-tapping screws × 1 set (keep ~10% spare)
3. **Screw Tightening**: When driving self-tapping screws into 3D-printed plastic parts, **stop as soon as they sit snug—never over-tighten**. Even an extra half-turn can crack the plastic or pinch the joint and cause binding.
4. **Pre-Assembly Checklist**: Before installing any RD05T servo into the frame, configure its ID (right leg `10–14`, left leg `20–24`, neck/head/mouth `30–34`, baud rate `1 Mbps`) and **center it to neutral (`Goal Position = 2048`)**.

---

## 2. Structural Optimizations (v20260919)

1. **Resolved interference between calf support and foot joint**: Adjusted clearances so the ankle joint swings smoothly across its full range without binding.
2. **Reinforced internal dual-servo torso mounting plate**: Thickened the side-by-side servo plate and added reinforcing ribs for higher torsional rigidity under load.
3. **Remodeled thigh fixture bracket**: Improved load distribution and print reliability.
4. **Merged foot sub-parts into a single-piece print**: Combined previously split foot pieces into one unified part to eliminate assembly misalignment.

---

## 3. Known Model Notes

Some current models were converted from STL meshes and may show dense triangulation or minor surface seam artifacts. These do not affect slicing, printing, or structural strength; parts will be progressively redrawn in parametric CAD in future updates.

---

## 4. Parts List (25 Items)

*(File names below match the Chinese filenames currently in this directory for easy lookup.)*

| No. | Filename | Qty | Description |
| :---: | :--- | :---: | :--- |
| 1 | `下巴` | ×1 | Chin / lower beak |
| 2 | `前脸` | ×1 | Face plate |
| 3 | `右脚` | ×1 | Right foot (single-piece print) |
| 4 | `右脚底板` | ×1 | Right foot sole |
| 5 | `右腿内测` | ×1 | Right leg inner shell |
| 6 | `右躯干` | ×1 | Right torso |
| 7 | `大腿固定件` | ×2 | Thigh fixture |
| 8 | `大腿根` | ×2 | Thigh root |
| 9 | `大腿轴承固定件` | ×2 | Thigh bearing mount |
| 10 | `头内部固定件` | ×1 | Head internal mount |
| 11 | `头盖骨` | ×1 | Head skull / top shell |
| 12 | `头颈连接件` | ×1 | Head-neck connector |
| 13 | `头骨架` | ×1 | Head skeleton / frame |
| 14 | `小腿固定件` | ×2 | Calf fixture |
| 15 | `左右腿内测` | ×2 | Left/right leg inner shell |
| 16 | `左脚` | ×1 | Left foot (single-piece print) |
| 17 | `左脚底板` | ×1 | Left foot sole |
| 18 | `左腿外侧` | ×1 | Left leg outer shell |
| 19 | `左躯干` | ×1 | Left torso |
| 20 | `电池支撑架` | ×1 | Battery support bracket |
| 21 | `眼圈` | ×1 | Eye ring |
| 22 | `舌头` | ×1 | Tongue |
| 23 | `踝关节固定件` | ×2 | Ankle joint mount |
| 24 | `躯干舵机底座` | ×1 | Torso servo base |
| 25 | `颈部连接件` | ×2 | Neck connector |