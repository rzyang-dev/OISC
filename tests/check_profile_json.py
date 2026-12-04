#!/usr/bin/env python3
import argparse
import json
import pathlib


REQUIRED = {
    "model",
    "instructions",
    "steps",
    "lanes",
    "code_bytes",
    "memory_bytes",
    "word_reads",
    "word_writes",
    "code_writes",
    "branch_taken",
    "branch_not_taken",
    "pc_redirects",
    "control_ops",
    "input_ops",
    "output_ops",
    "lane_ops",
    "data_ops",
    "lane_slots",
    "data_lane_ops",
    "masked_noops",
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("path")
    parser.add_argument("--model", type=int, required=True)
    parser.add_argument("--lanes", type=int)
    parser.add_argument("--instructions", type=int)
    args = parser.parse_args()

    lines = pathlib.Path(args.path).read_text().splitlines()
    if len(lines) != 1:
        raise SystemExit(f"expected one profile line, got {len(lines)}")
    try:
        profile = json.loads(lines[0])
    except json.JSONDecodeError as error:
        raise SystemExit(f"invalid profile JSON: {error}")
    missing = REQUIRED - profile.keys()
    if missing:
        raise SystemExit(f"missing profile fields: {sorted(missing)}")
    if profile["model"] != args.model:
        raise SystemExit(
            f"expected model {args.model}, got {profile['model']}"
        )
    if args.lanes is not None and profile["lanes"] != args.lanes:
        raise SystemExit(
            f"expected {args.lanes} lanes, got {profile['lanes']}"
        )
    if (
        args.instructions is not None
        and profile["instructions"] != args.instructions
    ):
        raise SystemExit(
            f"expected {args.instructions} instructions, "
            f"got {profile['instructions']}"
        )
    print(
        "ok   profile-json: "
        f"model={profile['model']} instructions={profile['instructions']} "
        f"reads={profile['word_reads']} writes={profile['word_writes']}"
    )


if __name__ == "__main__":
    main()
