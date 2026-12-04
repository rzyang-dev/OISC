#!/usr/bin/env python3
import argparse
import csv
import json
import pathlib
import platform
import statistics
import subprocess
import tempfile
import time


NATIVE_ITERATIONS = 1000


FLAT_CASES = [
    ("arithmetic_loop", "benchmarks/workloads/arithmetic_loop.c", True),
    ("branch_control", "benchmarks/workloads/branch_control.c", True),
    ("bitwise_shift", "benchmarks/workloads/bitwise_shift.c", True),
    ("array_sieve", "benchmarks/workloads/array_sieve.c", True),
    ("recursive_fib", "benchmarks/workloads/recursive_fib.c", True),
    ("insertion_sort", "benchmarks/workloads/insertion_sort.c", True),
    ("bitnet_scalar", "examples/bitnet/ternary_dot.c", True),
]


def run(command, expected=0, input_bytes=None, quiet=False):
    kwargs = {
        "input": input_bytes,
        "stderr": subprocess.PIPE,
    }
    if quiet:
        kwargs["stdout"] = subprocess.DEVNULL
    else:
        kwargs["stdout"] = subprocess.PIPE
    completed = subprocess.run(
        [str(part) for part in command],
        **kwargs,
    )
    if completed.returncode != expected:
        print("command failed:", " ".join(str(part) for part in command))
        if completed.stdout is not None:
            print(completed.stdout.decode(errors="replace"))
        print(completed.stderr.decode(errors="replace"))
        raise SystemExit(completed.returncode or 1)
    return completed


def timed(command, expected=0, repeats=1, quiet=False):
    samples = []
    last = None
    for _ in range(repeats):
        start = time.perf_counter_ns()
        last = run(command, expected=expected, quiet=quiet)
        samples.append((time.perf_counter_ns() - start) / 1_000_000)
    return statistics.median(samples), last


def host_description(cc):
    commands = {
        "platform": ["uname", "-a"],
        "cc": [cc, "--version"],
    }
    text = {}
    for name, command in commands.items():
        completed = subprocess.run(command, capture_output=True, text=True)
        text[name] = completed.stdout.splitlines()[0] if completed.stdout else ""
    return text


def scalar_metrics(profile):
    instructions = profile["instructions"]
    branch_total = (
        profile["branch_taken"] + profile["branch_not_taken"]
    )
    memory_ops = profile["word_reads"] + profile["word_writes"]
    return {
        "memory_ops": memory_ops,
        "memory_ops_per_instruction": (
            memory_ops / instructions if instructions else 0
        ),
        "branch_ratio": (
            branch_total / instructions if instructions else 0
        ),
        "taken_ratio": (
            profile["branch_taken"] / instructions if instructions else 0
        ),
        "redirect_ratio": (
            profile["pc_redirects"] / instructions if instructions else 0
        ),
        "control_ratio": (
            profile["control_ops"] / instructions if instructions else 0
        ),
        "selfmod_rate": (
            profile["code_writes"] / instructions if instructions else 0
        ),
        "lane_ops_per_instruction": (
            profile["lane_ops"] / instructions if instructions else 0
        ),
        "data_lane_utilization": (
            profile["data_lane_ops"] / profile["lane_slots"]
            if profile["lane_slots"] else 0
        ),
        "bytes_per_instruction": (
            profile["code_bytes"] / instructions if instructions else 0
        ),
    }


