#!/usr/bin/env python3
"""Reproducible CPU evaluation of Micro Duck walking ONNX policies on RD05T BAM."""

from __future__ import annotations

import argparse
import atexit
import csv
import hashlib
import json
import math
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from dataclasses import asdict
from datetime import UTC, datetime
from pathlib import Path
from typing import Any

import numpy as np

FORMAT = "microduck-rd05t-policy-evaluation"
VERSION = 1
DEFAULT_RD05T_CHECKPOINT = (
    "logs/rsl_rl/velocity/"
    "2026-11-03_10-14-10_rd05t_rd05t_m3_expanded_warmstart_512env_1000it/"
    "model_999.pt"
)
DEFAULT_RD05T_ONNX = (
    "logs/rsl_rl/velocity/"
    "2026-11-03_10-14-10_rd05t_rd05t_m3_expanded_warmstart_512env_1000it/"
    "2026-11-03_10-14-10_rd05t_rd05t_m3_expanded_warmstart_512env_1000it.onnx"
)
DEFAULT_M6_ONNX = "../ONNX/alpha_walking.onnx"
DEFAULT_BAM_PARAMS = (
    "src/mjlab_microduck/actuator/rd05t_m3_2000_multiload_repeat_2026-11-03.json"
)
TRAJECTORY_FIELDS = (
    "time_s",
    "command_vx_mps",
    "body_vx_mps",
    "world_vx_mps",
    "velocity_error_mps",
    "yaw_rate_rps",
    "roll_deg",
    "pitch_deg",
    "action_abs_max",
    "action_saturation_fraction",
)
_RUNTIME_INPUT_DIR: Path | None = None


def _project_root() -> Path:
    return Path(__file__).absolute().parents[1]


def _runtime_input_path(path: Path) -> Path:
    global _RUNTIME_INPUT_DIR
    if not any(ord(char) > 127 for char in str(path)):
        return path
    if _RUNTIME_INPUT_DIR is None:
        _RUNTIME_INPUT_DIR = Path(tempfile.mkdtemp(prefix="microduck_eval_inputs_"))
        atexit.register(shutil.rmtree, _RUNTIME_INPUT_DIR, ignore_errors=True)
    target = _RUNTIME_INPUT_DIR / path.name
    if not target.exists():
        shutil.copy2(path, target)
    return target


def _bootstrap_ascii_workspace() -> None:
    """Re-enter through an ASCII junction so MuJoCo can open Windows asset paths."""
    root = _project_root()
    if not any(ord(char) > 127 for char in str(root)):
        sys.path.insert(0, str(root / "src"))
        return

    digest = hashlib.sha256(str(root).encode("utf-8")).hexdigest()[:10]
    junction = Path(tempfile.gettempdir()) / f"microduck_eval_{digest}"
    created = False
    if junction.exists():
        if not os.path.samefile(junction, root):
            raise RuntimeError(
                f"ASCII workspace alias already points elsewhere: {junction}"
            )
    else:
        command = (
            "New-Item -ItemType Junction -Path "
            f"'{str(junction).replace(chr(39), chr(39) * 2)}' -Target "
            f"'{str(root).replace(chr(39), chr(39) * 2)}' | Out-Null"
        )
        subprocess.run(
            ["powershell.exe", "-NoProfile", "-Command", command],
            check=True,
        )
        created = True

    env = os.environ.copy()
    env["MICRODUCK_EVAL_ASCII_REEXEC"] = "1"
    script = junction / "scripts" / Path(__file__).name
    uv = shutil.which("uv")
    if uv is None:
        raise RuntimeError(
            "Could not find uv to re-enter the project through its ASCII alias."
        )
    try:
        result = subprocess.run(
            [
                uv,
                "run",
                "--no-sync",
                "--project",
                str(junction),
                "python",
                str(script),
                *sys.argv[1:],
            ],
            cwd=junction,
            env=env,
            check=False,
        )
    finally:
        if created and junction.exists():
            os.rmdir(junction)
    raise SystemExit(result.returncode)


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _canonical_json(value: Any) -> str:
    return json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=False)


def _atomic_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temp_path: Path | None = None
    try:
        with tempfile.NamedTemporaryFile(
            "w",
            encoding="utf-8",
            newline="",
            dir=path.parent,
            prefix=f".{path.name}.",
            suffix=".tmp",
            delete=False,
        ) as stream:
            temp_path = Path(stream.name)
            stream.write(text)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temp_path, path)
    finally:
        if temp_path is not None and temp_path.exists():
            temp_path.unlink()


def _atomic_json(path: Path, value: Any) -> None:
    _atomic_text(
        path, json.dumps(value, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
    )


def _atomic_csv(
    path: Path, rows: list[dict[str, Any]], fields: tuple[str, ...]
) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    temp_path: Path | None = None
    try:
        with tempfile.NamedTemporaryFile(
            "w",
            encoding="utf-8",
            newline="",
            dir=path.parent,
            prefix=f".{path.name}.",
            suffix=".tmp",
            delete=False,
        ) as stream:
            temp_path = Path(stream.name)
            writer = csv.DictWriter(stream, fieldnames=fields, extrasaction="ignore")
            writer.writeheader()
            writer.writerows(rows)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temp_path, path)
    finally:
        if temp_path is not None and temp_path.exists():
            temp_path.unlink()


def _read_json(path: Path) -> dict[str, Any]:
    with path.open(encoding="utf-8") as stream:
        value = json.load(stream)
    if not isinstance(value, dict):
        raise TypeError(f"Expected a JSON object in {path}")
    return value


def _git_provenance(root: Path) -> dict[str, Any]:
    commit = subprocess.run(
        ["git", "rev-parse", "HEAD"],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
    )
    diff = subprocess.run(
        ["git", "diff", "--binary", "HEAD"], cwd=root, capture_output=True, check=False
    )
    status = subprocess.run(
        ["git", "status", "--porcelain"],
        cwd=root,
        capture_output=True,
        text=True,
        check=False,
    )
    return {
        "commit": commit.stdout.strip() if commit.returncode == 0 else None,
        "working_tree_dirty": bool(status.stdout.strip())
        if status.returncode == 0
        else None,
        "working_tree_diff_sha256": (
            hashlib.sha256(diff.stdout).hexdigest() if diff.returncode == 0 else None
        ),
    }


def _load_runtime():
    import mjlab.tasks  # noqa: F401
    import onnxruntime as ort
    import torch
    from mjlab.envs import ManagerBasedRlEnv
    from mjlab.rl import RslRlVecEnvWrapper
    from mjlab.tasks.registry import load_env_cfg, load_rl_cfg, load_runner_cls

    return (
        torch,
        ort,
        ManagerBasedRlEnv,
        RslRlVecEnvWrapper,
        load_env_cfg,
        load_rl_cfg,
        load_runner_cls,
    )


