#!/usr/bin/env python3
import struct
import sys


def main():
    if len(sys.argv) != 2:
        print("usage: make_bad_banked.py OUTPUT", file=sys.stderr)
        return 2
    payload = struct.pack("<III", 1, 0, 0x40000000)
    header = struct.pack(
        "<8sIIIIIIII",
        b"SUBLEQ1",
        1,
        1,
        0,
        len(payload),
        0,
        0,
        0,
        0,
    )
    with open(sys.argv[1], "wb") as output:
        output.write(header)
        output.write(payload)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
