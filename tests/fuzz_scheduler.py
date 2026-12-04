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
    bodies = [[] for _ in range(stream_count)]
    loop_counts = [rng.randint(1, 3) for _ in range(stream_count)]
    ops = []
    for stream in range(stream_count):
        peers = [peer for peer in range(stream_count) if peer != stream]
        for _ in range(steps_per_stream):
            peer = rng.choice(peers)
            channel = rng.randrange(CHANNEL_COUNT)
            if rng.randrange(2):
                value = rng.choice(BOUNDARY_VALUES) \
                    if rng.random() < 0.4 else rng.getrandbits(32)
                bodies[stream].append({
                    "type": "send",
                    "channel": channel,
                    "target": peer,
                    "value": value,
                    "condition": rng.randrange(2),
                })
            else:
                bodies[stream].append({
                    "type": "recv",
                    "channel": channel,
                    "source": peer,
                    "condition": rng.randrange(2),
                })

    for stream in range(stream_count):
        expanded = []
        for _ in range(loop_counts[stream]):
            expanded.append({"type": "nop"})
            for op in bodies[stream]:
                expanded.append({"type": "nop"})
                if op["condition"]:
                    expanded.append(dict(op))
                    if op["type"] == "recv":
                        expanded.append({"type": "out"})
            expanded.append({"type": "nop"})
        expanded.append({"type": "nop"})
        expanded.append({
            "type": "exit" if stream == 0 else "halt",
        })
        ops.append(expanded)

    capacities = {}
    for source in range(stream_count):
        for target in range(stream_count):
            if source == target:
                continue
            for channel in range(CHANNEL_COUNT):
                capacities[(channel, source, target)] = rng.randint(1, 3)
    return bodies, loop_counts, ops, capacities


def channel_addr(channel, stream):
    return 0xFF000000 | (channel << 6) | stream


def make_source(bodies, loop_counts, capacities):
    stream_count = len(bodies)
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
        conditions = []
        lines.append(
            f"    subleq S{stream}_ONE, S{stream}_COUNTER, "
            f"S{stream}_LOOP_EXIT"
        )
        for index, op in enumerate(bodies[stream]):
            condition_index = len(conditions)
            conditions.append(op["condition"])
            lines.append(
                f"    subleq S{stream}_ZERO, "
                f"COND_{stream}_{condition_index}, "
                f"SKIP_{stream}_{index}"
            )
            if op["condition"] and op["type"] == "send":
                value_index = len(values)
                values.append(op["value"])
                lines.append(
                    f"    subleq VALUE_{stream}_{value_index}, "
                    f"0x{channel_addr(op['channel'], op['target']):08x}"
                )
            elif op["condition"]:
                got_index = len(got)
                got.append(got_index)
                lines.extend([
                    f"    subleq "
                    f"0x{channel_addr(op['channel'], op['source']):08x}, "
                    f"GOT_{stream}_{got_index}",
                    f"    subleq GOT_{stream}_{got_index}, -1",
                ])
            lines.append(f"SKIP_{stream}_{index}:")
        lines.extend([
            f"    subleq S{stream}_ZERO, S{stream}_ZERO, s{stream}",
            f"S{stream}_LOOP_EXIT:",
        ])
        if stream == 0:
            lines.append(f"    subleq S{stream}_RESULT, -2")
        else:
            lines.append(
                f"    subleq S{stream}_ZERO, S{stream}_ZERO, -1"
            )
        lines.extend([
            f"S{stream}_ZERO:",
            "    .word 0",
            f"S{stream}_ONE:",
            "    .word 1",
            f"S{stream}_COUNTER:",
            f"    .word {loop_counts[stream] + 1}",
            f"S{stream}_RESULT:",
            "    .word 42",
        ])
        for index, value in enumerate(values):
            lines.extend([
                f"VALUE_{stream}_{index}:",
                f"    .word 0x{value:08x}",
            ])
        for index, condition in enumerate(conditions):
            lines.extend([
                f"COND_{stream}_{index}:",
                f"    .word {condition}",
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
        deadlocks = []
        if deadlock:
            for stream in range(stream_count):
                op = waiting[stream]
                if op is None:
                    continue
                if states[stream] == "waiting_send":
                    direction = "send"
                    peer = op["target"]
                else:
                    direction = "recv"
                    peer = op["source"]
                deadlocks.append({
                    "stream": stream,
                    "direction": direction,
                    "peer": peer,
                    "channel": op["channel"],
                })
        return {
            "deadlock": deadlock,
            "rc": rc,
            "stdout": bytes(stdout),
            "steps": steps,
            "send_waits": send_waits,
            "recv_waits": recv_waits,
            "wakeups": wakeups,
            "max_queue_depth": max_queue_depth,
            "deadlocks": deadlocks,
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
            if kind == "nop":
                pcs[stream] += 1
                steps += 1
                progress = True
            elif kind == "send":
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
            bodies, loop_counts, ops, capacities = make_case(
                rng, args.steps
            )
            expected = reference_run(ops, capacities)
            source = temp / f"case_{case}.sq"
            image = temp / f"case_{case}.slexe"
            source.write_text(
                make_source(bodies, loop_counts, capacities)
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
                    "100000",
                    "--stats",
                ],
                capture_output=True,
            )
            stats = run.stderr.decode(errors="replace").replace(
                "\r\n", "\n"
            ).replace("\r", "\n")
            if expected["deadlock"]:
                if (run.returncode == 0 or
                        "scheduler deadlock" not in stats or
                        run.stdout != expected["stdout"]):
                    print(f"scheduler fuzz deadlock mismatch: case={case}")
                    print(source.read_text())
                    print(stats)
                    return 1
                for wait in expected["deadlocks"]:
                    detail = (
                        f"wait stream={wait['stream']} "
                        f"direction={wait['direction']} "
                        f"peer={wait['peer']} "
                        f"channel={wait['channel']}"
                    )
                    if detail not in stats:
                        print(
                            f"scheduler fuzz deadlock wait mismatch: "
                            f"case={case} missing {detail}"
                        )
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
