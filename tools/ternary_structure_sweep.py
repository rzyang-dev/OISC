#!/usr/bin/env python3
"""Compare element sparsity with column-structured sparse ternary kernels."""

import argparse
import csv
import json
import pathlib
import platform
import random
import statistics
import tempfile
import time

import ternary_kernel_sweep as kernel_sweep


DEFAULT_COLUMNS = (256, 1024, 4096)
DEFAULT_SPARSITIES = (0, 50, 90, 99)
DEFAULT_PATTERNS = ("element", "columns")
DEFAULT_MODES = ("mask", "skip")
DEFAULT_LANES = 4
DEFAULT_SEED = 1
DEFAULT_REPEATS = 3

CASE_FIELDS = (
    "pattern",
    "mode",
    "lanes",
    "columns",
    "sparsity",
    "actual_sparsity",
    "emitted_columns",
    "skipped_columns",
    "steps",
    "control_ops",
    "active_data_lanes",
    "lane_slots",
    "data_utilization_pct",
    "total_utilization_pct",
    "masked_noops",
    "step_reduction_vs_mask_pct",
    "code_bytes",
    "memory_bytes",
    "vm_median_us",
)


def parse_integer_list(value):
    parts = value.split(",")
    if not parts or any(not item.strip() for item in parts):
        raise argparse.ArgumentTypeError("list must not be empty")
    try:
        values = tuple(int(item) for item in parts)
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


def parse_pattern_list(value):
    values = tuple(item.strip() for item in value.split(",") if item.strip())
    if not values:
        raise argparse.ArgumentTypeError("list must not be empty")
    unknown = sorted(set(values) - set(DEFAULT_PATTERNS))
    if unknown:
        raise argparse.ArgumentTypeError(
            "unknown pattern(s): " + ", ".join(unknown)
        )
    if len(set(values)) != len(values):
        raise argparse.ArgumentTypeError("values must be unique")
    return values


def parse_mode_list(value):
    values = tuple(item.strip() for item in value.split(",") if item.strip())
    if not values:
        raise argparse.ArgumentTypeError("list must not be empty")
    unknown = sorted(set(values) - set(DEFAULT_MODES))
    if unknown:
        raise argparse.ArgumentTypeError(
            "unknown mode(s): " + ", ".join(unknown)
        )
    if len(set(values)) != len(values):
        raise argparse.ArgumentTypeError("values must be unique")
    return values


def zero_columns(weights):
    return [
        column
        for column in range(len(weights[0]))
        if all(row[column] == 0 for row in weights)
    ]


def make_case(seed, lanes, columns, sparsity, pattern):
    if lanes <= 0 or columns <= 0:
        raise ValueError("lanes and columns must be positive")
    if not 0 <= sparsity <= 100:
        raise ValueError("sparsity must be between 0 and 100")
    if pattern not in DEFAULT_PATTERNS:
        raise ValueError(f"unknown pattern: {pattern}")

    if pattern == "element":
        case = kernel_sweep.make_case(
            seed, lanes, columns, sparsity
        )
        case["pattern"] = pattern
        case["zero_columns"] = zero_columns(case["weights"])
        return case

    case_seed = (
        kernel_sweep.derive_case_seed(seed, lanes, columns, sparsity)
        ^ 0xC0A1CE
    )
    rng = random.Random(case_seed)
    zero_column_count = (columns * sparsity + 50) // 100
    positions = list(range(columns))
    rng.shuffle(positions)
    selected = set(positions[:zero_column_count])
    weights = [
        [
            0 if column in selected else rng.choice((-1, 1))
            for column in range(columns)
        ]
        for _ in range(lanes)
    ]
    return {
        "seed": seed,
        "case_seed": case_seed,
        "lanes": lanes,
        "columns": columns,
        "sparsity_pct": sparsity,
        "pattern": pattern,
        "zero_weights": zero_column_count * lanes,
        "total_weights": lanes * columns,
        "weights": weights,
        "activations": [rng.randint(-8, 8) for _ in range(columns)],
        "zero_columns": sorted(selected),
    }


def emitted_column_indices(weights, mode):
    if mode == "mask":
        return list(range(len(weights[0])))
    if mode == "skip":
        return [
            column
            for column in range(len(weights[0]))
            if any(row[column] != 0 for row in weights)
        ]
    raise ValueError(f"unknown mode: {mode}")


def data_size(lanes, columns, emitted_count):
    packed_words = (columns + 3) // 4
    variables = 3 + packed_words + 2 * emitted_count
    return lanes * variables * 4


