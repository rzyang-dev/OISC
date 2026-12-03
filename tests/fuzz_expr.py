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


def make_case(rng):
    a = signed_operand(rng)
    b = signed_operand(rng)
    c = rng.randint(-64, 64)
    u = unsigned_operand(rng)
    v = unsigned_operand(rng)
    n = rng.randint(0, 31)
    kind = rng.randrange(16)

    if kind == 0:
        return "d", f"({a} + {b})"
    if kind == 1:
        return "d", f"({a} - {b})"
    if kind == 2:
        return "d", f"({a} * {c})"
    if kind == 3:
        divisor = b if b != 0 else 1
        return "d", f"({a} / {divisor})"
    if kind == 4:
        divisor = b if b != 0 else 1
        return "d", f"({a} % {divisor})"
    if kind == 5:
        return "d", f"(({a} < {b}) + (({a} >= {b}) << 1))"
    if kind == 6:
        return "d", f"(({a} & {b}) ^ ({a} | {b}))"
    if kind == 7:
        return "d", f"(~{a})"
    if kind == 8:
        return "x", f"({u}u & {v}u)"
    if kind == 9:
        return "x", f"({u}u | {v}u)"
    if kind == 10:
        return "x", f"({u}u ^ {v}u)"
    if kind == 11:
        return "x", f"({u}u >> {n})"
    if kind == 12:
        return "x", f"({u}u << {n})"
    if kind == 13:
        return "d", f"({a} >> {n})"
    if kind == 14:
        return "d", f"(({u}u < {v}u) + (({u}u >= {v}u) << 1))"
    return "d", f"(({a} + {c}) ^ ({b} - {c}))"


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
        for index, (kind, expr) in enumerate(cases):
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
