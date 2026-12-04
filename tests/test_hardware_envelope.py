#!/usr/bin/env python3
import contextlib
import csv
import io
import json
import pathlib
import sys
import tempfile
import unittest
from decimal import Decimal


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools import hardware_envelope as envelope  # noqa: E402


def workload(**overrides):
    result = {
        "case": "synthetic",
        "kind": "test",
        "model": 0,
        "lanes": 1,
        "steps": 10,
        "word_reads": 7,
        "word_writes": 5,
        "code_bytes": 123,
    }
    result.update(overrides)
    return result


def profile(*cases, environment=None):
    return {
        "environment": environment or {},
        "cases": list(cases) or [workload()],
    }


class FormulaTests(unittest.TestCase):
    def test_ceil_requirements_and_average_bandwidth(self):
        report = envelope.build_report(
            profile(),
            target_time_us=3,
            frequency_hz=1_000_000,
        )
        case = report["cases"][0]

        self.assertEqual(report["target"]["available_cycles"], 3)
        self.assertEqual(case["issue_width"], 4)
        self.assertEqual(case["fetch_bytes_per_cycle"], 40)
        self.assertEqual(case["read_ports"], 3)
        self.assertEqual(case["write_ports"], 2)
        self.assertEqual(case["read_bandwidth_Bps"], 9_333_334)
        self.assertEqual(case["write_bandwidth_Bps"], 6_666_667)
        self.assertEqual(case["fetch_bandwidth_Bps"], 40_000_000)
        self.assertEqual(case["aggregate_bandwidth_Bps"], 56_000_000)
        self.assertEqual(case["sram_bytes_min"], 123)
        self.assertEqual(case["bottleneck"], "fetch")

    def test_cycle_budget_is_floored_before_resource_ceil(self):
        report = envelope.build_report(
            profile(),
            target_time_us=Decimal("3.5"),
            frequency_hz=1_000_000,
        )
        case = report["cases"][0]

        self.assertEqual(report["target"]["available_cycles"], 3)
        self.assertEqual(case["issue_width"], 4)
        self.assertEqual(case["read_ports"], 3)

    def test_non_fetch_resource_can_be_the_bottleneck(self):
        report = envelope.build_report(
            profile(
                workload(
                    steps=1,
                    word_reads=0,
                    word_writes=20,
                )
            ),
            target_time_us=1,
            frequency_hz=1_000_000,
        )
        case = report["cases"][0]

        self.assertEqual(case["bottleneck"], "write")
        self.assertEqual(case["bottleneck_ties"], ["write"])
        self.assertEqual(case["write_ports"], 20)

    def test_zero_workload_has_no_bottleneck(self):
        report = envelope.build_report(
            profile(
                workload(
                    steps=0,
                    word_reads=0,
                    word_writes=0,
                    code_bytes=0,
                )
            ),
            target_time_us=1,
            frequency_hz=1_000_000,
        )
        case = report["cases"][0]

        self.assertEqual(case["bottleneck"], "none")
        self.assertEqual(case["issue_width"], 0)
        self.assertEqual(case["fetch_bytes_per_cycle"], 0)


class ValidationTests(unittest.TestCase):
    def test_too_short_budget_is_rejected(self):
        with self.assertRaisesRegex(
            envelope.HardwareEnvelopeError,
            "zero whole cycles",
        ):
            envelope.build_report(
                profile(),
                target_time_us=Decimal("0.5"),
                frequency_hz=1_000_000,
            )

    def test_invalid_target_and_frequency_are_rejected(self):
        for value in (0, -1, "nan", "inf"):
            with self.subTest(target=value):
                with self.assertRaises(
                    envelope.HardwareEnvelopeError
                ):
                    envelope.build_report(
                        profile(),
                        target_time_us=value,
                        frequency_hz=1_000_000,
                    )
        for value in (0, -1, "nan", "inf"):
            with self.subTest(frequency=value):
                with self.assertRaises(
                    envelope.HardwareEnvelopeError
                ):
                    envelope.build_report(
                        profile(),
                        target_time_us=1,
                        frequency_hz=value,
                    )

    def test_invalid_profile_fields_are_rejected(self):
        cases = (
            {"word_reads": -1},
            {"steps": True},
            {"word_writes": 1.5},
            {"code_bytes": None},
        )
        for overrides in cases:
            with self.subTest(overrides=overrides):
                with self.assertRaises(
                    envelope.HardwareEnvelopeError
                ):
                    envelope.normalize_profile(
                        profile(workload(**overrides))
                    )

        missing = workload()
        del missing["steps"]
        with self.assertRaisesRegex(
            envelope.HardwareEnvelopeError,
            "missing required field",
        ):
            envelope.normalize_profile(profile(missing))

    def test_duplicate_and_unknown_workloads_are_rejected(self):
        with self.assertRaisesRegex(
            envelope.HardwareEnvelopeError,
            "duplicate workload",
        ):
            envelope.normalize_profile(
                profile(workload(), workload())
            )

        with self.assertRaisesRegex(
            envelope.HardwareEnvelopeError,
            "unknown workload",
        ):
            envelope.build_report(
                profile(),
                target_time_us=1,
                frequency_hz=1_000_000,
                workloads=["missing"],
            )

    def test_workload_filter_preserves_profile_order(self):
        report = envelope.build_report(
            profile(
                workload(case="first"),
                workload(case="second"),
                workload(case="third"),
            ),
            target_time_us=1,
            frequency_hz=1_000_000,
            workloads=["third", "first"],
        )
        self.assertEqual(
            [case["workload"] for case in report["cases"]],
            ["first", "third"],
        )