def _policy_session(ort, policy_path: Path):
    session = ort.InferenceSession(
        str(_runtime_input_path(policy_path)), providers=["CPUExecutionProvider"]
    )
    inputs = session.get_inputs()
    outputs = session.get_outputs()
    if len(inputs) != 1 or len(outputs) != 1:
        raise ValueError(f"Expected one ONNX input and output: {policy_path}")
    input_shape = inputs[0].shape
    output_shape = outputs[0].shape
    if len(input_shape) != 2 or input_shape[1] != 61:
        raise ValueError(f"Expected a 61D ONNX observation input, got {input_shape}")
    if len(output_shape) != 2 or output_shape[1] != 14:
        raise ValueError(f"Expected a 14D ONNX action output, got {output_shape}")
    return (
        session,
        inputs[0].name,
        {
            "input_name": inputs[0].name,
            "output_name": outputs[0].name,
            "input_shape": input_shape,
            "output_shape": output_shape,
            "providers": session.get_providers(),
        },
    )


def _task_id(terrain: str) -> str:
    return (
        "Mjlab-Velocity-Rough-Backlash-MicroDuck"
        if terrain == "rough"
        else "Mjlab-Velocity-Flat-Backlash-MicroDuck"
    )


def _configure_env(
    cfg, terrain: str, seed: int, duration_s: float, vx_mps: float
) -> None:
    cfg.scene.num_envs = 1
    cfg.seed = seed
    cfg.auto_reset = False
    cfg.episode_length_s = max(
        cfg.episode_length_s, duration_s + cfg.sim.mujoco.timestep * cfg.decimation
    )
    terrain_generator = getattr(cfg.scene.terrain, "terrain_generator", None)
    if terrain_generator is not None:
        terrain_generator.seed = seed
        terrain_generator.curriculum = False

    cfg.observations["actor"].enable_corruption = False
    cfg.events = {
        name: cfg.events[name]
        for name in (
            "reset_base",
            "reset_robot_joints",
            "reset_action_history",
            "expand_bam_friction_fields",
        )
        if name in cfg.events
    }
    cfg.curriculum = {}
    pose_range = cfg.events["reset_base"].params["pose_range"]
    pose_range.update(
        {"x": (0.0, 0.0), "y": (0.0, 0.0), "z": (0.125, 0.125), "yaw": (0.0, 0.0)}
    )
    twist = cfg.commands["twist"]
    twist.ranges.lin_vel_x = (vx_mps, vx_mps)
    twist.ranges.lin_vel_y = (0.0, 0.0)
    twist.ranges.ang_vel_z = (0.0, 0.0)
    twist.resampling_time_range = (duration_s + 1.0, duration_s + 1.0)
    twist.rel_standing_envs = 0.0
    twist.rel_heading_envs = 0.0
    twist.rel_world_envs = 0.0
    twist.rel_forward_envs = 0.0
    twist.rel_turn_in_place_envs = 0.0
    twist.init_velocity_prob = 0.0


def _reset_env(env, seed: int, vx_mps: float, duration_s: float):
    import torch

    obs, _ = env.reset(seed=seed)
    term = env.command_manager.get_term("twist")
    term.command[:] = torch.tensor([vx_mps, 0.0, 0.0], device=env.device)
    term.time_left[:] = duration_s + 2.0 * env.step_dt
    term.is_standing_env[:] = False
    term.is_heading_env[:] = False
    term.is_world_env[:] = False
    term.is_forward_env[:] = False
    return obs


def _flat_numpy(tensor) -> np.ndarray:
    return tensor.detach().cpu().numpy().reshape(-1).astype(np.float32, copy=False)


def _initial_state_fingerprint(env, actor_obs) -> str:
    robot = env.scene["robot"].data
    values = [
        _flat_numpy(robot.root_link_pose_w[0]),
        _flat_numpy(robot.root_link_lin_vel_w[0]),
        _flat_numpy(robot.root_link_ang_vel_w[0]),
        _flat_numpy(robot.joint_pos[0]),
        _flat_numpy(robot.joint_vel[0]),
        _flat_numpy(actor_obs[0])[:48],
    ]
    return hashlib.sha256(
        np.concatenate(values).astype("<f4", copy=False).tobytes()
    ).hexdigest()


def _quat_roll_pitch_deg(quat) -> tuple[float, float]:
    w, x, y, z = (float(value) for value in quat)
    roll = math.atan2(2.0 * (w * x + y * z), 1.0 - 2.0 * (x * x + y * y))
    pitch_sin = max(-1.0, min(1.0, 2.0 * (w * y - z * x)))
    return math.degrees(roll), math.degrees(math.asin(pitch_sin))


def _clip_action(action: np.ndarray, clip_actions: float | None) -> np.ndarray:
    if clip_actions is None:
        return action
    return np.clip(action, -clip_actions, clip_actions)


def _collect_parity_observations(env, session, input_name: str, seed: int, count: int):
    import torch

    rows = []
    obs_pack = _reset_env(env, seed, 0.15, 20.0)
    while len(rows) < count:
        actor_obs = obs_pack["actor"]
        rows.append(_flat_numpy(actor_obs[0]).copy())
        action = session.run(None, {input_name: _flat_numpy(actor_obs)[None, :]})[0]
        obs_pack, _, terminated, truncated, _ = env.step(
            torch.as_tensor(action, device=env.device, dtype=torch.float32)
        )
        if bool(terminated[0].item()) or bool(truncated[0].item()):
            obs_pack = _reset_env(env, seed, 0.15, 20.0)
    return np.stack(rows)


def _compare_torch_onnx(
    env,
    RslRlVecEnvWrapper,
    runner_cls,
    rl_cfg,
    checkpoint_path: Path,
    session,
    input_name: str,
    observations: np.ndarray,
    latency_samples: int,
    parity_atol: float,
) -> dict[str, Any]:
    import torch

    wrapped = RslRlVecEnvWrapper(env, clip_actions=rl_cfg.clip_actions)
    runner = runner_cls(wrapped, asdict(rl_cfg), device="cpu")
    runner.load(str(_runtime_input_path(checkpoint_path)), map_location="cpu")
    policy = runner.get_inference_policy(device="cpu")
    obs_tensor = torch.from_numpy(observations)
    with torch.inference_mode():
        torch_actions = policy({"actor": obs_tensor}).detach().cpu().numpy()

    onnx_actions = np.concatenate(
        [session.run(None, {input_name: row[None, :]})[0] for row in observations],
        axis=0,
    )
    if not np.isfinite(observations).all():
        raise ValueError("Parity observations contain NaN or Inf.")
    if not np.isfinite(torch_actions).all() or not np.isfinite(onnx_actions).all():
        raise ValueError("PyTorch or ONNX parity outputs contain NaN or Inf.")
    if torch_actions.shape != onnx_actions.shape or torch_actions.shape[1] != 14:
        raise ValueError(
            f"PyTorch/ONNX output shape mismatch: {torch_actions.shape} vs {onnx_actions.shape}"
        )
    errors = np.abs(torch_actions - onnx_actions)

    benchmark_obs = observations[0:1]
    for _ in range(30):
        session.run(None, {input_name: benchmark_obs})
    latency_ms = []
    for _ in range(latency_samples):
        start = time.perf_counter_ns()
        session.run(None, {input_name: benchmark_obs})
        latency_ms.append((time.perf_counter_ns() - start) / 1_000_000.0)

    result = {
        "observation_shape": list(observations.shape),
        "input_dimension": int(observations.shape[1]),
        "output_shape": list(onnx_actions.shape),
        "output_dimension": int(onnx_actions.shape[1]),
        "observations_finite": True,
        "pytorch_output_finite": True,
        "onnx_output_finite": True,
        "max_absolute_error": float(errors.max()),
        "mean_absolute_error": float(errors.mean()),
        "absolute_tolerance": parity_atol,
        "passed": bool(errors.max() <= parity_atol),
        "onnxruntime_cpu_latency_p50_ms": float(np.percentile(latency_ms, 50)),
        "onnxruntime_cpu_latency_p95_ms": float(np.percentile(latency_ms, 95)),
        "latency_samples": latency_samples,
        "parity_observation_count": int(observations.shape[0]),
        "preprocessing": (
            "Raw 61D actor observations from the mjlab environment; no external "
            "normalization. The PyTorch actor and exported ONNX both apply the "
            "checkpoint observation normalizer internally."
        ),
    }
    if not result["passed"]:
        raise RuntimeError(
            "PyTorch/ONNX parity exceeded --parity-atol: "
            f"max_abs_error={result['max_absolute_error']:.8g}, "
            f"tolerance={parity_atol:.8g}"
        )
    return result


