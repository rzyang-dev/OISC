#!/usr/bin/env python3
import argparse
import random
import re
import subprocess
import tempfile
from pathlib import Path


def stream_steps(stats, stream):
    match = re.search(
        rf"^stream={stream} stream-steps=(\d+)$",
        stats,
        re.MULTILINE,
    )
    return int(match.group(1)) if match else None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--tcc", required=True)
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=16)
    args = parser.parse_args()

    root = Path(args.root)
    source = root / "tests/cases/stream_shared_ring.c"
    with tempfile.TemporaryDirectory(prefix="oisc-ring-fuzz-") as temp:
        temp = Path(temp)
        for case in range(args.count):
            rng = random.Random((args.seed << 32) ^ case)
            items = rng.randint(1, 32)
            ready_capacity = rng.randint(1, 8)
            ack_capacity = rng.randint(items, items + 8)
            flat = temp / f"case_{case}.slexe"
            streamed = temp / f"case_{case}.streamed.slexe"

            compile_run = subprocess.run(
                [
                    args.tcc,
                    f"-B{root / 'build/tcc'}",
                    f"-I{root / 'include'}",
                    f"-DITEM_COUNT={items}",
                    str(source),
                    "-o",
                    str(flat),
                ],
                text=True,
                capture_output=True,
            )
            if compile_run.returncode != 0:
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
                    "--queue",
                    f"1:0:{ready_capacity}:0",
                    "--queue",
                    f"0:1:{ack_capacity}:1",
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
                    "10000000",
                    "--stats",
                ],
                capture_output=True,
            )
            stats = run.stderr.decode(errors="replace").replace(
                "\r\n", "\n"
            ).replace("\r", "\n")
            if run.returncode != 42 or run.stdout:
                print(
                    f"ring fuzz mismatch: case={case} items={items} "
                    f"ready={ready_capacity} ack={ack_capacity} "
                    f"expected_rc=42 actual_rc={run.returncode}"
                )
                print(stats)
                return 1
            if not stream_steps(stats, 0) or not stream_steps(stats, 1):
                print(
                    f"ring fuzz idle stream: case={case} items={items}"
                )
                print(stats)
                return 1
            match = re.search(
                r"^ipc-queue-high-water=(\d+)$",
                stats,
                re.MULTILINE,
            )
            if not match or int(match.group(1)) == 0:
                print(
                    f"ring fuzz empty queue: case={case} items={items}"
                )
                print(stats)
                return 1

    print(
        f"ring fuzz ok: seed={args.seed} count={args.count}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
