#!/usr/bin/env python3
import argparse
import json
import pathlib


EVENT_TYPES = {
    "step",
    "wait",
    "wake",
    "transfer",
    "halt",
    "exit",
    "deadlock-wait",
    "deadlock",
    "error",
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("path")
    parser.add_argument("--require", action="append", default=[])
    args = parser.parse_args()

    events = []
    for number, line in enumerate(
        pathlib.Path(args.path).read_text().splitlines(), 1
    ):
        if not line:
            continue
        try:
            events.append(json.loads(line))
        except json.JSONDecodeError as error:
            raise SystemExit(f"line {number}: invalid JSON: {error}")

    if not events or events[0].get("type") != "meta":
        raise SystemExit("trace must begin with a meta event")
    if events[0].get("format") != "oisc-stream-trace-v1":
        raise SystemExit("unexpected trace format")

    expected_seq = 1
    types = {events[0]["type"]}
    for event in events[1:]:
        if event.get("seq") != expected_seq:
            raise SystemExit(
                f"expected sequence {expected_seq}, got {event.get('seq')}"
            )
        if event.get("type") not in EVENT_TYPES:
            raise SystemExit(f"unknown trace event type: {event.get('type')}")
        expected_seq += 1
        types.add(event.get("type"))

    missing = sorted(set(args.require) - types)
    if missing:
        raise SystemExit(f"missing trace events: {', '.join(missing)}")
    print(f"ok   trace-json: {len(events)} events: {', '.join(sorted(types))}")


if __name__ == "__main__":
    main()
