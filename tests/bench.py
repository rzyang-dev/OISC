#!/usr/bin/env python3
import argparse
import re
import subprocess
import tempfile
from pathlib import Path


CASES = [
    ("return42", "tests/cases/return42.c", None),
    ("bitwise-high", "tests/cases/bitwise_high.c", None),
    ("sort-heap", "tests/cases/sort_heap.c", None),
    ("qsort", "tests/cases/qsort.c", None),
    ("bitnet-ternary-dot", "examples/bitnet/ternary_dot.c", None),
    ("forth-smoke", "apps/forth/oisc-forth.c", "tests/forth/smoke.fs"),
    ("forth-advanced", "apps/forth/oisc-forth.c", "tests/forth/advanced.fs"),
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tcc", required=True)
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    args = parser.parse_args()

    root = Path(args.root).resolve()
    rows = []
    with tempfile.TemporaryDirectory(prefix="oisc-bench-") as temp:
        temp = Path(temp)
        for name, source_name, input_name in CASES:
            image = temp / f"{name}.slexe"
            build = subprocess.run(
                [
                    args.tcc,
                    f"-B{root / 'build/tcc'}",
                    f"-I{root / 'include'}",
                    str(root / source_name),
                    "-o",
                    str(image),
                ],
                text=True,
                capture_output=True,
            )
            if build.returncode != 0:
                print(build.stdout)
                print(build.stderr)
                return 1

            stdin = None
            if input_name:
                stdin = (root / input_name).read_text()
            run = subprocess.run(
                [
                    args.sqvm,
                    "run",
                    str(image),
                    "--stats",
                    "--max-steps",
                    "1000000000",
                ],
                input=stdin,
                text=True,
                capture_output=True,
            )
            stats = run.stderr.replace("\r\n", "\n").replace("\r", "\n")
            match = re.search(r"^steps=(\d+)$", stats, re.MULTILINE)
            if not match:
                print(f"{name}: run failed rc={run.returncode}")
                print(run.stderr)
                return 1
            rows.append(
                (
                    name,
                    image.stat().st_size,
                    int(match.group(1)),
                    run.returncode,
                )
            )

    print(f"{'case':18} {'image':>10} {'steps':>14} {'exit':>4}")
    for name, image_size, steps, rc in rows:
        print(f"{name:18} {image_size:10d} {steps:14d} {rc:4d}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
