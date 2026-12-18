"""StandUp final-phase head-ground support penalty."""

import math
from types import SimpleNamespace

import pytest
import torch

from mjlab.managers.scene_entity_config import SceneEntityCfg
from mjlab_microduck.tasks import mdp as microduck_mdp
from mjlab_microduck.tasks.microduck_standup_env_cfg import (
    make_microduck_standup_env_cfg,
)


class _Sensor:
    def __init__(self, force, found=None):
        self.data = SimpleNamespace(force=force, found=found)


class _Scene:
    def __init__(self, force, z, quat, feet_found):
        self.sensors = {
            "head_ground_contact": _Sensor(
                force,
                torch.ones((force.shape[0], 1), dtype=torch.bool),
            )
        }
        self.sensors["feet_ground_contact"] = _Sensor(
            torch.zeros((force.shape[0], 2, 3)),
            feet_found,
        )
        self.terrain = SimpleNamespace(env_origins=torch.zeros((force.shape[0], 3)))
        self._asset = SimpleNamespace(
            data=SimpleNamespace(
                root_link_pos_w=torch.stack(
                    [torch.zeros_like(z), torch.zeros_like(z), z], dim=1
                ),
                root_link_quat_w=quat,
            )
        )

    def __getitem__(self, name):
        assert name == "robot"
        return self._asset


def _penalty(force, z, quat, feet_found, **kwargs):
    env = SimpleNamespace(
        scene=_Scene(force, torch.tensor(z), torch.tensor(quat), feet_found),
        num_envs=len(z),
        device=torch.device("cpu"),
        step_dt=0.02,
    )
    return microduck_mdp.upright_head_support_penalty(
        env,
        "head_ground_contact",
        asset_cfg=SceneEntityCfg("robot"),
        **kwargs,
    )


def test_head_support_with_both_feet_is_penalized_at_any_height():
    upright = [1.0, 0.0, 0.0, 0.0]
    force = torch.tensor(
        [
            [[5.0, 0.0, 0.0]],
            [[5.0, 0.0, 0.0]],
            [[5.0, 0.0, 0.0]],
        ]
    )
    out = _penalty(
        force,
        [0.095, 0.095, 0.095],
        [upright, upright, upright],
        torch.tensor([[4, 4], [4, 0], [0, 0]]),
        min_support_duration_s=0.0,
    )

    assert out[0] > 1.0  # crouched head tripod with both feet
    assert out[1] == 0.0  # one foot still in air: recovery contact
    assert out[2] == 0.0  # no body support


def test_standup_cfg_wires_late_head_support_recipe():
    cfg = make_microduck_standup_env_cfg()
    sensor_names = {sensor.name for sensor in cfg.scene.sensors}
    assert {"feet_ground_contact", "head_ground_contact"} <= sensor_names

    term = cfg.rewards["upright_head_support"]
    assert term.weight == 0.0
    assert term.params["threshold"] == pytest.approx(0.5)
    assert term.params["feet_sensor_name"] == "feet_ground_contact"
    assert term.params["contact_cost"] == pytest.approx(1.0)
    assert term.params["force_cost"] == pytest.approx(0.25)
    assert term.params["min_support_duration_s"] == pytest.approx(0.25)
    assert "gate_height_low" not in term.params

    stages = cfg.curriculum["upright_head_support_weight"].params["weight_stages"]
    assert stages[0]["weight"] == 0.0
    assert stages[-1]["weight"] == -5.0

    bonus = cfg.rewards["head_free_standing"]
    assert bonus.weight == pytest.approx(2.0)
    assert bonus.params["head_sensor_name"] == "head_ground_contact"
    assert bonus.params["require_both_feet"] is True

    body_tracking = cfg.rewards["body_pose_tracking"]
    assert body_tracking.params["head_sensor_name"] == "head_ground_contact"

    nan_sensors = cfg.terminations["nan_state"].params["sensor_names"]
    assert "head_ground_contact" in nan_sensors
