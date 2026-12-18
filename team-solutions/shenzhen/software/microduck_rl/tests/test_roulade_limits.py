import torch
from tensordict import TensorDict
from mjlab.tasks.registry import load_env_cfg

from mjlab_microduck.tasks.roulade_actions import (
    LimitedJointPositionActionCfg, LimitedRouladeActor, limit_roulade_action,
)


def test_limited_train_and_play_observe_applied_offsets():
    for play in (False, True):
        cfg = load_env_cfg("Mjlab-Roulade-Limited-Flat-MicroDuck", play=play)
        assert isinstance(cfg.actions["joint_pos"], LimitedJointPositionActionCfg)
        for group in ("actor", "critic"):
            assert cfg.observations[group].terms["actions"].params == {"action_name": "joint_pos"}
        base = load_env_cfg("Mjlab-Roulade-Flat-MicroDuck", play=play)
        assert not isinstance(base.actions["joint_pos"], LimitedJointPositionActionCfg)


def test_limited_export_uses_unnormalized_previous_target():
    torch.manual_seed(42)
    obs = torch.randn(4, 61)
    batch = TensorDict({"actor": obs}, batch_size=[4])
    actor = LimitedRouladeActor(batch, {"actor": ["actor"]}, "actor", 14,
                                hidden_dims=(8,), obs_normalization=True)
    actor.update_normalization(batch)
    actor.eval()
    previous = obs[:, 34:48].clamp(-1.4, 1.4)
    limited = actor.as_onnx(False)(obs)
    torch.testing.assert_close(limited, limit_roulade_action(actor(batch), previous))
    assert limited.abs().max() <= 1.400001
    assert (limited - previous).abs().max() <= 0.140001


def test_reversal_and_handover_respect_envelope():
    previous = torch.full((2, 14), 5.0)  # inherited from an unrestricted gait
    requested = torch.full_like(previous, -20.0)
    for _ in range(24):
        target = limit_roulade_action(requested, previous)
        assert target.abs().max() <= 1.400001
        assert (target - previous.clamp(-1.4, 1.4)).abs().max() <= 0.140001
        previous = target
    torch.testing.assert_close(target, torch.full_like(target, -1.4))
