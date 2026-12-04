#!/usr/bin/env python3
import hashlib
import json
import pathlib
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import compiler_sweep as sweep  # noqa: E402


class CompilerSweepTest(unittest.TestCase):
    def test_parameter_parsing_selects_cases_profiles_and_repeats(self):
        args = sweep.parse_args(
            [
                "--case",
                "arithmetic_loop",
                "--profile",
                "O1",
                "--compile-repeats",
                "2",
                "--repeats",
                "3",
            ]
        )
        self.assertEqual(args.cases, ["arithmetic_loop"])
        self.assertEqual(args.profiles, ["O1"])
        self.assertEqual(args.compile_repeats, 2)
        self.assertEqual(args.repeats, 3)
        self.assertEqual(
            args.tcc, args.root / "build" / "tcc" / "subleq-tcc"
        )
        self.assertEqual(args.sqvm, args.root / "build" / "sqvm")

    def test_image_metadata_counts_every_byte(self):
        contents = b"\x00SUBLEQ1\xff" + bytes(range(16))
        with tempfile.TemporaryDirectory(prefix="spill-image-bytes-") as name:
            image = pathlib.Path(name) / "image.slexe"
            image.write_bytes(contents)
            size, digest = sweep.image_metadata(image)
        self.assertEqual(size, len(contents))
        self.assertEqual(digest, hashlib.sha256(contents).hexdigest())

    def test_expected_stdout_is_exact(self):
        bitnet = sweep.CASE_BY_NAME["bitnet_ternary"]
        self.assertEqual(
            bitnet.expected_stdout,
            b"bitnet ternary dot: -21 0 -8 9\n",
        )
        self.assertNotEqual(bitnet.expected_stdout[:-1], bitnet.expected_stdout)
        self.assertEqual(
            sweep.CASE_BY_NAME["arithmetic_loop"].expected_stdout, b""
        )

    def test_profile_probe_describes_optimizer_macro(self):
        tcc = ROOT / "build" / "tcc" / "subleq-tcc"
        sqvm = ROOT / "build" / "sqvm"
        if not tcc.is_file() or not sqvm.is_file():
            self.skipTest("subleq-tcc or sqvm is not available")
        with tempfile.TemporaryDirectory(prefix="oisc-probe-test-") as name:
            temp = pathlib.Path(name)
            o0 = sweep.run_profile_probe(
                ROOT, tcc, sqvm, sweep.PROFILE_BY_NAME["O0"], temp, 30
            )
            o2 = sweep.run_profile_probe(
                ROOT, tcc, sqvm, sweep.PROFILE_BY_NAME["O2"], temp, 30
            )
        self.assertTrue(o0["compiler_accepted"])
        self.assertTrue(o0["backend_accepted"])
        self.assertFalse(o0["optimizer_macro"])
        self.assertTrue(o2["compiler_accepted"])
        self.assertTrue(o2["backend_accepted"])
        self.assertTrue(o2["optimizer_macro"])

    @unittest.skipUnless(
        (ROOT / "build" / "tcc" / "subleq-tcc").is_file()
        and (ROOT / "build" / "sqvm").is_file(),
        "subleq-tcc or sqvm is not available",
    )
    def test_small_end_to_end_sweep_is_deterministic(self):
        with tempfile.TemporaryDirectory(prefix="oisc-sweep-test-") as name:
            output = pathlib.Path(name)
            payload, rows, paths = sweep.run_sweep(
                ROOT,
                ROOT / "build" / "tcc" / "subleq-tcc",
                ROOT / "build" / "sqvm",
                case_names=["arithmetic_loop"],
                profile_names=["baseline", "O0", "O1", "O2"],
                compile_repeats=2,
                repeats=2,
                output_dir=output,
            )
            self.assertEqual(len(rows), 4)
            self.assertTrue(all(row["validation_ok"] for row in rows))
            self.assertTrue(all(row["compile_success"] for row in rows))
            self.assertTrue(all(row["runtime_success"] for row in rows))
            self.assertTrue(
                all(row["steps"] == 3783227 for row in rows)
            )
            self.assertTrue(
                all(
                    row["image_bytes"] - row["code_bytes"] == 40
                    for row in rows
                )
            )
            self.assertEqual(len({row["image_sha256"] for row in rows}), 1)
            self.assertEqual(
                payload["summary"]["o_level_evidence"]["images_changed"],
                False,
            )
            self.assertTrue(all(path.is_file() for path in paths))
            disk_payload = json.loads(paths[0].read_text())
            self.assertEqual(disk_payload["schema"], sweep.RESULT_SCHEMA)
            self.assertEqual(len(disk_payload["cases"]), 4)


if __name__ == "__main__":
    unittest.main()
