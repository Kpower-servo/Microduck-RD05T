"""Compare standing-start rolls and BAM motor-current estimates for exported policies."""

import argparse
from pathlib import Path

import mujoco as mj
import numpy as np
import onnxruntime as ort

from infer_policy import DEFAULT_POSE, MICRODUCK_XML, load_bam_model, load_mujoco_with_bam


def evaluate(policy, starts, voltage):
    opts = ort.SessionOptions()
    opts.intra_op_num_threads = 1
    net = ort.InferenceSession(str(policy), sess_options=opts, providers=["CPUExecutionProvider"])
    motor = load_bam_model(200, voltage, None)
    model, data, controller, names = load_mujoco_with_bam(MICRODUCK_XML, motor, 0.005, 0.1, 6.0)
    joints = [model.joint(name).id for name in names]
    qpos = model.jnt_qposadr[joints]
    qvel = model.jnt_dofadr[joints]
    floor = model.geom("floor").id
    feet = {model.geom(name + "_foot_collision").id for name in ("left", "right")}
    head = model.body("jaw_soft").id
    trunk = model.body("trunk_base").id
    results = []
    for start in starts:
        mj.mj_resetData(model, data)
        data.qpos[qpos] = DEFAULT_POSE + start
        data.qpos[2] = 0.118
        mj.mj_forward(model, data)
        controller.reset(data.qpos)
        previous = np.zeros(len(joints))
        velocity = data.qvel[qvel].copy()
        rotation = frontier = 0.0
        head_pivot = False
        stable_ticks = 0
        peak_sum = peak_motor = peak_step = peak_offset = peak_speed = 0.0
        # Settle for 0.5 s, then trigger one 5 s episode at 50 Hz.
        for tick in range(-25, 250):
            orientation = data.xmat[trunk].reshape(3, 3)
            if tick >= 0:
                obs = np.r_[data.sensor("imu_ang_vel").data, -orientation[2],
                            data.qpos[qpos] - DEFAULT_POSE, velocity, previous, np.zeros(13)]
                goal = net.run(None, {"obs": obs.astype("float32")[None]})[0][0]
                peak_step = max(peak_step, np.max(np.abs(goal - previous)))
                peak_offset = max(peak_offset, np.max(np.abs(goal)))
                previous = goal
            velocity = data.qvel[qvel].copy()
            controller.q_target[:] = DEFAULT_POSE + previous
            for _ in range(4):
                controller.update()
                mj.mj_step(model, data)
                if tick < 0:
                    continue
                # BAM DC motor equation, winding current before drivetrain friction.
                current = np.abs(data.ctrl[controller.act_indexes]) / motor.kt.value
                peak_motor = max(peak_motor, current.max())
                peak_sum = max(peak_sum, current.sum())
                peak_speed = max(peak_speed, np.abs(data.qvel[qvel]).max())
                contacts = {g for contact in data.contact if floor in contact.geom
                            for g in contact.geom if g != floor}
                orientation = data.xmat[trunk].reshape(3, 3)
                flat = np.clip((0.866 - abs(orientation[2, 1])) / 0.366, 0.0, 1.0)
                if contacts:
                    rotation += data.qvel[4] * model.opt.timestep * flat**2 * (3 - 2 * flat)
                frontier = max(rotation, frontier)
                top_z = data.xmat[head].reshape(3, 3)[2] @ [0.882, 0.0, 0.471]
                if np.deg2rad(20) < rotation < np.deg2rad(170) and top_z < -0.3:
                    head_pivot |= any(model.geom_bodyid[g] == head for g in contacts)
                standing = (feet <= contacts and orientation[2, 2] > np.cos(np.deg2rad(15))
                            and data.xpos[trunk, 2] >= 0.10)
                stable_ticks = stable_ticks + 1 if standing else 0
        completed = head_pivot and frontier >= np.deg2rad(330) and stable_ticks >= 50
        results.append((completed, peak_sum, peak_motor, peak_offset, peak_step, peak_speed))
    stats = np.asarray(results)
    print(f"{policy} ({voltage:g} V): standing rolls {int(sum(stats[:, 0]))}/{len(starts)}, "
          f"mean per-roll peak sum(abs(I)) {stats[:, 1].mean():.2f} A, "
          f"mean per-roll peak single motor {stats[:, 2].mean():.2f} A, "
          f"max target offset {stats[:, 3].max():.3f} rad, max step {stats[:, 4].max():.3f} rad, "
          f"mean per-roll peak measured speed {stats[:, 5].mean():.2f} rad/s",
          flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("policies", type=Path, nargs="+")
    parser.add_argument("--seed", type=int, default=42)
    parser.add_argument("--trials", type=int, default=20)
    parser.add_argument("--voltage", type=float, default=7.4)
    args = parser.parse_args()
    if args.trials < 1:
        parser.error("--trials must be positive")
    starts = np.random.default_rng(args.seed).uniform(-0.03, 0.03, (args.trials, 14))
    for policy in args.policies:
        evaluate(policy, starts, args.voltage)
