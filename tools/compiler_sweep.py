#!/usr/bin/env python3
"""Measure TinyCC's SUBLEQ compiler surface on the workload corpus."""

import argparse
import csv
import hashlib
import json
import pathlib
import platform
import statistics
import subprocess
import sys
import tempfile
import time
from dataclasses import dataclass


PROJECT_ROOT = pathlib.Path(__file__).resolve().parents[1]
RESULT_SCHEMA = 1
EXPECTED_EXIT = 42
DEFAULT_MAX_STEPS = 10_000_000


@dataclass(frozen=True)
class Workload:
    name: str
    source: str
    expected_stdout: bytes


@dataclass(frozen=True)
class Profile:
    name: str
    flags: tuple
    description: str


@dataclass
class CommandResult:
    returncode: object
    stdout: bytes
    stderr: bytes
    elapsed_ms: float
    error: str


WORKLOADS = (
    Workload("arithmetic_loop", "benchmarks/workloads/arithmetic_loop.c", b""),
    Workload("branch_control", "benchmarks/workloads/branch_control.c", b""),
    Workload("bitwise_shift", "benchmarks/workloads/bitwise_shift.c", b""),
    Workload("array_sieve", "benchmarks/workloads/array_sieve.c", b""),
    Workload("recursive_fib", "benchmarks/workloads/recursive_fib.c", b""),
    Workload("insertion_sort", "benchmarks/workloads/insertion_sort.c", b""),
    Workload(
        "bitnet_ternary",
        "examples/bitnet/ternary_dot.c",
        b"bitnet ternary dot: -21 0 -8 9\n",
    ),
)


PROFILES = (
    Profile("baseline", (), "no additional compiler flags"),
    Profile("O0", ("-O0",), "TinyCC -O0; no __OPTIMIZE__ macro"),
    Profile("O1", ("-O1",), "TinyCC -O1; defines __OPTIMIZE__"),
    Profile("O2", ("-O2",), "TinyCC -O2; defines __OPTIMIZE__"),
    Profile("no-common", ("-fno-common",), "place tentative definitions in BSS"),
    Profile(
        "unsigned-char",
        ("-funsigned-char",),
        "make plain char unsigned",
    ),
    Profile(
        "no-unwind",
        ("-fno-asynchronous-unwind-tables",),
        "disable asynchronous unwind-table emission",
    ),
    Profile(
        "O2-no-unwind",
        ("-O2", "-fno-asynchronous-unwind-tables"),
        "combine the optimizer macro with unwind-table suppression",
    ),
)


PROFILE_BY_NAME = {profile.name: profile for profile in PROFILES}
CASE_BY_NAME = {case.name: case for case in WORKLOADS}
PROFILE_FIELDS = (
    "model",
    "instructions",
    "steps",
    "lanes",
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
)
CSV_FIELDS = (
    "case",
    "source",
    "profile",
    "flags",
    "compile_success",
    "compile_ms",
    "image_bytes",
    "image_sha256",
    "instructions",
    "steps",
    "code_bytes",
    "memory_bytes",
    "pc_redirects",
    "code_writes",
    "control_ops",
    "stdout_bytes",
    "exit_code",
    "runtime_success",
    "validation_ok",
    "image_matches_baseline",
    "image_bytes_delta",
    "steps_delta",
    "error",
)


