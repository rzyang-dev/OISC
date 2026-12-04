#!/usr/bin/env python3
"""Solve for zero-penalty hardware resource envelopes from profiles.

The input counters are measurements from the OISC VM.  The output is a lower
bound under an intentionally simple throughput model, not a chip prediction.
"""

from __future__ import annotations

import argparse
import csv
import io
import json
import math
import pathlib
import sys
from decimal import Decimal, InvalidOperation
from fractions import Fraction
from typing import Any


ROOT = pathlib.Path(__file__).resolve().parents[1]
DEFAULT_PROFILE = ROOT / "benchmarks" / "results" / "profile_bench.json"
DEFAULT_TARGET_TIME_US = Decimal("100")
DEFAULT_FREQUENCY_HZ = Decimal("1000000000")
DEFAULT_INSTRUCTION_BYTES = 12
DEFAULT_WORD_BYTES = 4
SCHEMA = "oisc-hardware-envelope-v1"

REQUIRED_COUNTER_FIELDS = (
    "steps",
    "word_reads",
    "word_writes",
    "code_bytes",
)

CSV_FIELDS = (
    "target_time_us",
    "frequency_hz",
    "available_cycles",
    "workload",
    "kind",
    "model",
    "lanes",
    "steps",
    "instruction_bytes",
    "fetch_bytes",
    "word_reads",
    "word_writes",
    "word_bytes",
    "read_bytes",
    "write_bytes",
    "issue_width",
    "fetch_bytes_per_cycle",
    "read_ports",
    "write_ports",
    "fetch_bandwidth_Bps",
    "read_bandwidth_Bps",
    "write_bandwidth_Bps",
    "aggregate_bandwidth_Bps",
    "sram_bytes_min",
    "bottleneck",
    "bottleneck_pressure",
    "bottleneck_ties",
)

MISSING = object()


class HardwareEnvelopeError(ValueError):
    """Raised when a profile or command-line input is invalid."""


