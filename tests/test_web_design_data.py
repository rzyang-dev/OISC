#!/usr/bin/env python3
import contextlib
import io
import json
import pathlib
import re
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import make_web_design_data as design_data  # noqa: E402


def parse_bundle(text):
    match = re.search(r"window\.OISC_DESIGN_DATA = (\{.*\});", text, re.S)
    if not match:
        raise AssertionError("generated data bundle is malformed")
    return json.loads(match.group(1))


class WebDesignDataTest(unittest.TestCase):
    def test_checked_in_bundle_has_all_fixtures(self):
        bundle_path = ROOT / "web" / "design-data.js"
        payload = parse_bundle(bundle_path.read_text(encoding="utf-8"))
        self.assertEqual(payload["schema"], design_data.SCHEMA)
        self.assertEqual(len(payload["workloads"]), 10)
        self.assertEqual(len(payload["configs"]), 4)
        self.assertEqual(
            len(payload["fixtures"]),
            len(payload["workloads"]) * len(payload["configs"]),
        )
        fixture_keys = {
            (row["workload"], row["config"])
            for row in payload["fixtures"]
        }
        self.assertIn(("bitnet_runtime_decode", "wide_simd"), fixture_keys)

    def test_generator_is_deterministic_and_supports_external_output(self):
        with tempfile.TemporaryDirectory(prefix="oisc-design-data-") as name:
            first = pathlib.Path(name) / "first.js"
            second = pathlib.Path(name) / "second.js"
            stdout = io.StringIO()
            with contextlib.redirect_stdout(stdout):
                status = design_data.main(["--output", str(first)])
            self.assertEqual(status, 0)
            with contextlib.redirect_stdout(io.StringIO()):
                status = design_data.main(["--output", str(second)])
            self.assertEqual(status, 0)
            self.assertEqual(first.read_bytes(), second.read_bytes())
            self.assertIn("wrote /", stdout.getvalue())
            self.assertIn(
                "10 workloads, 4 presets, 40 model checks",
                stdout.getvalue(),
            )

    def test_fixture_matches_projection_formula(self):
        bundle_path = ROOT / "web" / "design-data.js"
        payload = parse_bundle(bundle_path.read_text(encoding="utf-8"))
        configs = {row["name"]: row for row in payload["configs"]}
        workloads = {row["case"]: row for row in payload["workloads"]}
        fixture = next(
            row
            for row in payload["fixtures"]
            if row["workload"] == "arithmetic_loop"
            and row["config"] == "balanced"
        )
        projection = design_data.project_workload(
            workloads["arithmetic_loop"],
            configs["balanced"],
        )
        self.assertEqual(
            fixture["cycles_proxy"],
            projection["cycles_proxy"],
        )
        self.assertEqual(
            fixture["bottleneck"],
            projection["bottleneck"],
        )


if __name__ == "__main__":
    unittest.main()