def build_parser():
    parser = argparse.ArgumentParser(
        description=(
            "Compile and profile all C workloads under TinyCC flag variants, "
            "then compare the resulting SUBLEQ images and dynamic behavior."
        )
    )
    parser.add_argument(
        "--root",
        type=pathlib.Path,
        default=PROJECT_ROOT,
        help="project root containing benchmarks/ and examples/",
    )
    parser.add_argument(
        "--tcc",
        type=pathlib.Path,
        help="subleq-tcc executable (default: ROOT/build/tcc/subleq-tcc)",
    )
    parser.add_argument(
        "--sqvm",
        type=pathlib.Path,
        help="sqvm executable (default: ROOT/build/sqvm)",
    )
    parser.add_argument(
        "--case",
        action="append",
        choices=tuple(CASE_BY_NAME),
        dest="cases",
        help="workload to run; repeat to select multiple (default: all)",
    )
    parser.add_argument(
        "--profile",
        action="append",
        choices=tuple(PROFILE_BY_NAME),
        dest="profiles",
        help="compiler profile to run; repeat to select multiple",
    )
    parser.add_argument(
        "--compile-repeats",
        type=int,
        default=3,
        help="compilations per case/profile, median time reported (default: 3)",
    )
    parser.add_argument(
        "--repeats",
        type=int,
        default=1,
        help="VM executions per case/profile (default: 1)",
    )
    parser.add_argument(
        "--max-steps",
        type=int,
        default=DEFAULT_MAX_STEPS,
        help=f"SUBLEQ instruction limit (default: {DEFAULT_MAX_STEPS})",
    )
    parser.add_argument(
        "--timeout",
        type=float,
        default=120.0,
        help="timeout in seconds for each compiler or VM process",
    )
    parser.add_argument(
        "--output-dir",
        type=pathlib.Path,
        help="result directory (default: ROOT/benchmarks/results)",
    )
    return parser


def parse_args(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)
    args.root = args.root.resolve()
    args.tcc = (
        args.tcc.resolve()
        if args.tcc
        else args.root / "build" / "tcc" / "subleq-tcc"
    )
    args.sqvm = (
        args.sqvm.resolve() if args.sqvm else args.root / "build" / "sqvm"
    )
    args.output_dir = (
        args.output_dir.resolve()
        if args.output_dir
        else args.root / "benchmarks" / "results"
    )
    if args.compile_repeats < 1:
        parser.error("--compile-repeats must be at least 1")
    if args.repeats < 1:
        parser.error("--repeats must be at least 1")
    if args.max_steps < 1:
        parser.error("--max-steps must be at least 1")
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    args.cases = args.cases or [case.name for case in WORKLOADS]
    args.profiles = args.profiles or [profile.name for profile in PROFILES]
    return args


def run_process(command, input_bytes=None, timeout=120.0):
    command = [str(part) for part in command]
    started = time.perf_counter_ns()
    try:
        completed = subprocess.run(
            command,
            input=input_bytes,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            timeout=timeout,
        )
        elapsed_ms = (time.perf_counter_ns() - started) / 1_000_000
        return CommandResult(
            completed.returncode,
            completed.stdout,
            completed.stderr,
            elapsed_ms,
            "",
        )
    except subprocess.TimeoutExpired as error:
        elapsed_ms = (time.perf_counter_ns() - started) / 1_000_000
        return CommandResult(
            None,
            error.stdout or b"",
            error.stderr or b"",
            elapsed_ms,
            f"timed out after {timeout:g}s",
        )
    except OSError as error:
        elapsed_ms = (time.perf_counter_ns() - started) / 1_000_000
        return CommandResult(None, b"", b"", elapsed_ms, str(error))


def image_metadata(path):
    digest = hashlib.sha256()
    size = 0
    with pathlib.Path(path).open("rb") as file:
        while True:
            chunk = file.read(1024 * 1024)
            if not chunk:
                break
            size += len(chunk)
            digest.update(chunk)
    return size, digest.hexdigest()


def compact_stream(data, limit=4000):
    return data.decode(errors="replace")[:limit].strip()


def compile_command(tcc, root, profile, source, image):
    return [
        tcc,
        f"-B{root / 'build/tcc'}",
        f"-I{root / 'include'}",
        *profile.flags,
        source,
        "-o",
        image,
    ]


def parse_profile(stderr):
    lines = stderr.decode(errors="replace").strip().splitlines()
    if len(lines) != 1:
        return None, f"expected one profile JSON line, got {len(lines)}"
    try:
        profile = json.loads(lines[0])
    except json.JSONDecodeError as error:
        return None, f"invalid profile JSON: {error}"
    missing = set(PROFILE_FIELDS) - profile.keys()
    if missing:
        return None, f"profile is missing fields: {sorted(missing)}"
    return profile, ""


