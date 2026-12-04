#!/usr/bin/env python3
import argparse
import csv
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

    compiler_path = (
        root / "benchmarks" / "results" / "compiler_sweep.csv"
    )
    if compiler_path.exists():
        with compiler_path.open(newline="") as file:
            compiler_rows = list(csv.DictReader(file))
        by_key = {
            (row["case"], row["profile"]): row
            for row in compiler_rows
            if row["compile_success"] == "True"
            and row["runtime_success"] == "True"
        }
        labels = {
            "arithmetic_loop": "Arithmetic",
            "branch_control": "Branch",
            "bitwise_shift": "Bitwise",
            "array_sieve": "Memory",
            "recursive_fib": "Recursion",
            "insertion_sort": "Sort",
            "bitnet_ternary": "BitNet",
        }
        lines = [
            "workload steps code_bytes no_unwind_bytes image_saved "
            "o_levels_identical"
        ]
        for case, label in labels.items():
            baseline = by_key[(case, "baseline")]
            no_unwind = by_key[(case, "no-unwind")]
            o_rows = [by_key[(case, profile)] for profile in ("O0", "O1", "O2")]
            o_hashes = {row["image_sha256"] for row in o_rows}
            lines.append(
                " ".join(
                    [
                        label,
                        baseline["steps"],
                        baseline["code_bytes"],
                        no_unwind["image_bytes"],
                        str(
                            int(baseline["image_bytes"])
                            - int(no_unwind["image_bytes"])
                        ),
                        "yes" if len(o_hashes) == 1 else "no",
                    ]
                )
            )
        (output_dir / "compiler_sweep.dat").write_text(
            "\n".join(lines) + "\n"
        )
        print(f"wrote {output_dir / 'compiler_sweep.dat'}")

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
        "mode model lanes instructions data_ops lane_slots active_data_lanes "
        "data_utilization_pct total_utilization_pct code_bytes memory_bytes vm_us"
    ]
    for name in bitnet_cases:
        case = cases[name]
        slots = case["lane_slots"]
        active = case["data_lane_ops"]
        total_slots = case["instructions"] * case["lanes"]
        lines.append(
            " ".join(
                [
                    bitnet_labels[name],
                    str(case["model"]),
                    str(case["lanes"]),
                    str(case["instructions"]),
                    str(case["data_ops"]),
                    str(slots),
                    str(case["data_lane_ops"]),
                    f"{100.0 * active / slots:.3f}",
                    f"{100.0 * active / total_slots:.3f}",
                    str(case["code_bytes"]),
                    str(case["memory_bytes"]),
                    f"{case['vm_ms'] * 1000:.1f}",
                ]
            )
        )
    (output_dir / "bitnet.dat").write_text("\n".join(lines) + "\n")

    ternary_path = (
        root / "benchmarks" / "results" / "ternary_sweep.json"
    )
    if ternary_path.exists():
        ternary = json.loads(ternary_path.read_text())
        rows = ternary["cases"]
        by_key = {
            (row["columns"], row["sparsity_pct"]): row
            for row in rows
        }
        lines = [
            "columns vector_steps control_ops active_dense active_50 "
            "active_90 data_util_dense data_util_90 total_util_dense "
            "total_util_90 masked_noops_dense masked_noops_90"
        ]
        for columns in sorted({row["columns"] for row in rows}):
            dense = by_key[(columns, 0)]
            half = by_key[(columns, 50)]
            sparse = by_key[(columns, 90)]
            lines.append(
                " ".join(
                    [
                        str(columns),
                        str(dense["vector_steps"]),
                        str(dense["control_ops"]),
                        str(dense["data_lane_ops"]),
                        str(half["data_lane_ops"]),
                        str(sparse["data_lane_ops"]),
                        f"{dense['data_utilization_pct']:.3f}",
                        f"{sparse['data_utilization_pct']:.3f}",
                        f"{dense['total_utilization_pct']:.3f}",
                        f"{sparse['total_utilization_pct']:.3f}",
                        str(dense["masked_noops"]),
                        str(sparse["masked_noops"]),
                    ]
                )
            )
        (output_dir / "ternary_scaling.dat").write_text(
            "\n".join(lines) + "\n"
        )
        print(f"wrote {output_dir / 'ternary_scaling.dat'}")

    lane_path = (
        root / "benchmarks" / "results" / "ternary_lane_sweep.json"
    )
    if lane_path.exists():
        lane_sweep = json.loads(lane_path.read_text())
        by_key = {
            (row["lanes"], row["sparsity"]): row
            for row in lane_sweep["cases"]
        }
        lanes = sorted({row["lanes"] for row in lane_sweep["cases"]})
        lines = [
            "lanes dense_all_noop_pct dense_total_pct sparse_all_noop_pct "
            "sparse_total_pct memory_mib"
        ]
        for width in lanes:
            dense = by_key[(width, 0)]
            sparse = by_key[(width, 90)]
            lines.append(
                " ".join(
                    [
                        str(width),
                        f"{dense['noop_instruction_pct']:.3f}",
                        f"{dense['total_utilization_pct']:.3f}",
                        f"{sparse['noop_instruction_pct']:.3f}",
                        f"{sparse['total_utilization_pct']:.3f}",
                        f"{dense['memory_bytes'] / (1024 * 1024):.3f}",
                    ]
                )
            )
        (output_dir / "ternary_lane_scaling.dat").write_text(
            "\n".join(lines) + "\n"
        )
        print(f"wrote {output_dir / 'ternary_lane_scaling.dat'}")

    structure_path = (
        root / "benchmarks" / "results" / "ternary_structure_sweep.json"
    )
    if structure_path.exists():
        structure = json.loads(structure_path.read_text())
        rows = [
            row for row in structure["cases"]
            if row["columns"] == 1024
        ]
        by_key = {
            (row["pattern"], row["mode"], row["sparsity"]): row
            for row in rows
        }
        lines = [
            "sparsity mask_steps element_skip_steps "
            "element_reduce_pct element_total_pct column_skip_steps "
            "column_reduce_pct column_total_pct"
        ]
        for sparsity in sorted({row["sparsity"] for row in rows}):
            mask = by_key[("element", "mask", sparsity)]
            element = by_key[("element", "skip", sparsity)]
            columns = by_key[("columns", "skip", sparsity)]
            lines.append(
                " ".join(
                    [
                        str(sparsity),
                        str(mask["steps"]),
                        str(element["steps"]),
                        f"{element['step_reduction_vs_mask_pct']:.3f}",
                        f"{element['total_utilization_pct']:.3f}",
                        str(columns["steps"]),
                        f"{columns['step_reduction_vs_mask_pct']:.3f}",
                        f"{columns['total_utilization_pct']:.3f}",
                    ]
                )
            )
        (output_dir / "ternary_structure_scaling.dat").write_text(
            "\n".join(lines) + "\n"
        )
        print(f"wrote {output_dir / 'ternary_structure_scaling.dat'}")

    hardware_path = (
        root / "benchmarks" / "results" / "hardware_projection.json"
    )
    if hardware_path.exists():
        hardware = json.loads(hardware_path.read_text())
        config_names = (
            "tiny",
            "balanced",
            "wide_simd",
            "compute_bound",
        )
        config_lines = [
            "config freq_ghz issue fetch_bpc read_ports write_ports "
            "redirect patch control sram_kib dram_gbps"
        ]
        for name in config_names:
            config = json.loads(
                (root / "benchmarks" / "configs" / f"{name}.json").read_text()
            )
            config_lines.append(
                " ".join(
                    [
                        config.get("name", name).replace("_", "-"),
                        f"{config['frequency_hz'] / 1e9:.3f}",
                        str(config["issue_width"]),
                        f"{config['fetch_bytes_per_cycle']:.1f}",
                        str(config["read_ports"]),
                        str(config["write_ports"]),
                        f"{config['redirect_penalty_cycles']:.1f}",
                        f"{config['patch_penalty_cycles']:.1f}",
                        f"{config['control_penalty_cycles']:.1f}",
                        f"{config['sram_bytes'] / 1024:.0f}",
                        f"{config['dram_bandwidth_Bps'] / 1e9:.1f}",
                    ]
                )
            )
        (output_dir / "hardware_configs.dat").write_text(
            "\n".join(config_lines) + "\n"
        )
        print(f"wrote {output_dir / 'hardware_configs.dat'}")

        selected = {
            "bitnet_simd",
            "bitnet_runtime_decode",
        }
        lines = [
            "config workload cycles time_us bandwidth_gbps "
            "data_util_pct total_util_pct bottleneck"
        ]
        labels = {
            "bitnet_simd": "SIMD",
            "bitnet_runtime_decode": "Runtime",
        }
        config_labels = {
            "tiny": "tiny",
            "balanced": "balanced",
            "wide_simd": "wide-simd",
            "compute_bound": "compute-bound",
        }
        for row in hardware["projections"]:
            if row["workload"] not in selected:
                continue
            lines.append(
                " ".join(
                    [
                        config_labels.get(row["config"], row["config"]),
                        labels[row["workload"]],
                        str(row["cycles_proxy"]),
                        f"{row['time_at_freq'] * 1_000_000:.3f}",
                        f"{row['bandwidth_req'] / 1_000_000_000:.3f}",
                        f"{row['utilization'] * 100:.3f}",
                        f"{row['total_utilization'] * 100:.3f}",
                        row["bottleneck"],
                    ]
                )
            )
        (output_dir / "hardware_projection.dat").write_text(
            "\n".join(lines) + "\n"
        )
        print(f"wrote {output_dir / 'hardware_projection.dat'}")

    envelope_path = (
        root / "benchmarks" / "results" / "hardware_envelope.json"
    )
    if envelope_path.exists():
        envelope = json.loads(envelope_path.read_text())
        selected = {
            "arithmetic_loop",
            "branch_control",
            "array_sieve",
            "recursive_fib",
            "bitnet_scalar",
            "bitnet_mimd",
            "bitnet_runtime_decode",
        }
        labels = {
            "arithmetic_loop": "Arithmetic",
            "branch_control": "Branch",
            "array_sieve": "Memory",
            "recursive_fib": "Recursion",
            "bitnet_scalar": "BitNetScalar",
            "bitnet_mimd": "BitNetMIMD",
            "bitnet_runtime_decode": "LocalRuntime",
        }
        lines = [
            "workload steps issue fetch_bpc read_ports write_ports "
            "fetch_gbps sram_kib"
        ]
        for row in envelope["cases"]:
            if row["workload"] not in selected:
                continue
            fetch_gbps = row["fetch_bandwidth_Bps"] / 1e9
            lines.append(
                " ".join(
                    [
                        labels[row["workload"]],
                        str(row["demand"]["steps"]),
                        str(row["issue_width"]),
                        str(row["fetch_bytes_per_cycle"]),
                        str(row["read_ports"]),
                        str(row["write_ports"]),
                        (
                            f"{fetch_gbps:.6f}"
                            if 0 < fetch_gbps < 0.001
                            else f"{fetch_gbps:.3f}"
                        ),
                        f"{row['sram_bytes_min'] / 1024:.1f}",
                    ]
                )
            )
        (output_dir / "hardware_envelope.dat").write_text(
            "\n".join(lines) + "\n"
        )
        print(f"wrote {output_dir / 'hardware_envelope.dat'}")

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
