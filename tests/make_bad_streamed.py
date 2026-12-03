#!/usr/bin/env python3
import struct
import sys


def wrap(payload):
    header = struct.pack(
        "<8sIIIIIIII",
        b"SUBLEQ1",
        1,
        3,
        0,
        len(payload),
        0,
        0,
        0,
        0,
    )
    return header + payload


def make_image(mode):
    bank_count = 1
    stream_count = 1
    bank_size = 64
    stream_pcs = [0]
    permissions = 7

    if mode == "zero-streams":
        stream_count = 0
        stream_pcs = []
    elif mode == "bad-entry":
        stream_pcs = [60]
    elif mode == "bad-perms":
        permissions = 1
    elif mode == "bad-queue":
        stream_count = 2
        stream_pcs = [0, 0]
    elif mode == "bad-local":
        pass
    elif mode == "bad-context":
        pass
    elif mode not in {"truncated-bank", "trailing-bytes"}:
        raise ValueError(mode)

    payload = struct.pack("<II", bank_count, stream_count)
    payload += struct.pack("<I", bank_size)
    payload += b"".join(
        struct.pack("<I", stream_pc) for stream_pc in stream_pcs
    )
    payload += struct.pack("<I", permissions)
    payload += b"\0" * bank_size

    if mode == "truncated-bank":
        payload = payload[:-4]
    elif mode == "trailing-bytes":
        payload += b"\0\0\0\0"
    elif mode == "bad-queue":
        body = struct.pack("<III", 0, 1, 2)
        body += struct.pack("<I", 0)
        body += struct.pack("<I", 1)
        payload += struct.pack("<I", len(body)) + body
    elif mode == "bad-local":
        body = struct.pack("<II", 1, 0)
        body += struct.pack("<I", 254)
        payload += struct.pack("<I", len(body)) + body
    elif mode == "bad-context":
        body = struct.pack("<III", 2, 0, 4096)
        payload += struct.pack("<I", len(body)) + body
    return wrap(payload)


def main():
    if len(sys.argv) != 3:
        print("usage: make_bad_streamed.py MODE OUTPUT", file=sys.stderr)
        return 2
    image = make_image(sys.argv[1])
    with open(sys.argv[2], "wb") as output:
        output.write(image)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