def _run_rollout(
    env,
    session,
    input_name: str,
    policy_name: str,
    terrain: str,
    speed: float,
    seed: int,
    duration_s: float,
    clip_actions: float | None,
    expected_initial_fingerprint: str | None,
    checkpoint_steps: int,
    partial_path: Path,
) -> tuple[dict[str, Any], list[dict[str, float]]]:
    import torch

    obs_pack = _reset_env(env, seed, speed, duration_s)
    initial_fingerprint = _initial_state_fingerprint(env, obs_pack["actor"])
    if (
        expected_initial_fingerprint is not None
        and initial_fingerprint != expected_initial_fingerprint
    ):
        raise RuntimeError(
            f"Paired initial state mismatch for {policy_name}/{terrain}/"
            f"vx={speed}/seed={seed}: expected "
            f"{expected_initial_fingerprint}, got {initial_fingerprint}"
        )

    dt = env.step_dt
    rows: list[dict[str, float]] = []
    raw_actions: list[np.ndarray] = []
    failure_reasons: list[str] = []
    episode_duration = 0.0
    failure_time: float | None = None
    max_roll = 0.0
    max_pitch = 0.0

    max_steps = math.ceil(duration_s / dt)
    for step_index in range(max_steps):
        actor_obs = obs_pack["actor"]
        observation = _flat_numpy(actor_obs[0])
        action = session.run(None, {input_name: observation[None, :]})[0].reshape(-1)
        if action.shape != (14,) or not np.isfinite(action).all():
            failure_reasons = ["non_finite_or_invalid_policy_action"]
            failure_time = step_index * dt
            break
        raw_actions.append(action.copy())
        saturation = float(np.mean(np.abs(action) >= 1.0))
        applied_action = _clip_action(action, clip_actions)
        obs_pack, _, terminated, truncated, _ = env.step(
            torch.as_tensor(
                applied_action[None, :], device=env.device, dtype=torch.float32
            )
        )

        robot = env.scene["robot"].data
        body_vx = float(robot.root_link_lin_vel_b[0, 0].item())
        world_vx = float(robot.root_link_lin_vel_w[0, 0].item())
        yaw_rate = float(robot.root_link_ang_vel_b[0, 2].item())
        roll_deg, pitch_deg = _quat_roll_pitch_deg(
            _flat_numpy(robot.root_link_quat_w[0])
        )
        max_roll = max(max_roll, abs(roll_deg))
        max_pitch = max(max_pitch, abs(pitch_deg))
        elapsed = min((step_index + 1) * dt, duration_s)
        rows.append(
            {
                "time_s": elapsed,
                "command_vx_mps": speed,
                "body_vx_mps": body_vx,
                "world_vx_mps": world_vx,
                "velocity_error_mps": body_vx - speed,
                "yaw_rate_rps": yaw_rate,
                "roll_deg": roll_deg,
                "pitch_deg": pitch_deg,
                "action_abs_max": float(np.max(np.abs(action))),
                "action_saturation_fraction": saturation,
            }
        )
        episode_duration = elapsed

        if (step_index + 1) % checkpoint_steps == 0:
            _atomic_csv(partial_path, rows, TRAJECTORY_FIELDS)

        non_finite_state = not (
            np.isfinite(_flat_numpy(robot.root_link_pose_w[0])).all()
            and np.isfinite(_flat_numpy(robot.joint_pos[0])).all()
            and np.isfinite(_flat_numpy(robot.joint_vel[0])).all()
        )
        if non_finite_state:
            failure_reasons = ["non_finite_state"]
            failure_time = elapsed
            break

        if bool(terminated[0].item()) or bool(truncated[0].item()):
            failure_reasons = [
                name
                for name in env.termination_manager.active_terms
                if name != "time_out"
                and bool(env.termination_manager.get_term(name)[0].item())
            ]
            if failure_reasons:
                failure_time = elapsed
            break

    if rows:
        trajectory = np.asarray(
            [[row[field] for field in TRAJECTORY_FIELDS] for row in rows],
            dtype=np.float64,
        )
    else:
        trajectory = np.empty((0, len(TRAJECTORY_FIELDS)), dtype=np.float64)
    action_values = (
        np.concatenate(raw_actions) if raw_actions else np.array([], dtype=float)
    )
    surviving = not failure_reasons and episode_duration >= duration_s - dt / 2.0
    metrics = {
        "survived": bool(surviving),
        "failure_time_s": failure_time,
        "failure_reason": ";".join(failure_reasons) if failure_reasons else None,
        "episode_duration_s": float(episode_duration),
        "average_body_vx_mps": float(np.mean(trajectory[:, 2])) if len(rows) else None,
        "average_world_vx_mps": float(np.mean(trajectory[:, 3])) if len(rows) else None,
        "velocity_tracking_error_mae_mps": (
            float(np.mean(np.abs(trajectory[:, 4]))) if len(rows) else None
        ),
        "mean_yaw_rate_rps": float(np.mean(trajectory[:, 5])) if len(rows) else None,
        "mean_abs_yaw_rate_rps": (
            float(np.mean(np.abs(trajectory[:, 5]))) if len(rows) else None
        ),
        "mean_abs_roll_deg": (
            float(np.mean(np.abs(trajectory[:, 6]))) if len(rows) else None
        ),
        "max_abs_roll_deg": float(max_roll),
        "mean_abs_pitch_deg": (
            float(np.mean(np.abs(trajectory[:, 7]))) if len(rows) else None
        ),
        "max_abs_pitch_deg": float(max_pitch),
        "action_saturation_fraction": (
            float(np.mean(trajectory[:, 9])) if len(rows) else None
        ),
        "action_abs_max": float(np.max(np.abs(action_values)))
        if action_values.size
        else None,
        "time_steps": len(rows),
    }
    return (
        {
            "policy": policy_name,
            "terrain": terrain,
            "command_vx_mps": speed,
            "seed": seed,
            "initial_state_sha256": initial_fingerprint,
            "metrics": metrics,
        },
        rows,
    )


