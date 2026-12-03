#!/usr/bin/env python3
import argparse
import random
import subprocess
import tempfile
from pathlib import Path


BOUNDARY_VALUES = [
    0,
    1,
    -1,
    0x7FFFFFFF,
    -0x80000000,
]


def make_values(rng, count):
    values = []
    for _ in range(count):
        if rng.random() < 0.4:
            values.append(rng.choice(BOUNDARY_VALUES))
        else:
            values.append(rng.getrandbits(32) - (1 << 32)
                          if rng.randrange(2) else rng.getrandbits(32))
    return values


def make_source(values, capacity):
    lines = [
        ".model streamed",
        ".stream producer",
        ".stream consumer",
        ".perm 0 rwx",
        ".perm 1 rwx",
        f".queue 0 1 {capacity}",
        "",
        ".bank 0 4096",
        "producer:",
    ]
    for index, _ in enumerate(values):
        lines.append(
            f"    subleq VALUE_{index}, 0xff000001"
        )
    lines.extend([
        "    subleq ZERO, ZERO, -1",
        "ZERO:",
        "    .word 0",
    ])
    for index, value in enumerate(values):
        lines.extend([
            f"VALUE_{index}:",
            f"    .word 0x{value & 0xFFFFFFFF:08x}",
        ])

    lines.extend([
        "",
        ".bank 1 4096",
        "consumer:",
    ])
    for index, _ in enumerate(values):
        lines.extend([
            "    subleq 0xff000000, GOT_{}".format(index),
            "    subleq GOT_{}, -1".format(index),
        ])
    lines.extend([
        "    subleq RESULT, -2",
        "RESULT:",
        "    .word 42",
    ])
    for index, _ in enumerate(values):
        lines.extend([
            f"GOT_{index}:",
            "    .word 0",
        ])
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=24)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="oisc-mailbox-fuzz-") as temp:
        temp = Path(temp)
        for case in range(args.count):
            rng = random.Random((args.seed << 32) ^ case)
            message_count = rng.randint(1, 12)
            capacity = rng.randint(1, 6)
            values = make_values(rng, message_count)
            expected = bytes(value & 0xFF for value in values)
            source = temp / f"case_{case}.sq"
            image = temp / f"case_{case}.slexe"
            source.write_text(make_source(values, capacity))

            assemble = subprocess.run(
                [args.sqvm, "asm", str(source), "-o", str(image)],
                text=True,
                capture_output=True,
            )
            if assemble.returncode != 0:
                print(source.read_text())
                print(assemble.stderr)
                return 1

            run = subprocess.run(
                [
                    args.sqvm,
                    "run",
                    str(image),
                    "--max-steps",
                    "100000",
                    "--stats",
                ],
                capture_output=True,
            )
            if run.returncode != 42 or run.stdout != expected:
                print(
                    f"mailbox fuzz mismatch: case={case} "
                    f"capacity={capacity} expected_rc=42 "
                    f"actual_rc={run.returncode}"
                )
                print(f"expected_stdout={expected.hex()}")
                print(f"actual_stdout={run.stdout.hex()}")
                print(source.read_text())
                print(run.stderr.decode(errors="replace"))
                return 1
            stats = run.stderr.decode(errors="replace")
            if ("stream=0 stream-steps=0" in stats or
                    "stream=1 stream-steps=0" in stats):
                print(
                    f"mailbox fuzz idle stream: case={case} "
                    f"capacity={capacity}"
                )
                print(stats)
                return 1

    print(
        f"mailbox fuzz ok: seed={args.seed} count={args.count}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
