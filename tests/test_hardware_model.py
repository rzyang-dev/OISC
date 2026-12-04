#!/usr/bin/env python3
import contextlib
import io
import json
import pathlib
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))

from tools import hardware_model as hardware  # noqa: E402


def workload(**overrides):
    result = {
        "case": "synthetic",
        "kind": "test",
        "model": 0,
        "instructions": 100,
        "steps": 100,
        "lanes": 1,
        "code_bytes": 4096,
        "memory_bytes": 8192,
        "word_reads": 200,
        "word_writes": 100,
        "code_writes": 20,
        "pc_redirects": 10,
        "control_ops": 5,
        "lane_ops": 100,
        "data_ops": 100,
        "lane_slots": 100,
        "data_lane_ops": 100,
        "masked_noops": 0,
    }
    result.update(overrides)
    return result


def config(**overrides):
    result = {
        "name": "test",
        "frequency_hz": 1_000_000_000,
        "issue_width": 2,
        "fetch_bytes_per_cycle": 24,
        "read_ports": 2,
        "write_ports": 1,
        "redirect_penalty_cycles": 3,
        "patch_penalty_cycles": 2,
        "control_penalty_cycles": 4,
        "sram_bytes": 4096,
        "dram_bandwidth_Bps": 1_000_000_000_000,
        "lane_utilization_threshold": 0.75,
        "penalty_share_threshold": 0.2,
    }
    result.update(overrides)
    return result


class ProjectionFormulaTests(unittest.TestCase):
    def test_projection_formula_and_measured_projected_split(self):
        projection = hardware.project_workload(
            workload(
                model=4,
                lanes=4,
                lane_ops=100,
                data_lane_ops=100,
                lane_slots=200,
            ),
            config(
                energy_coefficients={
                    "pj_per_cycle": 0.5,
                    "pj_per_logical_byte": 0.01,
                    "pj_per_redirect": 2.0,
                    "pj_per_patch": 3.0,
                    "pj_per_control_op": 4.0,
                }
            ),
        )

        projected = projection["evidence"]["projected"]
        self.assertEqual(projected["issue_cycles"], 50)
        self.assertEqual(projected["fetch_cycles"], 50)
        self.assertEqual(projected["read_port_cycles"], 100)
        self.assertEqual(projected["write_port_cycles"], 100)
        self.assertEqual(projected["redirect_penalty_cycles"], 30)
        self.assertEqual(projected["patch_penalty_cycles"], 40)
        self.assertEqual(projected["control_penalty_cycles"], 20)
        self.assertEqual(projection["cycles_proxy"], 190)
        self.assertEqual(projected["instruction_fetch_bytes"], 1200)
        self.assertEqual(projection["logical_bytes"], 2400)
        self.assertAlmostEqual(projection["time_at_freq"], 190e-9)
        self.assertAlmostEqual(
            projection["bandwidth_req"], 2400 / 190e-9
        )
        self.assertAlmostEqual(projection["utilization"], 0.5)
        self.assertAlmostEqual(projection["total_utilization"], 0.25)
        self.assertEqual(projected["energy_proxy_pj"], 219.0)
        self.assertEqual(projection["evidence"]["measured"]["steps"], 100)
        self.assertEqual(projection["evidence"]["measured"]["word_reads"], 200)

    def test_sram_fit_uses_measured_code_lower_bound(self):
        fits = hardware.project_workload(workload(), config())
        misses = hardware.project_workload(
            workload(), config(sram_bytes=1023)
        )
        self.assertTrue(fits["sram_fit"])
        self.assertEqual(fits["sram_required_bytes"], 4096)
        self.assertEqual(
            fits["sram_footprint_basis"],
            "measured code_bytes lower bound; data live set is not traced",
        )
        self.assertFalse(misses["sram_fit"])
        self.assertEqual(
            misses["evidence"]["projected"]["sram_footprint_basis"],
            "measured code_bytes lower bound; data live set is not traced",
        )

    def test_non_simd_utilization_is_marked_not_applicable(self):
        result = hardware.project_workload(
            workload(model=3, lanes=4, lane_ops=25),
            config(),
        )
        self.assertEqual(result["utilization"], 1.0)
        self.assertEqual(
            result["utilization_metric"],
            "not applicable outside model 4",
        )
        kinds = {item["kind"] for item in result["diagnostics"]}
        self.assertNotIn("lane-underutilization", kinds)