def assembly(lanes, weights, activations, mode):
    if not weights or len(weights) != lanes:
        raise ValueError("weight rows must match lanes")
    columns = len(activations)
    if any(len(row) != columns for row in weights):
        raise ValueError("weight rows must match columns")

    emitted = emitted_column_indices(weights, mode)
    packed = kernel_sweep.pack_weights(weights)
    instruction_count = kernel_sweep.kernel_instruction_count(
        len(emitted)
    )
    lines = [
        "; Generated packed ternary SIMD kernel.",
        (
            f"; lanes={lanes} columns={columns} emitted={len(emitted)} "
            f"mode={mode}"
        ),
        ".model simd",
        f".lanes {lanes}",
        f".code {instruction_count * 12}",
        f".data {data_size(lanes, columns, len(emitted))}",
        ".entry start",
        "",
        "start:",
        f"    subleq FULL, 0x{kernel_sweep.MASK_SET:08x}",
    ]
    for column in emitted:
        packed_index = column // 4
        shift = 2 * (column % 4)
        lines.extend(
            [
                f"    subleq PACKED{packed_index}, "
                f"0x{kernel_sweep.TERNARY_POSITIVE:08x}, {shift}",
                f"    subleq NEG{column}, ACC",
                f"    subleq PACKED{packed_index}, "
                f"0x{kernel_sweep.TERNARY_NEGATIVE:08x}, {shift}",
                f"    subleq ACT{column}, ACC",
            ]
        )
    lines.extend(
        [
            f"    subleq ACC, 0x{kernel_sweep.WORD_OUTPUT:08x}",
            "    subleq EXIT, -2",
            "",
            ".var ACC " + " ".join(["0"] * lanes),
            ".var FULL " + " ".join(["1"] * lanes),
            ".var EXIT " + " ".join([str(kernel_sweep.EXIT_CODE)] * lanes),
        ]
    )
    for packed_index, words in enumerate(zip(*packed)):
        values = " ".join(f"0x{word:08x}" for word in words)
        lines.append(f".var PACKED{packed_index} {values}")
    for column in emitted:
        activation = activations[column]
        lines.append(
            f".var NEG{column} " +
            " ".join([str(-activation)] * lanes)
        )
        lines.append(
            f".var ACT{column} " +
            " ".join([str(activation)] * lanes)
        )
    return "\n".join(lines) + "\n", len(emitted)


def validate_profile(profile, lanes, emitted_count, active_lanes):
    expected = {
        "model": 4,
        "lanes": lanes,
        "instructions": kernel_sweep.kernel_instruction_count(emitted_count),
        "steps": kernel_sweep.kernel_instruction_count(emitted_count),
        "control_ops": kernel_sweep.kernel_control_ops(emitted_count),
        "data_ops": 2 * emitted_count,
        "lane_slots": 2 * emitted_count * lanes,
        "data_lane_ops": active_lanes,
        "lane_ops": active_lanes,
    }
    for key, value in expected.items():
        if profile.get(key) != value:
            raise ValueError(
                f"profile {key}={profile.get(key)!r}, expected {value!r}"
            )
    if not 0 <= profile.get("masked_noops", -1) <= 2 * emitted_count:
        raise ValueError("invalid masked_noops in profile")


def make_row(case, mode, emitted_count, profile, vm_median_us):
    active = profile["data_lane_ops"]
    return {
        "pattern": case["pattern"],
        "mode": mode,
        "lanes": case["lanes"],
        "columns": case["columns"],
        "sparsity": case["sparsity_pct"],
        "actual_sparsity": (
            100.0 * case["zero_weights"] / case["total_weights"]
        ),
        "emitted_columns": emitted_count,
        "skipped_columns": case["columns"] - emitted_count,
        "steps": profile["steps"],
        "control_ops": profile["control_ops"],
        "active_data_lanes": active,
        "lane_slots": profile["lane_slots"],
        "data_utilization_pct": 100.0 * active / profile["lane_slots"],
        "total_utilization_pct": (
            100.0 * active / (profile["steps"] * case["lanes"])
        ),
        "masked_noops": profile["masked_noops"],
        "step_reduction_vs_mask_pct": 0.0,
        "code_bytes": profile["code_bytes"],
        "memory_bytes": profile["memory_bytes"],
        "vm_median_us": vm_median_us,
    }


def add_step_reductions(rows):
    mask_steps = {
        (row["pattern"], row["columns"], row["sparsity"]): row["steps"]
        for row in rows
        if row["mode"] == "mask"
    }
    for row in rows:
        baseline = mask_steps[
            (row["pattern"], row["columns"], row["sparsity"])
        ]
        row["step_reduction_vs_mask_pct"] = (
            100.0 * (baseline - row["steps"]) / baseline
        )


