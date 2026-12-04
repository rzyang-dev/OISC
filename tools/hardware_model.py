#!/usr/bin/env python3
"""Project measured OISC profiles onto parameterized hardware assumptions.

The profile counters are measurements from the VM.  Every cycle, time,
bandwidth, SRAM, and energy value emitted by this tool is a projection under
the supplied configuration; none of them is a silicon measurement.
"""

from __future__ import annotations

import argparse
import csv
import io
import json
import math
import pathlib
import sys
from typing import Any


ROOT = pathlib.Path(__file__).resolve().parents[1]
DEFAULT_PROFILE = ROOT / "benchmarks" / "results" / "profile_bench.json"
SCHEMA = "oisc-hardware-model-v1"

REQUIRED_CONFIG_FIELDS = (
    "frequency_hz",
    "issue_width",
    "fetch_bytes_per_cycle",
    "read_ports",
    "write_ports",
    "redirect_penalty_cycles",
    "patch_penalty_cycles",
    "control_penalty_cycles",
    "sram_bytes",
    "dram_bandwidth_Bps",
)

ENERGY_FIELDS = (
    "pj_per_cycle",
    "pj_per_logical_byte",
    "pj_per_redirect",
    "pj_per_patch",
    "pj_per_control_op",
)

REQUIRED_PROFILE_FIELDS = (
    "model",
    "instructions",
    "steps",
    "lanes",
    "code_bytes",
    "memory_bytes",
    "word_reads",
    "word_writes",
    "code_writes",
    "pc_redirects",
    "control_ops",
    "lane_ops",
    "data_ops",
    "lane_slots",
    "data_lane_ops",
    "masked_noops",
)

CSV_FIELDS = (
    "config",
    "workload",
    "kind",
    "model",
    "measured_vm_ms",
    "measured_instructions",
    "measured_steps",
    "measured_word_reads",
    "measured_word_writes",
    "measured_code_writes",
    "measured_pc_redirects",
    "measured_control_ops",
    "measured_lane_ops",
    "measured_data_ops",
    "measured_lane_slots",
    "measured_data_lane_ops",
    "measured_masked_noops",
    "measured_lanes",
    "measured_code_bytes",
    "cycles_proxy",
    "time_at_freq",
    "logical_bytes",
    "bandwidth_req",
    "sram_fit",
    "sram_required_bytes",
    "sram_footprint_basis",
    "bottleneck",
    "utilization",
    "total_utilization",
    "issue_cycles",
    "fetch_cycles",
    "read_port_cycles",
    "write_port_cycles",
    "redirect_penalty_cycles",
    "patch_penalty_cycles",
    "control_penalty_cycles",
    "energy_proxy_pj",
    "diagnostics",
)

MISSING = object()


class HardwareModelError(ValueError):
    """Raised for invalid profiles, configurations, or CLI inputs."""