def run_profile_probe(root, tcc, sqvm, profile, temp, timeout):
    probe_source = temp / f"probe-{profile.name}.c"
    probe_image = temp / f"probe-{profile.name}.slexe"
    probe_source.write_text("int main(void) { return 42; }\n")

    compile_result = run_process(
        compile_command(tcc, root, profile, probe_source, probe_image),
        timeout=timeout,
    )
    compiler_accepted = compile_result.returncode == 0
    image_bytes = None
    image_sha256 = None
    backend_accepted = False
    run_status = None
    run_stderr = ""
    if compiler_accepted and probe_image.is_file():
        image_bytes, image_sha256 = image_metadata(probe_image)
        run_result = run_process(
            [sqvm, "run", probe_image, "--max-steps", 10_000_000],
            timeout=timeout,
        )
        run_status = run_result.returncode
        backend_accepted = run_result.returncode == EXPECTED_EXIT
        run_stderr = compact_stream(run_result.stderr)

    define_result = run_process(
        [tcc, *profile.flags, "-E", "-dM", "-"],
        input_bytes=b"",
        timeout=timeout,
    )
    optimizer_define = define_result.returncode == 0 and any(
        line.startswith("#define __OPTIMIZE__")
        for line in define_result.stdout.decode(errors="replace").splitlines()
    )
    return {
        "profile": profile.name,
        "flags": list(profile.flags),
        "description": profile.description,
        "compiler_accepted": compiler_accepted,
        "backend_accepted": backend_accepted,
        "compiler_exit_code": compile_result.returncode,
        "backend_exit_code": run_status,
        "optimizer_macro": optimizer_define,
        "image_bytes": image_bytes,
        "image_sha256": image_sha256,
        "compile_stdout": compact_stream(compile_result.stdout),
        "compile_stderr": compact_stream(compile_result.stderr),
        "backend_stderr": run_stderr,
        "error": compile_result.error or (
            "" if compiler_accepted else "probe compilation failed"
        ),
    }


def run_case_profile(root, tcc, sqvm, workload, profile, temp, args):
    compile_results = []
    image_paths = []
    metadata = []
    errors = []
    compile_stdout = []
    compile_stderr = []

    for repeat in range(args.compile_repeats):
        image = temp / (
            f"{workload.name}-{profile.name}-compile-{repeat}.slexe"
        )
        result = run_process(
            compile_command(
                tcc, root, profile, root / workload.source, image
            ),
            timeout=args.timeout,
        )
        compile_results.append(result)
        image_paths.append(image)
        compile_stdout.append(compact_stream(result.stdout))
        compile_stderr.append(compact_stream(result.stderr))
        if result.returncode != 0:
            errors.append(
                f"compile repeat {repeat} failed with "
                f"{result.returncode}: "
                f"{compact_stream(result.stderr) or result.error}"
            )
        elif not image.is_file():
            errors.append(
                f"compile repeat {repeat} returned success without an image"
            )
        else:
            metadata.append(image_metadata(image))

    compile_success = (
        len(metadata) == args.compile_repeats
        and all(result.returncode == 0 for result in compile_results)
    )
    hashes = [entry[1] for entry in metadata]
    sizes = [entry[0] for entry in metadata]
    compile_deterministic = (
        compile_success and len(set(hashes)) == 1 and len(set(sizes)) == 1
    )
    if compile_success and not compile_deterministic:
        errors.append("repeated compilations produced different images")

    runtime_results = []
    runtime_profiles = []
    exit_codes = []
    stdout_runs = []
    if compile_success:
        for repeat in range(args.repeats):
            run_result = run_process(
                [
                    sqvm,
                    "run",
                    image_paths[0],
                    "--profile-json",
                    "--max-steps",
                    args.max_steps,
                ],
                timeout=args.timeout,
            )
            runtime_results.append(run_result)
            exit_codes.append(run_result.returncode)
            stdout_runs.append(run_result.stdout)
            if run_result.returncode != EXPECTED_EXIT:
                errors.append(
                    f"run repeat {repeat} exited {run_result.returncode}, "
                    f"expected {EXPECTED_EXIT}: "
                    f"{compact_stream(run_result.stderr) or run_result.error}"
                )
            if run_result.stdout != workload.expected_stdout:
                errors.append(
                    f"run repeat {repeat} stdout was "
                    f"{len(run_result.stdout)} bytes, expected "
                    f"{len(workload.expected_stdout)} bytes"
                )
            runtime_profile, profile_error = parse_profile(run_result.stderr)
            if runtime_profile is None:
                errors.append(f"run repeat {repeat}: {profile_error}")
            else:
                runtime_profiles.append(runtime_profile)

    runtime_success = (
        compile_success
        and len(runtime_results) == args.repeats
        and all(code == EXPECTED_EXIT for code in exit_codes)
        and all(
            output == workload.expected_stdout for output in stdout_runs
        )
        and len(runtime_profiles) == args.repeats
    )
    runtime_deterministic = (
        runtime_success
        and len({json.dumps(item, sort_keys=True) for item in runtime_profiles})
        == 1
        and len(set(stdout_runs)) == 1
        and len(set(exit_codes)) == 1
    )
    if runtime_success and not runtime_deterministic:
        errors.append("repeated VM executions produced different results")

    dynamic = runtime_profiles[0] if runtime_profiles else {}
    image_bytes = sizes[0] if sizes else None
    image_sha256 = hashes[0] if hashes else None
    compile_ms = statistics.median(
        result.elapsed_ms for result in compile_results
    )
    stdout_bytes = len(stdout_runs[0]) if stdout_runs else None
    exit_code = exit_codes[0] if exit_codes else None
    row = {
        "case": workload.name,
        "source": workload.source,
        "profile": profile.name,
        "flags": " ".join(profile.flags),
        "compile_success": compile_success,
        "compile_ms": round(compile_ms, 6),
        "image_bytes": image_bytes,
        "image_sha256": image_sha256,
        "instructions": dynamic.get("instructions"),
        "steps": dynamic.get("steps"),
        "code_bytes": dynamic.get("code_bytes"),
        "memory_bytes": dynamic.get("memory_bytes"),
        "pc_redirects": dynamic.get("pc_redirects"),
        "code_writes": dynamic.get("code_writes"),
        "control_ops": dynamic.get("control_ops"),
        "stdout_bytes": stdout_bytes,
        "exit_code": exit_code,
        "runtime_success": runtime_success,
        "validation_ok": (
            compile_success
            and compile_deterministic
            and runtime_success
            and runtime_deterministic
            and not errors
        ),
        "image_matches_baseline": None,
        "image_bytes_delta": None,
        "steps_delta": None,
        "error": "; ".join(errors),
        "compile_stdout": [text for text in compile_stdout if text],
        "compile_stderr": [text for text in compile_stderr if text],
    }
    return row


