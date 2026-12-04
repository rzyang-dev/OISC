#!/usr/bin/env python3
import argparse
import json
import pathlib
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import ternary_kernel_sweep as kernel_sweep  # noqa: E402
import ternary_lane_sweep as lane_sweep  # noqa: E402


class TernaryLaneSweepTest(unittest.TestCase):
    def test_case_generation_is_deterministic(self):
        first = kernel_sweep.make_case(9, 16, 32, 50)
        second = kernel_sweep.make_case(9, 16, 32, 50)
        self.assertEqual(first, second)
        self.assertEqual(first["zero_weights"], 256)
        self.assertEqual(
            kernel_sweep.unpack_weights(
                kernel_sweep.pack_weights(first["weights"]),
                first["columns"],
            ),
            first["weights"],
        )

    def test_positive_integer_list_rejects_empty_and_nonpositive(self):
        self.assertEqual(
            lane_sweep.parse_positive_integer_list("2,4,8"),
            (2, 4, 8),
        )
        for value in ("", "2,,4", "2,0", "-1"):
            with self.subTest(value=value):
                with self.assertRaises(argparse.ArgumentTypeError):
                    lane_sweep.parse_positive_integer_list(value)

    def test_sparsity_list_accepts_zero_and_rejects_out_of_range(self):
        self.assertEqual(
            lane_sweep.parse_sparsity_list("0,50,100"),
            (0, 50, 100),
        )
        for value in ("", "0,,50", "-1", "101"):
            with self.subTest(value=value):
                with self.assertRaises(argparse.ArgumentTypeError):
                    lane_sweep.parse_sparsity_list(value)

    def test_parameter_validation_rejects_empty_and_nonpositive_lanes(self):
        with self.assertRaisesRegex(ValueError, "lane_widths"):
            lane_sweep.validate_parameters((64,), (0,), (), 1)
        with self.assertRaisesRegex(ValueError, "lane_widths"):
            lane_sweep.validate_parameters((64,), (0,), (0, 4), 1)

    def test_case_row_formulas(self):
        case = kernel_sweep.make_case(1, 8, 16, 50)
        profile = {
            "steps": 67,
            "control_ops": 35,
            "data_ops": 32,
            "lane_slots": 256,
            "data_lane_ops": 64,
            "masked_noops": 4,
            "code_bytes": 804,
            "memory_bytes": 3300,
        }
        row = lane_sweep.case_row(case, profile, 12.5)
        self.assertEqual(row["actual_sparsity"], 50.0)
        self.assertEqual(row["data_utilization_pct"], 25.0)
        self.assertEqual(
            row["total_utilization_pct"],
            100.0 * 64 / (67 * 8),
        )
        self.assertEqual(
            row["noop_instruction_pct"],
            100.0 * 4 / 67,
        )
        self.assertEqual(tuple(row), lane_sweep.CASE_FIELDS)

    @unittest.skipUnless(
        (ROOT / "build" / "sqvm").is_file(),
        "build/sqvm is not available",
    )
    def test_small_end_to_end_sweep(self):
        with tempfile.TemporaryDirectory(
            prefix="oisc-ternary-lane-test-"
        ) as name:
            temp_root = pathlib.Path(name)
            rows, paths = lane_sweep.run_sweep(
                temp_root,
                ROOT / "build" / "sqvm",
                columns=(4,),
                sparsities=(0, 90),
                lane_widths=(2, 4),
                seed=1,
                repeats=2,
            )
            self.assertEqual(len(rows), 4)
            self.assertTrue(all(path.is_file() for path in paths))
            self.assertTrue(
                all(tuple(row) == lane_sweep.CASE_FIELDS for row in rows)
            )
            self.assertTrue(all(row["steps"] == 19 for row in rows))
            self.assertTrue(all(row["control_ops"] == 11 for row in rows))
            self.assertTrue(all(row["data_ops"] == 8 for row in rows))
            for row in rows:
                self.assertEqual(
                    row["lane_slots"],
                    row["data_ops"] * row["lanes"],
                )
                self.assertAlmostEqual(
                    row["data_utilization_pct"],
                    100.0 * row["active_data_lanes"] /
                    row["lane_slots"],
                )
                self.assertAlmostEqual(
                    row["total_utilization_pct"],
                    100.0 * row["active_data_lanes"] /
                    (row["steps"] * row["lanes"]),
                )
                self.assertAlmostEqual(
                    row["noop_instruction_pct"],
                    100.0 * row["masked_noops"] / row["steps"],
                )

            json_path = next(
                path for path in paths if path.suffix == ".json"
            )
            payload = json.loads(json_path.read_text())
            self.assertEqual(
                list(payload),
                ["configuration", "environment", "cases"],
            )
            self.assertEqual(
                payload["configuration"]["lane_widths"],
                [2, 4],
            )
            self.assertEqual(payload["cases"], rows)


if __name__ == "__main__":
    unittest.main()