def _aggregate(results: list[dict[str, Any]]) -> list[dict[str, Any]]:
    groups: dict[tuple[str, str, float], list[dict[str, Any]]] = {}
    for result in results:
        key = (result["policy"], result["terrain"], result["command_vx_mps"])
        groups.setdefault(key, []).append(result)
    summary = []
    for (policy, terrain, speed), trials in sorted(groups.items()):
        metric_names = (
            "average_body_vx_mps",
            "average_world_vx_mps",
            "velocity_tracking_error_mae_mps",
            "mean_yaw_rate_rps",
            "mean_abs_yaw_rate_rps",
            "mean_abs_roll_deg",
            "max_abs_roll_deg",
            "mean_abs_pitch_deg",
            "max_abs_pitch_deg",
            "action_saturation_fraction",
            "episode_duration_s",
        )
        entry: dict[str, Any] = {
            "policy": policy,
            "terrain": terrain,
            "command_vx_mps": speed,
            "trial_count": len(trials),
            "survived_count": sum(bool(item["metrics"]["survived"]) for item in trials),
            "survival_rate": sum(bool(item["metrics"]["survived"]) for item in trials)
            / len(trials),
        }
        for name in metric_names:
            values = [
                float(item["metrics"][name])
                for item in trials
                if item["metrics"][name] is not None
            ]
            entry[name] = statistics.mean(values) if values else None
        summary.append(entry)
    return summary


def _write_markdown(path: Path, report: dict[str, Any]) -> None:
    config = report["configuration"]

    def fmt(value: Any, spec: str) -> str:
        return format(value, spec) if value is not None else "n/a"

    lines = [
        "# RD05T / Micro Duck ONNX policy evaluation",
        "",
        f"- Status: **{report['status']}**",
        f"- Generated: {report['generated_at']}",
        (
            f"- Actuator: `{config['actuator_params']['path']}` "
            f"(SHA-256 `{config['actuator_params']['sha256']}`)"
        ),
        (
            f"- Physics / policy step: {config['physics_dt_s']:.4f} s / "
            f"{config['policy_dt_s']:.4f} s; duration {config['duration_s']:.1f} s"
        ),
        (
            f"- Conditions: terrain={', '.join(config['terrains'])}; "
            f"vx={', '.join(f'{v:.2f}' for v in config['speeds_mps'])} m/s; "
            f"seeds={', '.join(map(str, config['seeds']))}"
        ),
        f"- Actuator profile: {config['actuator_profile_label']}",
        f"- Policy interpretation: {config.get('policy_interpretation', 'not specified')}",
        (
            "- Reproducibility: each terrain/seed uses the same reset seed and terrain "
            "generator seed; paired initial robot/observation state fingerprints are checked."
        ),
        "",
        "## PyTorch / ONNX parity",
        "",
    ]
    parity = report.get("parity")
    if parity:
        lines.extend(
            [
                (
                    f"- Result: **{'PASS' if parity['passed'] else 'FAIL'}** "
                    f"over {parity['parity_observation_count']} real actor observations."
                ),
                f"- Dimensions: {parity['input_dimension']} → {parity['output_dimension']}",
                (
                    f"- Absolute error: max {parity['max_absolute_error']:.8g}; "
                    f"mean {parity['mean_absolute_error']:.8g}; "
                    f"tolerance {parity['absolute_tolerance']:.8g}."
                ),
                (
                    f"- ONNX Runtime CPU latency: P50 "
                    f"{parity['onnxruntime_cpu_latency_p50_ms']:.4f} ms; P95 "
                    f"{parity['onnxruntime_cpu_latency_p95_ms']:.4f} ms."
                ),
                (
                    f"- Finite inputs/outputs: {parity['observations_finite']}/"
                    f"{parity['pytorch_output_finite']}/{parity['onnx_output_finite']}."
                ),
            ]
        )
    else:
        reason = config.get("parity_skipped_reason")
        lines.append(f"Skipped: {reason}" if reason else "Not completed.")
    lines.extend(
        [
            "",
            "## Summary by policy, terrain and speed",
            "",
            (
                "| Policy | Terrain | Command (m/s) | Survival | Mean body vx (m/s) | "
                "Tracking MAE (m/s) | Mean |yaw| (rad/s) | Max |roll| (deg) | "
                "Max |pitch| (deg) | Action saturation | Mean duration (s) |"
            ),
            "|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|",
        ]
    )
    for item in report["summary"]:
        lines.append(
            f"| {item['policy']} | {item['terrain']} | {item['command_vx_mps']:.2f} | "
            f"{item['survived_count']}/{item['trial_count']} "
            f"({fmt(item['survival_rate'], '.0%')}) | "
            f"{fmt(item['average_body_vx_mps'], '.3f')} | "
            f"{fmt(item['velocity_tracking_error_mae_mps'], '.3f')} | "
            f"{fmt(item['mean_abs_yaw_rate_rps'], '.3f')} | "
            f"{fmt(item['max_abs_roll_deg'], '.2f')} | "
            f"{fmt(item['max_abs_pitch_deg'], '.2f')} | "
            f"{fmt(item['action_saturation_fraction'], '.2%')} | "
            f"{fmt(item['episode_duration_s'], '.2f')} |"
        )
    lines.extend(
        [
            "",
            "## Individual trials",
            "",
            (
                "| Policy | Terrain | vx (m/s) | Seed | Survived | Duration (s) | "
                "Failure time (s) | Failure reason | Initial state SHA-256 |"
            ),
            "|---|---|---:|---:|---:|---:|---:|---|---|",
        ]
    )
    for item in report["runs"]:
        metrics = item["metrics"]
        failure_time = (
            f"{metrics['failure_time_s']:.3f}"
            if metrics["failure_time_s"] is not None
            else "—"
        )
        lines.append(
            f"| {item['policy']} | {item['terrain']} | {item['command_vx_mps']:.2f} | "
            f"{item['seed']} | {'yes' if metrics['survived'] else 'no'} | "
            f"{metrics['episode_duration_s']:.3f} | {failure_time} | "
            f"{metrics['failure_reason'] or '—'} | `{item['initial_state_sha256']}` |"
        )
    lines.extend(
        [
            "",
            "## Provenance and interpretation",
            "",
            (
                f"- Git commit: `{report['provenance']['git']['commit'] or 'unavailable'}`; "
                f"working tree dirty: `{report['provenance']['git']['working_tree_dirty']}`."
            ),
            f"- Evaluator SHA-256: `{report['provenance']['evaluator_sha256']}`.",
            (
                "- Every policy and the checkpoint, BAM parameter file, and source task files "
                "are hashed in `report.json`."
            ),
            (
                "- `results.csv` has one row per completed rollout. `trajectories/` contains "
                "per-control-step data. A `.partial.csv` is an incomplete rollout and will be "
                "rerun from its recorded seed when resumed."
            ),
            (
                "- These are CPU simulation results, not physical confidence intervals or "
                "permission to deploy on a real robot."
            ),
            "",
        ]
    )
    for plot in report.get("plots", []):
        lines.append(f"- Plot: `{plot}`")
    _atomic_text(path, "\n".join(lines))


