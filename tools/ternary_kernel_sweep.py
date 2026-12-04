#!/usr/bin/env python3
import argparse
import csv
import json
import pathlib
import platform
import random
import statistics
import subprocess
import tempfile
import time


TERNARY_POSITIVE = 0xFFFFFFFA
TERNARY_NEGATIVE = 0xFFFFFFF9
MASK_SET = 0xFFFFFFFC
WORD_OUTPUT = 0xFFFFFFFD
EXIT_CODE = 42

DEFAULT_LANES = 4
DEFAULT_COLUMNS = (8, 16, 32, 64)
DEFAULT_SPARSITIES = (0, 50, 90)
DEFAULT_SEED = 1
DEFAULT_REPEATS = 7


def wrap32(value):
    return value & 0xFFFFFFFF


def signed32(value):
    value = wrap32(value)
    return value - 0x100000000 if value & 0x80000000 else value


def derive_case_seed(seed, lanes, columns, sparsity_pct):
    value = seed & 0xFFFFFFFF
    for item in (lanes, columns, sparsity_pct):
        value ^= (item + 0x9E3779B9 + ((value << 6) & 0xFFFFFFFF) +
                  (value >> 2)) & 0xFFFFFFFF
        value &= 0xFFFFFFFF
    return value


def make_case(seed, lanes, columns, sparsity_pct):
    if lanes <= 0:
        raise ValueError("lanes must be positive")
    if columns <= 0:
        raise ValueError("columns must be positive")
    if not 0 <= sparsity_pct <= 100:
        raise ValueError("sparsity must be between 0 and 100")

    case_seed = derive_case_seed(seed, lanes, columns, sparsity_pct)
    rng = random.Random(case_seed)
    total_weights = lanes * columns
    zero_count = (total_weights * sparsity_pct + 50) // 100
    positions = [
        (lane, column)
        for lane in range(lanes)
        for column in range(columns)
    ]
    rng.shuffle(positions)
    zero_positions = set(positions[:zero_count])
    weights = [
        [
            0 if (lane, column) in zero_positions
            else rng.choice((-1, 1))
            for column in range(columns)
        ]
        for lane in range(lanes)
    ]

    activations = [rng.randint(-8, 8) for _ in range(columns)]
    return {
        "seed": seed,
        "case_seed": case_seed,
        "lanes": lanes,
        "columns": columns,
        "sparsity_pct": sparsity_pct,
        "zero_weights": sum(row.count(0) for row in weights),
        "total_weights": total_weights,
        "weights": weights,
        "activations": activations,
    }


def reference_model(weights, activations):
    if not weights or len(weights[0]) != len(activations):
        raise ValueError("weight and activation dimensions do not match")
    lanes = len(weights)
    if any(len(row) != len(activations) for row in weights):
        raise ValueError("weight rows have inconsistent lengths")

    accumulators = [0] * lanes
    # The generated kernel begins with FULL, MASK_SET.
    masks = [True] * lanes
    for column, activation in enumerate(activations):
        masks = [weights[lane][column] == 1 for lane in range(lanes)]
        for lane in range(lanes):
            if masks[lane]:
                accumulators[lane] = wrap32(
                    accumulators[lane] - wrap32(-activation)
                )

        masks = [weights[lane][column] == -1 for lane in range(lanes)]
        for lane in range(lanes):
            if masks[lane]:
                accumulators[lane] = wrap32(
                    accumulators[lane] - wrap32(activation)
                )

    return [signed32(value) for value in accumulators]


def weight_code(weight):
    if weight == 1:
        return 1
    if weight == -1:
        return 2
    if weight == 0:
        return 0
    raise ValueError(f"weight is not ternary: {weight}")


def pack_weights(weights):
    packed = []
    for row in weights:
        words = []
        for start in range(0, len(row), 4):
            word = 0
            for slot, weight in enumerate(row[start:start + 4]):
                word |= weight_code(weight) << (2 * slot)
            words.append(word)
        packed.append(words)
    return packed


def unpack_weight(code):
    if code == 1:
        return 1
    if code == 2:
        return -1
    if code == 0:
        return 0
    raise ValueError(f"invalid ternary code: {code}")


