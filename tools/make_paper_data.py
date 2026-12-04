#!/usr/bin/env python3
import argparse
import json
import pathlib


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", required=True)
    args = parser.parse_args()
    root = pathlib.Path(args.root).resolve()
    source = root / "benchmarks" / "results" / "profile_bench.json"
    output_dir = root / "paper" / "data"
    output_dir.mkdir(parents=True, exist_ok=True)
    payload = json.loads(source.read_text())
    cases = {case["case"]: case for case in payload["cases"]}

    workload_cases = [
        "arithmetic_loop",
        "branch_control",
        "bitwise_shift",
        "array_sieve",
        "recursive_fib",
        "insertion_sort",
    ]
    workload_labels = {
        "arithmetic_loop": "Arithmetic",
        "branch_control": "Branch",
        "bitwise_shift": "Bitwise",
        "array_sieve": "Memory",
        "recursive_fib": "Recursion",
        "insertion_sort": "Sort",
    }
    lines = [
        "workload steps vm_us native_us speedup code_bytes redirect_pct "
        "control_pct selfmod_pct memory_ops_per_instruction"
    ]
    for name in workload_cases:
        case = cases[name]
        lines.append(
            " ".join(
                [
                    workload_labels[name],
                    str(case["instructions"]),
                    f"{case['vm_ms'] * 1000:.1f}",
                    f"{case['native_ms'] * 1000:.3f}",
                    f"{case['native_speedup']:.1f}",
                    str(case["code_bytes"]),
                    f"{case['redirect_ratio'] * 100:.3f}",
                    f"{case['control_ratio'] * 100:.6f}",
                    f"{case['selfmod_rate'] * 100:.3f}",
                    f"{case['memory_ops_per_instruction']:.3f}",
                ]
            )
        )
    (output_dir / "workloads.dat").write_text("\n".join(lines) + "\n")

    bitnet_cases = [
        "bitnet_scalar",
        "bitnet_mimd",
        "bitnet_simd",
        "bitnet_runtime_decode",
    ]
    bitnet_labels = {
        "bitnet_scalar": "Scalar",
        "bitnet_mimd": "MIMD",
        "bitnet_simd": "SIMD",
        "bitnet_runtime_decode": "Runtime",
    }
    lines = [
        "mode model lanes instructions lane_slots active_lane_ops "
        "utilization_pct code_bytes memory_bytes vm_us"
    ]
    for name in bitnet_cases:
        case = cases[name]
        slots = case["instructions"] * case["lanes"]
        active = (
            case["lane_ops"]
            if name in ("bitnet_simd", "bitnet_runtime_decode")
            else case["instructions"]
        )
        lines.append(
            " ".join(
                [
                    bitnet_labels[name],
                    str(case["model"]),
                    str(case["lanes"]),
                    str(case["instructions"]),
                    str(slots),
                    str(active),
                    f"{100.0 * active / slots:.3f}",
                    str(case["code_bytes"]),
                    str(case["memory_bytes"]),
                    f"{case['vm_ms'] * 1000:.1f}",
                ]
            )
        )
    (output_dir / "bitnet.dat").write_text("\n".join(lines) + "\n")

    environment = payload["environment"]
    (output_dir / "environment.txt").write_text(
        "\n".join(f"{key}: {value}" for key, value in environment.items())
        + "\n"
    )
    print(f"wrote {output_dir / 'workloads.dat'}")
    print(f"wrote {output_dir / 'bitnet.dat'}")
    print(f"wrote {output_dir / 'environment.txt'}")


if __name__ == "__main__":
    main()
