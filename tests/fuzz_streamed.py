#!/usr/bin/env python3
import argparse
import random
import subprocess
import tempfile
from pathlib import Path


MASK = (1 << 32) - 1
WORDS = 16


def make_case(rng, instructions):
    initial = [
        [rng.getrandbits(32) for _ in range(WORDS)],
        [rng.getrandbits(32) for _ in range(WORDS)],
    ]
    memory = [bank[:] for bank in initial]
    program = []
    for _ in range(instructions):
        a_bank = rng.randrange(2)
        b_bank = rng.randrange(2)
        a = rng.randrange(WORDS)
        b = rng.randrange(WORDS)
        memory[b_bank][b] = (
            memory[b_bank][b] - memory[a_bank][a]
        ) & MASK
        program.append((a_bank + 1, a, b_bank + 1, b))
    result_word = rng.randrange(WORDS)
    result_bank = rng.randrange(2)
    expected = memory[result_bank][result_word] & 0xFF
    return initial, program, result_bank, result_word, expected


def make_source(memory, program, result_bank, result_word):
    lines = [
        ".model streamed",
        ".stream start",
        ".perm 0 rwx",
        ".perm 1 rwx",
        ".perm 2 rwx",
        "",
        ".bank 0 4096",
        "start:",
    ]
    for index, (a_bank, a, b_bank, b) in enumerate(program):
        lines.append(
            f"    subleq D{a_bank}_{a}, D{b_bank}_{b}, next_{index}"
        )
        lines.append(f"next_{index}:")
    lines.append(
        f"    subleq D{result_bank + 1}_{result_word}, -2"
    )
    for bank in range(2):
        lines.extend(["", f".bank {bank + 1} {WORDS * 4}"])
        for word, value in enumerate(memory[bank]):
            lines.append(f"D{bank + 1}_{word}:")
            lines.append(f"    .word 0x{value:08x}")
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=16)
    parser.add_argument("--instructions", type=int, default=12)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="oisc-streamed-fuzz-") as temp:
        temp = Path(temp)
        for case in range(args.count):
            rng = random.Random((args.seed << 32) ^ case)
            memory, program, result_bank, result_word, expected = make_case(
                rng, args.instructions
            )
            source = temp / f"case_{case}.sq"
            image = temp / f"case_{case}.slexe"
            source.write_text(
                make_source(memory, program, result_bank, result_word)
            )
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
                    "10000",
                ],
                text=True,
                capture_output=True,
            )
            if run.returncode != expected:
                print(
                    f"streamed fuzz mismatch: case={case} "
                    f"expected={expected} actual={run.returncode}"
                )
                print(source.read_text())
                print(run.stderr)
                return 1

    print(
        f"streamed fuzz ok: seed={args.seed} count={args.count} "
        f"instructions={args.instructions}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
