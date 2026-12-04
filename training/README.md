# Microduck RL

<img width="2215" height="884" alt="image" src="https://github.com/user-attachments/assets/5db7cc83-b3ce-4f7c-83f0-0572a63baed7" />


RL training environments for [Microduck](https://github.com/pollen-robotics/microduck) —
a ~800 g, ~25 cm tall bipedal robot — built on
[mjlab](https://github.com/mujocolab/mjlab) (MuJoCo Warp) with PPO.
Policies are trained here at 50 Hz, exported to ONNX, and deployed on the real
robot by the runtime in [pollen-robotics/microduck](https://github.com/pollen-robotics/microduck).

<!-- HERO VIDEO — real robot montage: walking, standup, roulade, roller skating.
     Keep it short (~30 s) and real-robot-first: this is the "why should I care" shot. -->

https://github.com/user-attachments/assets/50c3d537-8db2-4005-9d9c-3472faeec4d0

The repo encodes the full sim2real recipe: [BAM](https://github.com/Rhoban/bam)
actuator physics, domain randomization, backlash simulation, and the
reward-design lessons that made it work
(see [AGENTS.md](AGENTS.md) for the distilled playbook).

## Quickstart

Requires a CUDA GPU (training runs through MuJoCo Warp) and [uv](https://docs.astral.sh/uv/).

> **On ARM boxes (DGX Spark / GB10, Jetson):** `uv sync` pulls ~2 GB of CUDA
> wheels on first run and uv's default 30 s HTTP timeout can abort mid-download.
> Export `UV_HTTP_TIMEOUT=600` for the first sync. 

```bash
git clone https://github.com/pollen-robotics/microduck_rl
cd microduck_rl

# train the walking policy (uses your GPU; ~1-2 h for a usable gait at 4096 envs)
uv run train Mjlab-Velocity-Flat-MicroDuck --env.scene.num-envs 4096

# watch a trained policy in the viewer
uv run play Mjlab-Velocity-Flat-MicroDuck --wandb-run-path <entity/project/run_id>

# export to ONNX for deployment
uv run scripts/export.py Mjlab-Velocity-Flat-MicroDuck --wandb-run-path <...>
uv run publish --onnx output.onnx --repo <user>/microduck-<name> --kind episodic --duration-s 4.0   # share it (see "Publishing a policy")

# drive the exported policy in CPU MuJoCo with the keyboard
uv run scripts/infer_policy.py --walking output.onnx
```

Resume from a checkpoint:

```bash
uv run train Mjlab-Velocity-Flat-MicroDuck --env.scene.num-envs 4096 \
    --agent.run-name resume --agent.load-checkpoint model_29999.pt --agent.resume True
```

No GPU? Add `--hf-jobs` to any train command to run it on Hugging Face Jobs
instead of locally (see [scripts/hf/README.md](scripts/hf/README.md)).

## Tasks

`uv run list-envs` prints the live registry. Flat/Rough variants exist where noted.

<!-- SHOWCASE GRID — one short GIF per task family (sim or real), 3 per row.
     Priority order if you only record a few: Velocity, VelStand (fall+recover),
     Roulade, SitStand, Rollers/Swizzle, BallKick. -->

| Task id | Terrain | Description |
|---|---|---|
| `Mjlab-Velocity-{Flat,Rough}-MicroDuck` | flat/rough | **The main task**: walking with velocity commands + head-pose commands |
| `Mjlab-VelStand-{Flat,Rough}-MicroDuck` | flat/rough | Walking + fall recovery in one policy |
| `Mjlab-StandUp-{Flat,Rough}-MicroDuck` | flat/rough | Stand up from face-down/face-up/sitting, then hold the stand + body-pose control |
| `Mjlab-SitStand-{Flat,Rough}-MicroDuck` | flat/rough | Commanded sit ↔ stand in one policy, gently, head commandable |
| `Mjlab-GroundPick-{Flat,Rough}-MicroDuck` | flat/rough | Crouch and touch the ground with the mouth tip, return to stand |
| `Mjlab-BallKick-Flat-MicroDuck` | flat | Kick a 70 mm / 15 g ball forward (actor is ball-blind) |
| `Mjlab-Roulade-Flat-MicroDuck` | flat | Forward roll over the head, land back on the feet |
| `Mjlab-Velocity-Flat-MicroDuck-Rollers` | flat | Roller-skate velocity tracking (passive wheels under the feet) |
| `Mjlab-Velocity-Swizzle-MicroDuck` | flat | Classic symmetric swizzle skating |
| `Mjlab-RollerCrouch-Flat-MicroDuck` | flat | Crouch while gliding on rollers |
| `Mjlab-RollerSlope-Flat-MicroDuck` | slope | Glide down slopes on rollers |
| `Mjlab-RollerStandUp-Flat-MicroDuck` | flat | Stand up from the ground onto the wheels |
| `Mjlab-Spin-Flat-MicroDuck` | flat | Fast spin in place on rollers |

At deployment the runtime hot-swaps these policies (walk / recover / trick)
behind a shared 61-dimensional observation contract, so any of them can take
over the robot at any moment. `scripts/infer_policy.py` rehearses exactly that:

```bash
uv run scripts/infer_policy.py --walking walk.onnx --standing stand.onnx \
    --sitstand sitstand.onnx --roulade roulade.onnx --new-cmd-obs
```

Keyboard-driven (velocity commands, `G` ground pick, `Y` sit/stand, `R` roulade,
`K`/`L` kicks); `--debug`, `--save-csv`, `--record` support sim2real comparisons.
The servos can be simulated with the fitted RD05T M3 candidate selected by
`MICRODUCK_BAM_PARAMS` (voltage control + load-dependent friction, via
`bam.mujoco.MujocoController`); `--vin` / `--vin-drop-gain` / `--kp-fw` pin the
training DR ranges to one value. This clone-specific M3 model replaced the
repository's original XL330 M6 training actuator; old ONNX policies should not
be assumed to have been trained with the RD05T fit. `--no-bam` uses XML PD
actuators and is a diagnostic only, not a BAM-compatible policy evaluation.
CPU MuJoCo and ONNX Runtime inference do not require CUDA; CUDA is required for
MuJoCo Warp RL training, not for `scripts/infer_policy.py`.

### Backlash variants

Every main task has a **Backlash** twin that trains on a model with ±1° of gear
play (2° total) in series with each of the 14 servo joints: insert `-Backlash`
before `MicroDuck` in the task id, e.g. `Mjlab-Velocity-Flat-Backlash-MicroDuck`.

The backlash is modeled properly for sim2real: each servo gets an unactuated
`passive_<joint>_backlash` hinge, and because the real encoder sits on the
output side of the play, both the firmware PD emulation
(`BacklashEncoderBamActuator`) and the `joint_pos`/`joint_vel` observations
read *through* the backlash (`qpos[servo] + qpos[backlash]`). Observation and
action dims are unchanged, so ONNX export and the runtime need no changes.
See `src/mjlab_microduck/tasks/backlash.py`.

## Actuator model

The default is the earlier provisional fit in
[`rd05t_m3_2000.json`](src/mjlab_microduck/actuator/rd05t_m3_2000.json).
The expanded 2026-11-03 multi-load fit is available separately in
[`rd05t_m3_2000_multiload_repeat_2026-11-03.json`](src/mjlab_microduck/actuator/rd05t_m3_2000_multiload_repeat_2026-11-03.json).
Select it for a training or CPU inference process without changing the default:

```powershell
$env:MICRODUCK_BAM_PARAMS = "src\mjlab_microduck\actuator\rd05t_m3_2000_multiload_repeat_2026-11-03.json"
uv run train Mjlab-Velocity-Flat-MicroDuck --env.scene.num-envs 64 --agent.max_iterations 5
```

Clear the variable to return to the default. The expanded file uses BAM's
registered `xl330` actuator implementation because the Micro Duck BAM package
does not register the fit-time `rd05t` alias; the RD05T fit coefficients are
preserved. Both files describe the RD05T clone, not original XL330 hardware.
The default fit has mean position MAE 0.45° on eight training logs and 0.36° on
the two held-out Kp=300 logs. The resistance
fit (2.0025 Ω) is near its lower search bound, so these parameters are a
simulation candidate, not a fully identified physical model. The original
upstream Microduck hardware uses XL330 servos; do not use this clone-specific
parameter file for an original XL330 robot.

### RD05T / Micro Duck policy evaluation

The local CPU evaluator compares the `model_999` ONNX policy with the
XL330-M6-trained `alpha_walking.onnx` reference while keeping the expanded
RD05T M3 actuator parameters fixed for both actors. It checks PyTorch/ONNX
parity on real actor observations and runs paired flat/rough terrain rollouts
at 0.05, 0.15, and 0.30 m/s for seeds 42–44 (36 rollouts total, 20 seconds
each). It does not train a policy, change the checkpoint/default actuator
parameters, or connect to hardware. CUDA is not required.

From the project root:

```powershell
uv run python scripts/rd05t_policy_eval.py --output-dir reports/rd05t_eval
```

The evaluator records policy, checkpoint, actuator-parameter, and source
hashes. It writes Markdown/JSON reports, per-run CSV/JSON, per-control-step
trajectories, and PNG comparison plots into the output directory. Both actors
use the same actuator candidate; “M6” identifies the reference policy's
training origin, not a second actuator configuration.

To continue an interrupted run safely, repeat the exact command and add
`--resume`. The manifest's input/configuration hashes must match; completed
rollouts are retained and not overwritten. The optional
`--resistance-stress-ohm 2.5 3.5 5.0` runs three isolated R perturbations and
produces a separate robustness report. These are sensitivity pressure tests,
not physical confidence intervals, and do not alter the nominal parameter file.

The supplied `alpha_stand.onnx`, `alpha_walking.onnx`, and `velstand.onnx`
policies were checked with CPUExecutionProvider (all have 61D observations and
14D actions). Example CPU inference with the paired alpha policies:

```powershell
$env:MICRODUCK_BAM_PARAMS = "src\mjlab_microduck\actuator\rd05t_m3_2000_multiload_repeat_2026-11-03.json"
uv run scripts/infer_policy.py --walking "D:\采样\ONNX\alpha_walking.onnx" --standing "D:\采样\ONNX\alpha_stand.onnx" --new-cmd-obs --lin-vel-x 0.3
```

The public training bundle
`pollen-robotics/microduck-training/bundles/velocity2/441tzs6d_3750` ties this
exact `alpha_walking.onnx` file to checkpoint `model_3750.pt`: the local ONNX
SHA-256 is `e36332d383997d51401897734cd3e79cf5038406feddb18b4d57ecfb141daa6c`,
and the bundle records the same hash with actor weights verified bit-exact.
The checkpoint SHA-256 is
`702c01bd02aeda1d7869390342e00298193e7071d475f3776e0a6eedfc5c8209`.
Its source task was `Mjlab-Velocity2-Rough-Backlash-MicroDuck`, using XL330 M6
at firmware Kp 200. The ONNX's own `run_path=None` is therefore not a blocker
for provenance, but the training domain matters: the earlier CPU actuator
comparisons used the flat `scene.xml` without backlash, not the policy's
rough-terrain/backlash training scene.

Three paired 20-second CPU runs per actuator configuration at a 0.30 m/s
command yielded mean forward speeds of 0.087 m/s (default RD05T M3), 0.083 m/s
(expanded RD05T M3), and 0.110 m/s (original XL330 M6 reference); none fell.
This is a small diagnostic sample with a terrain/backlash mismatch, not policy
qualification or proof that the M6 model matches RD05T hardware. Do not rank
RD05T candidates using the old M6-trained policy alone. A five-iteration GPU
smoke test has since verified loading this checkpoint into the current
`Mjlab-Velocity-Rough-Backlash-MicroDuck` task with the expanded RD05T M3
candidate; it only proves warm-start compatibility, not a trained result. See
[`reports/rd05t_bam_policy_comparison_2026-11-03.json`](reports/rd05t_bam_policy_comparison_2026-11-03.json).
The same five-iteration smoke completed at 512 environments (about 2.6 s per
iteration after startup) on the RTX 4060 8 GiB GPU. A first 1,000-iteration
warm-start run produced `model_999.pt` and an ONNX export. In a seeded
rough/backlash comparison (16 environments per seed, 0.30 m/s command, three
seeds), the unadapted M6-trained actor running on the expanded RD05T M3 model
fell in 14/48 trials; the 1,000-iteration checkpoint fell in 7/48 and reached
the 20-second limit in 40/48. Its mean forward speed by seed was 0.162, 0.140,
and 0.104 m/s, so it remains well below command and is not qualified.
Continuing for another 1,000 updates to `model_1998.pt` worsened the seed-42
result (7/16 falls versus 1/16 for `model_999.pt`), so the shorter checkpoint
is the provisional candidate; do not extend training blindly. These
simulation-only results are not sim-to-real qualification.

The actuator still uses BAM's voltage control law and back-EMF, with per-env
domain randomization on battery voltage, voltage sag under load, command delay,
and friction magnitude (`FrictionDRBamActuator` in `src/mjlab_microduck/actuator/`).

At this scale — tiny servos driving a ~800 g biped — actuator fidelity is most
of the sim2real gap, which is why the actuator is modeled down to its voltage
control law instead of an ideal PD.

## Robot models

MJCF models live in `src/mjlab_microduck/robot/microduck/` and are exported
from Onshape with [onshape-to-robot](https://github.com/Rhoban/onshape-to-robot),
one `config_mjcf_*.json` per model:

| XML | Used by |
|---|---|
| `robot_walk.xml` | Velocity (stripped trunk/head contacts — falling is cheap) |
| `robot_groundcontact.xml` | VelStand, StandUp, SitStand, GroundPick, BallKick, Roulade (curated collision set for the parts that touch the floor — body can physically lie on the ground; formerly `robot_allcollisions.xml`) |
| `robot_groundcontact_rollers.xml` | Roller tasks (passive wheels) |
| `robot_allcollisions.xml` | True full-collision model — every part has a collision geom. No task uses it yet |
| `robot_*_backlash.xml` | Backlash task variants (generated by `add_backlash.py`) |

`scene*.xml` files wrap the robots with a floor + keyframes (STAND/SIT/FOLD)
for quick viewing and for `infer_policy.py`.

<!-- IMAGE — side-by-side render: walk model vs rollers model (or a collision-geom
     visualization). One image here makes the model-variant story instant. -->

## Project structure

```
src/mjlab_microduck/
├── robot/
│   ├── microduck/                    # MJCF exports, export configs, scenes, add_backlash.py
│   └── microduck_constants.py        # robot cfgs, HOME frame, BAM actuator cfg
├── actuator/friction_dr_bam.py       # BAM + friction DR + backlash encoder feedback
├── tasks/
│   ├── __init__.py                   # task registration (base + backlash variants)
│   ├── mdp.py                        # rewards, events, observations, custom classes
│   ├── backlash.py                   # make_backlash_variant() env-cfg wrapper
│   └── microduck_*_env_cfg.py        # one cfg module per task family
├── train_cli.py                      # `train` script (identical to mjlab's)
├── train_hook.py                     # intercepts `train ... --hf-jobs`
└── hf_jobs.py                        # Hugging Face Jobs submission
```

Conventions worth knowing:

- The observation layout is shared across every policy (61-dim actor obs:
  48 proprioception + commands `[twist(3), head_pose(4), body_pose(6)]`), which
  is what makes runtime policy hot-swapping possible. Envs that don't use a
  command slot zero-pad it rather than dropping it.
- Unactuated joints are all named `passive_*` (roller wheels, backlash
  hinges); actuators, joint observations and pose rewards select servo joints
  with `^(?!passive_).*`.
- Domain-randomization toggles are `ENABLE_*` booleans at the top of each
  env cfg file.
- Joint layout (14 servos): 0–4 left leg (hip_yaw, hip_roll, hip_pitch, knee,
  ankle), 5–8 neck/head (neck_pitch, head_pitch, head_yaw, head_roll),
  9–13 right leg.
- The exporter bakes the observation normalizer into the ONNX graph — always
  deploy ONNX produced by `scripts/export.py`, never a hand-converted
  checkpoint, or the policy sees unnormalized observations at runtime.

[AGENTS.md](AGENTS.md) documents the env-building workflow and the reward-design
rules learned across the project (also aimed at AI coding agents working in
this repo).

## Publishing a policy

`uv run publish` puts a policy on the Hugging Face Hub in the shape the robot's
daemon loads: one `policy.onnx` with the observation normalizer baked in, a
`manifest.json` following schema 2 of the
[microduck policy manifest](https://github.com/pollen-robotics/microduck/blob/main/docs/policy-manifest.md),
and a README saying how to run it. Anyone with a microduck can then install it
with one command, no daemon release needed.

```bash
# From a wandb run — exports through the one safe path, then uploads
uv run publish --task Mjlab-PoliteBow-Flat-MicroDuck \
    --wandb-run-path <entity/project/run_id> --checkpoint 3000 \
    --repo <user>/microduck-polite-bow --kind episodic --duration-s 4.0 \
    --description "Bows from a two-foot stand and comes back up."

# From an ONNX you already exported (validated, not re-exported)
uv run publish --onnx output.onnx --repo <user>/microduck-flamingo \
    --kind perpetual --unwind-s 1.5 --twist-help "[flag, side, 0]"

# A new gait for a slot
uv run publish --onnx output.onnx --repo <user>/microduck-my-walk --kind perpetual --slot walk

# Ship a rollout video too: uploaded as replay.mp4, which the Hub's replay widget plays
uv run scripts/render_policy.py output.onnx --seconds 10 --video media/bow.mp4
uv run publish --onnx output.onnx --repo <user>/microduck-bow --kind episodic --duration-s 4.0 \
    --video media/bow.mp4

# A remix (warm-started / fine-tuned from someone's published policy): name the parent so the
# model card sets `base_model` and the Hub links the two
uv run publish --onnx output.onnx --repo <user>/microduck-deep-bow --kind episodic --duration-s 5.0 \
    --base-model <owner>/microduck-polite-bow

# See what would be uploaded without touching the Hub
uv run publish --onnx output.onnx --repo <user>/microduck-bow --kind episodic --duration-s 4.0 --dry-run
```

Then on a robot:

```bash
sudo robotctl policy add polite-bow <user>/microduck-polite-bow   # episodic: length comes from the manifest
sudo robotctl policy add flamingo <user>/microduck-flamingo --hold 5   # held pose: you pick how long
sudo robotctl policy load walk <user>/microduck-my-walk                # gait: into the walk slot
robotctl robot do polite-bow
```

What `--kind` means, and what each needs:

- **episodic** — runs for `--duration-s` and returns itself to a standing pose
  (kicks, roulade, a bow). Add `--chain` if holding the button should repeat it.
- **perpetual** — runs until told otherwise. Two shapes:
  - a **gait** (a new walk or stand): add `--slot walk` (or `stand`) and
    nothing else; the owner installs it with `robotctl policy load walk <repo>`.
  - a **held pose** (the flamingo): give `--unwind-s`, how long the daemon
    drives the idle twist (`--idle`, zeros by default) before handing back to
    the gait, so the robot is not let go of on one foot. The owner runs it as a
    one-shot with `policy add ... --hold <seconds>`.

Before anything is uploaded, `publish` checks the graph is `[1,61] -> [1,14]`
(a 51-D legacy policy is refused with a message), runs it on plausible inputs
and refuses NaNs or a constant output, fills the `training` block from git and
wandb (task, commit, branch, dirty flag, run, checkpoint), and refuses to
overwrite an existing `.onnx` in the repo without `--force`. Repos are created
private; `--no-private` for public, `--tag v1` to tag the revision.

Only constant-command policies are publishable this way. Phase-driven moves
(the ground pick) and the posture-flag sit↔stand are driven by the daemon
itself and live in the official set, `pollen-robotics/microduck-policies`.

## Tests

```bash
uv run --with pytest pytest tests/
```

CPU-only config-invariant and reward-function regression tests — they lock in
joint-index mappings, reward sign conventions, and NaN guards.

## Related projects

- [microduck](https://github.com/pollen-robotics/microduck) — the Microduck project home, including the onboard runtime that runs the exported policies
- [mjlab](https://github.com/mujocolab/mjlab) — the training framework (MuJoCo Warp + rsl_rl)
- [BAM](https://github.com/Rhoban/bam) — better actuator models, by Rhoban

## License

The code in this repository is licensed under the Apache License 2.0. See the [LICENSE](LICENSE) file for details.

The 3D model files (the `.stl` meshes in `src/mjlab_microduck/robot/microduck/assets/`
and `src/mjlab_microduck/robot/xl330_test_bench/assets/`) are licensed under
[Creative Commons Attribution-NonCommercial-ShareAlike 4.0 International (CC BY-NC-SA 4.0)](https://creativecommons.org/licenses/by-nc-sa/4.0/).
See [LICENSE-MODELS.md](LICENSE-MODELS.md) for the exact scope and attribution.
