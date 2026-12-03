#!/usr/bin/env python3
import argparse
import pathlib
import struct
import subprocess
import sys
import tempfile


MAGIC = b"SUBLEQ1\x00"
MODEL_FLAT = 0
MAX_MEMORY = 16 * 1024 * 1024
ABI_ARGC = 0x00800000
ABI_ARGV = 0x00800004
COMMAND_LINE_BASE = 0x00B00000


def read_flat_image(path):
    data = pathlib.Path(path).read_bytes()
    if len(data) < 40:
        raise SystemExit("qemu-flat: truncated image")
    magic, version, model, entry, image_size, memory_size, flags, r0, r1 = (
        struct.unpack_from("<8s8I", data)
    )
    if magic != MAGIC or version != 1 or model != MODEL_FLAT:
        raise SystemExit("qemu-flat: input must be a version 1 flat image")
    if image_size > len(data) - 40 or len(data) != 40 + image_size:
        raise SystemExit("qemu-flat: bad image size")
    if memory_size < image_size or memory_size > MAX_MEMORY:
        raise SystemExit("qemu-flat: unsupported memory size")
    return entry, memory_size, data[40:]


def initialize_memory(memory_size, payload, argv):
    memory = bytearray(memory_size)
    memory[:len(payload)] = payload
    argc = len(argv)
    cursor = COMMAND_LINE_BASE + (argc + 1) * 4
    if ABI_ARGV + 4 > memory_size or cursor > memory_size:
        raise SystemExit("qemu-flat: argument area does not fit in memory")
    for index, value in enumerate(argv):
        encoded = value.encode() + b"\0"
        if cursor + len(encoded) > memory_size:
            raise SystemExit("qemu-flat: command line does not fit in memory")
        memory[cursor:cursor + len(encoded)] = encoded
        struct.pack_into(
            "<I", memory, COMMAND_LINE_BASE + index * 4, cursor
        )
        cursor = (cursor + len(encoded) + 3) & ~3
    struct.pack_into("<I", memory, COMMAND_LINE_BASE + argc * 4, 0)
    struct.pack_into("<I", memory, ABI_ARGC, argc)
    struct.pack_into("<I", memory, ABI_ARGV, COMMAND_LINE_BASE)
    return memory


def build_source(entry, memory_file):
    template = pathlib.Path(__file__).with_name(
        "qemu_flat_runtime.S.in"
    ).read_text()
    return (
        template.replace("@ENTRY@", f"0x{entry:08x}")
        .replace("@MEMORY_FILE@", str(memory_file))
    )


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("image")
    parser.add_argument("--llvm-mc", default="llvm-mc")
    parser.add_argument("--objcopy", default="llvm-objcopy")
    parser.add_argument("--qemu", default="qemu-system-riscv32")
    parser.add_argument("--timeout", type=float, default=30.0)
    parser.add_argument("--stdin")
    parser.add_argument("--arg", action="append", default=[])
    args = parser.parse_args()

    entry, memory_size, payload = read_flat_image(args.image)
    argv = [str(pathlib.Path(args.image))] + args.arg
    memory = initialize_memory(memory_size, payload, argv)
    stdin_data = None
    if args.stdin:
        stdin_data = pathlib.Path(args.stdin).read_bytes()

    with tempfile.TemporaryDirectory(prefix="oisc-qemu-flat-") as temp:
        temp = pathlib.Path(temp)
        assembly = temp / "runtime.S"
        memory_file = temp / "memory.bin"
        obj = temp / "runtime.o"
        binary = temp / "runtime.bin"
        memory_file.write_bytes(memory)
        source = build_source(entry, memory_file)
        assembly.write_text(source)
        subprocess.run(
            [
                args.llvm_mc,
                "-triple=riscv32",
                "-mattr=+m",
                "-filetype=obj",
                "-o",
                str(obj),
                str(assembly),
            ],
            check=True,
        )
        subprocess.run(
            [
                args.objcopy,
                "-O",
                "binary",
                "--only-section=.text",
                str(obj),
                str(binary),
            ],
            check=True,
        )
        try:
            run = subprocess.run(
                [
                    args.qemu,
                    "-machine",
                    "virt",
                    "-nographic",
                    "-monitor",
                    "none",
                    "-bios",
                    str(binary),
                ],
                input=stdin_data,
                capture_output=True,
                timeout=args.timeout,
            )
        except subprocess.TimeoutExpired as error:
            print((error.stdout or b"").decode(errors="replace"), end="")
            print(
                f"qemu-flat: timed out after {args.timeout:.1f}s",
                file=sys.stderr,
            )
            return 1

    output = run.stdout.decode(errors="replace")
    print(output, end="")
    marker = "exit="
    offset = output.rfind(marker)
    if offset < 0:
        return 1
    try:
        return int(output[offset + len(marker):offset + len(marker) + 2], 16)
    except ValueError:
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
