#!/usr/bin/env python3
import argparse
import pathlib
import re
import subprocess
import tempfile


def run(command, stdin=None, expected=0):
    completed = subprocess.run(
        [str(part) for part in command],
        input=stdin,
        text=True,
        capture_output=True,
    )
    if completed.returncode != expected:
        print("command failed:", " ".join(str(part) for part in command))
        print(completed.stdout, end="")
        print(completed.stderr, end="")
        raise SystemExit(completed.returncode or 1)
    return completed


def steps(stderr):
    match = re.search(r"^steps=(\d+)$", stderr, re.MULTILINE)
    return match.group(1) if match else "unknown"


def metric(stderr, name):
    match = re.search(rf"^{re.escape(name)}=(\d+)$", stderr, re.MULTILINE)
    return match.group(1) if match else "unknown"


def show_output(completed):
    if completed.stdout:
        for line in completed.stdout.rstrip("\n").splitlines():
            print(f"    {line}")
    else:
        print("    <no stdout>")


def heading(index, title):
    print()
    print(f"[{index}/5] {title}")
    print("-" * 64)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tcc", required=True)
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    tcc = pathlib.Path(args.tcc).resolve()
    sqvm = pathlib.Path(args.sqvm).resolve()
    build = root / "build" / "tcc"

    print("OISC Lab tour")
    print("TinyCC -> self-modifying SUBLEQ -> deterministic streams")

    with tempfile.TemporaryDirectory(prefix="oisc-tour-") as temp_name:
        temp = pathlib.Path(temp_name)

        heading(1, "Raw SUBLEQ")
        image = temp / "return42.slexe"
        run([sqvm, "asm", root / "examples/return42.sq", "-o", image])
        completed = run([sqvm, "run", image, "--stats"], expected=42)
        print("    three words, one instruction, no hidden opcodes")
        print(
            f"    exit={completed.returncode} "
            f"steps={steps(completed.stderr)}"
        )

        heading(2, "C compiled directly to SUBLEQ")
        image = temp / "hello.slexe"
        run(
            [
                tcc,
                f"-B{build}",
                f"-I{root / 'include'}",
                root / "examples/hello.c",
                "-o",
                image,
            ]
        )
        completed = run([sqvm, "run", image, "--stats"])
        show_output(completed)
        print(f"    exit=0 steps={steps(completed.stderr)}")

        heading(3, "Two isolated streams with a strict channel")
        flat = temp / "two_streams.slexe"
        streamed = temp / "two_streams.sl3"
        run(
            [
                tcc,
                f"-B{build}",
                f"-I{root / 'include'}",
                root / "examples/two_streams.c",
                "-o",
                flat,
            ]
        )
        run(
            [
                sqvm,
                "wrap-streamed",
                flat,
                "-o",
                streamed,
                "--streams",
                "2",
                "--context",
                "0",
                "--strict-channels",
                "--queue",
                "1:0:1:0",
            ]
        )
        completed = run([sqvm, "run", streamed, "--stats"], expected=42)
        show_output(completed)
        print(f"    exit=42 steps={steps(completed.stderr)}")

        heading(4, "Four-lane SIMD ternary dot product")
        image = temp / "simd_bitnet.slexe"
        run(
            [
                sqvm,
                "asm",
                root / "tests/samples/simd_bitnet_dot.sq",
                "-o",
                image,
            ]
        )
        completed = run([sqvm, "run", image, "--stats"], expected=42)
        show_output(completed)
        print(
            f"    exit=42 steps={steps(completed.stderr)} "
            f"step-lanes={metric(completed.stderr, 'simd-step-lanes')}"
        )

        heading(5, "Forth compiled by the same backend")
        forth = temp / "forth.slexe"
        run(
            [
                tcc,
                f"-B{build}",
                f"-I{root / 'include'}",
                root / "apps/forth/oisc-forth.c",
                "-o",
                forth,
            ]
        )
        source = (root / "examples/square.fs").read_text()
        completed = run([sqvm, "run", forth], stdin=source)
        show_output(completed)
        print("    source-level definition executed on the guest")

    print()
    print("Next:")
    print("  make test               full compiler and VM suite")
    print("  make streamed-tcc-test  multi-stream C integration suite")
    print("  make fuzz               differential compiler and VM fuzzing")
    print("  make qemu-flat-smoke    independent RISC-V QEMU cross-check")
    print("  web/index.html          browser SUBLEQ experiment bench")


if __name__ == "__main__":
    main()
