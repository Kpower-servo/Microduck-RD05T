**简体中文** | [English](README_EN.md)

# Kpower RD05T 执行器 BAM 辨识数据与拟合参数

本目录收录了 **Kpower RD05T** 串口总线舵机的台架原始采样数据集，以及基于 **Rhoban / BAM（Better Actuator Model）** 拟合得到的 **V55（`m6` 模型）** 执行器动力学参数，用于 `mjlab` / MuJoCo 强化学习训练的 Sim-to-Real 对齐。

---

## 目录文件说明

| 文件名 | 大小 | 说明 |
| :--- | :---: | :--- |
| **`RD05T_BAM_2026-11-20-V55.json`** | 1 KB | **最终拟合参数（V55，`m6` 模型）**，已用于本仓库行走/站立、地面拾取及左右踢球 RL 策略训练与真机验证 |
| **`PC2-2026-11-19-A-data.zip`** | ~63 MB | 2026-11-19 批次 A 组台架原始采集数据 |
| **`PC3-2026-11-19-B-data.zip`** | ~65 MB | 2026-11-19 批次 B 组台架原始采集数据 |
| **`PC-2026-11-20-B-data.zip`** | ~52 MB | 2026-11-20 批次 B 组台架原始采集数据 |
| **`PC2-2026-11-20-C-data.zip`** | ~57 MB | 2026-11-20 批次 C 组台架原始采集数据 |

---

## 在 RL 训练中的使用方式

1. **直接使用拟合参数**：本仓库 `training/` 目录已默认集成 V55 参数，无需另写独立的执行器类，沿用上游 [Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl) 的 `BAM` 管线即可。
2. **云端 / 旧版 `bam` 兼容提示**：`RD05T_BAM_2026-11-20-V55.json` 中的 `"actuator"` 字段为 `"rd05t"`。如果在 Google Colab 或未注册 `rd05t` 名称的旧版 `bam` 环境中报 `KeyError: 'rd05t'`，只需把该字段临时改为 `"xl330"`（**其余拟合数值保持不变**）即可正常加载。
3. **二次辨识与验证**：如需重新拟合不同阶数的执行器模型（或校验仿真轨迹与实测轨迹误差），可解压上述 4 份原始数据 `.zip` 直接喂给 BAM 拟合脚本。

---

## 致谢

* 执行器动力学建模框架：**Rhoban / BAM**
* 机器人本体与强化学习训练框架：**[Pollen Robotics / microduck_rl](https://github.com/pollen-robotics/microduck_rl)**