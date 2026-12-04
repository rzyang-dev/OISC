#!/usr/bin/env python3
import argparse
import base64
import json
import pathlib
import re
import struct
import subprocess
import tempfile


HEADER = struct.Struct("<8s8I")


def run(command, expected=0, input_bytes=None):
    completed = subprocess.run(
        [str(part) for part in command],
        input=input_bytes,
        capture_output=True,
    )
    if completed.returncode != expected:
        print("command failed:", " ".join(str(part) for part in command))
        print(completed.stdout.decode(errors="replace"))
        print(completed.stderr.decode(errors="replace"))
        raise SystemExit(completed.returncode or 1)
    return completed


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--node", required=True)
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    runner = root / "web" / "conformance_runner.js"
    node = run([args.node, runner])
    cases = json.loads(node.stdout)

    with tempfile.TemporaryDirectory(prefix="oisc-web-conf-") as temp_name:
        temp = pathlib.Path(temp_name)
        for case in cases:
            name = case["id"]
            source = temp / f"{name}.sq"
            image = temp / f"{name}.slexe"
            source.write_text(case["source"])
            run([args.sqvm, "asm", source, "-o", image])

            raw = image.read_bytes()
            header = HEADER.unpack(raw[: HEADER.size])
            if header[0] != b"SUBLEQ1\x00" or header[1] != 1:
                raise SystemExit(f"{name}: invalid C VM image header")
            if header[2] != 0:
                raise SystemExit(f"{name}: expected flat model")
            if header[3] != case["entry"]:
                raise SystemExit(
                    f"{name}: entry mismatch {header[3]} != {case['entry']}"
                )
            if header[4] != len(base64.b64decode(case["image"])):
                raise SystemExit(f"{name}: image size mismatch")
            if header[5] != case["memorySize"]:
                raise SystemExit(
                    f"{name}: memory size mismatch "
                    f"{header[5]} != {case['memorySize']}"
                )
            if raw[HEADER.size :] != base64.b64decode(case["image"]):
                raise SystemExit(f"{name}: assembled image bytes differ")

            expected_rc = case["exitCode"] if case["reason"] == "exit" else 0
            completed = run(
                [
                    args.sqvm,
                    "run",
                    image,
                    "--stats",
                    "--max-steps",
                    "1000000",
                ],
                expected=expected_rc,
            )
            output = completed.stdout
            if output != base64.b64decode(case["output"]):
                raise SystemExit(f"{name}: stdout differs")
            stats = completed.stderr.replace(b"\r\n", b"\n").replace(
                b"\r", b"\n"
            )
            match = re.search(rb"^steps=(\d+)$", stats, re.MULTILINE)
            if not match:
                raise SystemExit(f"{name}: C VM did not report steps")
            actual_steps = int(match.group(1))
            if actual_steps != case["steps"]:
                raise SystemExit(
                    f"{name}: step mismatch {actual_steps} != {case['steps']}"
                )
            print(
                f"ok   {name}: image={len(raw) - HEADER.size}B "
                f"steps={actual_steps} exit={expected_rc}"
            )


if __name__ == "__main__":
    main()
