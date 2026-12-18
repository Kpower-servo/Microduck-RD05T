**简体中文** | [English](README_EN.md)

# ONNX 动作策略模型

本目录包含可直接部署到 Radxa Zero 3W（`/home/spiiling/`）的 61 维输入 ONNX 动作策略：

- `velstand.onnx`：行走 + 站立主策略（`walk` / `stand`）
- `ball_kick_left.onnx`：RD05T V55 BAM 自训左踢球（`kick_left`）
- `ball_kick_right.onnx`：RD05T V55 BAM 自训右踢球（`kick_right`）
- `alpha_ground_pick.onnx`：地面拾取（`ground_pick`）
- `alpha_sitstand.onnx`：坐下 / 起身（`sitstand`）
- `roulade.onnx`：前滚翻（`roulade`）
- `alpha_stand.onnx` / `alpha_walking.onnx` / `roller.onnx` / `roller_crouch.onnx`：备用站立、纯步态与轮足策略
