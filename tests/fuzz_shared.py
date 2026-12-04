#!/usr/bin/env python3
import argparse
import random
import re
import subprocess
import tempfile
from pathlib import Path


BOUNDARY_VALUES = [
    0,
    1,
    0xFFFFFFFF,
    0x7FFFFFFF,
    0x80000000,
]


def make_values(rng, count):
    values = []
    for _ in range(count):
        if rng.random() < 0.5:
            values.append(rng.choice(BOUNDARY_VALUES))
        else:
            values.append(rng.getrandbits(32))
    return values


def make_source(values):
    lines = [
        '#include "oisc.h"',
        "",
        f"static const unsigned values[{len(values)}] = {{",
    ]
    for value in values:
        lines.append(f"    0x{value:08x}u,")
    lines.extend([
        "};",
        "",
        "int main(void)",
        "{",
        "    unsigned *shared = (unsigned *)oisc_shared_base();",
        "    int id = oisc_stream_id();",
        "    int i;",
        "",
        "    if (id == 1) {",
        f"        for (i = 0; i < {len(values)}; i = i + 1) {{",
        "            shared[i] = values[i];",
        "            if (oisc_send(i + 1, 0) != i + 1)",
        "                return 1;",
        "            if (oisc_recv(0) != 100 + i)",
        "                return 2;",
        "        }",
        "        oisc_halt();",
        "        return 3;",
        "    }",
        "",
        f"    for (i = 0; i < {len(values)}; i = i + 1) {{",
        "        if (oisc_recv(1) != i + 1)",
        "            return 4;",
        "        if (shared[i] != values[i])",
        "            return 5;",
        "        if (oisc_send(100 + i, 1) != 100 + i)",
        "            return 6;",
        "    }",
        "    return 42;",
        "}",
    ])
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tcc", required=True)
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=12)
    args = parser.parse_args()

    root = Path(args.root)
    with tempfile.TemporaryDirectory(prefix="oisc-shared-fuzz-") as temp:
        temp = Path(temp)
        for case in range(args.count):
            rng = random.Random((args.seed << 32) ^ case)
            values = make_values(rng, rng.randint(1, 12))
            source = temp / f"case_{case}.c"
            flat = temp / f"case_{case}.slexe"
            streamed = temp / f"case_{case}.streamed.slexe"
            source.write_text(make_source(values))

            compile_run = subprocess.run(
                [
                    args.tcc,
                    f"-B{root / 'build/tcc'}",
                    f"-I{root / 'include'}",
                    str(source),
                    "-o",
                    str(flat),
                ],
                text=True,
                capture_output=True,
            )
            if compile_run.returncode != 0:
                print(source.read_text())
                print(compile_run.stderr)
                return 1

            wrap_run = subprocess.run(
                [
                    args.sqvm,
                    "wrap-streamed",
                    str(flat),
                    "-o",
                    str(streamed),
                    "--streams",
                    "2",
                    "--context",
                    "0",
                    "--shared",
                    "4096",
                ],
                text=True,
                capture_output=True,
            )
            if wrap_run.returncode != 0:
                print(wrap_run.stderr)
                return 1

            run = subprocess.run(
                [
                    args.sqvm,
                    "run",
                    str(streamed),
                    "--max-steps",
                    "1000000",
                    "--stats",
                ],
                capture_output=True,
            )
            stats = run.stderr.decode(errors="replace").replace(
                "\r\n", "\n"
            ).replace("\r", "\n")
            if run.returncode != 42 or run.stdout:
                print(
                    f"shared fuzz mismatch: case={case} "
                    f"expected_rc=42 actual_rc={run.returncode}"
                )
                print(source.read_text())
                print(stats)
                return 1
            for stream in (0, 1):
                match = re.search(
                    rf"^stream={stream} stream-steps=(\d+)$",
                    stats,
                    re.MULTILINE,
                )
                if not match or int(match.group(1)) == 0:
                    print(
                        f"shared fuzz idle stream: case={case} "
                        f"stream={stream}"
                    )
                    print(stats)
                    return 1

    print(
        f"shared fuzz ok: seed={args.seed} count={args.count}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