def _write_plots(
    output_dir: Path,
    results: list[dict[str, Any]],
    speeds: list[float],
    duration_s: float,
    policy_dt_s: float,
) -> list[str]:
    import matplotlib

    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    trajectories: dict[str, list[dict[str, float]]] = {}
    for result in results:
        with (output_dir / result["trajectory_file"]).open(
            encoding="utf-8", newline=""
        ) as stream:
            trajectories[result["run_id"]] = list(csv.DictReader(stream))

    plot_paths = []
    policies = sorted({item["policy"] for item in results})
    terrains = sorted({item["terrain"] for item in results})
    for terrain in terrains:
        fig, axes = plt.subplots(
            1, len(speeds), figsize=(5 * len(speeds), 4), squeeze=False
        )
        for ax, speed in zip(axes[0], speeds, strict=True):
            for policy in policies:
                series = []
                times = (
                    np.arange(1, math.ceil(duration_s / policy_dt_s) + 1) * policy_dt_s
                )
                for item in results:
                    if (
                        item["policy"] != policy
                        or item["terrain"] != terrain
                        or item["command_vx_mps"] != speed
                    ):
                        continue
                    rows = trajectories[item["run_id"]]
                    values = np.full(times.shape, np.nan, dtype=float)
                    for index, row in enumerate(rows[: len(values)]):
                        values[index] = float(row["body_vx_mps"])
                    series.append(values)
                if series:
                    values = np.vstack(series)
                    valid_counts = np.isfinite(values).sum(axis=0)
                    mean = np.divide(
                        np.nansum(values, axis=0),
                        valid_counts,
                        out=np.full(times.shape, np.nan),
                        where=valid_counts > 0,
                    )
                    squared_error = np.where(
                        np.isfinite(values), (values - mean) ** 2, 0.0
                    )
                    std = np.sqrt(
                        np.divide(
                            squared_error.sum(axis=0),
                            valid_counts,
                            out=np.full(times.shape, np.nan),
                            where=valid_counts > 0,
                        )
                    )
                    ax.plot(times, mean, label=policy)
                    ax.fill_between(times, mean - std, mean + std, alpha=0.15)
            ax.axhline(
                speed, color="black", linestyle="--", linewidth=1, label="command"
            )
            ax.set_title(f"vx={speed:.2f} m/s")
            ax.set_xlabel("Time (s)")
            ax.set_ylabel("Body forward velocity (m/s)")
            ax.grid(True, alpha=0.25)
        axes[0, 0].legend()
        fig.suptitle(f"{terrain.title()} terrain — velocity tracking (mean ± SD)")
        fig.tight_layout()
        path = output_dir / f"velocity_tracking_{terrain}.png"
        fig.savefig(path, dpi=150)
        plt.close(fig)
        plot_paths.append(path.name)

    summary = _aggregate(results)
    fig, ax = plt.subplots(figsize=(11, 5))
    labels = []
    xpos = []
    values = []
    colors = []
    for index, item in enumerate(summary):
        label = f"{item['terrain']}\n{item['command_vx_mps']:.2f}"
        labels.append(label)
        xpos.append(index)
        values.append(item["survival_rate"])
        colors.append("#2878B5" if "RD05T" in item["policy"] else "#F28E2B")
    ax.bar(xpos, values, color=colors)
    ax.set_xticks(xpos, labels)
    ax.set_ylim(0, 1.05)
    ax.set_ylabel("Survival rate")
    ax.set_title("Survival rate by policy / terrain / commanded speed")
    from matplotlib.patches import Patch

    ax.legend(
        handles=[
            Patch(
                color="#2878B5" if "RD05T" in policy else "#F28E2B",
                label=policy,
            )
            for policy in policies
        ]
    )
    ax.grid(axis="y", alpha=0.25)
    fig.tight_layout()
    path = output_dir / "survival_rate.png"
    fig.savefig(path, dpi=150)
    plt.close(fig)
    plot_paths.append(path.name)

    fig, ax = plt.subplots(figsize=(11, 5))
    labels = []
    means = []
    errors = []
    for item in summary:
        labels.append(
            f"{item['policy']}\n{item['terrain']} {item['command_vx_mps']:.2f}"
        )
        means.append(item["mean_abs_yaw_rate_rps"] or 0.0)
        matching = [
            trial["metrics"]["mean_abs_yaw_rate_rps"]
            for trial in results
            if trial["policy"] == item["policy"]
            and trial["terrain"] == item["terrain"]
            and trial["command_vx_mps"] == item["command_vx_mps"]
            and trial["metrics"]["mean_abs_yaw_rate_rps"] is not None
        ]
        errors.append(float(np.std(matching)) if matching else 0.0)
    ax.bar(np.arange(len(labels)), means, yerr=errors, capsize=3)
    ax.set_xticks(np.arange(len(labels)), labels, rotation=45, ha="right")
    ax.set_ylabel("Mean absolute yaw rate (rad/s)")
    ax.set_title("Yaw-rate drift by condition (mean ± SD across seeds)")
    ax.grid(axis="y", alpha=0.25)
    fig.tight_layout()
    path = output_dir / "yaw_rate.png"
    fig.savefig(path, dpi=150)
    plt.close(fig)
    plot_paths.append(path.name)
    return plot_paths


def _result_csv_row(result: dict[str, Any]) -> dict[str, Any]:
    row = {
        "run_id": result["run_id"],
        "policy": result["policy"],
        "terrain": result["terrain"],
        "command_vx_mps": result["command_vx_mps"],
        "seed": result["seed"],
        "initial_state_sha256": result["initial_state_sha256"],
        "trajectory_file": result["trajectory_file"],
    }
    row.update(result["metrics"])
    return row


def _write_reports(
    output_dir: Path,
    configuration: dict[str, Any],
    provenance: dict[str, Any],
    parity: dict[str, Any] | None,
    results: list[dict[str, Any]],
    expected_trials: int,
    speeds: list[float],
    finalizing: bool,
) -> dict[str, Any]:
    status = (
        "complete" if len(results) == expected_trials and finalizing else "in_progress"
    )
    report: dict[str, Any] = {
        "format": FORMAT,
        "version": VERSION,
        "generated_at": datetime.now(UTC).isoformat(),
        "status": status,
        "configuration": configuration,
        "provenance": provenance,
        "parity": parity,
        "expected_trials": expected_trials,
        "completed_trials": len(results),
        "summary": _aggregate(results),
        "runs": results,
    }
    fields = (
        "run_id",
        "policy",
        "terrain",
        "command_vx_mps",
        "seed",
        "initial_state_sha256",
        "trajectory_file",
        "survived",
        "failure_time_s",
        "failure_reason",
        "episode_duration_s",
        "average_body_vx_mps",
        "average_world_vx_mps",
        "velocity_tracking_error_mae_mps",
        "mean_yaw_rate_rps",
        "mean_abs_yaw_rate_rps",
        "mean_abs_roll_deg",
        "max_abs_roll_deg",
        "mean_abs_pitch_deg",
        "max_abs_pitch_deg",
        "action_saturation_fraction",
        "action_abs_max",
        "time_steps",
    )
    if results and finalizing:
        report["plots"] = _write_plots(
            output_dir,
            results,
            speeds,
            configuration["duration_s"],
            configuration["policy_dt_s"],
        )
    _atomic_json(output_dir / "report.json", report)
    _atomic_csv(
        output_dir / "results.csv", [_result_csv_row(item) for item in results], fields
    )
    _write_markdown(output_dir / "report.md", report)
    return report


