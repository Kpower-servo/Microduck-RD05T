import importlib.util
import unittest
from pathlib import Path

SCRIPT = Path(__file__).absolute().parents[1] / "scripts" / "rd05t_policy_eval.py"
SPEC = importlib.util.spec_from_file_location("rd05t_policy_eval", SCRIPT)
assert SPEC is not None and SPEC.loader is not None
EVALUATOR = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(EVALUATOR)


class PolicyEvaluatorTests(unittest.TestCase):
    def test_quaternion_to_roll_pitch_uses_wxyz_order(self):
        self.assertEqual(EVALUATOR._quat_roll_pitch_deg((1, 0, 0, 0)), (0.0, 0.0))

        roll, pitch = EVALUATOR._quat_roll_pitch_deg((0.9238795325, 0.3826834324, 0, 0))
        self.assertAlmostEqual(roll, 45.0)
        self.assertAlmostEqual(pitch, 0.0)

    def test_scenario_key_is_stable_and_disambiguates_conditions(self):
        self.assertEqual(
            EVALUATOR._scenario_key("RD05T_model_999", "rough", 0.15, 42),
            "RD05T_model_999__rough__vx0p150__seed42",
        )

    def test_aggregate_reports_survival_and_run_metric_means(self):
        results = [
            {
                "policy": "RD05T_model_999",
                "terrain": "flat",
                "command_vx_mps": 0.15,
                "metrics": {
                    "survived": True,
                    "average_body_vx_mps": 0.1,
                    "average_world_vx_mps": 0.11,
                    "velocity_tracking_error_mae_mps": 0.05,
                    "mean_yaw_rate_rps": 0.01,
                    "mean_abs_yaw_rate_rps": 0.02,
                    "mean_abs_roll_deg": 1.0,
                    "max_abs_roll_deg": 3.0,
                    "mean_abs_pitch_deg": 2.0,
                    "max_abs_pitch_deg": 4.0,
                    "action_saturation_fraction": 0.0,
                    "episode_duration_s": 20.0,
                },
            },
            {
                "policy": "RD05T_model_999",
                "terrain": "flat",
                "command_vx_mps": 0.15,
                "metrics": {
                    "survived": False,
                    "average_body_vx_mps": 0.08,
                    "average_world_vx_mps": 0.09,
                    "velocity_tracking_error_mae_mps": 0.07,
                    "mean_yaw_rate_rps": 0.03,
                    "mean_abs_yaw_rate_rps": 0.04,
                    "mean_abs_roll_deg": 2.0,
                    "max_abs_roll_deg": 6.0,
                    "mean_abs_pitch_deg": 3.0,
                    "max_abs_pitch_deg": 8.0,
                    "action_saturation_fraction": 0.1,
                    "episode_duration_s": 10.0,
                },
            },
        ]

        summary = EVALUATOR._aggregate(results)

        self.assertEqual(len(summary), 1)
        self.assertEqual(summary[0]["survived_count"], 1)
        self.assertAlmostEqual(summary[0]["survival_rate"], 0.5)
        self.assertAlmostEqual(summary[0]["average_body_vx_mps"], 0.09)
        self.assertAlmostEqual(summary[0]["episode_duration_s"], 15.0)

    def test_manifest_resume_requires_same_config_and_preserves_manifest(self):
        from tempfile import TemporaryDirectory

        with TemporaryDirectory() as temp_dir:
            output = Path(temp_dir) / "run"
            first = {"configuration": {"seed": 42}, "configuration_sha256": "same"}
            EVALUATOR._load_or_create_manifest(output, "same", first, resume=False)
            original = (output / "manifest.json").read_text(encoding="utf-8")

            EVALUATOR._load_or_create_manifest(output, "same", first, resume=True)
            self.assertEqual(
                (output / "manifest.json").read_text(encoding="utf-8"), original
            )

            with self.assertRaisesRegex(
                ValueError, "configuration or input hashes differ"
            ):
                EVALUATOR._load_or_create_manifest(
                    output, "different", first, resume=True
                )

    def test_atomic_csv_writes_rows_to_a_stable_path(self):
        from tempfile import TemporaryDirectory

        with TemporaryDirectory() as temp_dir:
            path = Path(temp_dir) / "samples.csv"
            EVALUATOR._atomic_csv(
                path,
                [{"time_s": 0.02, "command_vx_mps": 0.15}],
                ("time_s", "command_vx_mps"),
            )

            self.assertEqual(
                path.read_text(encoding="utf-8").splitlines(),
                ["time_s,command_vx_mps", "0.02,0.15"],
            )


if __name__ == "__main__":
    unittest.main()
