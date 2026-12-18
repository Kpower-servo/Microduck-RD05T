#!/usr/bin/env python3
"""Evaluate a frozen policy against one fixed BAM model.

This is an inference rollout, not PPO training: after loading the actor it only
calls the deterministic policy and steps the environment. No optimizer,
return computation, storage update, or observation-normalizer update runs.
"""

from __future__ import annotations

import argparse
import json
import math
import os
from collections import deque
from dataclasses import asdict
from pathlib import Path

import torch


def _scalar(value) -> float:
    if isinstance(value, torch.Tensor):
        return float(value.detach().mean().item())
    return float(value)


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--bam-json", required=True)
    parser.add_argument("--checkpoint", required=True)
    parser.add_argument("--output", required=True)
    parser.add_argument("--num-envs", type=int, default=1024)
    parser.add_argument("--iterations", type=int, default=15)
    parser.add_argument("--steps-per-iteration", type=int, default=24)
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--device", default="cuda:0")
    parser.add_argument("--stand-tilt-deg", type=float, default=10.0)
    parser.add_argument("--stand-min-height-m", type=float, default=0.09)
    parser.add_argument("--stand-max-lin-vel-ms", type=float, default=0.15)
    parser.add_argument("--stand-max-ang-vel-rads", type=float, default=1.0)
    parser.add_argument("--unstable-tilt-deg", type=float, default=20.0)
    args = parser.parse_args()

    os.environ["MICRODUCK_BAM_JSON"] = str(Path(args.bam_json).resolve())
    os.environ["MICRODUCK_DISABLE_DR"] = "1"

    from mjlab.envs import ManagerBasedRlEnv
    from mjlab.rl import RslRlVecEnvWrapper
    from mjlab_microduck.tasks import MicroduckOnPolicyRunner
    from mjlab_microduck.tasks.microduck_velocity_env_cfg import (
        MicroduckRlCfg,
        make_microduck_velocity_env_cfg,
    )

    env_cfg = make_microduck_velocity_env_cfg()
    env_cfg.scene.num_envs = args.num_envs
    env_cfg.seed = args.seed
    env = ManagerBasedRlEnv(cfg=env_cfg, device=args.device)
    wrapped = RslRlVecEnvWrapper(env, clip_actions=MicroduckRlCfg.clip_actions)

    runner = MicroduckOnPolicyRunner(
        wrapped, asdict(MicroduckRlCfg), log_dir=None, device=args.device
    )
    runner.load(
        args.checkpoint,
        load_cfg={"actor": True},
        strict=True,
        map_location=args.device,
    )
    # The checkpoint restore above updates common_step_counter. Reset once more
    # so the final-stage curricula are applied before collecting metrics.
    obs, _ = wrapped.reset()
    policy = runner.get_inference_policy(device=args.device)

    device = torch.device(args.device)
    num_envs = args.num_envs
    dt = float(wrapped.unwrapped.step_dt)
    robot = wrapped.unwrapped.scene["robot"]
    stable_deg = math.radians(args.stand_tilt_deg)
    unstable_deg = math.radians(args.unstable_tilt_deg)

    cur_return = torch.zeros(num_envs, device=device)
    cur_length = torch.zeros(num_envs, device=device)
    cur_stable_steps = torch.zeros(num_envs, device=device)
    cur_stable_streak = torch.zeros(num_envs, device=device)
    cur_longest_stable_streak = torch.zeros(num_envs, device=device)
    first_unstable_step = torch.full(
        (num_envs,), float("inf"), device=device, dtype=torch.float32
    )
    return_buffer: deque[float] = deque(maxlen=100)
    length_buffer: deque[float] = deque(maxlen=100)
    stable_time_buffer: deque[float] = deque(maxlen=100)
    first_unstable_buffer: deque[float] = deque(maxlen=100)
    longest_streak_buffer: deque[float] = deque(maxlen=100)
    rows = []

    with torch.inference_mode():
        for iteration in range(args.iterations):
            step_rewards = []
            step_logs = []
            window_stable_steps = 0.0
            for _ in range(args.steps_per_iteration):
                gravity = robot.data.projected_gravity_b
                tilt = torch.acos((-gravity[:, 2]).clamp(-1.0, 1.0))
                root_height = robot.data.root_link_pos_w[:, 2]
                lin_speed = torch.linalg.vector_norm(
                    robot.data.root_link_lin_vel_w[:, :2], dim=1
                )
                ang_speed = torch.linalg.vector_norm(
                    robot.data.root_link_ang_vel_w, dim=1
                )
                stable = (
                    (tilt < stable_deg)
                    & (root_height > args.stand_min_height_m)
                    & (lin_speed < args.stand_max_lin_vel_ms)
                    & (ang_speed < args.stand_max_ang_vel_rads)
                )
                unstable = (tilt > unstable_deg) | (
                    root_height < args.stand_min_height_m
                )
                first_unstable_step[
                    unstable & torch.isinf(first_unstable_step)
                ] = cur_length[unstable & torch.isinf(first_unstable_step)]

                cur_stable_steps += stable.float()
                cur_stable_streak = torch.where(
                    stable, cur_stable_streak + 1.0, torch.zeros_like(cur_stable_streak)
                )
                cur_longest_stable_streak = torch.maximum(
                    cur_longest_stable_streak, cur_stable_streak
                )
                window_stable_steps += float(stable.sum().item())

                actions = policy(obs)
                obs, rewards, dones, extras = wrapped.step(actions)
                step_rewards.append(float(rewards.mean().item()))
                cur_return += rewards
                cur_length += 1
                done_ids = (dones > 0).nonzero(as_tuple=False).squeeze(-1)
                if done_ids.numel():
                    return_buffer.extend(cur_return[done_ids].cpu().tolist())
                    length_buffer.extend(cur_length[done_ids].cpu().tolist())
                    stable_time_buffer.extend(
                        (cur_stable_steps[done_ids] * dt).cpu().tolist()
                    )
                    first_unstable_buffer.extend(
                        (
                            torch.where(
                                torch.isfinite(first_unstable_step[done_ids]),
                                first_unstable_step[done_ids],
                                cur_length[done_ids],
                            )
                            * dt
                        )
                        .cpu()
                        .tolist()
                    )
                    longest_streak_buffer.extend(
                        (cur_longest_stable_streak[done_ids] * dt).cpu().tolist()
                    )
                    cur_return[done_ids] = 0.0
                    cur_length[done_ids] = 0.0
                    cur_stable_steps[done_ids] = 0.0
                    cur_stable_streak[done_ids] = 0.0
                    cur_longest_stable_streak[done_ids] = 0.0
                    first_unstable_step[done_ids] = float("inf")
                if "log" in extras and extras["log"]:
                    step_logs.append(extras["log"])

            metrics = {}
            for log in step_logs:
                for key, value in log.items():
                    metrics.setdefault(key, []).append(_scalar(value))
            row = {
                "iteration": iteration,
                "mean_step_reward": sum(step_rewards) / len(step_rewards),
                "current_stable_stand_time_mean_s": float(
                    (cur_stable_steps * dt).mean().item()
                ),
                "current_longest_stable_streak_mean_s": float(
                    (cur_longest_stable_streak * dt).mean().item()
                ),
                "current_stable_stand_fraction": float(
                    (
                        cur_stable_steps / cur_length.clamp_min(1.0)
                    ).mean().item()
                ),
                "window_stable_stand_time_s": (
                    window_stable_steps * dt / args.num_envs
                ),
                "window_stable_stand_fraction": (
                    window_stable_steps
                    / (args.num_envs * args.steps_per_iteration)
                ),
            }
            if return_buffer:
                row["mean_episode_return"] = sum(return_buffer) / len(return_buffer)
                row["mean_episode_length"] = sum(length_buffer) / len(length_buffer)
                row["reward_per_step"] = (
                    row["mean_episode_return"] / row["mean_episode_length"]
                )
                row["episode_stable_stand_time_s"] = (
                    sum(stable_time_buffer) / len(stable_time_buffer)
                )
                row["episode_time_to_first_unstable_s"] = (
                    sum(first_unstable_buffer) / len(first_unstable_buffer)
                )
                row["episode_longest_stable_streak_s"] = (
                    sum(longest_streak_buffer) / len(longest_streak_buffer)
                )
            elapsed_s = (iteration + 1) * args.steps_per_iteration * dt
            horizon_unstable_time = torch.minimum(
                first_unstable_step * dt,
                torch.full_like(first_unstable_step, elapsed_s),
            )
            row["horizon_time_to_first_unstable_mean_s"] = float(
                horizon_unstable_time.mean().item()
            )
            row.update({key: sum(values) / len(values) for key, values in metrics.items()})
            rows.append(row)
            print(
                f"[eval] iter={iteration + 1}/{args.iterations} "
                f"step_reward={row['mean_step_reward']:.6f} "
                f"episode_return={row.get('mean_episode_return', float('nan')):.4f} "
                f"episode_length={row.get('mean_episode_length', float('nan')):.2f} "
                f"stable_stand={row.get('episode_stable_stand_time_s', float('nan')):.3f}s "
                f"current_stable={row['current_stable_stand_time_mean_s']:.3f}s "
                f"first_unstable={row['horizon_time_to_first_unstable_mean_s']:.3f}s",
                flush=True,
            )

    output = {
        "bam_json": str(Path(args.bam_json).resolve()),
        "checkpoint": str(Path(args.checkpoint).resolve()),
        "num_envs": args.num_envs,
        "iterations": args.iterations,
        "steps_per_iteration": args.steps_per_iteration,
        "seed": args.seed,
        "stand_criteria": {
            "tilt_below_deg": args.stand_tilt_deg,
            "height_above_m": args.stand_min_height_m,
            "linear_speed_below_ms": args.stand_max_lin_vel_ms,
            "angular_speed_below_rads": args.stand_max_ang_vel_rads,
            "unstable_tilt_above_deg": args.unstable_tilt_deg,
        },
        "rows": rows,
    }
    output_path = Path(args.output)
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text(json.dumps(output, indent=2) + "\n")
    wrapped.close()


if __name__ == "__main__":
    main()
