#!/usr/bin/env python3
import argparse
import difflib
import random
import subprocess
import tempfile
from pathlib import Path


def signed_operand(rng):
    return rng.randint(-1000, 1000)


def unsigned_operand(rng):
    return rng.getrandbits(32)


def wide_signed_operand(rng):
    return rng.randint(-(1 << 31), (1 << 31) - 1)


def make_case(rng):
    a = signed_operand(rng)
    b = signed_operand(rng)
    c = rng.randint(-64, 64)
    u = unsigned_operand(rng)
    v = unsigned_operand(rng)
    p = wide_signed_operand(rng)
    q = wide_signed_operand(rng)
    if q == 0 or (p == -(1 << 31) and q == -1):
        q = 1
    n = rng.randint(0, 31)
    kind = rng.randrange(24)

    if kind == 0:
        kind, expr = "d", "(a + b)"
    elif kind == 1:
        kind, expr = "d", "(a - b)"
    elif kind == 2:
        kind, expr = "d", "(a * c)"
    elif kind == 3:
        divisor = "b" if b != 0 else "1"
        kind, expr = "d", f"(a / {divisor})"
    elif kind == 4:
        divisor = "b" if b != 0 else "1"
        kind, expr = "d", f"(a % {divisor})"
    elif kind == 5:
        kind, expr = "d", "((a < b) + ((a >= b) << 1))"
    elif kind == 6:
        kind, expr = "d", "((a & b) ^ (a | b))"
    elif kind == 7:
        kind, expr = "d", "(~a)"
    elif kind == 8:
        kind, expr = "x", "(u & v)"
    elif kind == 9:
        kind, expr = "x", "(u | v)"
    elif kind == 10:
        kind, expr = "x", "(u ^ v)"
    elif kind == 11:
        kind, expr = "x", "(u >> n)"
    elif kind == 12:
        kind, expr = "x", "(u << n)"
    elif kind == 13:
        kind, expr = "d", "(a >> n)"
    elif kind == 14:
        kind, expr = "d", "((u < v) + ((u >= v) << 1))"
    elif kind == 15:
        kind, expr = "d", "((a + c) ^ (b - c))"
    elif kind == 16:
        kind, expr = "d", "((!!a) + ((!!b) << 1) + ((!(a == b)) << 2))"
    elif kind == 17:
        kind, expr = "d", "(((a < b) == (a != b)) + (((u < v) == (u != v)) << 1))"
    elif kind == 18:
        kind, expr = "d", "((a < b) ? (a == 0 ? 1 : 2) : (b != 0 ? 4 : 8))"
    elif kind == 19:
        kind, expr = "d", "((!a) + ((!b) << 1) + ((!(a < b)) << 2))"
    elif kind == 20:
        kind, expr = "x", f"(u / (v ? v : 1u))"
    elif kind == 21:
        kind, expr = "x", f"(u % (v ? v : 1u))"
    elif kind == 22:
        kind, expr = "d", f"(p / {q})"
    else:
        kind, expr = "d", f"(p % {q})"
    return kind, expr, a, b, c, u, v, p, q, n


def compile_source(tcc, root, source, output):
    return subprocess.run(
        [
            str(tcc),
            f"-B{root / 'build/tcc'}",
            f"-I{root / 'include'}",
            str(source),
            "-o",
            str(output),
        ],
        text=True,
        capture_output=True,
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tcc", required=True)
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=64)
    parser.add_argument("--max-steps", default="300000000")
    args = parser.parse_args()

    root = Path(args.root).resolve()
    rng = random.Random(args.seed)
    cases = [make_case(rng) for _ in range(args.count)]
    with tempfile.TemporaryDirectory(prefix="oisc-fuzz-") as temp:
        temp = Path(temp)
        for index, (kind, expr, a, b, c, u, v, p, q, n) in enumerate(cases):
            output = (
                f"    putint({expr});"
                if kind == "d"
                else f"    puthex((unsigned)({expr}));"
            )
            output = output + "\n    putchar('\\n');"
            source_text = "\n".join(
                [
                    '#include "oisc.h"',
                    "",
                    "#ifndef __SUBLEQ__",
                    "int putint(int value)",
                    "{",
                    '    printf("%d", value);',
                    "    return 0;",
                    "}",
                    "",
                    "int puthex(unsigned value)",
                    "{",
                    '    printf("%08x", value);',
                    "    return 0;",
                    "}",
                    "#endif",
                    "",
                    "int main(void)",
                    "{",
                    f"    volatile int a = {a};",
                    f"    volatile int b = {b};",
                    f"    volatile int c = {c};",
                    f"    volatile unsigned u = {u}u;",
                    f"    volatile unsigned v = {v}u;",
                    f"    volatile int p = {p};",
                    f"    volatile int q = {q};",
                    f"    volatile int n = {n};",
                    output,
                    "    return 0;",
                    "}",
                    "",
                ]
            )
            source = temp / f"fuzz_{index}.c"
            source.write_text(source_text)
            target_image = temp / f"target_{index}.slexe"
            native_binary = temp / f"native_{index}"

            target_build = compile_source(
                Path(args.tcc), root, source, target_image
            )
            if target_build.returncode != 0:
                print(target_build.stdout)
                print(target_build.stderr)
                print(source_text)
                return 1

            native_build = subprocess.run(
                ["cc", "-O0", "-fwrapv", f"-I{root / 'include'}",
                 str(source), "-o", str(native_binary)],
                text=True,
                capture_output=True,
            )
            if native_build.returncode != 0:
                print(native_build.stdout)
                print(native_build.stderr)
                return 1

            native_run = subprocess.run(
                [str(native_binary)], text=True, capture_output=True
            )
            target_run = subprocess.run(
                [
                    args.sqvm,
                    "run",
                    str(target_image),
                    "--max-steps",
                    args.max_steps,
                ],
                text=True,
                capture_output=True,
            )

            if native_run.returncode != 0 or target_run.returncode != 0:
                print(f"case {index}: {expr}")
                print(f"native rc={native_run.returncode}")
                print(f"target rc={target_run.returncode}")
                print(target_run.stderr)
                print(source_text)
                return 1
            if native_run.stdout != target_run.stdout:
                print(
                    f"fuzz mismatch: seed={args.seed} "
                    f"count={args.count} case={index}"
                )
                diff = difflib.unified_diff(
                    native_run.stdout.splitlines(True),
                    target_run.stdout.splitlines(True),
                    fromfile="native",
                    tofile="subleq",
                )
                print("".join(diff))
                print(source_text)
                return 1

    print(f"fuzz ok: seed={args.seed} count={args.count}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
