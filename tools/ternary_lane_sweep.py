#!/usr/bin/env python3
"""Sweep SIMD lane widths for the packed ternary SUBLEQ kernel."""

import argparse
import csv
import json
import pathlib
import platform
import statistics
import tempfile
import time

import ternary_kernel_sweep as kernel_sweep


DEFAULT_COLUMNS = (64,)
DEFAULT_SPARSITIES = (0, 50, 90)
DEFAULT_LANE_WIDTHS = (2, 4, 8, 16, 32, 64)
DEFAULT_SEED = 1
DEFAULT_REPEATS = 5

CASE_FIELDS = (
    "lanes",
    "columns",
    "sparsity",
    "actual_sparsity",
    "steps",
    "control_ops",
    "data_ops",
    "lane_slots",
    "active_data_lanes",
    "masked_noops",
    "data_utilization_pct",
    "total_utilization_pct",
    "noop_instruction_pct",
    "code_bytes",
    "memory_bytes",
    "vm_median_us",
)

INTEGER_FIELDS = (
    "lanes",
    "columns",
    "sparsity",
    "steps",
    "control_ops",
    "data_ops",
    "lane_slots",
    "active_data_lanes",
    "masked_noops",
    "code_bytes",
    "memory_bytes",
)
PERCENT_FIELDS = (
    "actual_sparsity",
    "data_utilization_pct",
    "total_utilization_pct",
    "noop_instruction_pct",
)


def parse_integer_list(value):
    parts = value.split(",")
    if not parts or any(not part.strip() for part in parts):
        raise argparse.ArgumentTypeError("list must not be empty")
    try:
        values = tuple(int(part) for part in parts)
    except ValueError as error:
        raise argparse.ArgumentTypeError(str(error)) from error
    if len(set(values)) != len(values):
        raise argparse.ArgumentTypeError("values must be unique")
    return values


def parse_positive_integer_list(value):
    values = parse_integer_list(value)
    if any(item <= 0 for item in values):
        raise argparse.ArgumentTypeError("all values must be positive")
    return values


def parse_sparsity_list(value):
    values = parse_integer_list(value)
    if any(not 0 <= item <= 100 for item in values):
        raise argparse.ArgumentTypeError(
            "sparsity values must be between 0 and 100"
        )
    return values


def validate_parameters(columns, sparsities, lane_widths, repeats):
    for name, values in (
        ("columns", columns),
        ("lane_widths", lane_widths),
    ):
        if not values:
            raise ValueError(f"{name} must not be empty")
        if any(not isinstance(item, int) or item <= 0 for item in values):
            raise ValueError(f"{name} values must be positive integers")

    if not sparsities:
        raise ValueError("sparsities must not be empty")
    if any(
        not isinstance(item, int) or not 0 <= item <= 100
        for item in sparsities
    ):
        raise ValueError("sparsities must be integers between 0 and 100")
    if not isinstance(repeats, int) or repeats <= 0:
        raise ValueError("repeats must be positive")


def case_row(case, profile, vm_median_us):
    steps = profile["steps"]
    lanes = case["lanes"]
    lane_slots = profile["lane_slots"]
    active_data_lanes = profile["data_lane_ops"]
    masked_noops = profile["masked_noops"]
    actual_sparsity = (
        100.0 * case["zero_weights"] / case["total_weights"]
    )
    return {
        "lanes": lanes,
        "columns": case["columns"],
        "sparsity": case["sparsity_pct"],
        "actual_sparsity": actual_sparsity,
        "steps": steps,
        "control_ops": profile["control_ops"],
        "data_ops": profile["data_ops"],
        "lane_slots": lane_slots,
        "active_data_lanes": active_data_lanes,
        "masked_noops": masked_noops,
        "data_utilization_pct": (
            100.0 * active_data_lanes / lane_slots
        ),
        "total_utilization_pct": (
            100.0 * active_data_lanes / (steps * lanes)
        ),
        "noop_instruction_pct": 100.0 * masked_noops / steps,
        "code_bytes": profile["code_bytes"],
        "memory_bytes": profile["memory_bytes"],
        "vm_median_us": vm_median_us,
    }


def write_outputs(root, columns, sparsities, lane_widths, seed, repeats,
                  sqvm, rows):
    output_dir = root / "benchmarks" / "results"
    paper_dir = root / "paper" / "data"
    output_dir.mkdir(parents=True, exist_ok=True)
    paper_dir.mkdir(parents=True, exist_ok=True)

    csv_path = output_dir / "ternary_lane_sweep.csv"
    with csv_path.open("w", newline="") as file:
        writer = csv.DictWriter(
            file,
            fieldnames=CASE_FIELDS,
            lineterminator="\n",
        )
        writer.writeheader()
        writer.writerows(rows)

    payload = {
        "configuration": {
            "sqvm": str(sqvm),
            "columns": list(columns),
            "sparsities": list(sparsities),
            "lane_widths": list(lane_widths),
            "seed": seed,
            "repeats": repeats,
        },
        "environment": {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "python": platform.python_version(),
            "measured_at": time.strftime(
                "%Y-%m-%dT%H:%M:%SZ", time.gmtime()
            ),
        },
        "cases": rows,
    }
    json_path = output_dir / "ternary_lane_sweep.json"
    json_path.write_text(json.dumps(payload, indent=2) + "\n")

    dat_path = paper_dir / "ternary_lane_sweep.dat"
    dat_lines = [" ".join(CASE_FIELDS)]
    for row in rows:
        values = []
        for field in CASE_FIELDS:
            if field in INTEGER_FIELDS:
                values.append(str(row[field]))
            elif field in PERCENT_FIELDS:
                values.append(f"{row[field]:.6f}")
            else:
                values.append(f"{row[field]:.6f}")
        dat_lines.append(" ".join(values))
    dat_path.write_text("\n".join(dat_lines) + "\n")
    return csv_path, json_path, dat_path