def collect_profile(command, repeats):
    vm_ms, completed = timed(command, expected=42, repeats=repeats)
    lines = completed.stderr.decode().strip().splitlines()
    if len(lines) != 1:
        raise SystemExit(f"expected one profile line, got {len(lines)}")
    profile = json.loads(lines[0])
    profile.update(scalar_metrics(profile))
    return vm_ms, profile, completed.stdout


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tcc", required=True)
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--repeats", type=int, default=7)
    parser.add_argument("--native-repeats", type=int, default=31)
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    output_dir = root / "benchmarks" / "results"
    output_dir.mkdir(parents=True, exist_ok=True)
    cases = []

    with tempfile.TemporaryDirectory(prefix="oisc-profile-") as temp_name:
        temp = pathlib.Path(temp_name)
        for name, source_name, host_runnable in FLAT_CASES:
            source = root / source_name
            image = temp / f"{name}.slexe"
            compile_command = [
                args.tcc,
                f"-B{root / 'build/tcc'}",
                f"-I{root / 'include'}",
                source,
                "-o",
                image,
            ]
            compile_ms, _ = timed(compile_command, repeats=3)
            vm_ms, profile, output = collect_profile(
                [args.sqvm, "run", image, "--profile-json"],
                args.repeats,
            )
            native_ms = ""
            if host_runnable:
                native = temp / name
                harness = temp / f"{name}_harness.c"
                harness.write_text(
                    "int workload_main(void) __attribute__((noinline));\n"
                    "#define main workload_main\n"
                    f'#include "{source.as_posix()}"\n'
                    "#undef main\n"
                    "int main(void)\n"
                    "{\n"
                    "    int i;\n"
                    "    int (*volatile fn)(void) = workload_main;\n"
                    f"    for (i = 0; i < {NATIVE_ITERATIONS}; i++)\n"
                    "        if (fn() != 42)\n"
                    "            return 2;\n"
                    "    return 42;\n"
                    "}\n"
                )
                run(
                    [
                        args.cc,
                        "-O2",
                        f"-I{root / 'include'}",
                        harness,
                        "-o",
                        native,
                    ]
                )
                native_total_ms, _ = timed(
                    [native],
                    expected=42,
                    repeats=args.native_repeats,
                    quiet=True,
                )
                native_ms = native_total_ms / NATIVE_ITERATIONS
            cases.append(
                {
                    "case": name,
                    "kind": "flat-c",
                    "source": source_name,
                    "compile_ms": compile_ms,
                    "vm_ms": vm_ms,
                    "native_ms": native_ms,
                    "native_speedup": (
                        vm_ms / native_ms if native_ms else ""
                    ),
                    "stdout_bytes": len(output),
                    **profile,
                }
            )

        mimd_image = temp / "bitnet_mimd.slexe"
        mimd_wrapped = temp / "bitnet_mimd.sl3"
        run(
            [
                args.tcc,
                f"-B{root / 'build/tcc'}",
                f"-I{root / 'include'}",
                root / "examples/bitnet/ternary_rows_mimd.c",
                "-o",
                mimd_image,
            ]
        )
        run(
            [
                args.sqvm,
                "wrap-streamed",
                mimd_image,
                "-o",
                mimd_wrapped,
                "--streams",
                "4",
                "--context",
                "0",
                "--strict-channels",
                "--queue",
                "1:0:1:0",
                "--queue",
                "2:0:1:0",
                "--queue",
                "3:0:1:0",
            ]
        )
        vm_ms, profile, output = collect_profile(
            [args.sqvm, "run", mimd_wrapped, "--profile-json"],
            args.repeats,
        )
        cases.append(
            {
                "case": "bitnet_mimd",
                "kind": "streamed-mimd",
                "source": "examples/bitnet/ternary_rows_mimd.c",
                "compile_ms": "",
                "vm_ms": vm_ms,
                "native_ms": "",
                "native_speedup": "",
                "stdout_bytes": len(output),
                **profile,
            }
        )

        simd_image = temp / "simd_bitnet.slexe"
        assemble_ms, _ = timed(
            [
                args.sqvm,
                "asm",
                root / "tests/samples/simd_bitnet_dot.sq",
                "-o",
                simd_image,
            ],
            repeats=3,
        )
        vm_ms, profile, output = collect_profile(
            [args.sqvm, "run", simd_image, "--profile-json"],
            args.repeats,
        )
        cases.append(
            {
                "case": "bitnet_simd",
                "kind": "simd",
                "source": "tests/samples/simd_bitnet_dot.sq",
                "compile_ms": assemble_ms,
                "vm_ms": vm_ms,
                "native_ms": "",
                "native_speedup": "",
                "stdout_bytes": len(output),
                **profile,
            }
        )

        runtime_image = temp / "simd_bitnet_runtime.slexe"
        assemble_ms, _ = timed(
            [
                args.sqvm,
                "asm",
                root / "tests/samples/simd_bitnet_runtime_decode.sq",
                "-o",
                runtime_image,
            ],
            repeats=3,
        )
        vm_ms, profile, output = collect_profile(
            [args.sqvm, "run", runtime_image, "--profile-json"],
            args.repeats,
        )
        cases.append(
            {
                "case": "bitnet_runtime_decode",
                "kind": "simd-runtime-decode",
                "source": "tests/samples/simd_bitnet_runtime_decode.sq",
                "compile_ms": assemble_ms,
                "vm_ms": vm_ms,
                "native_ms": "",
                "native_speedup": "",
                "stdout_bytes": len(output),
                **profile,
            }
        )

    environment = host_description(args.cc)
    environment.update(
        {
            "python": platform.python_version(),
            "machine": platform.machine(),
            "measured_at": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
        }
    )
    payload = {"environment": environment, "cases": cases}
    (output_dir / "profile_bench.json").write_text(
        json.dumps(payload, indent=2) + "\n"
    )

    columns = [
        "case",
        "kind",
        "source",
        "compile_ms",
        "native_ms",
        "vm_ms",
        "native_speedup",
        "model",
        "lanes",
        "instructions",
        "steps",
        "code_bytes",
        "memory_bytes",
        "word_reads",
        "word_writes",
        "code_writes",
        "branch_taken",
        "branch_not_taken",
        "pc_redirects",
        "control_ops",
        "input_ops",
        "output_ops",
        "lane_ops",
        "data_ops",
        "lane_slots",
        "data_lane_ops",
        "masked_noops",
        "memory_ops",
        "memory_ops_per_instruction",
        "branch_ratio",
        "taken_ratio",
        "redirect_ratio",
        "control_ratio",
        "selfmod_rate",
        "lane_ops_per_instruction",
        "data_lane_utilization",
        "bytes_per_instruction",
        "stdout_bytes",
    ]
    with (output_dir / "profile_bench.csv").open("w", newline="") as file:
        writer = csv.DictWriter(
            file,
            fieldnames=columns,
            lineterminator="\n",
        )
        writer.writeheader()
        writer.writerows(cases)

    print(
        f"{'case':20} {'model':>5} {'lanes':>5} {'steps':>12} "
        f"{'vm_ms':>9} {'native_ms':>10}"
    )
    for case in cases:
        native = (
            f"{case['native_ms']:.3f}"
            if case["native_ms"] != ""
            else "-"
        )
        print(
            f"{case['case']:20} {case['model']:5d} {case['lanes']:5d} "
            f"{case['steps']:12d} {case['vm_ms']:9.3f} {native:>10}"
        )
    print(f"wrote {output_dir / 'profile_bench.csv'}")
    print(f"wrote {output_dir / 'profile_bench.json'}")


if __name__ == "__main__":
    main()