def _build_parser(root: Path) -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rd05t-policy", type=Path, default=root / DEFAULT_RD05T_ONNX)
    parser.add_argument("--m6-policy", type=Path, default=root / DEFAULT_M6_ONNX)
    parser.add_argument(
        "--checkpoint", type=Path, default=root / DEFAULT_RD05T_CHECKPOINT
    )
    parser.add_argument(
        "--actuator-params", type=Path, default=root / DEFAULT_BAM_PARAMS
    )
    parser.add_argument(
        "--actuator-profile",
        choices=("xl330_m6", "rd05t_m3"),
        default="rd05t_m3",
        help="Select the original XL330 M6 model or the fitted RD05T M3 JSON model.",
    )
    parser.add_argument(
        "--single-policy",
        type=Path,
        default=None,
        help="Evaluate one fixed ONNX policy only; skips checkpoint parity comparison.",
    )
    parser.add_argument(
        "--policy-label",
        default="alpha_walking_teacher",
        help="Report label used with --single-policy.",
    )
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--speeds", type=float, nargs="+", default=[0.05, 0.15, 0.30])
    parser.add_argument(
        "--terrains", choices=("flat", "rough"), nargs="+", default=["flat", "rough"]
    )
    parser.add_argument("--seeds", type=int, nargs="+", default=[42, 43, 44])
    parser.add_argument("--duration", type=float, default=20.0)
    parser.add_argument("--parity-samples", type=int, default=128)
    parser.add_argument("--latency-samples", type=int, default=200)
    parser.add_argument("--parity-atol", type=float, default=1e-4)
    parser.add_argument("--cpu-threads", type=int, default=1)
    parser.add_argument("--checkpoint-steps", type=int, default=100)
    parser.add_argument("--resume", action="store_true")
    parser.add_argument(
        "--actuator-profile-label",
        default="RD05T expanded M3 candidate (nominal)",
        help="Profile description written to the report.",
    )
    parser.add_argument(
        "--resistance-stress-ohm",
        type=float,
        nargs="+",
        default=None,
        help=(
            "Also run isolated R stress profiles (for example 2.5 3.5 5.0 Ω). "
            "These are sensitivity stress cases, not physical confidence intervals."
        ),
    )
    return parser


def _resolve_file(path: Path, label: str) -> Path:
    resolved = path.expanduser().resolve()
    if not resolved.is_file():
        raise FileNotFoundError(f"{label} not found: {resolved}")
    return resolved


def _load_or_create_manifest(
    output_dir: Path, fingerprint: str, manifest: dict[str, Any], resume: bool
):
    path = output_dir / "manifest.json"
    if path.exists():
        if not resume:
            raise FileExistsError(
                f"Output already contains a manifest; pass --resume to continue safely: {output_dir}"
            )
        existing = _read_json(path)
        if existing.get("configuration_sha256") != fingerprint:
            raise ValueError(
                "Cannot resume: configuration or input hashes differ from the existing manifest."
            )
        return existing
    existing_files = list(output_dir.iterdir()) if output_dir.exists() else []
    if existing_files:
        raise FileExistsError(
            f"Refusing to use a non-empty unmanifested output directory: {output_dir}"
        )
    output_dir.mkdir(parents=True, exist_ok=True)
    _atomic_json(
        path, {**manifest, "configuration_sha256": fingerprint, "status": "in_progress"}
    )
    return manifest


def _scenario_key(policy: str, terrain: str, speed: float, seed: int) -> str:
    vx = f"{speed:.3f}".replace(".", "p")
    return f"{policy}__{terrain}__vx{vx}__seed{seed}"


def _make_env(
    ManagerBasedRlEnv,
    load_env_cfg,
    terrain: str,
    seed: int,
    duration: float,
    speed: float,
):
    cfg = load_env_cfg(_task_id(terrain), play=True)
    _configure_env(cfg, terrain, seed, duration, speed)
    return ManagerBasedRlEnv(cfg=cfg, device="cpu")


def _run_stress_profiles(args, root: Path, output_dir: Path, base_params: Path | None) -> None:
    if not args.resistance_stress_ohm:
        return
    nominal = _read_json(base_params)
    nominal_r = float(nominal["R"])
    values = sorted(set(args.resistance_stress_ohm))
    if any(not math.isfinite(value) or value <= 0 for value in values):
        raise ValueError(
            "Resistance stress values must be finite and greater than zero."
        )
    if any(math.isclose(value, nominal_r, abs_tol=1e-9) for value in values):
        raise ValueError(
            "The nominal R already runs in the main profile; omit it from stress values."
        )

    index: dict[str, Any] = {
        "format": f"{FORMAT}-resistance-stress",
        "version": VERSION,
        "interpretation": (
            "Sensitivity stress tests only. R comes from the previously reported "
            "2.0/2.5/3.5/5.0 ohm profile study; only R is changed here, all other "
            "fitted coefficients are fixed. These values are not physical confidence intervals."
        ),
        "nominal_R_ohm": nominal_r,
        "profiles": [],
    }
    stress_dir = output_dir / "actuator_stress"
    stress_dir.mkdir(parents=True, exist_ok=True)
    script = Path(__file__).absolute()
    for resistance in values:
        tag = f"R_{resistance:g}".replace(".", "p")
        params_path = stress_dir / f"rd05t_{tag}.json"
        profile = dict(nominal)
        profile["R"] = resistance
        _atomic_json(params_path, profile)
        profile_output = output_dir / "robustness" / tag
        command = [
            sys.executable,
            str(script),
            "--rd05t-policy",
            str(args.rd05t_policy),
            "--m6-policy",
            str(args.m6_policy),
            "--checkpoint",
            str(args.checkpoint),
            "--actuator-params",
            str(params_path),
            "--actuator-profile-label",
            f"R={resistance:g} ohm stress test (not a physical confidence interval)",
            "--output-dir",
            str(profile_output),
            "--speeds",
            *map(str, args.speeds),
            "--terrains",
            *args.terrains,
            "--seeds",
            *map(str, args.seeds),
            "--duration",
            str(args.duration),
            "--parity-samples",
            str(args.parity_samples),
            "--latency-samples",
            str(args.latency_samples),
            "--parity-atol",
            str(args.parity_atol),
            "--cpu-threads",
            str(args.cpu_threads),
            "--checkpoint-steps",
            str(args.checkpoint_steps),
        ]
        if args.resume:
            command.append("--resume")
        result = subprocess.run(command, cwd=root, check=False)
        index["profiles"].append(
            {
                "R_ohm": resistance,
                "parameters_file": str(params_path.relative_to(output_dir)),
                "parameters_sha256": _sha256(params_path),
                "output_dir": str(profile_output.relative_to(output_dir)),
                "return_code": result.returncode,
                "interpretation": "pressure test only; not a physical confidence interval",
            }
        )
        _atomic_json(output_dir / "robustness_index.json", index)
        if result.returncode != 0:
            raise RuntimeError(
                f"R={resistance:g} Ω stress run failed with exit code {result.returncode}; "
                f"completed results are preserved under {profile_output}"
            )

    lines = [
        "# RD05T actuator R sensitivity stress tests",
        "",
        (
            "These tests change only R while holding the fitted parameters fixed. "
            "They are pressure tests, not physical confidence intervals."
        ),
        "",
        "| R (Ω) | Parameter file | SHA-256 | Results |",
        "|---:|---|---|---|",
    ]
    for item in index["profiles"]:
        lines.append(
            f"| {item['R_ohm']:g} | `{item['parameters_file']}` | "
            f"`{item['parameters_sha256']}` | `{item['output_dir']}` |"
        )
    _atomic_text(output_dir / "robustness_report.md", "\n".join(lines) + "\n")


