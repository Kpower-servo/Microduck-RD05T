[简体中文](README.md) | **English**

# Kpower RD05T Actuator BAM Identification Dataset & Fitted Parameters

This directory contains the raw benchtop sampling datasets for the **Kpower RD05T** serial bus servo, along with the **V55 (`m6` model)** actuator dynamics parameters fitted using **Rhoban / BAM (Better Actuator Model)** for Sim-to-Real alignment in `mjlab` / MuJoCo reinforcement learning training.

---

## Directory Contents

| Filename | Size | Description |
| :--- | :---: | :--- |
| **`RD05T_BAM_2026-11-20-V55.json`** | 1 KB | **Final fitted parameters (V55, `m6` model)**, used for training and real-robot validation of the walking/standing, ground-pick, and left/right ball-kick RL policies in this repo |
| **`PC2-2026-11-19-A-data.zip`** | ~63 MB | Raw benchtop dataset — 2026-11-19, Batch A |
| **`PC3-2026-11-19-B-data.zip`** | ~65 MB | Raw benchtop dataset — 2026-11-19, Batch B |
| **`PC-2026-11-20-B-data.zip`** | ~52 MB | Raw benchtop dataset — 2026-11-20, Batch B |
| **`PC2-2026-11-20-C-data.zip`** | ~57 MB | Raw benchtop dataset — 2026-11-20, Batch C |

---

## Using in RL Training

1. **Use the fitted parameters directly**: The `training/` directory in this repository integrates the V55 parameters by default. No separate actuator class is needed—just use the upstream [Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl) `BAM` pipeline.
2. **Cloud / older `bam` compatibility note**: The `"actuator"` field in `RD05T_BAM_2026-11-20-V55.json` is set to `"rd05t"`. If you hit `KeyError: 'rd05t'` in Google Colab or an older `bam` environment where `rd05t` isn't registered, temporarily change that field to `"xl330"` (**leave all other fitted values unchanged**) to load it normally.
3. **Re-identification & validation**: To refit a different-order actuator model (or compare simulated vs. measured trajectories), extract the 4 raw `.zip` datasets above and pass them directly to the BAM fitting scripts.

---

## Acknowledgements

- Actuator dynamics modeling framework: **Rhoban / BAM**
- Robot platform & RL training framework: **[Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl)**