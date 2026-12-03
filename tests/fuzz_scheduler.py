#!/usr/bin/env python3
import argparse
import collections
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
CHANNEL_COUNT = 4


def make_case(rng, steps_per_stream):
    stream_count = rng.randint(2, 4)
    ops = [[] for _ in range(stream_count)]
    for stream in range(stream_count):
        peers = [peer for peer in range(stream_count) if peer != stream]
        for _ in range(steps_per_stream):
            peer = rng.choice(peers)
            channel = rng.randrange(CHANNEL_COUNT)
            if rng.randrange(2):
                value = rng.choice(BOUNDARY_VALUES) \
                    if rng.random() < 0.4 else rng.getrandbits(32)
                ops[stream].append({
                    "type": "send",
                    "channel": channel,
                    "target": peer,
                    "value": value,
                })
            else:
                ops[stream].append({
                    "type": "recv",
                    "channel": channel,
                    "source": peer,
                })
        ops[stream].append({
            "type": "exit" if stream == 0 else "halt",
        })

    capacities = {}
    for source in range(stream_count):
        for target in range(stream_count):
            if source == target:
                continue
            for channel in range(CHANNEL_COUNT):
                capacities[(channel, source, target)] = rng.randint(1, 3)
    return ops, capacities


def channel_addr(channel, stream):
    return 0xFF000000 | (channel << 6) | stream


def make_source(ops, capacities):
    stream_count = len(ops)
    lines = [".model streamed"]
    for stream in range(stream_count):
        lines.append(f".stream s{stream}")
    for (channel, source, target), capacity in sorted(capacities.items()):
        lines.append(
            f".queue {source} {target} {capacity} {channel}"
        )
    for stream in range(stream_count):
        lines.extend([
            "",
            f".bank {stream} 4096",
            f"s{stream}:",
        ])
        values = []
        got = []
        for index, op in enumerate(ops[stream]):
            if op["type"] == "send":
                value_index = len(values)
                values.append(op["value"])
                lines.append(
                    f"    subleq VALUE_{stream}_{value_index}, "
                    f"0x{channel_addr(op['channel'], op['target']):08x}"
                )
            elif op["type"] == "recv":
                got_index = len(got)
                got.append(got_index)
                lines.extend([
                    f"    subleq "
                    f"0x{channel_addr(op['channel'], op['source']):08x}, "
                    f"GOT_{stream}_{got_index}",
                    f"    subleq GOT_{stream}_{got_index}, -1",
                ])
            elif op["type"] == "halt":
                lines.append(
                    f"    subleq S{stream}_ZERO, S{stream}_ZERO, -1"
                )
            else:
                lines.append(f"    subleq S{stream}_RESULT, -2")
        lines.extend([
            f"S{stream}_ZERO:",
            "    .word 0",
            f"S{stream}_RESULT:",
            "    .word 42",
        ])
        for index, value in enumerate(values):
            lines.extend([
                f"VALUE_{stream}_{index}:",
                f"    .word 0x{value:08x}",
            ])
        for index in got:
            lines.extend([
                f"GOT_{stream}_{index}:",
                "    .word 0",
            ])
    return "\n".join(lines) + "\n"


def reference_run(ops, capacities):
    stream_count = len(ops)
    queues = {
        key: collections.deque()
        for key in capacities
    }
    stream_ops = [list(stream) for stream in ops]
    pcs = [0] * stream_count
    states = ["runnable"] * stream_count
    waiting = [None] * stream_count
    received_values = [None] * stream_count
    stdout = []
    steps = 0
    alive = stream_count
    send_waits = [0] * stream_count
    recv_waits = [0] * stream_count
    wakeups = [0] * stream_count
    max_queue_depth = 0

    def result(deadlock, rc):
        return {
            "deadlock": deadlock,
            "rc": rc,
            "stdout": bytes(stdout),
            "steps": steps,
            "send_waits": send_waits,
            "recv_waits": recv_waits,
            "wakeups": wakeups,
            "max_queue_depth": max_queue_depth,
        }

    while alive > 0:
        progress = False
        for stream in range(stream_count):
            if states[stream] == "halted":
                continue
            if states[stream] == "waiting_send":
                op = waiting[stream]
                queue = queues[(op["channel"], stream, op["target"])]
                if len(queue) < capacities[(op["channel"], stream,
                                            op["target"])]:
                    queue.append(op["value"])
                    if len(queue) > max_queue_depth:
                        max_queue_depth = len(queue)
                    states[stream] = "runnable"
                    pcs[stream] += 1
                    waiting[stream] = None
                    steps += 1
                    wakeups[stream] += 1
                    progress = True
                continue
            if states[stream] == "waiting_recv":
                op = waiting[stream]
                queue = queues[(op["channel"], op["source"], stream)]
                if queue:
                    received_values[stream] = queue.popleft()
                    states[stream] = "runnable"
                    pcs[stream] += 1
                    waiting[stream] = None
                    steps += 1
                    wakeups[stream] += 1
                    progress = True
                continue

            op = stream_ops[stream][pcs[stream]]
            kind = op["type"]
            if kind == "send":
                queue = queues[(op["channel"], stream, op["target"])]
                if len(queue) < capacities[(op["channel"], stream,
                                            op["target"])]:
                    queue.append(op["value"])
                    if len(queue) > max_queue_depth:
                        max_queue_depth = len(queue)
                    pcs[stream] += 1
                    steps += 1
                else:
                    states[stream] = "waiting_send"
                    waiting[stream] = op
                    send_waits[stream] += 1
                progress = True
            elif kind == "recv":
                queue = queues[(op["channel"], op["source"], stream)]
                if queue:
                    received_values[stream] = queue.popleft()
                    pcs[stream] += 1
                    steps += 1
                else:
                    states[stream] = "waiting_recv"
                    waiting[stream] = op
                    recv_waits[stream] += 1
                progress = True
            elif kind == "out":
                stdout.append(received_values[stream] & 0xFF)
                pcs[stream] += 1
                steps += 1
                progress = True
            elif kind == "halt":
                states[stream] = "halted"
                pcs[stream] += 1
                alive -= 1
                steps += 1
                progress = True
            else:
                steps += 1
                return result(False, 42)

        if not progress:
            return result(True, 1)

    return result(False, 0)