def write_outputs(root, configuration, rows):
    output_dir = root / "benchmarks" / "results"
    paper_dir = root / "paper" / "data"
    output_dir.mkdir(parents=True, exist_ok=True)
    paper_dir.mkdir(parents=True, exist_ok=True)

    csv_path = output_dir / "ternary_structure_sweep.csv"
    with csv_path.open("w", newline="") as file:
        writer = csv.DictWriter(
            file, fieldnames=CASE_FIELDS, lineterminator="\n"
        )
        writer.writeheader()
        writer.writerows(rows)

    payload = {
        "configuration": configuration,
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
    json_path = output_dir / "ternary_structure_sweep.json"
    json_path.write_text(json.dumps(payload, indent=2) + "\n")

    dat_path = paper_dir / "ternary_structure_sweep.dat"
    lines = [" ".join(CASE_FIELDS)]
    for row in rows:
        values = []
        for field in CASE_FIELDS:
            value = row[field]
            if isinstance(value, str):
                values.append(value)
            elif isinstance(value, int):
                values.append(str(value))
            else:
                values.append(f"{value:.6f}")
        lines.append(" ".join(values))
    dat_path.write_text("\n".join(lines) + "\n")
    return csv_path, json_path, dat_path


def run_sweep(root, sqvm, lanes=DEFAULT_LANES,
              columns=DEFAULT_COLUMNS, sparsities=DEFAULT_SPARSITIES,
              patterns=DEFAULT_PATTERNS, modes=DEFAULT_MODES,
              seed=DEFAULT_SEED, repeats=DEFAULT_REPEATS, timeout=60):
    if repeats <= 0:
        raise ValueError("repeats must be positive")
    root = pathlib.Path(root).resolve()
    sqvm = kernel_sweep.resolve_sqvm(root, sqvm)
    rows = []

    with tempfile.TemporaryDirectory(
        prefix="oisc-ternary-structure-"
    ) as temp_name:
        temp = pathlib.Path(temp_name)
        for columns_value in columns:
            for sparsity in sparsities:
                for pattern in patterns:
                    case = make_case(
                        seed, lanes, columns_value, sparsity, pattern
                    )
                    expected = kernel_sweep.reference_model(
                        case["weights"], case["activations"]
                    )
                    expected_stdout = (
                        " ".join(str(value) for value in expected) + "\n"
                    )
                    for mode in modes:
                        stem = (
                            f"ternary_structure_{pattern}_{mode}_"
                            f"c{columns_value}_s{sparsity}"
                        )
                        source = temp / f"{stem}.sq"
                        image = temp / f"{stem}.slexe"
                        source_text, emitted_count = assembly(
                            lanes, case["weights"],
                            case["activations"], mode,
                        )
                        source.write_text(source_text)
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
                                    f"{stem}: stdout mismatch"
                                )
                            profiles.append(
                                kernel_sweep.parse_profile(completed.stderr)
                            )

                        first = profiles[0]
                        if any(
                            profile != first for profile in profiles[1:]
                        ):
                            raise RuntimeError(
                                f"{stem}: profile changed between runs"
                            )
                        active_lanes = (
                            case["total_weights"] - case["zero_weights"]
                        )
                        validate_profile(
                            first, lanes, emitted_count, active_lanes,
                        )
                        rows.append(
                            make_row(
                                case, mode, emitted_count, first,
                                statistics.median(samples_us),
                            )
                        )

    add_step_reductions(rows)
    configuration = {
        "sqvm": str(sqvm),
        "lanes": lanes,
        "columns": list(columns),
        "sparsity_pct": list(sparsities),
        "patterns": list(patterns),
        "modes": list(modes),
        "seed": seed,
        "repeats": repeats,
    }
    paths = write_outputs(root, configuration, rows)
    return rows, paths


def main():
    parser = argparse.ArgumentParser(
        description=(
            "Compare element and column sparsity for mask-only and "
            "column-eliding ternary SIMD kernels."
        )
    )
    parser.add_argument(
        "--root",
        default=str(pathlib.Path(__file__).resolve().parents[1]),
    )
    parser.add_argument("--sqvm", default="build/sqvm")
    parser.add_argument("--lanes", type=int, default=DEFAULT_LANES)
    parser.add_argument(
        "--columns", type=parse_positive_integer_list,
        default=DEFAULT_COLUMNS,
    )
    parser.add_argument(
        "--sparsities", type=parse_sparsity_list,
        default=DEFAULT_SPARSITIES,
    )
    parser.add_argument(
        "--patterns", type=parse_pattern_list,
        default=DEFAULT_PATTERNS,
    )
    parser.add_argument(
        "--modes", type=parse_mode_list, default=DEFAULT_MODES
    )
    parser.add_argument("--seed", type=int, default=DEFAULT_SEED)
    parser.add_argument("--repeats", type=int, default=DEFAULT_REPEATS)
    parser.add_argument("--timeout", type=float, default=60.0)
    args = parser.parse_args()

    try:
        rows, paths = run_sweep(
            root=args.root,
            sqvm=args.sqvm,
            lanes=args.lanes,
            columns=args.columns,
            sparsities=args.sparsities,
            patterns=args.patterns,
            modes=args.modes,
            seed=args.seed,
            repeats=args.repeats,
            timeout=args.timeout,
        )
    except (FileNotFoundError, RuntimeError, ValueError) as error:
        parser.error(str(error))

    print(
        f"{'pattern':>8} {'mode':>5} {'cols':>5} {'sparse%':>8} "
        f"{'emit':>5} {'steps':>7} {'total%':>7} {'reduce%':>8}"
    )
    for row in rows:
        print(
            f"{row['pattern']:>8} {row['mode']:>5} "
            f"{row['columns']:5d} {row['sparsity']:8d} "
            f"{row['emitted_columns']:5d} {row['steps']:7d} "
            f"{row['total_utilization_pct']:6.2f}% "
            f"{row['step_reduction_vs_mask_pct']:7.1f}%"
        )
    for path in paths:
        print(f"wrote {path}")


if __name__ == "__main__":
    main()