class DiagnosticTests(unittest.TestCase):
    def test_ports_are_primary_when_memory_ports_bind(self):
        projection = hardware.project_workload(
            workload(
                code_writes=0,
                pc_redirects=0,
                control_ops=0,
            ),
            config(
                read_ports=1,
                write_ports=1,
                dram_bandwidth_Bps=1_000_000_000_000,
            ),
        )
        kinds = {item["kind"] for item in projection["diagnostics"]}
        self.assertIn("ports", kinds)
        self.assertEqual(projection["bottleneck"], "ports")
        port = next(
            item
            for item in projection["diagnostics"]
            if item["kind"] == "ports"
        )
        self.assertEqual(port["score"], 4.0)

    def test_redirect_and_patch_diagnostics_use_penalty_share(self):
        redirect = hardware.project_workload(
            workload(
                word_reads=100,
                word_writes=50,
                pc_redirects=50,
                code_writes=0,
                control_ops=0,
            ),
            config(
                redirect_penalty_cycles=5,
                dram_bandwidth_Bps=1_000_000_000_000,
            ),
        )
        self.assertEqual(redirect["bottleneck"], "redirects")
        redirect_item = next(
            item
            for item in redirect["diagnostics"]
            if item["kind"] == "redirects"
        )
        self.assertAlmostEqual(
            redirect_item["metrics"]["share_of_cycles"],
            250 / 300,
        )

        patch = hardware.project_workload(
            workload(
                pc_redirects=0,
                code_writes=50,
                control_ops=0,
            ),
            config(dram_bandwidth_Bps=1_000_000_000_000),
        )
        self.assertEqual(patch["bottleneck"], "patches")
        self.assertIn(
            "patches",
            {item["kind"] for item in patch["diagnostics"]},
        )

    def test_bandwidth_and_sram_hard_limits_are_reported(self):
        bandwidth = hardware.project_workload(
            workload(
                pc_redirects=0,
                code_writes=0,
                control_ops=0,
            ),
            config(dram_bandwidth_Bps=1_000_000_000),
        )
        self.assertEqual(bandwidth["bottleneck"], "bandwidth")
        self.assertIn(
            "bandwidth",
            {item["kind"] for item in bandwidth["diagnostics"]},
        )

        sram = hardware.project_workload(
            workload(
                code_bytes=8192,
                pc_redirects=0,
                code_writes=0,
                control_ops=0,
            ),
            config(dram_bandwidth_Bps=1_000_000_000_000),
        )
        self.assertEqual(sram["bottleneck"], "SRAM")
        self.assertFalse(sram["sram_fit"])
        self.assertIn(
            "SRAM",
            {item["kind"] for item in sram["diagnostics"]},
        )

    def test_simd_lane_underutilization_is_diagnosed(self):
        projection = hardware.project_workload(
            workload(
                model=4,
                lanes=4,
                lane_ops=100,
                data_lane_ops=100,
                lane_slots=400,
                code_writes=0,
                pc_redirects=0,
                control_ops=0,
            ),
            config(dram_bandwidth_Bps=1_000_000_000_000),
        )
        self.assertAlmostEqual(projection["utilization"], 0.25)
        self.assertEqual(projection["bottleneck"], "lane-underutilization")
        lane_item = next(
            item
            for item in projection["diagnostics"]
            if item["kind"] == "lane-underutilization"
        )
        self.assertAlmostEqual(lane_item["score"], 2.0 / 3.0)

    def test_balanced_when_no_configured_limit_binds(self):
        projection = hardware.project_workload(
            workload(
                steps=10,
                instructions=10,
                word_reads=20,
                word_writes=10,
                code_writes=0,
                pc_redirects=0,
                control_ops=0,
                lane_ops=10,
            ),
            config(
                issue_width=1,
                fetch_bytes_per_cycle=12,
                read_ports=4,
                write_ports=4,
                sram_bytes=8192,
                dram_bandwidth_Bps=1_000_000_000_000,
            ),
        )
        self.assertEqual(projection["bottleneck"], "balanced")
        self.assertEqual(projection["diagnostics"], [])


class ValidationAndCliTests(unittest.TestCase):
    def test_missing_config_field_is_rejected(self):
        raw = config()
        del raw["frequency_hz"]
        with self.assertRaisesRegex(
            hardware.HardwareModelError,
            "frequency_hz",
        ):
            hardware.normalize_config(raw)

    def test_unknown_energy_coefficient_is_rejected(self):
        with self.assertRaisesRegex(
            hardware.HardwareModelError,
            "unknown fields",
        ):
            hardware.normalize_config(
                config(
                    energy_coefficients={
                        "pj_per_cycle": 1.0,
                        "pj_per_widget": 2.0,
                    }
                )
            )

    def test_cli_emits_csv(self):
        with tempfile.TemporaryDirectory() as temp_name:
            temp = pathlib.Path(temp_name)
            profile_path = temp / "profile.json"
            config_path = temp / "config.json"
            profile_path.write_text(
                json.dumps({"environment": {}, "cases": [workload()]}),
                encoding="utf-8",
            )
            config_path.write_text(
                json.dumps(config()),
                encoding="utf-8",
            )
            stdout = io.StringIO()
            stderr = io.StringIO()
            with contextlib.redirect_stdout(stdout), contextlib.redirect_stderr(
                stderr
            ):
                status = hardware.main(
                    [
                        "--profile",
                        str(profile_path),
                        "--config",
                        str(config_path),
                        "--format",
                        "csv",
                    ]
                )
            self.assertEqual(status, 0, stderr.getvalue())
            lines = stdout.getvalue().splitlines()
            self.assertEqual(lines[0].split(",")[:4], [
                "config",
                "workload",
                "kind",
                "model",
            ])
            self.assertIn("cycles_proxy", lines[0])
            self.assertIn("test,synthetic,test,0", lines[1])


if __name__ == "__main__":
    unittest.main()