def main(argv: list[str] | None = None) -> int:
    _bootstrap_ascii_workspace()
    root = _project_root()
    parser = _build_parser(root.resolve())
    args = parser.parse_args(argv)
    if args.duration <= 0 or args.parity_samples <= 0 or args.latency_samples <= 0:
        parser.error(
            "duration and parity/latency sample counts must be greater than zero"
        )
    if args.checkpoint_steps <= 0 or args.cpu_threads <= 0:
        parser.error("checkpoint-steps and cpu-threads must be greater than zero")
    if not args.speeds or any(not math.isfinite(v) or v < 0 for v in args.speeds):
        parser.error("speeds must be finite and non-negative")
    if len(set(args.speeds)) != len(args.speeds):
        parser.error("speeds must be unique")
    if len({f"{speed:.3f}" for speed in args.speeds}) != len(args.speeds):
        parser.error(
            "speeds must be distinct to 0.001 m/s because run IDs use millesimal resolution"
        )
    if len(set(args.seeds)) != len(args.seeds):
        parser.error("seeds must be unique")
    if any(seed < 0 for seed in args.seeds):
        parser.error("seeds must be non-negative")
    if len(set(args.terrains)) != len(args.terrains):
        parser.error("terrains must be unique")
    if not math.isfinite(args.parity_atol) or args.parity_atol <= 0:
        parser.error("parity-atol must be finite and greater than zero")

    checkpoint = _resolve_file(args.checkpoint, "PyTorch checkpoint")
    output_dir = args.output_dir.expanduser().absolute()
    if output_dir.resolve() in (root.resolve(),):
        parser.error("output-dir must not be the workspace root")

    os.environ["MICRODUCK_ACTUATOR_PROFILE"] = args.actuator_profile
    if args.single_policy is not None:
        os.environ["MICRODUCK_AB_FIXED_SUPPLY"] = "1"
    else:
        os.environ.pop("MICRODUCK_AB_FIXED_SUPPLY", None)
    if args.actuator_profile == "rd05t_m3":
        actuator_params = _resolve_file(
            args.actuator_params, "RD05T BAM parameter file"
        )
        os.environ["MICRODUCK_BAM_PARAMS"] = str(actuator_params)
        actuator_descriptor = str(actuator_params)
        actuator_sha256 = _sha256(actuator_params)
    else:
        if args.resistance_stress_ohm:
            parser.error("--resistance-stress-ohm is only valid for rd05t_m3")
        actuator_params = None
        os.environ.pop("MICRODUCK_BAM_PARAMS", None)
        actuator_descriptor = "builtin:BAM motor_name=xl330 model=m6 kp_fw=200"
        actuator_sha256 = hashlib.sha256(
            actuator_descriptor.encode("utf-8")
        ).hexdigest()

    if args.single_policy is not None:
        single_policy = _resolve_file(args.single_policy, "Single ONNX policy")
        if not args.policy_label.strip():
            parser.error("--policy-label must not be empty")
        policy_inputs = {args.policy_label: single_policy}
        policy_interpretation = (
            f"The same fixed ONNX policy ({args.policy_label}) is evaluated under "
            f"the {args.actuator_profile} actuator profile. Checkpoint parity is skipped."
        )
        parity_skipped_reason = (
            "single-policy actuator A/B run; no matching PyTorch checkpoint was supplied"
        )
        parity_enabled = False
    else:
        rd05t_policy = _resolve_file(args.rd05t_policy, "RD05T policy")
        m6_policy = _resolve_file(args.m6_policy, "M6-trained reference policy")
        policy_inputs = {
            "RD05T_model_999": rd05t_policy,
            "M6_trained_actor": m6_policy,
        }
        policy_interpretation = (
            "Both actors use the selected actuator profile. M6_trained_actor is "
            "the original XL330 M6-trained policy."
        )
        parity_skipped_reason = None
        parity_enabled = True

    import torch

    torch.set_num_threads(args.cpu_threads)
    (
        torch_runtime,
        ort,
        ManagerBasedRlEnv,
        rsl_vec_env_wrapper,
        load_env_cfg,
        load_rl_cfg,
        load_runner_cls,
    ) = _load_runtime()
    del torch_runtime

    sessions = {}
    policy_metadata = {}
    for name, path in policy_inputs.items():
        session, input_name, metadata = _policy_session(ort, path)
        sessions[name] = (session, input_name)
        policy_metadata[name] = {
            **metadata,
            "path": str(path),
            "sha256": _sha256(path),
        }

    rl_cfg = load_rl_cfg(_task_id("rough"))
    runner_cls = load_runner_cls(_task_id("rough"))
    if runner_cls is None:
        raise RuntimeError(
            "The rough/backlash task does not provide its registered policy runner."
        )

    configuration = {
        "policy_interpretation": policy_interpretation,
        "policies": policy_metadata,
        "checkpoint": (
            {"path": str(checkpoint), "sha256": _sha256(checkpoint)}
            if parity_enabled
            else None
        ),
        "parity_skipped_reason": parity_skipped_reason,
        "actuator_params": {
            "path": actuator_descriptor,
            "sha256": actuator_sha256,
        },
        "actuator_profile": args.actuator_profile,
        "actuator_profile_label": args.actuator_profile_label,
        "speeds_mps": sorted(set(args.speeds)),
        "terrains": sorted(args.terrains),
        "seeds": sorted(args.seeds),
        "duration_s": args.duration,
        "terrain_task_ids": {
            terrain: _task_id(terrain) for terrain in sorted(args.terrains)
        },
        "physics_dt_s": 0.005,
        "policy_dt_s": 0.02,
        "device": "cpu",
        "onnx_execution_provider": "CPUExecutionProvider",
        "cpu_threads": args.cpu_threads,
        "terrain_seed_policy": "terrain_generator.seed = environment seed",
        "initial_conditions": (
            "fixed nominal robot pose and zero velocity; same terrain seed and reset "
            "seed for paired policies; initial robot/actor-observation SHA-256 is checked"
        ),
        "domain_randomization": (
            "task randomization events, interval pushes, and actor observation "
            "corruption and curricula are disabled for the deterministic baseline; "
            "BAM actuator voltage and sag retain the task's configured ranges"
        ),
        "action_saturation_definition": "fraction of raw actor action elements with abs(action) >= 1.0",
        "parity_atol": args.parity_atol,
        "parity_samples": args.parity_samples,
        "latency_samples": args.latency_samples,
    }
    provenance = {
        "git": _git_provenance(root),
        "evaluator_sha256": _sha256(Path(__file__).absolute()),
        "task_source_sha256": {
            relative: _sha256(root / relative)
            for relative in (
                "src/mjlab_microduck/tasks/microduck_velocity_env_cfg.py",
                "src/mjlab_microduck/tasks/backlash.py",
                "src/mjlab_microduck/actuator/friction_dr_bam.py",
                "src/mjlab_microduck/robot/microduck_constants.py",
            )
        },
        "versions": {
            "python": sys.version.split()[0],
            "torch": torch.__version__,
            "mujoco": __import__("mujoco").__version__,
            "onnxruntime": ort.__version__,
        },
    }
    fingerprint = hashlib.sha256(
        _canonical_json(
            {
                "configuration": configuration,
                "evaluator_sha256": provenance["evaluator_sha256"],
                "task_source_sha256": provenance["task_source_sha256"],
                "git_commit": provenance["git"]["commit"],
            }
        ).encode("utf-8")
    ).hexdigest()
    manifest = {
        "format": FORMAT,
        "version": VERSION,
        "created_at": datetime.now(UTC).isoformat(),
        "configuration_sha256": fingerprint,
        "configuration": configuration,
        "provenance": provenance,
        "status": "in_progress",
    }
    _load_or_create_manifest(output_dir, fingerprint, manifest, args.resume)

    results_dir = output_dir / "runs"
    trajectories_dir = output_dir / "trajectories"
    results_dir.mkdir(parents=True, exist_ok=True)
    trajectories_dir.mkdir(parents=True, exist_ok=True)
    expected = (
        len(policy_inputs) * len(args.terrains) * len(args.speeds) * len(args.seeds)
    )
    completed: dict[str, dict[str, Any]] = {}
    for policy in policy_inputs:
        for terrain in args.terrains:
            for speed in args.speeds:
                for seed in args.seeds:
                    run_id = _scenario_key(policy, terrain, speed, seed)
                    result_path = results_dir / f"{run_id}.json"
                    if result_path.exists():
                        if not args.resume:
                            raise FileExistsError(
                                f"Completed run exists; pass --resume: {result_path}"
                            )
                        stored = _read_json(result_path)
                        if stored.get("configuration_sha256") != fingerprint:
                            raise ValueError(
                                f"Stale or mismatched completed run: {result_path}"
                            )
                        if (
                            stored.get("trajectory_file") is None
                            or not (output_dir / stored["trajectory_file"]).is_file()
                        ):
                            raise ValueError(
                                f"Completed run is missing its trajectory: {result_path}"
                            )
                        completed[run_id] = stored

    ordered_results = list(completed.values())
    parity: dict[str, Any] | None = None
    previous_report_path = output_dir / "report.json"
    if args.resume and previous_report_path.exists():
        previous_report = _read_json(previous_report_path)
        if previous_report.get("configuration") == configuration:
            parity = previous_report.get("parity")
    paired_states: dict[tuple[str, float, int], str] = {}
    for item in ordered_results:
        key = (item["terrain"], item["command_vx_mps"], item["seed"])
        previous = paired_states.setdefault(key, item["initial_state_sha256"])
        if previous != item["initial_state_sha256"]:
            raise ValueError(f"Stored paired initial states disagree for {key}")
    _write_reports(
        output_dir,
        configuration,
        provenance,
        parity,
        ordered_results,
        expected,
        args.speeds,
        finalizing=False,
    )

    parity_done = (not parity_enabled) or bool(parity and parity.get("passed") is True)
    envs = []
    try:
        for terrain in args.terrains:
            for seed in args.seeds:
                needed = [
                    (policy, speed)
                    for policy in policy_inputs
                    for speed in args.speeds
                    if _scenario_key(policy, terrain, speed, seed) not in completed
                ]
                if not needed:
                    continue
                env = _make_env(
                    ManagerBasedRlEnv,
                    load_env_cfg,
                    terrain,
                    seed,
                    args.duration,
                    args.speeds[0],
                )
                envs.append(env)
                if not parity_done:
                    sample_obs = _collect_parity_observations(
                        env,
                        *sessions["RD05T_model_999"],
                        seed,
                        args.parity_samples,
                    )
                    parity = _compare_torch_onnx(
                        env,
                        rsl_vec_env_wrapper,
                        runner_cls,
                        rl_cfg,
                        checkpoint,
                        *sessions["RD05T_model_999"],
                        sample_obs,
                        args.latency_samples,
                        args.parity_atol,
                    )
                    parity_done = True
                    _write_reports(
                        output_dir,
                        configuration,
                        provenance,
                        parity,
                        ordered_results,
                        expected,
                        args.speeds,
                        finalizing=False,
                    )

                for speed in args.speeds:
                    for policy in policy_inputs:
                        run_id = _scenario_key(policy, terrain, speed, seed)
                        if run_id in completed:
                            continue
                        expected_state = paired_states.get((terrain, speed, seed))
                        partial_path = trajectories_dir / f"{run_id}.partial.csv"
                        try:
                            result, rows = _run_rollout(
                                env,
                                *sessions[policy],
                                policy,
                                terrain,
                                speed,
                                seed,
                                args.duration,
                                rl_cfg.clip_actions,
                                expected_state,
                                args.checkpoint_steps,
                                partial_path,
                            )
                            if expected_state is None:
                                paired_states[(terrain, speed, seed)] = result[
                                    "initial_state_sha256"
                                ]
                            trajectory_path = trajectories_dir / f"{run_id}.csv"
                            _atomic_csv(trajectory_path, rows, TRAJECTORY_FIELDS)
                            result["run_id"] = run_id
                            result["trajectory_file"] = str(
                                trajectory_path.relative_to(output_dir)
                            )
                            result["configuration_sha256"] = fingerprint
                            result_path = results_dir / f"{run_id}.json"
                            _atomic_json(result_path, result)
                            completed[run_id] = result
                            ordered_results = sorted(
                                completed.values(),
                                key=lambda item: (
                                    item["terrain"],
                                    item["seed"],
                                    item["command_vx_mps"],
                                    item["policy"],
                                ),
                            )
                            if partial_path.exists():
                                partial_path.unlink()
                            _write_reports(
                                output_dir,
                                configuration,
                                provenance,
                                parity,
                                ordered_results,
                                expected,
                                args.speeds,
                                finalizing=False,
                            )
                            print(
                                f"[{len(completed)}/{expected}] {policy} {terrain} "
                                f"vx={speed:.2f} seed={seed}: "
                                f"survived={result['metrics']['survived']} "
                                f"duration={result['metrics']['episode_duration_s']:.2f}s "
                                f"vx_mean={result['metrics']['average_body_vx_mps']}"
                            )
                        except Exception:
                            if partial_path.exists():
                                print(
                                    f"Incomplete rollout checkpoint preserved: {partial_path}"
                                )
                            raise
    finally:
        for env in envs:
            env.close()

    if parity_enabled and not parity_done:
        parity_env = _make_env(
            ManagerBasedRlEnv,
            load_env_cfg,
            args.terrains[0],
            args.seeds[0],
            args.duration,
            args.speeds[0],
        )
        try:
            sample_obs = _collect_parity_observations(
                parity_env,
                *sessions["RD05T_model_999"],
                args.seeds[0],
                args.parity_samples,
            )
            parity = _compare_torch_onnx(
                parity_env,
                rsl_vec_env_wrapper,
                runner_cls,
                rl_cfg,
                checkpoint,
                *sessions["RD05T_model_999"],
                sample_obs,
                args.latency_samples,
                args.parity_atol,
            )
        finally:
            parity_env.close()

    final_report = _write_reports(
        output_dir,
        configuration,
        provenance,
        parity,
        ordered_results,
        expected,
        args.speeds,
        finalizing=True,
    )
    if len(ordered_results) == expected:
        _atomic_json(
            output_dir / "manifest.json",
            {**manifest, "status": "complete", "configuration_sha256": fingerprint},
        )
    print(
        f"Report: {output_dir / 'report.md'} "
        f"({final_report['completed_trials']}/{expected} completed)"
    )
    _run_stress_profiles(args, root, output_dir, actuator_params)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
