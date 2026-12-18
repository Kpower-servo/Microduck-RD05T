"""Cfg invariants for the commanded crouch ↔ stand task."""

import mujoco

import mjlab_microduck.tasks  # noqa: F401  (registers tasks)
from mjlab_microduck.robot.microduck_constants import (
    MICRODUCK_BACKLASH_ROBOT_CFG,
    MICRODUCK_STANDUP_ROBOT_CFG,
    get_standup_spec,
)
from mjlab_microduck.tasks import _BACKLASH_TASKS
from mjlab_microduck.tasks import mdp as microduck_mdp
from mjlab_microduck.tasks import microduck_crouch_env_cfg as crouch


def test_crouch_command_reuses_the_tested_two_state_command():
    assert microduck_mdp.CrouchCommandCfg is microduck_mdp.SitStandCommandCfg


def test_crouch_cfg_contract():
    cfg = crouch.make_microduck_crouch_env_cfg()

    assert isinstance(cfg.commands["twist"], microduck_mdp.CrouchCommandCfg)
    assert crouch.CROUCH_Z < crouch.STAND_Z

    # Head control stays active; the crouch keyframe only defines leg joints.
    head_ranges = cfg.commands["head_pose"].ranges
    assert any(lo != hi for lo, hi in head_ranges)
    assert set(crouch.CROUCH_TARGET_OVERRIDES).isdisjoint(crouch._NECK_JOINTS)

    # A crouch must stay on planted, flat feet.
    assert cfg.rewards["feet_grounded"].weight > 0
    assert cfg.rewards["feet_flat"].weight < 0
    assert cfg.rewards["head_impact"].weight < 0

    reset = cfg.events["set_ground_state"].params
    assert reset["sitting_joint_overrides"] is crouch.CROUCH_TARGET_OVERRIDES


def test_crouch_backlash_variant_mirrors_base_robot():
    row = next(r for r in _BACKLASH_TASKS if r[0] == "Mjlab-Crouch-Flat-Backlash-MicroDuck")
    assert row[4] is MICRODUCK_BACKLASH_ROBOT_CFG
    cfg = crouch.make_microduck_crouch_env_cfg()
    assert cfg.scene.entities["robot"] is MICRODUCK_STANDUP_ROBOT_CFG


def test_crouch_targets_are_sim_reachable():
    model = get_standup_spec().compile()
    for servo_idx, target in crouch.CROUCH_TARGET_OVERRIDES.items():
        joint_id = int(model.actuator_trnid[servo_idx, 0])
        lo, hi = model.jnt_range[joint_id]
        assert lo <= target <= hi, (servo_idx, target, lo, hi)
