#!/usr/bin/env python3
import struct
import sys


def wrap(payload):
    header = struct.pack(
        "<8sIIIIIIII",
        b"SUBLEQ1",
        1,
        2,
        0,
        len(payload),
        0,
        0,
        0,
        0,
    )
    return header + payload


def trailer(core_count, entries, code_perms):
    body = struct.pack("<II", 0, core_count)
    body += b"".join(struct.pack("<I", entry) for entry in entries)
    body += b"".join(struct.pack("<I", perm) for perm in code_perms)
    return struct.pack("<I", len(body)) + body


def make_image(mode):
    if mode == "huge-code-size":
        return wrap(struct.pack("<III", 1, 0, 0x40000000))

    code_words = (0, 0, 0)
    prefix = struct.pack("<III", 1, 0, len(code_words))
    prefix += b"".join(struct.pack("<I", word) for word in code_words)

    if mode == "core-count-zero":
        return wrap(prefix + trailer(0, [], [4]))
    if mode == "bad-entry":
        return wrap(prefix + trailer(1, [3], [4]))
    if mode == "bad-code-perms":
        return wrap(prefix + trailer(1, [0], [1]))
    if mode == "trailing-bytes":
        return wrap(prefix + trailer(1, [0], [4]) + b"\0\0\0\0")
    raise ValueError(mode)


def main():
    if len(sys.argv) != 3:
        print("usage: make_bad_banked.py MODE OUTPUT", file=sys.stderr)
        return 2
    image = make_image(sys.argv[1])
    with open(sys.argv[2], "wb") as output:
        output.write(image)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