def _mapping(value: Any, context: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise HardwareEnvelopeError(f"{context} must be a JSON object")
    return value


def _fraction(value: Any, context: str) -> Fraction:
    """Convert a finite numeric input to an exact rational value."""

    if isinstance(value, bool) or not isinstance(
        value, (int, float, Decimal)
    ):
        raise HardwareEnvelopeError(f"{context} must be a finite number")
    if isinstance(value, float) and not math.isfinite(value):
        raise HardwareEnvelopeError(f"{context} must be finite")
    if isinstance(value, Decimal) and not value.is_finite():
        raise HardwareEnvelopeError(f"{context} must be finite")
    try:
        decimal_value = (
            value if isinstance(value, Decimal) else Decimal(str(value))
        )
        return Fraction(decimal_value)
    except (InvalidOperation, ValueError, ZeroDivisionError) as error:
        raise HardwareEnvelopeError(
            f"{context} must be a finite number"
        ) from error


def _positive_fraction(value: Any, context: str) -> Fraction:
    result = _fraction(value, context)
    if result <= 0:
        raise HardwareEnvelopeError(f"{context} must be > 0")
    return result


def _counter(
    mapping: dict[str, Any],
    key: str,
    context: str,
    *,
    required: bool = True,
    positive: bool = False,
) -> int | None:
    value = mapping.get(key, MISSING)
    if value is MISSING:
        if required:
            raise HardwareEnvelopeError(
                f"{context} is missing required field {key!r}"
            )
        return None
    if isinstance(value, bool) or not isinstance(value, int):
        raise HardwareEnvelopeError(f"{context}.{key} must be an integer")
    minimum = 1 if positive else 0
    if value < minimum:
        comparator = "> 0" if positive else ">= 0"
        raise HardwareEnvelopeError(
            f"{context}.{key} must be {comparator}, got {value!r}"
        )
    return value


def normalize_workload(raw: dict[str, Any]) -> dict[str, Any]:
    """Validate one profile case and retain the counters used by the model."""

    workload = dict(_mapping(raw, "workload"))
    case = workload.get("case")
    if not isinstance(case, str) or not case.strip():
        raise HardwareEnvelopeError(
            "workload.case must be a non-empty string"
        )
    workload["case"] = case.strip()

    for key in REQUIRED_COUNTER_FIELDS:
        workload[key] = _counter(
            workload, key, f"workload {workload['case']!r}"
        )

    for key in ("model",):
        optional = _counter(
            workload,
            key,
            f"workload {workload['case']!r}",
            required=False,
        )
        if optional is not None:
            workload[key] = optional

    lanes = _counter(
        workload,
        "lanes",
        f"workload {workload['case']!r}",
        required=False,
        positive=True,
    )
    if lanes is not None:
        workload["lanes"] = lanes

    kind = workload.get("kind", "")
    if not isinstance(kind, str):
        raise HardwareEnvelopeError(
            f"workload {workload['case']!r}.kind must be a string"
        )
    workload["kind"] = kind
    return workload


def normalize_profile(raw: dict[str, Any]) -> dict[str, Any]:
    """Validate a profile document and reject duplicate workload names."""

    profile = dict(_mapping(raw, "profile"))
    cases = profile.get("cases")
    if not isinstance(cases, list) or not cases:
        raise HardwareEnvelopeError(
            "profile must contain a non-empty 'cases' array"
        )

    normalized_cases = []
    seen = set()
    for index, case in enumerate(cases):
        try:
            normalized = normalize_workload(case)
        except HardwareEnvelopeError as error:
            raise HardwareEnvelopeError(
                f"profile.cases[{index}]: {error}"
            ) from error
        name = normalized["case"]
        if name in seen:
            raise HardwareEnvelopeError(
                f"profile contains duplicate workload {name!r}"
            )
        seen.add(name)
        normalized_cases.append(normalized)

    environment = profile.get("environment", {})
    if not isinstance(environment, dict):
        raise HardwareEnvelopeError("profile.environment must be an object")
    profile["environment"] = environment
    profile["cases"] = normalized_cases
    return profile


def load_profile(path: pathlib.Path | str) -> dict[str, Any]:
    profile_path = pathlib.Path(path)
    try:
        raw = json.loads(profile_path.read_text(encoding="utf-8"))
    except OSError as error:
        raise HardwareEnvelopeError(
            f"cannot read profile {profile_path}: {error}"
        ) from error
    except json.JSONDecodeError as error:
        raise HardwareEnvelopeError(
            f"invalid JSON in profile {profile_path}: {error}"
        ) from error
    try:
        return normalize_profile(raw)
    except HardwareEnvelopeError as error:
        raise HardwareEnvelopeError(f"{profile_path}: {error}") from error


def _ceil_div(numerator: int, denominator: int) -> int:
    if denominator <= 0:
        raise HardwareEnvelopeError("denominator must be > 0")
    return (numerator + denominator - 1) // denominator


def _ceil_fraction(value: Fraction) -> int:
    return -((-value.numerator) // value.denominator)


def _json_number(value: Fraction) -> int | float | str:
    if value.denominator == 1:
        return value.numerator
    as_float = float(value)
    if math.isfinite(as_float):
        return as_float
    return f"{value.numerator}/{value.denominator}"


def _select_workloads(
    cases: list[dict[str, Any]],
    workloads: list[str] | None,
) -> list[dict[str, Any]]:
    selected = workloads or []
    if any(not isinstance(name, str) or not name for name in selected):
        raise HardwareEnvelopeError(
            "--workload values must be non-empty strings"
        )
    available = {case["case"] for case in cases}
    unknown = sorted(set(selected) - available)
    if unknown:
        raise HardwareEnvelopeError(
            "unknown workload(s): " + ", ".join(unknown)
        )
    if selected:
        wanted = set(selected)
        cases = [case for case in cases if case["case"] in wanted]
    return cases


def _resource_bottleneck(
    steps: int,
    fetch_bytes: int,
    word_reads: int,
    word_writes: int,
    available_cycles: int,
) -> tuple[str, Fraction, list[str], dict[str, Fraction]]:
    pressures = {
        "issue": Fraction(steps, available_cycles),
        "fetch": Fraction(fetch_bytes, available_cycles),
        "read": Fraction(word_reads, available_cycles),
        "write": Fraction(word_writes, available_cycles),
    }
    highest = max(pressures.values())
    if highest == 0:
        return "none", highest, [], pressures
    ties = [
        name
        for name in ("issue", "fetch", "read", "write")
        if pressures[name] == highest
    ]
    return ties[0], highest, ties, pressures


def build_report(
    raw_profile: dict[str, Any],
    *,
    target_time_us: Any = DEFAULT_TARGET_TIME_US,
    frequency_hz: Any = DEFAULT_FREQUENCY_HZ,
    workloads: list[str] | None = None,
    profile_path: pathlib.Path | str | None = None,
) -> dict[str, Any]:
    """Build a zero-penalty resource envelope for selected workloads."""

    profile = normalize_profile(raw_profile)
    target_us = _positive_fraction(
        target_time_us, "--target-time-us"
    )
    frequency = _positive_fraction(frequency_hz, "--frequency-hz")
    target_seconds = target_us / 1_000_000

    exact_cycles = target_seconds * frequency
    available_cycles = exact_cycles.numerator // exact_cycles.denominator
    if available_cycles < 1:
        raise HardwareEnvelopeError(
            "target budget is too short: target_time_us * frequency_hz / "
            "1e6 resolves to zero whole cycles; increase the target time "
            "or frequency"
        )

    cases = _select_workloads(profile["cases"], workloads)
    output_cases = []
    for workload in cases:
        steps = workload["steps"]
        word_reads = workload["word_reads"]
        word_writes = workload["word_writes"]
        fetch_bytes = steps * DEFAULT_INSTRUCTION_BYTES
        read_bytes = word_reads * DEFAULT_WORD_BYTES
        write_bytes = word_writes * DEFAULT_WORD_BYTES
        total_bytes = fetch_bytes + read_bytes + write_bytes

        (
            bottleneck,
            bottleneck_pressure,
            bottleneck_ties,
            pressures,
        ) = _resource_bottleneck(
            steps,
            fetch_bytes,
            word_reads,
            word_writes,
            available_cycles,
        )

        output_cases.append(
            {
                "workload": workload["case"],
                "kind": workload["kind"],
                "model": workload.get("model"),
                "lanes": workload.get("lanes"),
                "available_cycles": available_cycles,
                "issue_width": _ceil_div(steps, available_cycles),
                "fetch_bytes_per_cycle": _ceil_div(
                    fetch_bytes, available_cycles
                ),
                "read_ports": _ceil_div(
                    word_reads, available_cycles
                ),
                "write_ports": _ceil_div(
                    word_writes, available_cycles
                ),
                "read_bandwidth_Bps": _ceil_fraction(
                    Fraction(read_bytes) / target_seconds
                ),
                "write_bandwidth_Bps": _ceil_fraction(
                    Fraction(write_bytes) / target_seconds
                ),
                "fetch_bandwidth_Bps": _ceil_fraction(
                    Fraction(fetch_bytes) / target_seconds
                ),
                "aggregate_bandwidth_Bps": _ceil_fraction(
                    Fraction(total_bytes) / target_seconds
                ),
                "sram_bytes_min": workload["code_bytes"],
                "sram_basis": "measured code_bytes lower bound",
                "bottleneck": bottleneck,
                "bottleneck_pressure": _json_number(
                    bottleneck_pressure
                ),
                "bottleneck_ties": bottleneck_ties,
                "resource_pressure": {
                    name: _json_number(value)
                    for name, value in pressures.items()
                },
                "demand": {
                    "steps": steps,
                    "fetch_bytes": fetch_bytes,
                    "word_reads": word_reads,
                    "word_writes": word_writes,
                    "read_bytes": read_bytes,
                    "write_bytes": write_bytes,
                    "total_bytes": total_bytes,
                },
            }
        )

    measured_at = profile["environment"].get("measured_at")
    return {
        "schema": SCHEMA,
        "evidence_level": "zero_penalty_projection_from_measured_profile",
        "disclaimer": (
            "This is a lower-bound resource envelope derived from measured "
            "retired counters and arithmetic assumptions. It is not a "
            "silicon measurement or a prediction of unavoidable real-hardware "
            "resource usage."
        ),
        "profile": {
            "path": (
                str(pathlib.Path(profile_path).resolve())
                if profile_path is not None
                else None
            ),
            "measured_at": measured_at,
            "environment": profile["environment"],
            "available_workloads": len(profile["cases"]),
            "selected_workloads": len(output_cases),
        },
        "target": {
            "time_us": _json_number(target_us),
            "time_seconds": _json_number(target_seconds),
            "frequency_hz": _json_number(frequency),
            "available_cycles": available_cycles,
            "exact_cycles": _json_number(exact_cycles),
        },
        "assumptions": {
            "word_bytes": DEFAULT_WORD_BYTES,
            "instruction_bytes": DEFAULT_INSTRUCTION_BYTES,
            "cycle_budget": (
                "floor(target_time_us * frequency_hz / 1e6), using exact "
                "rational arithmetic; zero whole cycles is rejected"
            ),
            "integer_resource_requirements": (
                "ceil(total demand / available_cycles) for issue_width, "
                "fetch_bytes_per_cycle, read_ports, and write_ports"
            ),
            "integer_average_bandwidth": (
                "ceil(total bytes / target_time_seconds), reported in B/s"
            ),
            "bottleneck": (
                "resource with the largest unrounded demand per available "
                "cycle; exact ties are retained in bottleneck_ties"
            ),
            "sram": (
                "minimum SRAM is the measured executable code_bytes; the "
                "dynamic data live set is not traced"
            ),
            "zero_penalty": True,
        },
        "zero_penalty": {
            "enabled": True,
            "included": [
                "instruction issue",
                "instruction fetch",
                "operand reads",
                "operand writes",
            ],
            "excluded": [
                "PC redirect penalties",
                "self-modifying-code patch penalties",
                "control-operation penalties",
            ],
            "note": (
                "All dynamic penalties are deliberately set to zero. Results "
                "are a best-case lower bound, not a real-machine latency."
            ),
        },
        "unmodeled": [
            "pipeline fill, drain, hazards, and stalls",
            "cache and memory latency, misses, and bank conflicts",
            "simultaneous read/write and multi-port access conflicts",
            "shared bandwidth contention across concurrent workloads",
            "branch prediction, speculation, and penalty recovery",
            "dynamic data footprint beyond the measured code image",
            "clock frequency limits, area, energy, power, and thermal limits",
            "instruction encoding beyond the assumed fixed 12-byte fetch cost",
        ],
        "cases": output_cases,
    }


def report_to_csv(report: dict[str, Any]) -> str:
    output = io.StringIO()
    writer = csv.DictWriter(
        output,
        fieldnames=CSV_FIELDS,
        lineterminator="\n",
    )
    writer.writeheader()
    target_us = report["target"]["time_us"]
    frequency_hz = report["target"]["frequency_hz"]
    for case in report["cases"]:
        demand = case["demand"]
        row = {
            "target_time_us": target_us,
            "frequency_hz": frequency_hz,
            "available_cycles": case["available_cycles"],
            "workload": case["workload"],
            "kind": case["kind"],
            "model": case["model"],
            "lanes": case["lanes"],
            "steps": demand["steps"],
            "instruction_bytes": DEFAULT_INSTRUCTION_BYTES,
            "fetch_bytes": demand["fetch_bytes"],
            "word_reads": demand["word_reads"],
            "word_writes": demand["word_writes"],
            "word_bytes": DEFAULT_WORD_BYTES,
            "read_bytes": demand["read_bytes"],
            "write_bytes": demand["write_bytes"],
            "issue_width": case["issue_width"],
            "fetch_bytes_per_cycle": case["fetch_bytes_per_cycle"],
            "read_ports": case["read_ports"],
            "write_ports": case["write_ports"],
            "fetch_bandwidth_Bps": case["fetch_bandwidth_Bps"],
            "read_bandwidth_Bps": case["read_bandwidth_Bps"],
            "write_bandwidth_Bps": case["write_bandwidth_Bps"],
            "aggregate_bandwidth_Bps": case[
                "aggregate_bandwidth_Bps"
            ],
            "sram_bytes_min": case["sram_bytes_min"],
            "bottleneck": case["bottleneck"],
            "bottleneck_pressure": case["bottleneck_pressure"],
            "bottleneck_ties": "|".join(case["bottleneck_ties"]),
        }
        writer.writerow(
            {
                key: "" if row[key] is None else row[key]
                for key in CSV_FIELDS
            }
        )
    return output.getvalue()


def _decimal_argument(text: str) -> Decimal:
    try:
        value = Decimal(text)
    except InvalidOperation as error:
        raise argparse.ArgumentTypeError(
            f"invalid numeric value: {text!r}"
        ) from error
    if not value.is_finite():
        raise argparse.ArgumentTypeError("value must be finite")
    return value


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=(
            "Compute zero-penalty hardware resource envelopes from measured "
            "OISC profiles."
        )
    )
    parser.add_argument(
        "--profile",
        type=pathlib.Path,
        default=DEFAULT_PROFILE,
        help=f"profile JSON (default: {DEFAULT_PROFILE})",
    )
    parser.add_argument(
        "--target-time-us",
        type=_decimal_argument,
        default=DEFAULT_TARGET_TIME_US,
        help="target latency in microseconds (default: 100)",
    )
    parser.add_argument(
        "--frequency-hz",
        type=_decimal_argument,
        default=DEFAULT_FREQUENCY_HZ,
        help="clock frequency in hertz (default: 1000000000)",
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
        "--workload",
        nargs="+",
        action="extend",
        help="optional workload names to include",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        profile = load_profile(args.profile)
        report = build_report(
            profile,
            target_time_us=args.target_time_us,
            frequency_hz=args.frequency_hz,
            workloads=args.workload,
            profile_path=args.profile,
        )
        if args.format == "csv":
            text = report_to_csv(report)
        else:
            text = json.dumps(report, indent=2) + "\n"

        if args.output:
            args.output.write_text(text, encoding="utf-8")
        else:
            sys.stdout.write(text)
        return 0
    except (HardwareEnvelopeError, OSError) as error:
        print(f"hardware_envelope: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
