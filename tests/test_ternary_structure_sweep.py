#!/usr/bin/env python3
import argparse
import pathlib
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import ternary_structure_sweep as sweep  # noqa: E402


class TernaryStructureSweepTest(unittest.TestCase):
    def test_column_pattern_has_exact_zero_columns(self):
        case = sweep.make_case(1, 4, 64, 50, "columns")
        self.assertEqual(len(case["zero_columns"]), 32)
        self.assertEqual(case["zero_weights"], 128)
        for column in case["zero_columns"]:
            self.assertTrue(
                all(row[column] == 0 for row in case["weights"])
            )
        for column in set(range(64)) - set(case["zero_columns"]):
            self.assertTrue(
                all(row[column] != 0 for row in case["weights"])
            )

    def test_skip_mode_emits_fewer_columns(self):
        case = sweep.make_case(1, 4, 64, 90, "columns")
        mask_source, mask_count = sweep.assembly(
            4, case["weights"], case["activations"], "mask"
        )
        skip_source, skip_count = sweep.assembly(
            4, case["weights"], case["activations"], "skip"
        )
        self.assertEqual(mask_count, 64)
        self.assertEqual(skip_count, 6)
        self.assertIn(".code 3108", mask_source)
        self.assertIn(".code 324", skip_source)
        self.assertEqual(
            skip_source.count("0xfffffffa"),
            6,
        )

    def test_lists_and_invalid_patterns(self):
        self.assertEqual(
            sweep.parse_pattern_list("element,columns"),
            ("element", "columns"),
        )
        self.assertEqual(sweep.parse_mode_list("mask,skip"), ("mask", "skip"))
        for value in ("", "element,bad"):
            with self.subTest(value=value):
                with self.assertRaises(argparse.ArgumentTypeError):
                    sweep.parse_pattern_list(value)

    @unittest.skipUnless(
        (ROOT / "build" / "sqvm").is_file(),
        "build/sqvm is not available",
    )
    def test_small_end_to_end_structure_sweep(self):
        with tempfile.TemporaryDirectory(
            prefix="oisc-ternary-structure-test-"
        ) as name:
            rows, paths = sweep.run_sweep(
                pathlib.Path(name),
                ROOT / "build" / "sqvm",
                lanes=4,
                columns=(8,),
                sparsities=(0, 50, 90),
                patterns=("element", "columns"),
                modes=("mask", "skip"),
                seed=1,
                repeats=1,
            )
            self.assertEqual(len(rows), 12)
            self.assertTrue(all(path.is_file() for path in paths))

            column_90_mask = next(
                row for row in rows
                if row["pattern"] == "columns"
                and row["mode"] == "mask"
                and row["sparsity"] == 90
            )
            column_90_skip = next(
                row for row in rows
                if row["pattern"] == "columns"
                and row["mode"] == "skip"
                and row["sparsity"] == 90
            )
            self.assertEqual(column_90_mask["steps"], 35)
            self.assertEqual(column_90_skip["steps"], 7)
            self.assertEqual(column_90_skip["emitted_columns"], 1)
            self.assertAlmostEqual(
                column_90_skip["step_reduction_vs_mask_pct"], 80.0
            )


if __name__ == "__main__":
    unittest.main()