def annotate_baseline_comparisons(rows):
    baseline = {
        row["case"]: row for row in rows if row["profile"] == "baseline"
    }
    dynamic_fields = (
        "instructions",
        "steps",
        "pc_redirects",
        "code_writes",
        "control_ops",
    )
    for row in rows:
        reference = baseline.get(row["case"])
        if reference is None or not row["compile_success"]:
            continue
        if reference["image_sha256"] and row["image_sha256"]:
            row["image_matches_baseline"] = (
                row["image_sha256"] == reference["image_sha256"]
            )
        if (
            reference["image_bytes"] is not None
            and row["image_bytes"] is not None
        ):
            row["image_bytes_delta"] = (
                row["image_bytes"] - reference["image_bytes"]
            )
        if reference["steps"] is not None and row["steps"] is not None:
            row["steps_delta"] = row["steps"] - reference["steps"]
        row["dynamic_matches_baseline"] = all(
            row[field] == reference[field] for field in dynamic_fields
        )


def summarize_profile(profile_name, rows, probes):
    profile_rows = [row for row in rows if row["profile"] == profile_name]
    valid_rows = [row for row in profile_rows if row["validation_ok"]]
    changed = [
        row["case"]
        for row in profile_rows
        if row["image_matches_baseline"] is False
    ]
    identical = [
        row["case"]
        for row in profile_rows
        if row["image_matches_baseline"] is True
    ]
    dynamic_changed = [
        row["case"]
        for row in profile_rows
        if row.get("dynamic_matches_baseline") is False
    ]
    deltas = [
        row["image_bytes_delta"]
        for row in profile_rows
        if row["image_bytes_delta"] not in (None, 0)
    ]
    probe = probes[profile_name]
    if not profile_rows:
        verdict = "not run"
    elif len(valid_rows) != len(profile_rows):
        verdict = "incomplete or invalid; inspect row errors"
    elif profile_name == "baseline":
        verdict = "reference profile"
    elif changed:
        verdict = "changes SUBLEQ images"
    elif dynamic_changed:
        verdict = "images match but dynamic metrics differ"
    elif probe["compiler_accepted"] and probe["backend_accepted"]:
        verdict = "accepted but no image or dynamic difference on this corpus"
    else:
        verdict = "not accepted by the compiler or backend"
    return {
        "profile": profile_name,
        "flags": list(PROFILE_BY_NAME[profile_name].flags),
        "description": PROFILE_BY_NAME[profile_name].description,
        "compiler_accepted": probe["compiler_accepted"],
        "backend_accepted": probe["backend_accepted"],
        "optimizer_macro": probe["optimizer_macro"],
        "cases_total": len(profile_rows),
        "cases_validated": len(valid_rows),
        "image_changed_cases": changed,
        "image_identical_cases": identical,
        "dynamic_changed_cases": dynamic_changed,
        "image_byte_delta_min": min(deltas) if deltas else 0,
        "image_byte_delta_max": max(deltas) if deltas else 0,
        "verdict": verdict,
    }


