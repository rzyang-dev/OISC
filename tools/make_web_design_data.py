#!/usr/bin/env python3
"""Build the file://-safe data bundle for the OISC hardware design bench."""

from __future__ import annotations

import argparse
import hashlib
import json
import pathlib
import sys
from typing import Any

from hardware_model import (
    HardwareModelError,
    load_configs,
    load_profile,
    project_workload,
)


ROOT = pathlib.Path(__file__).resolve().parents[1]
DEFAULT_PROFILE = ROOT / "benchmarks" / "results" / "profile_bench.json"
DEFAULT_CONFIG_DIR = ROOT / "benchmarks" / "configs"
DEFAULT_OUTPUT = ROOT / "web" / "design-data.js"
PRESET_ORDER = ("tiny", "balanced", "wide_simd", "compute_bound")
SCHEMA = "oisc-web-design-data-v1"


def _digest(path: pathlib.Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def _relative(path: pathlib.Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path.resolve())


def _fixture(
    workload: dict[str, Any],
    config: dict[str, Any],
) -> dict[str, Any]:
    projection = project_workload(workload, config)
    projected = projection["evidence"]["projected"]
    return {
        "workload": workload["case"],
        "config": config["name"],
        "cycles_proxy": projection["cycles_proxy"],
        "time_at_freq": projection["time_at_freq"],
        "logical_bytes": projection["logical_bytes"],
        "bandwidth_req": projection["bandwidth_req"],
        "sram_required_bytes": projection["sram_required_bytes"],
        "issue_cycles": projected["issue_cycles"],
        "fetch_cycles": projected["fetch_cycles"],
        "read_port_cycles": projected["read_port_cycles"],
        "write_port_cycles": projected["write_port_cycles"],
        "redirect_penalty_cycles": projected["redirect_penalty_cycles"],
        "patch_penalty_cycles": projected["patch_penalty_cycles"],
        "control_penalty_cycles": projected["control_penalty_cycles"],
        "bottleneck": projection["bottleneck"],
    }


def build_payload(
    profile_path: pathlib.Path,
    config_paths: list[pathlib.Path],
) -> dict[str, Any]:
    profile = load_profile(profile_path)
    configs = load_configs([str(path) for path in config_paths])
    by_name = {config["name"]: config for config in configs}
    missing = [name for name in PRESET_ORDER if name not in by_name]
    extra = sorted(set(by_name) - set(PRESET_ORDER))
    if missing or extra:
        raise HardwareModelError(
            "design presets must be exactly "
            + ", ".join(PRESET_ORDER)
            + (f"; missing {', '.join(missing)}" if missing else "")
            + (f"; unexpected {', '.join(extra)}" if extra else "")
        )

    ordered_configs = [by_name[name] for name in PRESET_ORDER]
    fixtures = [
        _fixture(workload, config)
        for config in ordered_configs
        for workload in profile["cases"]
    ]

    return {
        "schema": SCHEMA,
        "source": {
            "modelSchema": profile.get("schema", "oisc-profile-bench-v1"),
            "profile": _relative(profile_path),
            "profileSha256": _digest(profile_path),
            "configs": [_relative(path) for path in config_paths],
            "environment": profile.get("environment", {}),
        },
        "formula": {
            "name": "oisc-hardware-model-v1",
            "cycleFloor": "max(issue, fetch, read, write)",
            "issue": "ceil(steps / issue_width)",
            "fetch": "ceil(steps * instruction_bytes / fetch_bytes_per_cycle)",
            "read": "ceil(word_reads / read_ports)",
            "write": "ceil(word_writes / write_ports)",
            "penalty": "redirects + patches + control",
            "logicalBytes": (
                "steps * instruction_bytes + "
                "(word_reads + word_writes) * word_bytes"
            ),
            "bandwidth": "logicalBytes / (cycles / frequency_hz)",
            "sram": "code_bytes lower bound; data live set is not traced",
            "evidence": (
                "Profile counters are measured in the VM. Every cycle, time, "
                "bandwidth, and capacity result is a projection."
            ),
        },
        "presetOrder": list(PRESET_ORDER),
        "configs": ordered_configs,
        "workloads": profile["cases"],
        "fixtures": fixtures,
    }


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--profile",
        type=pathlib.Path,
        default=DEFAULT_PROFILE,
        help="measured profile_bench.json",
    )
    parser.add_argument(
        "--configs",
        type=pathlib.Path,
        nargs="+",
        default=sorted(DEFAULT_CONFIG_DIR.glob("*.json")),
        help="hardware preset JSON files",
    )
    parser.add_argument(
        "--output",
        type=pathlib.Path,
        default=DEFAULT_OUTPUT,
        help="generated classic-script data bundle",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    try:
        payload = build_payload(
            args.profile.resolve(),
            [path.resolve() for path in args.configs],
        )
    except (HardwareModelError, OSError) as error:
        print(f"make_web_design_data.py: {error}", file=sys.stderr)
        return 1

    output = args.output.resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    body = json.dumps(payload, indent=2, sort_keys=True)
    output.write_text(
        "/* Generated by tools/make_web_design_data.py. */\n"
        "window.OISC_DESIGN_DATA = "
        + body
        + ";\n",
        encoding="utf-8",
    )
    try:
        rendered_output = output.relative_to(ROOT)
    except ValueError:
        rendered_output = output
    print(
        f"wrote {rendered_output}: "
        f"{len(payload['workloads'])} workloads, "
        f"{len(payload['configs'])} presets, "
        f"{len(payload['fixtures'])} model checks"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
