"""Roulade joint-target limits, shared by the environment and the exported actor."""

from dataclasses import dataclass

import torch
from mjlab.envs.mdp.actions import JointPositionAction, JointPositionActionCfg
from rsl_rl.models.mlp_model import MLPModel, _OnnxMLPModel


# HOME-relative offsets in radians, at the robot's 50 Hz policy rate.
MAX_OFFSET_RAD = 1.4
MAX_RATE_RAD_S = 7.0
POLICY_PERIOD_S = 0.02


def limit_roulade_action(request: torch.Tensor, previous: torch.Tensor) -> torch.Tensor:
    # On policy handover the preceding network may have produced an out-of-range
    # offset. Project that initial reference into the amplitude envelope first.
    previous = previous.clamp(-MAX_OFFSET_RAD, MAX_OFFSET_RAD)
    target = request.clamp(-MAX_OFFSET_RAD, MAX_OFFSET_RAD)
    step = MAX_RATE_RAD_S * POLICY_PERIOD_S
    return previous + (target - previous).clamp(-step, step)


class LimitedJointPositionAction(JointPositionAction):
    def process_actions(self, actions: torch.Tensor) -> None:
        # The parent stores this limited offset in raw_action, applies HOME and
        # encoder calibration, and clears the offset for just the environments reset.
        super().process_actions(limit_roulade_action(actions, self.raw_action))


@dataclass(kw_only=True)
class LimitedJointPositionActionCfg(JointPositionActionCfg):
    def build(self, env) -> LimitedJointPositionAction:
        if abs(env.step_dt - POLICY_PERIOD_S) > 1e-8 or self.scale != 1.0:
            raise ValueError("Limited roulade requires a 50 Hz policy and unit action scale")
        return LimitedJointPositionAction(self, env)


class LimitedRouladeActor(MLPModel):
    def as_onnx(self, verbose: bool) -> torch.nn.Module:
        return LimitedRouladeOnnx(self, verbose)


class LimitedRouladeOnnx(_OnnxMLPModel):
    def forward(self, obs: torch.Tensor) -> torch.Tensor:
        # Use the original observation, before the actor's normalizer. robotd
        # feeds the previous ONNX output back in slots 34..47.
        return limit_roulade_action(super().forward(obs), obs[..., 34:48])