def run_sweep(root, sqvm, columns=DEFAULT_COLUMNS,
              sparsities=DEFAULT_SPARSITIES,
              lane_widths=DEFAULT_LANE_WIDTHS, seed=DEFAULT_SEED,
              repeats=DEFAULT_REPEATS, timeout=60):
    columns = tuple(columns)
    sparsities = tuple(sparsities)
    lane_widths = tuple(lane_widths)
    validate_parameters(columns, sparsities, lane_widths, repeats)

    root = pathlib.Path(root).resolve()
    sqvm = kernel_sweep.resolve_sqvm(root, sqvm)
    rows = []

    with tempfile.TemporaryDirectory(
        prefix="oisc-ternary-lane-sweep-"
    ) as temp_name:
        temp = pathlib.Path(temp_name)
        for columns_value in columns:
            for sparsity in sparsities:
                for lanes in lane_widths:
                    case = kernel_sweep.make_case(
                        seed, lanes, columns_value, sparsity
                    )
                    expected = kernel_sweep.reference_model(
                        case["weights"], case["activations"]
                    )
                    expected_stdout = (
                        " ".join(str(value) for value in expected) + "\n"
                    )
                    stem = (
                        f"ternary_lane_l{lanes}_c{columns_value}_"
                        f"s{sparsity}"
                    )
                    source = temp / f"{stem}.sq"
                    image = temp / f"{stem}.slexe"
                    source.write_text(
                        kernel_sweep.assembly(
                            lanes, case["weights"], case["activations"]
                        )
                    )
                    kernel_sweep.run_command(
                        [sqvm, "asm", source, "-o", image],
                        expected=0,
                        timeout=timeout,
                    )

                    samples_us = []
                    profiles = []
                    for _ in range(repeats):
                        started = time.perf_counter_ns()
                        completed = kernel_sweep.run_command(
                            [sqvm, "run", image, "--profile-json"],
                            expected=kernel_sweep.EXIT_CODE,
                            timeout=timeout,
                        )
                        samples_us.append(
                            (time.perf_counter_ns() - started) / 1_000.0
                        )
                        actual_stdout = completed.stdout.decode(
                            errors="replace"
                        )
                        if actual_stdout != expected_stdout:
                            raise RuntimeError(
                                f"{stem}: stdout mismatch\n"
                                f"expected: {expected_stdout!r}\n"
                                f"actual:   {actual_stdout!r}"
                            )
                        profiles.append(
                            kernel_sweep.parse_profile(completed.stderr)
                        )

                    first = profiles[0]
                    if any(profile != first for profile in profiles[1:]):
                        raise RuntimeError(
                            f"{stem}: profile changed between runs"
                        )
                    active_lane_ops = (
                        case["total_weights"] - case["zero_weights"]
                    )
                    kernel_sweep.validate_profile(
                        first, lanes, columns_value, active_lane_ops
                    )
                    rows.append(
                        case_row(
                            case,
                            first,
                            statistics.median(samples_us),
                        )
                    )

    paths = write_outputs(
        root,
        columns,
        sparsities,
        lane_widths,
        seed,
        repeats,
        sqvm,
        rows,
    )
    return rows, paths


def main():
    parser = argparse.ArgumentParser(
        description=(
            "Sweep SIMD lane widths for the packed ternary SUBLEQ kernel."
        )
    )
    parser.add_argument(
        "--root",
        default=str(pathlib.Path(__file__).resolve().parents[1]),
    )
    parser.add_argument("--sqvm", default="build/sqvm")
    parser.add_argument(
        "--columns",
        type=parse_positive_integer_list,
        default=DEFAULT_COLUMNS,
    )
    parser.add_argument(
        "--sparsities",
        type=parse_sparsity_list,
        default=DEFAULT_SPARSITIES,
    )
    parser.add_argument(
        "--lane-widths",
        type=parse_positive_integer_list,
        default=DEFAULT_LANE_WIDTHS,
    )
    parser.add_argument("--seed", type=int, default=DEFAULT_SEED)
    parser.add_argument("--repeats", type=int, default=DEFAULT_REPEATS)
    parser.add_argument("--timeout", type=float, default=60.0)
    args = parser.parse_args()

    try:
        rows, paths = run_sweep(
            root=args.root,
            sqvm=args.sqvm,
            columns=args.columns,
            sparsities=args.sparsities,
            lane_widths=args.lane_widths,
            seed=args.seed,
            repeats=args.repeats,
            timeout=args.timeout,
        )
    except (FileNotFoundError, RuntimeError, ValueError) as error:
        parser.error(str(error))

    print(
        f"{'lanes':>5} {'col':>4} {'sparse%':>8} {'actual%':>8} "
        f"{'steps':>6} {'data%':>6} {'total%':>7} {'noop%':>7} "
        f"{'masked':>7} {'vm_us':>10}"
    )
    for row in rows:
        print(
            f"{row['lanes']:5d} {row['columns']:4d} "
            f"{row['sparsity']:8d} {row['actual_sparsity']:7.1f}% "
            f"{row['steps']:6d} {row['data_utilization_pct']:5.1f}% "
            f"{row['total_utilization_pct']:6.1f}% "
            f"{row['noop_instruction_pct']:6.1f}% "
            f"{row['masked_noops']:7d} {row['vm_median_us']:10.1f}"
        )
    for path in paths:
        print(f"wrote {path}")


if __name__ == "__main__":
    main()