def _mapping(value: Any, context: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise HardwareModelError(f"{context} must be a JSON object")
    return value


def _number(
    mapping: dict[str, Any],
    key: str,
    context: str,
    *,
    integer: bool = False,
    minimum: float | None = None,
    maximum: float | None = None,
) -> int | float:
    value = mapping.get(key, MISSING)
    if value is MISSING:
        raise HardwareModelError(f"{context} is missing required field {key!r}")
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise HardwareModelError(f"{context}.{key} must be a number")
    if not math.isfinite(float(value)):
        raise HardwareModelError(f"{context}.{key} must be finite")
    if integer and value != int(value):
        raise HardwareModelError(f"{context}.{key} must be an integer")
    if minimum is not None and value < minimum:
        raise HardwareModelError(
            f"{context}.{key} must be >= {minimum:g}, got {value!r}"
        )
    if maximum is not None and value > maximum:
        raise HardwareModelError(
            f"{context}.{key} must be <= {maximum:g}, got {value!r}"
        )
    return int(value) if integer else float(value)


def _positive(
    mapping: dict[str, Any],
    key: str,
    context: str,
    *,
    integer: bool = False,
) -> int | float:
    value = _number(
        mapping,
        key,
        context,
        integer=integer,
        minimum=0,
    )
    if value <= 0:
        raise HardwareModelError(f"{context}.{key} must be > 0")
    return value


def normalize_config(
    raw: dict[str, Any],
    *,
    default_name: str = "config",
) -> dict[str, Any]:
    """Validate and normalize one hardware assumption object."""

    config = dict(_mapping(raw, "configuration"))
    name = config.get("name", default_name)
    if not isinstance(name, str) or not name.strip():
        raise HardwareModelError("configuration.name must be a non-empty string")
    config["name"] = name.strip()

    config["frequency_hz"] = _positive(
        config, "frequency_hz", "configuration"
    )
    config["issue_width"] = _positive(
        config, "issue_width", "configuration", integer=True
    )
    config["fetch_bytes_per_cycle"] = _positive(
        config, "fetch_bytes_per_cycle", "configuration"
    )
    config["read_ports"] = _positive(
        config, "read_ports", "configuration", integer=True
    )
    config["write_ports"] = _positive(
        config, "write_ports", "configuration", integer=True
    )
    for key in (
        "redirect_penalty_cycles",
        "patch_penalty_cycles",
        "control_penalty_cycles",
    ):
        config[key] = _number(
            config, key, "configuration", minimum=0
        )
    config["sram_bytes"] = _positive(
        config, "sram_bytes", "configuration", integer=True
    )
    config["dram_bandwidth_Bps"] = _positive(
        config, "dram_bandwidth_Bps", "configuration"
    )

    config["instruction_bytes"] = _positive(
        config, "instruction_bytes", "configuration", integer=True
    ) if "instruction_bytes" in config else 12
    config["word_bytes"] = _positive(
        config, "word_bytes", "configuration", integer=True
    ) if "word_bytes" in config else 4
    config["lane_utilization_threshold"] = _number(
        config,
        "lane_utilization_threshold",
        "configuration",
        minimum=0,
        maximum=1,
    ) if "lane_utilization_threshold" in config else 0.75
    config["penalty_share_threshold"] = _number(
        config,
        "penalty_share_threshold",
        "configuration",
        minimum=0,
        maximum=1,
    ) if "penalty_share_threshold" in config else 0.20
    if config["lane_utilization_threshold"] <= 0:
        raise HardwareModelError(
            "configuration.lane_utilization_threshold must be > 0"
        )
    if config["penalty_share_threshold"] <= 0:
        raise HardwareModelError(
            "configuration.penalty_share_threshold must be > 0"
        )

    if "energy_coefficients" in config:
        energy = _mapping(
            config["energy_coefficients"],
            "configuration.energy_coefficients",
        )
        unknown = sorted(set(energy) - set(ENERGY_FIELDS))
        if unknown:
            raise HardwareModelError(
                "configuration.energy_coefficients has unknown fields: "
                + ", ".join(unknown)
            )
        normalized_energy: dict[str, float] = {}
        for key in ENERGY_FIELDS:
            if key in energy:
                normalized_energy[key] = _number(
                    energy,
                    key,
                    "configuration.energy_coefficients",
                    minimum=0,
                )
        config["energy_coefficients"] = normalized_energy

    return config


def normalize_workload(raw: dict[str, Any]) -> dict[str, Any]:
    """Validate one measured workload from profile_bench.json."""

    workload = dict(_mapping(raw, "workload"))
    case = workload.get("case")
    if not isinstance(case, str) or not case.strip():
        raise HardwareModelError("workload.case must be a non-empty string")
    workload["case"] = case.strip()

    for key in (
        "model",
        "instructions",
        "steps",
        "lanes",
        "code_bytes",
        "memory_bytes",
        "word_reads",
        "word_writes",
        "code_writes",
        "pc_redirects",
        "control_ops",
        "lane_ops",
        "data_ops",
        "lane_slots",
        "data_lane_ops",
        "masked_noops",
    ):
        workload[key] = _number(
            workload, key, f"workload {case!r}", integer=True, minimum=0
        )
    if workload["lanes"] <= 0:
        raise HardwareModelError(
            f"workload {case!r}.lanes must be > 0"
        )

    return workload


def load_profile(path: pathlib.Path | str) -> dict[str, Any]:
    profile_path = pathlib.Path(path)
    try:
        raw = json.loads(profile_path.read_text(encoding="utf-8"))
    except OSError as error:
        raise HardwareModelError(
            f"cannot read profile {profile_path}: {error}"
        ) from error
    except json.JSONDecodeError as error:
        raise HardwareModelError(
            f"invalid JSON in profile {profile_path}: {error}"
        ) from error

    profile = _mapping(raw, str(profile_path))
    cases = profile.get("cases")
    if not isinstance(cases, list) or not cases:
        raise HardwareModelError(
            f"profile {profile_path} must contain a non-empty 'cases' array"
        )

    normalized_cases = []
    seen = set()
    for index, case in enumerate(cases):
        try:
            normalized = normalize_workload(case)
        except HardwareModelError as error:
            raise HardwareModelError(
                f"{profile_path}: cases[{index}]: {error}"
            ) from error
        if normalized["case"] in seen:
            raise HardwareModelError(
                f"{profile_path}: duplicate workload "
                f"{normalized['case']!r}"
            )
        seen.add(normalized["case"])
        normalized_cases.append(normalized)

    result = dict(profile)
    result["cases"] = normalized_cases
    return result


def load_config(path: pathlib.Path | str) -> dict[str, Any]:
    config_path = pathlib.Path(path)
    try:
        raw = json.loads(config_path.read_text(encoding="utf-8"))
    except OSError as error:
        raise HardwareModelError(
            f"cannot read config {config_path}: {error}"
        ) from error
    except json.JSONDecodeError as error:
        raise HardwareModelError(
            f"invalid JSON in config {config_path}: {error}"
        ) from error
    try:
        return normalize_config(raw, default_name=config_path.stem)
    except HardwareModelError as error:
        raise HardwareModelError(f"{config_path}: {error}") from error


def load_configs(paths: list[pathlib.Path | str]) -> list[dict[str, Any]]:
    configs = [load_config(path) for path in paths]
    names = [config["name"] for config in configs]
    duplicates = sorted({name for name in names if names.count(name) > 1})
    if duplicates:
        raise HardwareModelError(
            "duplicate configuration names: " + ", ".join(duplicates)
        )
    return configs


def _ceil_div(numerator: int, denominator: int) -> int:
    return (numerator + denominator - 1) // denominator


def _ceil_ratio(numerator: float, denominator: float) -> int:
    return int(math.ceil(numerator / denominator))


def _diagnostic(
    kind: str,
    severity: str,
    score: float,
    priority: int,
    detail: str,
    metrics: dict[str, Any],
) -> dict[str, Any]:
    return {
        "kind": kind,
        "severity": severity,
        "score": score,
        "priority": priority,
        "detail": detail,
        "metrics": metrics,
    }


def _diagnose(
    workload: dict[str, Any],
    config: dict[str, Any],
    projected: dict[str, Any],
) -> list[dict[str, Any]]:
    diagnostics: list[dict[str, Any]] = []
    sram_required = projected["sram_required_bytes"]
    sram_available = config["sram_bytes"]
    if sram_required > sram_available:
        ratio = sram_required / sram_available
        diagnostics.append(
            _diagnostic(
                "SRAM",
                "critical",
                ratio,
                3,
                f"measured code lower bound {sram_required} B exceeds "
                f"SRAM capacity {sram_available} B",
                {
                    "required_bytes": sram_required,
                    "available_bytes": sram_available,
                    "pressure": ratio,
                },
            )
        )

    bandwidth_req = projected["bandwidth_req"]
    bandwidth_limit = config["dram_bandwidth_Bps"]
    if bandwidth_req > bandwidth_limit:
        ratio = bandwidth_req / bandwidth_limit
        diagnostics.append(
            _diagnostic(
                "bandwidth",
                "critical",
                ratio,
                3,
                f"projected logical bandwidth {bandwidth_req:.6g} B/s "
                f"exceeds DRAM limit {bandwidth_limit:.6g} B/s",
                {
                    "required_Bps": bandwidth_req,
                    "available_Bps": bandwidth_limit,
                    "pressure": ratio,
                },
            )
        )

    cycles = max(projected["cycles_proxy"], 1)
    threshold = config["penalty_share_threshold"]
    penalty_specs = (
        (
            "redirects",
            projected["redirect_penalty_cycles"],
            workload["pc_redirects"],
            config["redirect_penalty_cycles"],
            "PC redirects",
        ),
        (
            "patches",
            projected["patch_penalty_cycles"],
            workload["code_writes"],
            config["patch_penalty_cycles"],
            "self-modifying code patches",
        ),
        (
            "control",
            projected["control_penalty_cycles"],
            workload["control_ops"],
            config["control_penalty_cycles"],
            "control operations",
        ),
    )
    for kind, penalty_cycles, count, unit_cycles, label in penalty_specs:
        share = penalty_cycles / cycles
        if penalty_cycles > 0 and share >= threshold:
            diagnostics.append(
                _diagnostic(
                    kind,
                    "warning",
                    share / threshold,
                    2,
                    f"{label} add {penalty_cycles} projected cycles "
                    f"({share:.1%} of cycles)",
                    {
                        "count": count,
                        "cycles_per_event": unit_cycles,
                        "penalty_cycles": penalty_cycles,
                        "share_of_cycles": share,
                        "threshold": threshold,
                    },
                )
            )

    port_cycles = max(
        projected["read_port_cycles"],
        projected["write_port_cycles"],
    )
    issue_fetch_floor = max(
        projected["issue_cycles"],
        projected["fetch_cycles"],
        1,
    )
    if port_cycles >= issue_fetch_floor:
        pressure = port_cycles / issue_fetch_floor
        diagnostics.append(
            _diagnostic(
                "ports",
                "binding" if pressure == 1 else "warning",
                pressure,
                1,
                f"memory ports require {port_cycles} cycles versus "
                f"issue/fetch floor {issue_fetch_floor}",
                {
                    "read_port_cycles": projected["read_port_cycles"],
                    "write_port_cycles": projected["write_port_cycles"],
                    "issue_fetch_floor_cycles": issue_fetch_floor,
                    "pressure": pressure,
                },
            )
        )

    utilization = projected["utilization"]
    lane_threshold = config["lane_utilization_threshold"]
    if (
        workload["model"] == 4
        and workload["lanes"] > 1
        and utilization < lane_threshold
    ):
        diagnostics.append(
            _diagnostic(
                "lane-underutilization",
                "warning",
                (lane_threshold - utilization) / lane_threshold,
                2,
                f"SIMD active-lane fraction {utilization:.1%} is below "
                f"the configured {lane_threshold:.1%} threshold",
                {
                    "utilization": utilization,
                    "threshold": lane_threshold,
                    "lane_slots": workload["lane_slots"],
                    "active_data_lanes": workload["data_lane_ops"],
                },
            )
        )

    return diagnostics


def _project_normalized_workload(
    workload: dict[str, Any],
    config: dict[str, Any],
) -> dict[str, Any]:
    issue_cycles = _ceil_div(
        workload["steps"], int(config["issue_width"])
    )
    instruction_fetch_bytes = (
        workload["steps"] * int(config["instruction_bytes"])
    )
    fetch_cycles = _ceil_ratio(
        instruction_fetch_bytes,
        float(config["fetch_bytes_per_cycle"]),
    )
    read_port_cycles = _ceil_div(
        workload["word_reads"], int(config["read_ports"])
    )
    write_port_cycles = _ceil_div(
        workload["word_writes"], int(config["write_ports"])
    )
    base_cycles = max(
        issue_cycles,
        fetch_cycles,
        read_port_cycles,
        write_port_cycles,
    )

    redirect_penalty_cycles = int(
        workload["pc_redirects"] * config["redirect_penalty_cycles"]
    )
    patch_penalty_cycles = int(
        workload["code_writes"] * config["patch_penalty_cycles"]
    )
    control_penalty_cycles = int(
        workload["control_ops"] * config["control_penalty_cycles"]
    )
    cycles_proxy = (
        base_cycles
        + redirect_penalty_cycles
        + patch_penalty_cycles
        + control_penalty_cycles
    )

    data_read_bytes = workload["word_reads"] * int(config["word_bytes"])
    data_write_bytes = workload["word_writes"] * int(config["word_bytes"])
    logical_bytes = (
        instruction_fetch_bytes + data_read_bytes + data_write_bytes
    )
    time_at_freq = (
        cycles_proxy / float(config["frequency_hz"])
        if cycles_proxy
        else 0.0
    )
    bandwidth_req = (
        logical_bytes / time_at_freq if time_at_freq else 0.0
    )

    sram_required_bytes = workload["code_bytes"]
    sram_fit = sram_required_bytes <= config["sram_bytes"]

    if workload["model"] == 4:
        lane_slots = workload["lane_slots"]
        utilization = (
            workload["data_lane_ops"] / lane_slots if lane_slots else 0.0
        )
        utilization = min(max(utilization, 0.0), 1.0)
        total_slots = workload["steps"] * workload["lanes"]
        total_utilization = (
            workload["data_lane_ops"] / total_slots if total_slots else 0.0
        )
        total_utilization = min(max(total_utilization, 0.0), 1.0)
        utilization_metric = "data_lane_ops / lane_slots"
    else:
        utilization = 1.0 if workload["steps"] else 0.0
        total_utilization = utilization
        utilization_metric = "not applicable outside model 4"

    projected = {
        "issue_cycles": issue_cycles,
        "instruction_fetch_bytes": instruction_fetch_bytes,
        "fetch_cycles": fetch_cycles,
        "read_port_cycles": read_port_cycles,
        "write_port_cycles": write_port_cycles,
        "base_cycles": base_cycles,
        "redirect_penalty_cycles": redirect_penalty_cycles,
        "patch_penalty_cycles": patch_penalty_cycles,
        "control_penalty_cycles": control_penalty_cycles,
        "cycles_proxy": cycles_proxy,
        "data_read_bytes": data_read_bytes,
        "data_write_bytes": data_write_bytes,
        "logical_bytes": logical_bytes,
        "time_at_freq": time_at_freq,
        "bandwidth_req": bandwidth_req,
        "sram_required_bytes": sram_required_bytes,
        "sram_fit": sram_fit,
        "sram_footprint_basis": (
            "measured code_bytes lower bound; data live set is not traced"
        ),
        "utilization": utilization,
        "total_utilization": total_utilization,
        "utilization_metric": utilization_metric,
    }

    if "energy_coefficients" in config:
        energy = config["energy_coefficients"]
        energy_proxy_pj = (
            cycles_proxy * energy.get("pj_per_cycle", 0.0)
            + logical_bytes * energy.get("pj_per_logical_byte", 0.0)
            + workload["pc_redirects"]
            * energy.get("pj_per_redirect", 0.0)
            + workload["code_writes"] * energy.get("pj_per_patch", 0.0)
            + workload["control_ops"]
            * energy.get("pj_per_control_op", 0.0)
        )
        projected["energy_proxy_pj"] = energy_proxy_pj

    diagnostics = _diagnose(workload, config, projected)
    if diagnostics:
        primary = max(
            diagnostics,
            key=lambda item: (
                item["priority"],
                item["score"],
                item["kind"],
            ),
        )
        bottleneck = primary["kind"]
    else:
        primary = None
        bottleneck = "balanced"

    measured = {
        "vm_ms": workload.get("vm_ms"),
        "instructions": workload["instructions"],
        "steps": workload["steps"],
        "word_reads": workload["word_reads"],
        "word_writes": workload["word_writes"],
        "code_writes": workload["code_writes"],
        "pc_redirects": workload["pc_redirects"],
        "control_ops": workload["control_ops"],
        "lane_ops": workload["lane_ops"],
        "data_ops": workload["data_ops"],
        "lane_slots": workload["lane_slots"],
        "data_lane_ops": workload["data_lane_ops"],
        "masked_noops": workload["masked_noops"],
        "lanes": workload["lanes"],
        "code_bytes": workload["code_bytes"],
        "memory_bytes": workload["memory_bytes"],
    }

    return {
        "config": config["name"],
        "workload": workload["case"],
        "kind": workload.get("kind", ""),
        "model": workload["model"],
        "cycles_proxy": cycles_proxy,
        "time_at_freq": time_at_freq,
        "logical_bytes": logical_bytes,
        "bandwidth_req": bandwidth_req,
        "sram_fit": sram_fit,
        "sram_required_bytes": sram_required_bytes,
        "sram_footprint_basis": (
            "measured code_bytes lower bound; data live set is not traced"
        ),
        "bottleneck": bottleneck,
        "utilization": utilization,
        "total_utilization": total_utilization,
        "utilization_metric": utilization_metric,
        "diagnostics": diagnostics,
        "evidence": {
            "measured": measured,
            "projected": projected,
        },
        "assumptions": config,
    }


def project_workload(
    workload: dict[str, Any],
    config: dict[str, Any],
) -> dict[str, Any]:
    """Project one workload with one configuration."""

    normalized_workload = normalize_workload(workload)
    normalized_config = normalize_config(
        config,
        default_name=str(config.get("name", "config")),
    )
    return _project_normalized_workload(
        normalized_workload, normalized_config
    )


def evaluate(
    profile: dict[str, Any],
    configs: list[dict[str, Any]],
    *,
    profile_path: str | pathlib.Path | None = None,
    workloads: list[str] | None = None,
) -> dict[str, Any]:
    """Build a measured-plus-projected report for all selected workloads."""

    if not configs:
        raise HardwareModelError("at least one configuration is required")
    normalized_configs = [
        normalize_config(
            config,
            default_name=str(config.get("name", "config")),
        )
        for config in configs
    ]
    names = [config["name"] for config in normalized_configs]
    if len(set(names)) != len(names):
        raise HardwareModelError("configuration names must be unique")

    cases = [
        normalize_workload(case)
        for case in _mapping(profile, "profile").get("cases", [])
    ]
    if not cases:
        raise HardwareModelError("profile contains no workloads")

    selected = set(workloads or [])
    available = {case["case"] for case in cases}
    unknown = sorted(selected - available)
    if unknown:
        raise HardwareModelError(
            "unknown workload(s): " + ", ".join(unknown)
        )
    if selected:
        cases = [case for case in cases if case["case"] in selected]

    projections = []
    for config in normalized_configs:
        for workload in cases:
            projections.append(
                _project_normalized_workload(workload, config)
            )

    environment = profile.get("environment", {})
    measured_at = (
        environment.get("measured_at")
        if isinstance(environment, dict)
        else None
    )
    return {
        "schema": SCHEMA,
        "evidence_level": "projection_from_measured_profile",
        "disclaimer": (
            "cycles_proxy, time_at_freq, bandwidth_req, and energy are "
            "analytical projections under the supplied assumptions. They "
            "are not silicon measurements or claims about a real chip."
        ),
        "profile": {
            "path": (
                str(pathlib.Path(profile_path).resolve())
                if profile_path is not None
                else None
            ),
            "measured_at": measured_at,
            "environment": environment,
        },
        "units": {
            "cycles_proxy": "cycles",
            "time_at_freq": "seconds",
            "logical_bytes": "bytes",
            "bandwidth_req": "bytes/second",
            "sram_required_bytes": "bytes",
            "sram_bytes": "bytes",
            "dram_bandwidth_Bps": "bytes/second",
            "energy_proxy_pj": "picojoules",
        },
        "configs": [
            {"name": config["name"], "assumptions": config}
            for config in normalized_configs
        ],
        "projections": projections,
    }


def _csv_value(value: Any) -> Any:
    if value is None:
        return ""
    if isinstance(value, bool):
        return "true" if value else "false"
    return value


def report_to_csv(report: dict[str, Any]) -> str:
    output = io.StringIO()
    writer = csv.DictWriter(
        output,
        fieldnames=CSV_FIELDS,
        lineterminator="\n",
    )
    writer.writeheader()
    for projection in report["projections"]:
        measured = projection["evidence"]["measured"]
        projected = projection["evidence"]["projected"]
        row = {
            "config": projection["config"],
            "workload": projection["workload"],
            "kind": projection["kind"],
            "model": projection["model"],
            "measured_vm_ms": measured["vm_ms"],
            "measured_instructions": measured["instructions"],
            "measured_steps": measured["steps"],
            "measured_word_reads": measured["word_reads"],
            "measured_word_writes": measured["word_writes"],
            "measured_code_writes": measured["code_writes"],
            "measured_pc_redirects": measured["pc_redirects"],
            "measured_control_ops": measured["control_ops"],
            "measured_lane_ops": measured["lane_ops"],
            "measured_data_ops": measured["data_ops"],
            "measured_lane_slots": measured["lane_slots"],
            "measured_data_lane_ops": measured["data_lane_ops"],
            "measured_masked_noops": measured["masked_noops"],
            "measured_lanes": measured["lanes"],
            "measured_code_bytes": measured["code_bytes"],
            "cycles_proxy": projection["cycles_proxy"],
            "time_at_freq": projection["time_at_freq"],
            "logical_bytes": projection["logical_bytes"],
            "bandwidth_req": projection["bandwidth_req"],
            "sram_fit": projection["sram_fit"],
            "sram_required_bytes": projection["sram_required_bytes"],
            "sram_footprint_basis": projection["sram_footprint_basis"],
            "bottleneck": projection["bottleneck"],
            "utilization": projection["utilization"],
            "total_utilization": projection["total_utilization"],
            "issue_cycles": projected["issue_cycles"],
            "fetch_cycles": projected["fetch_cycles"],
            "read_port_cycles": projected["read_port_cycles"],
            "write_port_cycles": projected["write_port_cycles"],
            "redirect_penalty_cycles": projected[
                "redirect_penalty_cycles"
            ],
            "patch_penalty_cycles": projected["patch_penalty_cycles"],
            "control_penalty_cycles": projected[
                "control_penalty_cycles"
            ],
            "energy_proxy_pj": projected.get("energy_proxy_pj"),
            "diagnostics": json.dumps(
                [
                    {
                        "kind": item["kind"],
                        "severity": item["severity"],
                        "score": item["score"],
                        "detail": item["detail"],
                    }
                    for item in projection["diagnostics"]
                ],
                separators=(",", ":"),
            ),
        }
        writer.writerow(
            {key: _csv_value(row.get(key)) for key in CSV_FIELDS}
        )
    return output.getvalue()


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Project measured OISC profiles onto parameterized hardware "
            "assumptions. Outputs are projections, not chip measurements."
        )
    )
    parser.add_argument(
        "--profile",
        type=pathlib.Path,
        default=DEFAULT_PROFILE,
        help=f"profile JSON (default: {DEFAULT_PROFILE})",
    )
    parser.add_argument(
        "--config",
        type=pathlib.Path,
        nargs="+",
        action="extend",
        required=True,
        help="one or more hardware configuration JSON files",
    )
    parser.add_argument(
        "--workload",
        nargs="+",
        action="extend",
        help="optional workload names to include",
    )
    parser.add_argument(
        "--format",
        choices=("json", "csv"),
        default="json",
        help="output format (default: json)",
    )
    parser.add_argument(
        "--output",
        type=pathlib.Path,
        help="write output to a file instead of stdout",
    )
    parser.add_argument(
        "--compact",
        action="store_true",
        help="emit compact JSON instead of indented JSON",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        profile = load_profile(args.profile)
        configs = load_configs(args.config)
        report = evaluate(
            profile,
            configs,
            profile_path=args.profile,
            workloads=args.workload,
        )
        if args.format == "csv":
            text = report_to_csv(report)
        elif args.compact:
            text = json.dumps(
                report, separators=(",", ":"), sort_keys=True
            ) + "\n"
        else:
            text = json.dumps(report, indent=2, sort_keys=True) + "\n"
        if args.output:
            args.output.write_text(text, encoding="utf-8")
        else:
            sys.stdout.write(text)
        return 0
    except (HardwareModelError, OSError) as error:
        print(f"hardware_model: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