class CliTests(unittest.TestCase):
    def _write_profile(self, directory):
        profile_path = directory / "profile.json"
        profile_path.write_text(
            json.dumps(
                profile(
                    workload(
                        steps=2,
                        word_reads=3,
                        word_writes=4,
                        code_bytes=100,
                    )
                )
            ),
            encoding="utf-8",
        )
        return profile_path

    def test_cli_json_output_and_schema(self):
        with tempfile.TemporaryDirectory() as temp_name:
            temp = pathlib.Path(temp_name)
            profile_path = self._write_profile(temp)
            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(
                stderr
            ):
                status = envelope.main(
                    [
                        "--profile",
                        str(profile_path),
                        "--target-time-us",
                        "2",
                        "--frequency-hz",
                        "1000000",
                        "--format",
                        "json",
                    ]
                )

            self.assertEqual(status, 0, stderr.getvalue())
            report = json.loads(stdout.getvalue())
            self.assertEqual(
                report["schema"], "oisc-hardware-envelope-v1"
            )
            self.assertTrue(report["assumptions"]["zero_penalty"])
            self.assertIn("unmodeled", report)
            self.assertEqual(report["target"]["available_cycles"], 2)
            case = report["cases"][0]
            self.assertEqual(case["issue_width"], 1)
            self.assertEqual(case["fetch_bytes_per_cycle"], 12)
            self.assertEqual(case["read_ports"], 2)
            self.assertEqual(case["write_ports"], 2)

    def test_cli_csv_file_output_is_flat(self):
        with tempfile.TemporaryDirectory() as temp_name:
            temp = pathlib.Path(temp_name)
            profile_path = self._write_profile(temp)
            output_path = temp / "envelope.csv"
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                with self.assertRaises(SystemExit) as raised:
                    envelope.main(
                        [
                            "--profile",
                            str(profile_path),
                            "--target-time-us",
                            "2",
                            "--frequency-hz",
                            "1M",
                            "--format",
                            "csv",
                            "--output",
                            str(output_path),
                        ]
                    )
            self.assertEqual(raised.exception.code, 2)
            self.assertIn("invalid numeric value", stderr.getvalue())

            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(
                stderr
            ):
                status = envelope.main(
                    [
                        "--profile",
                        str(profile_path),
                        "--target-time-us",
                        "2",
                        "--frequency-hz",
                        "1000000",
                        "--format",
                        "csv",
                        "--output",
                        str(output_path),
                    ]
                )

            self.assertEqual(status, 0, stderr.getvalue())
            self.assertEqual(stdout.getvalue(), "")
            with output_path.open(newline="", encoding="utf-8") as handle:
                rows = list(csv.DictReader(handle))
            self.assertEqual(len(rows), 1)
            self.assertEqual(rows[0]["workload"], "synthetic")
            self.assertEqual(rows[0]["available_cycles"], "2")
            self.assertEqual(rows[0]["issue_width"], "1")

    def test_cli_reports_short_budget(self):
        with tempfile.TemporaryDirectory() as temp_name:
            temp = pathlib.Path(temp_name)
            profile_path = self._write_profile(temp)
            stderr = io.StringIO()
            with contextlib.redirect_stderr(stderr):
                status = envelope.main(
                    [
                        "--profile",
                        str(profile_path),
                        "--target-time-us",
                        "0.5",
                        "--frequency-hz",
                        "1000000",
                    ]
                )
            self.assertEqual(status, 2)
            self.assertIn("zero whole cycles", stderr.getvalue())


if __name__ == "__main__":
    unittest.main()
