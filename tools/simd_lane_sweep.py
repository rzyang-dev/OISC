#!/usr/bin/env python3
import argparse
import csv
import json
import pathlib
import statistics
import subprocess
import tempfile
import time


PACKED_WEIGHTS = [
    [0x61, 0x60],
    [0x06, 0x49],
    [0x94, 0x24],
    [0x49, 0x92],
]
ACTIVATIONS = [1, -2, 3, -4, 5, -6, 7, -8]
EXPECTED = [-21, 0, -8, 9]
LANE_WIDTHS = [1, 2, 4, 8, 16, 32, 64]


def ternary_weight(packed, index):
    code = (packed >> (2 * index)) & 3
    if code == 1:
        return 1
    if code == 2:
        return -1
    return 0


def contributions(lanes):
    result = []
    for lane in range(lanes):
        row = lane % 4
        terms = []
        for column in range(8):
            packed = PACKED_WEIGHTS[row][column >> 2]
            weight = ternary_weight(packed, column & 3)
            terms.append(-(weight * ACTIVATIONS[column]))
        result.append(terms)
    return result


def assembly(lanes):
    terms = contributions(lanes)
    lines = [
        ".model simd",
        f".lanes {lanes}",
        ".code 256",
        ".data 64",
        ".entry start",
        "",
        "start:",
    ]
    for column in range(8):
        lines.append(f"    subleq N{column}, ACC")
    lines.extend(
        [
            "    subleq ACC, 0xfffffffd",
            "    subleq EXIT, -2",
            "",
            ".var ACC " + " ".join(["0"] * lanes),
            ".var EXIT " + " ".join(["42"] * lanes),
        ]
    )
    for column in range(8):
        values = [str(terms[lane][column]) for lane in range(lanes)]
        lines.append(f".var N{column} " + " ".join(values))
    return "\n".join(lines) + "\n"


def run(command, expected=0):
    completed = subprocess.run(
        [str(part) for part in command],
        capture_output=True,
    )
    if completed.returncode != expected:
        print(completed.stdout.decode(errors="replace"))
        print(completed.stderr.decode(errors="replace"))
        raise SystemExit(
            f"{' '.join(str(part) for part in command)}: "
            f"expected {expected}, got {completed.returncode}"
        )
    return completed


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    parser.add_argument("--repeats", type=int, default=5)
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    output_dir = root / "benchmarks" / "results"
    paper_dir = root / "paper" / "data"
    output_dir.mkdir(parents=True, exist_ok=True)
    paper_dir.mkdir(parents=True, exist_ok=True)
    rows = []

    with tempfile.TemporaryDirectory(prefix="oisc-lane-sweep-") as temp_name:
        temp = pathlib.Path(temp_name)
        for lanes in LANE_WIDTHS:
            source = temp / f"simd_lanes_{lanes}.sq"
            image = temp / f"simd_lanes_{lanes}.slexe"
            source.write_text(assembly(lanes))
            run([args.sqvm, "asm", source, "-o", image])
            samples = []
            profile = None
            for _ in range(args.repeats):
                started = time.perf_counter_ns()
                completed = run(
                    [args.sqvm, "run", image, "--profile-json"],
                    expected=42,
                )
                samples.append((time.perf_counter_ns() - started) / 1_000_000)
                profile = json.loads(completed.stderr.decode().strip())
            expected_output = " ".join(
                str(EXPECTED[lane % 4]) for lane in range(lanes)
            )
            if completed.stdout.decode().strip() != expected_output:
                raise SystemExit(f"lanes={lanes}: output mismatch")
            vm_ms = statistics.median(samples)
            rows.append(
                {
                    "lanes": lanes,
                    "vm_ms": vm_ms,
                    "instructions": profile["instructions"],
                    "step_lanes": (
                        profile["instructions"] * profile["lanes"]
                    ),
                    "active_lane_ops": profile["lane_ops"],
                    "utilization_pct": (
                        100.0 * profile["lane_ops"] /
                        (profile["instructions"] * profile["lanes"])
                    ),
                    "code_bytes": profile["code_bytes"],
                    "memory_bytes": profile["memory_bytes"],
                }
            )

    csv_path = output_dir / "simd_lane_sweep.csv"
    with csv_path.open("w", newline="") as file:
        writer = csv.DictWriter(
            file,
            fieldnames=list(rows[0].keys()),
            lineterminator="\n",
        )
        writer.writeheader()
        writer.writerows(rows)

    dat_path = paper_dir / "lane_sweep.dat"
    lines = [
        "lanes vm_us vector_steps step_lanes active_lane_ops "
        "utilization_pct code_bytes memory_bytes"
    ]
    for row in rows:
        lines.append(
            " ".join(
                [
                    str(row["lanes"]),
                    f"{row['vm_ms'] * 1000:.1f}",
                    str(row["instructions"]),
                    str(row["step_lanes"]),
                    str(row["active_lane_ops"]),
                    f"{row['utilization_pct']:.1f}",
                    str(row["code_bytes"]),
                    str(row["memory_bytes"]),
                ]
            )
        )
    dat_path.write_text("\n".join(lines) + "\n")

    print(
        f"{'lanes':>5} {'steps':>8} {'lane-ops':>10} "
        f"{'util':>7} {'memory':>9} {'vm_us':>9}"
    )
    for row in rows:
        print(
            f"{row['lanes']:5d} {row['instructions']:8d} "
            f"{row['active_lane_ops']:10d} "
            f"{row['utilization_pct']:6.1f}% "
            f"{row['memory_bytes']:9d} {row['vm_ms'] * 1000:9.1f}"
        )
    print(f"wrote {csv_path}")
    print(f"wrote {dat_path}")


if __name__ == "__main__":
    main()
