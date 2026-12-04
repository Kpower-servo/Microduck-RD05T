# Microduck-RD05T

Kpower RD05T 15-DOF Microduck bipedal robot replication guide, BAM parameters, and RL training codebase (adapted from [pollen-robotics/microduck_rl](https://github.com/pollen-robotics/microduck_rl)).

## Directory Structure

- `training/` - Clean RL training workspace (`mjlab` + RD05T V55 BAM params, without local logs/caches).
- `cad/` - *(Coming soon)* RD05T adapted 3D CAD/STL files & BOM.
- `docs/` - *(Coming soon)* Assembly, OS flashing, calibration, and RL tutorials.

## Quick Start (Training)

```powershell
cd training
uv sync
$env:MICRODUCK_ACTUATOR_PROFILE = 'rd05t_m3'
$env:MICRODUCK_BAM_PARAMS = (Resolve-Path 'src\mjlab_microduck\actuator\RD05T_BAM_V55.json').Path
$env:WANDB_MODE = 'offline'
.\.venv\Scripts\python.exe -m mjlab_microduck.train_cli Mjlab-GroundPick-Flat-MicroDuck --env.scene.num-envs 2048 --agent.max-iterations 3000
```
