#!/usr/bin/env python3
import pathlib
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import ternary_kernel_sweep as sweep  # noqa: E402


SAMPLE_PACKED = [
    [0x61, 0x60],
    [0x06, 0x49],
    [0x94, 0x24],
    [0x49, 0x92],
]
SAMPLE_ACTIVATIONS = [1, -2, 3, -4, 5, -6, 7, -8]


class TernaryKernelSweepTest(unittest.TestCase):
    def test_runtime_decode_sample_semantics(self):
        weights = sweep.unpack_weights(SAMPLE_PACKED, 8)
        self.assertEqual(
            sweep.reference_model(weights, SAMPLE_ACTIVATIONS),
            [-21, 0, -8, 9],
        )

    def test_case_generation_is_deterministic_and_exactly_sparse(self):
        first = sweep.make_case(7, 4, 32, 50)
        second = sweep.make_case(7, 4, 32, 50)
        self.assertEqual(first, second)
        self.assertEqual(first["zero_weights"], 64)
        self.assertEqual(
            sweep.unpack_weights(
                sweep.pack_weights(first["weights"]), first["columns"]
            ),
            first["weights"],
        )

    def test_assembly_uses_runtime_ternary_ports(self):
        case = sweep.make_case(1, 4, 8, 50)
        source = sweep.assembly(
            case["lanes"], case["weights"], case["activations"]
        )
        self.assertIn(".model simd", source)
        self.assertIn(".lanes 4", source)
        self.assertIn("0xfffffffa", source)
        self.assertIn("0xfffffff9", source)
        self.assertIn("0xfffffffc", source)
        self.assertIn("0xfffffffd", source)
        self.assertEqual(
            source.count("subleq NEG"),
            case["columns"],
        )
        self.assertEqual(
            source.count("subleq ACT"),
            case["columns"],
        )

    @unittest.skipUnless(
        (ROOT / "build" / "sqvm").is_file(),
        "build/sqvm is not available",
    )
    def test_small_end_to_end_sweep(self):
        with tempfile.TemporaryDirectory(prefix="oisc-ternary-test-") as name:
            temp_root = pathlib.Path(name)
            rows, paths = sweep.run_sweep(
                temp_root,
                ROOT / "build" / "sqvm",
                lanes=4,
                columns=(8,),
                sparsities=(0, 50, 90),
                seed=1,
                repeats=1,
            )
            self.assertEqual(len(rows), 3)
            self.assertTrue(all(path.is_file() for path in paths))
            self.assertTrue(
                all(row["vector_steps"] == 35 for row in rows)
            )
            self.assertTrue(all(row["control_ops"] == 19 for row in rows))
            self.assertTrue(all(row["data_ops"] == 16 for row in rows))
            self.assertTrue(all(row["lane_slots"] == 64 for row in rows))
            self.assertTrue(
                all(row["data_utilization_pct"] <= 50.0 for row in rows)
            )
            self.assertGreater(rows[-1]["masked_noops"], 0)
            self.assertEqual(
                [row["zero_weights"] for row in rows],
                [0, 16, 29],
            )


if __name__ == "__main__":
    unittest.main()