def expand_ops(ops):
    expanded = []
    for stream_ops in ops:
        stream_expanded = []
        for op in stream_ops:
            stream_expanded.append(dict(op))
            if op["type"] == "recv":
                stream_expanded.append({"type": "out"})
        expanded.append(stream_expanded)
    return expanded


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--seed", type=int, default=1)
    parser.add_argument("--count", type=int, default=64)
    parser.add_argument("--steps", type=int, default=4)
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(prefix="oisc-sched-fuzz-") as temp:
        temp = Path(temp)
        for case in range(args.count):
            rng = random.Random((args.seed << 32) ^ case)
            ops, capacities = make_case(rng, args.steps)
            expected = reference_run(expand_ops(ops), capacities)
            source = temp / f"case_{case}.sq"
            image = temp / f"case_{case}.slexe"
            source.write_text(make_source(ops, capacities))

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
            stats = run.stderr.decode(errors="replace")
            if expected["deadlock"]:
                if (run.returncode == 0 or
                        "scheduler deadlock" not in stats or
                        run.stdout != expected["stdout"]):
                    print(f"scheduler fuzz deadlock mismatch: case={case}")
                    print(source.read_text())
                    print(stats)
                    return 1
                continue

            if run.returncode != expected["rc"]:
                print(
                    f"scheduler fuzz rc mismatch: case={case} "
                    f"expected={expected['rc']} actual={run.returncode}"
                )
                print(source.read_text())
                print(stats)
                return 1
            if run.stdout != expected["stdout"]:
                print(f"scheduler fuzz stdout mismatch: case={case}")
                print(f"expected={expected['stdout'].hex()}")
                print(f"actual={run.stdout.hex()}")
                print(source.read_text())
                return 1
            match = re.search(r"^steps=(\d+)$", stats, re.MULTILINE)
            if not match or int(match.group(1)) != expected["steps"]:
                print(
                    f"scheduler fuzz step mismatch: case={case} "
                    f"expected={expected['steps']} "
                    f"actual={match.group(1) if match else 'missing'}"
                )
                print(source.read_text())
                print(stats)
                return 1
            for stream in range(len(ops)):
                match = re.search(
                    rf"^stream={stream} send-waits=(\d+) "
                    rf"recv-waits=(\d+) wakeups=(\d+)$",
                    stats,
                    re.MULTILINE,
                )
                actual_waits = (
                    int(match.group(1)),
                    int(match.group(2)),
                    int(match.group(3)),
                ) if match else None
                expected_waits = (
                    expected["send_waits"][stream],
                    expected["recv_waits"][stream],
                    expected["wakeups"][stream],
                )
                if actual_waits != expected_waits:
                    print(
                        f"scheduler fuzz wait mismatch: case={case} "
                        f"stream={stream} expected={expected_waits} "
                        f"actual={actual_waits}"
                    )
                    print(source.read_text())
                    print(stats)
                    return 1
            match = re.search(
                r"^ipc-queue-high-water=(\d+)$",
                stats,
                re.MULTILINE,
            )
            actual_depth = int(match.group(1)) if match else None
            if actual_depth != expected["max_queue_depth"]:
                print(
                    f"scheduler fuzz depth mismatch: case={case} "
                    f"expected={expected['max_queue_depth']} "
                    f"actual={actual_depth}"
                )
                print(source.read_text())
                print(stats)
                return 1

    print(
        f"scheduler fuzz ok: seed={args.seed} count={args.count}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
