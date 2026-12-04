#!/usr/bin/env python3
import argparse
import random
import subprocess
import tempfile
from pathlib import Path


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=32)
    args = parser.parse_args()

    rng = random.Random(args.seed)
    with tempfile.TemporaryDirectory(prefix="oisc-simd-fuzz-") as temp_name:
        temp = Path(temp_name)
        for case in range(args.count):
            lane_count = rng.randint(1, 8)
            values = [
                [rng.randint(-1000000, 1000000) for _ in range(lane_count)]
                for _ in range(3)
            ]
            operations = [
                (rng.randrange(3), rng.randrange(3))
                for _ in range(rng.randint(4, 12))
            ]
            mask_values = [rng.randint(0, 1) for _ in range(lane_count)]
            mask_values[0] = 1

            expected = [[value & 0xFFFFFFFF for value in row]
                        for row in values]
            for left, right in operations:
                for lane in range(lane_count):
                    if not mask_values[lane]:
                        continue
                    expected[right][lane] = (
                        expected[right][lane] - expected[left][lane]
                    ) & 0xFFFFFFFF

            lines = [
                ".model simd",
                f".lanes {lane_count}",
                ".code 256",
                ".data 256",
                ".entry start",
                "",
                "start:",
                "    subleq MASK, 0xfffffffc",
            ]
            for left, right in operations:
                lines.append(f"    subleq V{left}, V{right}")
            for index in range(3):
                lines.append(f"    subleq V{index}, -1")
            lines.append("    subleq EXIT, -2")
            lines.append("")
            for index, row in enumerate(values):
                lines.append(
                    f".var V{index} " + " ".join(str(value) for value in row)
                )
            lines.append(".var EXIT " + " ".join(["42"] * lane_count))
            lines.append(
                ".var MASK " + " ".join(str(value) for value in mask_values)
            )

            source = temp / f"case_{case}.sq"
            image = temp / f"case_{case}.slexe"
            source.write_text("\n".join(lines) + "\n")
            build = subprocess.run(
                [args.sqvm, "asm", source, "-o", image],
                capture_output=True,
            )
            if build.returncode != 0:
                print(source.read_text())
                print(build.stderr.decode(errors="replace"))
                return 1
            run = subprocess.run(
                [
                    args.sqvm,
                    "run",
                    image,
                    "--max-steps",
                    "1000000",
                ],
                capture_output=True,
            )
            wanted = bytes(
                value & 0xFF
                for row in expected
                for value in row
            )
            if run.returncode != 42 or run.stdout != wanted:
                print(source.read_text())
                print(f"case={case} rc={run.returncode}")
                print(f"expected={wanted.hex()} actual={run.stdout.hex()}")
                print(run.stderr.decode(errors="replace"))
                return 1

    print(
        f"simd fuzz ok: seed={args.seed} count={args.count}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