def build_o_level_evidence(rows, all_cases):
    o_names = ("O0", "O1", "O2")
    by_case = {}
    for case_name in all_cases:
        images = {}
        for profile_name in o_names:
            row = next(
                (
                    item
                    for item in rows
                    if item["case"] == case_name
                    and item["profile"] == profile_name
                ),
                None,
            )
            if row is not None and row["image_sha256"]:
                images[profile_name] = row["image_sha256"]
        by_case[case_name] = images
    complete = all(
        len(images) == len(o_names) for images in by_case.values()
    )
    image_changed = any(
        len(set(images.values())) > 1 for images in by_case.values()
    )
    if complete and not image_changed:
        conclusion = (
            "-O0, -O1, and -O2 are accepted by this backend, but they "
            "produce byte-identical SUBLEQ images for every tested source. "
            "-O1/-O2 only define __OPTIMIZE__; no optimizer pass changes "
            "these images."
        )
    elif complete:
        conclusion = (
            "-O levels produce at least one different SUBLEQ image in this "
            "corpus; inspect image_changed_cases and hashes."
        )
    else:
        conclusion = (
            "The -O probe series is incomplete; inspect invalid case rows."
        )
    return {
        "profiles": list(o_names),
        "complete": complete,
        "images_changed": image_changed,
        "conclusion": conclusion,
    }


def environment_description(root, tcc, sqvm, args):
    tcc_version = run_process([tcc, "-v"], timeout=args.timeout)
    tcc_version_text = compact_stream(tcc_version.stdout + tcc_version.stderr)
    return {
        "python": platform.python_version(),
        "platform": platform.platform(),
        "machine": platform.machine(),
        "root": str(root),
        "tcc": str(tcc),
        "tcc_version": tcc_version_text,
        "sqvm": str(sqvm),
        "compile_repeats": args.compile_repeats,
        "runtime_repeats": args.repeats,
        "max_steps": args.max_steps,
    }


def write_results(payload, rows, output_dir):
    output_dir.mkdir(parents=True, exist_ok=True)
    json_path = output_dir / "compiler_sweep.json"
    csv_path = output_dir / "compiler_sweep.csv"
    json_path.write_text(json.dumps(payload, indent=2, sort_keys=True) + "\n")
    with csv_path.open("w", newline="") as file:
        writer = csv.DictWriter(
            file,
            fieldnames=CSV_FIELDS,
            extrasaction="ignore",
            lineterminator="\n",
        )
        writer.writeheader()
        writer.writerows(rows)
    return json_path, csv_path