def unpack_weights(packed, columns):
    weights = []
    for words in packed:
        row = []
        for column in range(columns):
            word = words[column // 4]
            row.append(unpack_weight((word >> (2 * (column % 4))) & 3))
        weights.append(row)
    return weights


def kernel_instruction_count(columns):
    if columns <= 0:
        raise ValueError("columns must be positive")
    return 4 * columns + 3


def kernel_control_ops(columns):
    if columns <= 0:
        raise ValueError("columns must be positive")
    return 2 * columns + 3


def kernel_data_size(lanes, columns):
    packed_words = (columns + 3) // 4
    variables = 3 + packed_words + 2 * columns
    return lanes * variables * 4


def assembly(lanes, weights, activations):
    if not weights or len(weights) != lanes:
        raise ValueError("weight rows must match lanes")
    columns = len(activations)
    if any(len(row) != columns for row in weights):
        raise ValueError("weight rows must match columns")

    packed = pack_weights(weights)
    instruction_count = kernel_instruction_count(columns)
    lines = [
        "; Generated packed ternary SIMD kernel.",
        f"; seed-derived case: lanes={lanes} columns={columns}",
        ".model simd",
        f".lanes {lanes}",
        f".code {instruction_count * 12}",
        f".data {kernel_data_size(lanes, columns)}",
        ".entry start",
        "",
        "start:",
        f"    subleq FULL, 0x{MASK_SET:08x}",
    ]

    for column in range(columns):
        packed_index = column // 4
        shift = 2 * (column % 4)
        lines.extend(
            [
                f"    subleq PACKED{packed_index}, "
                f"0x{TERNARY_POSITIVE:08x}, {shift}",
                f"    subleq NEG{column}, ACC",
                f"    subleq PACKED{packed_index}, "
                f"0x{TERNARY_NEGATIVE:08x}, {shift}",
                f"    subleq ACT{column}, ACC",
            ]
        )

    lines.extend(
        [
            f"    subleq ACC, 0x{WORD_OUTPUT:08x}",
            "    subleq EXIT, -2",
            "",
            ".var ACC " + " ".join(["0"] * lanes),
            ".var FULL " + " ".join(["1"] * lanes),
            ".var EXIT " + " ".join([str(EXIT_CODE)] * lanes),
        ]
    )
    for packed_index, words in enumerate(zip(*packed)):
        values = " ".join(f"0x{word:08x}" for word in words)
        lines.append(f".var PACKED{packed_index} {values}")
    for column, activation in enumerate(activations):
        lines.append(
            f".var NEG{column} " +
            " ".join([str(-activation)] * lanes)
        )
        lines.append(
            f".var ACT{column} " +
            " ".join([str(activation)] * lanes)
        )
    return "\n".join(lines) + "\n"


def parse_profile(stderr):
    lines = stderr.decode(errors="replace").splitlines()
    if len(lines) != 1:
        raise ValueError(f"expected one profile JSON line, got {len(lines)}")
    try:
        return json.loads(lines[0])
    except json.JSONDecodeError as error:
        raise ValueError(f"invalid profile JSON: {error}") from error


def validate_profile(profile, lanes, columns, active_lane_ops):
    expected = {
        "model": 4,
        "lanes": lanes,
        "instructions": kernel_instruction_count(columns),
        "steps": kernel_instruction_count(columns),
        "control_ops": kernel_control_ops(columns),
        "data_ops": 2 * columns,
        "lane_slots": 2 * columns * lanes,
        "data_lane_ops": active_lane_ops,
        "lane_ops": active_lane_ops,
    }
    for key, value in expected.items():
        if profile.get(key) != value:
            raise ValueError(
                f"profile {key}={profile.get(key)!r}, expected {value!r}"
            )
    masked_noops = profile.get("masked_noops")
    if (
        not isinstance(masked_noops, int)
        or not 0 <= masked_noops <= 2 * columns
    ):
        raise ValueError(
            f"invalid profile masked_noops: {masked_noops!r}"
        )
    for key in ("code_bytes", "memory_bytes"):
        if not isinstance(profile.get(key), int) or profile[key] <= 0:
            raise ValueError(f"invalid profile {key}: {profile.get(key)!r}")


def run_command(command, expected, timeout):
    completed = subprocess.run(
        [str(part) for part in command],
        capture_output=True,
        timeout=timeout,
    )
    if completed.returncode != expected:
        rendered = " ".join(str(part) for part in command)
        stdout = completed.stdout.decode(errors="replace")
        stderr = completed.stderr.decode(errors="replace")
        raise RuntimeError(
            f"{rendered}: expected exit {expected}, got "
            f"{completed.returncode}\nstdout:\n{stdout}\nstderr:\n{stderr}"
        )
    return completed


def parse_integer_list(value):
    try:
        values = tuple(int(item) for item in value.split(",") if item)
    except ValueError as error:
        raise argparse.ArgumentTypeError(str(error)) from error
    if not values:
        raise argparse.ArgumentTypeError("list must not be empty")
    return values


def resolve_sqvm(root, value):
    path = pathlib.Path(value)
    if not path.is_absolute():
        path = root / path
    path = path.resolve()
    if not path.is_file():
        raise FileNotFoundError(f"sqvm executable not found: {path}")
    return path


def write_outputs(root, lanes, columns, sparsities, seed, repeats,
                  sqvm, rows):
    output_dir = root / "benchmarks" / "results"
    paper_dir = root / "paper" / "data"
    output_dir.mkdir(parents=True, exist_ok=True)
    paper_dir.mkdir(parents=True, exist_ok=True)

    csv_path = output_dir / "ternary_sweep.csv"
    fieldnames = [
        "lanes",
        "columns",
        "sparsity_pct",
        "actual_sparsity_pct",
        "seed",
        "case_seed",
        "zero_weights",
        "total_weights",
        "vector_steps",
        "control_ops",
        "data_ops",
        "lane_slots",
        "active_lane_ops",
        "data_lane_ops",
        "masked_noops",
        "data_utilization_pct",
        "total_utilization_pct",
        "code_bytes",
        "memory_bytes",
        "vm_median_ms",
        "vm_median_us",
    ]
    with csv_path.open("w", newline="") as file:
        writer = csv.DictWriter(
            file,
            fieldnames=fieldnames,
            lineterminator="\n",
        )
        writer.writeheader()
        writer.writerows(rows)

    payload = {
        "environment": {
            "platform": platform.platform(),
            "machine": platform.machine(),
            "python": platform.python_version(),
            "measured_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        },
        "configuration": {
            "sqvm": str(sqvm),
            "lanes": lanes,
            "columns": list(columns),
            "sparsity_pct": list(sparsities),
            "seed": seed,
            "repeats": repeats,
        },
        "cases": rows,
    }
    json_path = output_dir / "ternary_sweep.json"
    json_path.write_text(json.dumps(payload, indent=2) + "\n")

    dat_path = paper_dir / "ternary_sweep.dat"
    dat_lines = [
        "lanes columns sparsity_pct actual_zero_pct vector_steps "
        "control_ops data_ops lane_slots active_data_lanes masked_noops "
        "data_utilization_pct total_utilization_pct code_bytes memory_bytes "
        "vm_median_ms vm_median_us"
    ]
    for row in rows:
        dat_lines.append(
            " ".join(
                [
                    str(row["lanes"]),
                    str(row["columns"]),
                    str(row["sparsity_pct"]),
                    f"{row['actual_sparsity_pct']:.3f}",
                    str(row["vector_steps"]),
                    str(row["control_ops"]),
                    str(row["data_ops"]),
                    str(row["lane_slots"]),
                    str(row["active_lane_ops"]),
                    str(row["masked_noops"]),
                    f"{row['data_utilization_pct']:.3f}",
                    f"{row['total_utilization_pct']:.3f}",
                    str(row["code_bytes"]),
                    str(row["memory_bytes"]),
                    f"{row['vm_median_ms']:.6f}",
                    f"{row['vm_median_us']:.3f}",
                ]
            )
        )
    dat_path.write_text("\n".join(dat_lines) + "\n")
    return csv_path, json_path, dat_path


def run_sweep(root, sqvm, lanes=DEFAULT_LANES, columns=DEFAULT_COLUMNS,
              sparsities=DEFAULT_SPARSITIES, seed=DEFAULT_SEED,
              repeats=DEFAULT_REPEATS, timeout=60):
    if repeats <= 0:
        raise ValueError("repeats must be positive")
    root = pathlib.Path(root).resolve()
    sqvm = resolve_sqvm(root, sqvm)
    rows = []

    with tempfile.TemporaryDirectory(prefix="oisc-ternary-sweep-") as temp_name:
        temp = pathlib.Path(temp_name)
        for columns_value in columns:
            for sparsity_pct in sparsities:
                case = make_case(
                    seed, lanes, columns_value, sparsity_pct
                )
                expected = reference_model(
                    case["weights"], case["activations"]
                )
                expected_stdout = (
                    " ".join(str(value) for value in expected) + "\n"
                )
                stem = (
                    f"ternary_l{lanes}_c{columns_value}_"
                    f"s{sparsity_pct}"
                )
                source = temp / f"{stem}.sq"
                image = temp / f"{stem}.slexe"
                source.write_text(
                    assembly(lanes, case["weights"], case["activations"])
                )
                run_command(
                    [sqvm, "asm", source, "-o", image],
                    expected=0,
                    timeout=timeout,
                )

                samples_ms = []
                profiles = []
                for _ in range(repeats):
                    started = time.perf_counter_ns()
                    completed = run_command(
                        [sqvm, "run", image, "--profile-json"],
                        expected=EXIT_CODE,
                        timeout=timeout,
                    )
                    samples_ms.append(
                        (time.perf_counter_ns() - started) / 1_000_000
                    )
                    actual_stdout = completed.stdout.decode(errors="replace")
                    if actual_stdout != expected_stdout:
                        raise RuntimeError(
                            f"{stem}: stdout mismatch\n"
                            f"expected: {expected_stdout!r}\n"
                            f"actual:   {actual_stdout!r}"
                        )
                    profiles.append(parse_profile(completed.stderr))

                first = profiles[0]
                if any(profile != first for profile in profiles[1:]):
                    raise RuntimeError(f"{stem}: profile changed between runs")
                active_lane_ops = (
                    case["total_weights"] - case["zero_weights"]
                )
                validate_profile(
                    first, lanes, columns_value, active_lane_ops
                )
                vm_median_ms = statistics.median(samples_ms)
                data_utilization_pct = (
                    100.0 * first["data_lane_ops"] /
                    first["lane_slots"]
                )
                total_utilization_pct = (
                    100.0 * first["data_lane_ops"] /
                    (first["steps"] * lanes)
                )
                rows.append(
                    {
                        "lanes": lanes,
                        "columns": columns_value,
                        "sparsity_pct": sparsity_pct,
                        "actual_sparsity_pct": (
                            100.0 * case["zero_weights"] /
                            case["total_weights"]
                        ),
                        "seed": seed,
                        "case_seed": case["case_seed"],
                        "zero_weights": case["zero_weights"],
                        "total_weights": case["total_weights"],
                        "vector_steps": first["instructions"],
                        "control_ops": first["control_ops"],
                        "data_ops": first["data_ops"],
                        "lane_slots": first["lane_slots"],
                        "active_lane_ops": first["lane_ops"],
                        "data_lane_ops": first["data_lane_ops"],
                        "masked_noops": first["masked_noops"],
                        "data_utilization_pct": data_utilization_pct,
                        "total_utilization_pct": total_utilization_pct,
                        "code_bytes": first["code_bytes"],
                        "memory_bytes": first["memory_bytes"],
                        "vm_median_ms": vm_median_ms,
                        "vm_median_us": vm_median_ms * 1000.0,
                    }
                )

    paths = write_outputs(
        root, lanes, columns, sparsities, seed, repeats, sqvm, rows
    )
    return rows, paths


def main():
    parser = argparse.ArgumentParser(
        description="Sweep packed ternary SIMD kernel columns and sparsity."
    )
    parser.add_argument(
        "--root",
        default=str(pathlib.Path(__file__).resolve().parents[1]),
    )
    parser.add_argument("--sqvm", default="build/sqvm")
    parser.add_argument("--lanes", type=int, default=DEFAULT_LANES)
    parser.add_argument(
        "--columns",
        type=parse_integer_list,
        default=DEFAULT_COLUMNS,
    )
    parser.add_argument(
        "--sparsities",
        type=parse_integer_list,
        default=DEFAULT_SPARSITIES,
    )
    parser.add_argument("--seed", type=int, default=DEFAULT_SEED)
    parser.add_argument("--repeats", type=int, default=DEFAULT_REPEATS)
    parser.add_argument("--timeout", type=float, default=60.0)
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    try:
        rows, paths = run_sweep(
            root=root,
            sqvm=args.sqvm,
            lanes=args.lanes,
            columns=args.columns,
            sparsities=args.sparsities,
            seed=args.seed,
            repeats=args.repeats,
            timeout=args.timeout,
        )
    except (FileNotFoundError, RuntimeError, ValueError) as error:
        parser.error(str(error))

    print(
        f"{'cols':>4} {'zero%':>6} {'actual%':>8} {'steps':>6} "
        f"{'ctl':>5} {'data%':>6} {'total%':>6} {'noop':>5} "
        f"{'code':>6} {'memory':>8} {'vm_us':>9}"
    )
    for row in rows:
        print(
            f"{row['columns']:4d} {row['sparsity_pct']:6d} "
            f"{row['actual_sparsity_pct']:7.1f}% "
            f"{row['vector_steps']:6d} {row['control_ops']:5d} "
            f"{row['data_utilization_pct']:5.1f}% "
            f"{row['total_utilization_pct']:5.1f}% "
            f"{row['masked_noops']:5d} {row['code_bytes']:6d} "
            f"{row['memory_bytes']:8d} {row['vm_median_us']:9.1f}"
        )
    for path in paths:
        print(f"wrote {path}")


if __name__ == "__main__":
    main()
