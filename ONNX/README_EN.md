[简体中文](README.md) | **English**

# ONNX Motion Policy Models

This directory contains 61-dimensional input ONNX motion policies ready for deployment on Radxa Zero 3W (`/home/spiiling/`):

- `velstand.onnx`: Primary walking + standing policy (`walk` / `stand`)
- `ball_kick_left.onnx`: Left ball-kick policy trained with RD05T V55 BAM parameters (`kick_left`)
- `ball_kick_right.onnx`: Right ball-kick policy trained with RD05T V55 BAM parameters (`kick_right`)
- `alpha_ground_pick.onnx`: Ground-pick policy (`ground_pick`)
- `alpha_sitstand.onnx`: Sit / stand transition policy (`sitstand`)
- `roulade.onnx`: Forward roll policy (`roulade`)
- `alpha_stand.onnx` / `alpha_walking.onnx` / `roller.onnx` / `roller_crouch.onnx`: Alternate standing, walking-only, and roller-skating policies