def run_sweep(
    root,
    tcc,
    sqvm,
    case_names=None,
    profile_names=None,
    compile_repeats=3,
    repeats=1,
    max_steps=DEFAULT_MAX_STEPS,
    timeout=120.0,
    output_dir=None,
):
    root = pathlib.Path(root).resolve()
    tcc = pathlib.Path(tcc).resolve()
    sqvm = pathlib.Path(sqvm).resolve()
    output_dir = (
        pathlib.Path(output_dir).resolve()
        if output_dir
        else root / "benchmarks" / "results"
    )
    case_names = list(case_names or [case.name for case in WORKLOADS])
    profile_names = list(
        profile_names or [profile.name for profile in PROFILES]
    )
    unknown_cases = set(case_names) - CASE_BY_NAME.keys()
    unknown_profiles = set(profile_names) - PROFILE_BY_NAME.keys()
    if unknown_cases:
        raise ValueError(f"unknown workloads: {sorted(unknown_cases)}")
    if unknown_profiles:
        raise ValueError(f"unknown profiles: {sorted(unknown_profiles)}")
    if compile_repeats < 1 or repeats < 1:
        raise ValueError("compile_repeats and repeats must be positive")

    class Args:
        pass

    args = Args()
    args.compile_repeats = compile_repeats
    args.repeats = repeats
    args.max_steps = max_steps
    args.timeout = timeout

    rows = []
    probes = {}
    with tempfile.TemporaryDirectory(prefix="oisc-compiler-sweep-") as temp_name:
        temp = pathlib.Path(temp_name)
        for profile_name in profile_names:
            probes[profile_name] = run_profile_probe(
                root,
                tcc,
                sqvm,
                PROFILE_BY_NAME[profile_name],
                temp,
                timeout,
            )
        for profile_name in profile_names:
            for case_name in case_names:
                rows.append(
                    run_case_profile(
                        root,
                        tcc,
                        sqvm,
                        CASE_BY_NAME[case_name],
                        PROFILE_BY_NAME[profile_name],
                        temp,
                        args,
                    )
                )

    annotate_baseline_comparisons(rows)
    summaries = [
        summarize_profile(profile_name, rows, probes)
        for profile_name in profile_names
    ]
    validation_failures = [
        {
            "case": row["case"],
            "profile": row["profile"],
            "error": row["error"],
        }
        for row in rows
        if not row["validation_ok"]
    ]
    payload = {
        "schema": RESULT_SCHEMA,
        "tool": "compiler_sweep",
        "expected_exit": EXPECTED_EXIT,
        "environment": environment_description(root, tcc, sqvm, args),
        "profiles": [probes[name] for name in profile_names],
        "cases": rows,
        "summary": {
            "workloads": case_names,
            "profile_evidence": summaries,
            "o_level_evidence": build_o_level_evidence(rows, case_names),
            "validation_failures": validation_failures,
        },
    }
    json_path, csv_path = write_results(payload, rows, output_dir)
    return payload, rows, (json_path, csv_path)


def print_summary(payload, paths):
    summary = payload["summary"]
    print(
        f"{'profile':16} {'compiler':>8} {'backend':>7} {'valid':>7} "
        f"{'image+':>7} {'dyn+':>5}  verdict"
    )
    for entry in summary["profile_evidence"]:
        print(
            f"{entry['profile']:16} "
            f"{str(entry['compiler_accepted']):>8} "
            f"{str(entry['backend_accepted']):>7} "
            f"{entry['cases_validated']:>3}/{entry['cases_total']:<3} "
            f"{len(entry['image_changed_cases']):>7} "
            f"{len(entry['dynamic_changed_cases']):>5}  "
            f"{entry['verdict']}"
        )
    print()
    print(summary["o_level_evidence"]["conclusion"])
    if summary["validation_failures"]:
        print(
            f"{len(summary['validation_failures'])} validation failure(s); "
            "see result JSON and CSV."
        )
    print(f"wrote {paths[0]}")
    print(f"wrote {paths[1]}")


def main(argv=None):
    args = parse_args(argv)
    payload, _, paths = run_sweep(
        args.root,
        args.tcc,
        args.sqvm,
        case_names=args.cases,
        profile_names=args.profiles,
        compile_repeats=args.compile_repeats,
        repeats=args.repeats,
        max_steps=args.max_steps,
        timeout=args.timeout,
        output_dir=args.output_dir,
    )
    print_summary(payload, paths)
    return 1 if payload["summary"]["validation_failures"] else 0


if __name__ == "__main__":
    sys.exit(main())
