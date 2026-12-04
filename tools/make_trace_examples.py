#!/usr/bin/env python3
import argparse
import json
import pathlib
import subprocess


CASES = [
    {
        "file": "fifo.ndjson",
        "source": "tests/samples/streamed_mp_fifo_channel.sq",
        "expected": 42,
        "id": "fifo",
        "name": "FIFO handshake / exit 42",
        "description": "Two streams rendezvous through a capacity-3 channel.",
        "trace_source": "web/traces/fifo.ndjson",
    },
    {
        "file": "deadlock.ndjson",
        "source": "tests/samples/streamed_mp_deadlock.sq",
        "expected": 1,
        "id": "deadlock",
        "name": "Deadlock / opposing receives",
        "description": "Both streams wait for the other; the scheduler reports deadlock.",
        "trace_source": "web/traces/deadlock.ndjson",
    },
    {
        "file": "error.ndjson",
        "source": "tests/samples/streamed_strict_undeclared.sq",
        "expected": 1,
        "id": "error",
        "name": "Strict topology / rejected recv",
        "description": "An undeclared receive fails before a mailbox can be created.",
        "trace_source": "web/traces/error.ndjson",
    },
]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--sqvm", required=True)
    parser.add_argument("--root", required=True)
    args = parser.parse_args()

    root = pathlib.Path(args.root).resolve()
    output_dir = root / "web" / "traces"
    output_dir.mkdir(parents=True, exist_ok=True)
    examples = []
    for case in CASES:
        name = case["file"]
        source = case["source"]
        expected = case["expected"]
        completed = subprocess.run(
            [
                args.sqvm,
                "run-source",
                source,
                "--trace-json",
            ],
            cwd=root,
            capture_output=True,
        )
        if completed.returncode != expected:
            print(completed.stdout.decode(errors="replace"), end="")
            print(completed.stderr.decode(errors="replace"), end="")
            raise SystemExit(
                f"{source}: expected exit {expected}, got "
                f"{completed.returncode}"
            )
        for number, line in enumerate(
            completed.stderr.decode().splitlines(), 1
        ):
            try:
                json.loads(line)
            except json.JSONDecodeError as error:
                raise SystemExit(
                    f"{source} line {number}: invalid trace JSON: {error}"
                )
        (output_dir / name).write_bytes(completed.stderr)
        print(f"wrote {output_dir / name}")
        examples.append(
            {
                "id": case["id"],
                "name": case["name"],
                "description": case["description"],
                "source": case["trace_source"],
                "lines": completed.stderr.decode().splitlines(),
            }
        )

    script = [
        "(function (root, factory) {",
        '  if (typeof module === "object" && module.exports) {',
        "    module.exports = factory();",
        "  } else {",
        "    root.OISC_TRACE_EXAMPLES = factory();",
        "  }",
        '})(typeof globalThis !== "undefined" ? globalThis : this, function () {',
        '  "use strict";',
        "  return [",
    ]
    for example in examples:
        script.extend(
            [
                "    {",
                f"      id: {json.dumps(example['id'])},",
                f"      name: {json.dumps(example['name'])},",
                f"      description: {json.dumps(example['description'])},",
                f"      source: {json.dumps(example['source'])},",
                "      ndjson: [",
            ]
        )
        for line in example["lines"]:
            script.append(f"        {json.dumps(line)},")
        script.extend(
            [
                '      ].join("\\n")',
                "    },",
            ]
        )
    script.extend(
        [
            "  ];",
            "});",
            "",
        ]
    )
    output = root / "web" / "trace-examples.js"
    output.write_text("\n".join(script))
    print(f"wrote {output}")


if __name__ == "__main__":
    main()
