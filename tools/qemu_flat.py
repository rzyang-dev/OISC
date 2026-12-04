#!/usr/bin/env python3
import argparse
import os
import pathlib
import shutil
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
TOOL_ENV = {
    "qemu": "QEMU",
    "llvm_mc": "LLVM_MC",
    "llvm_objcopy": "LLVM_OBJCOPY",
}


class ToolLookupError(Exception):
    pass


def executable_names(name):
    if os.name == "nt" and not name.lower().endswith(".exe"):
        return (name, name + ".exe")
    return (name,)


def normalize_tool_value(value):
    value = value.strip()
    if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
        value = value[1:-1]
    if os.name != "nt":
        return value
    if (
        len(value) >= 3
        and value[0] == "/"
        and value[1].isalpha()
        and value[2] == "/"
    ):
        return value[1].upper() + ":" + value[2:].replace("/", "\\")
    if value.lower().startswith("/cygdrive/") and len(value) >= 12:
        return value[10].upper() + ":" + value[11:].replace("/", "\\")
    return value


def executable_file(path):
    if not path.is_file():
        return False
    return os.name == "nt" or os.access(path, os.X_OK)


def add_directory(directories, path):
    directory = pathlib.Path(path)
    if directory not in directories:
        directories.append(directory)


def known_tool_directories(tool):
    directories = []
    if os.name == "nt":
        drive = os.environ.get("SystemDrive", "C:")
        roots = [
            pathlib.Path(drive + "\\w64devkit"),
            pathlib.Path(drive + "\\MinGW"),
            pathlib.Path(drive + "\\msys64"),
        ]
        for name in ("W64DEVKIT_ROOT", "MINGW_ROOT", "MSYS2_ROOT"):
            value = os.environ.get(name)
            if value:
                roots.append(pathlib.Path(normalize_tool_value(value)))
        for root in roots:
            add_directory(directories, root / "bin")
            for environment in ("mingw64", "ucrt64", "clang64"):
                add_directory(directories, root / environment / "bin")
        for name in ("ProgramFiles", "ProgramFiles(x86)"):
            value = os.environ.get(name)
            if value:
                base = pathlib.Path(value)
                add_directory(directories, base / "qemu")
                add_directory(directories, base / "LLVM" / "bin")
        for name in ("QEMU_HOME", "LLVM_HOME"):
            value = os.environ.get(name)
            if value:
                base = pathlib.Path(normalize_tool_value(value))
                add_directory(directories, base)
                add_directory(directories, base / "bin")
    else:
        for path in (
            "/usr/local/bin",
            "/usr/bin",
            "/opt/homebrew/bin",
            "/opt/homebrew/opt/llvm/bin",
            "/usr/local/opt/llvm/bin",
            "/opt/local/bin",
        ):
            add_directory(directories, path)
        if tool in ("llvm_mc", "llvm_objcopy"):
            lib = pathlib.Path("/usr/lib")
            if lib.is_dir():
                for path in sorted(lib.glob("llvm-*/bin")):
                    add_directory(directories, path)
    return directories


def locate_tool(tool, supplied, name):
    environment_name = TOOL_ENV[tool]
    override = supplied
    if override is None:
        override = os.environ.get(environment_name)
    if override and override.strip():
        value = normalize_tool_value(override)
        path = pathlib.Path(value)
        if executable_file(path):
            return str(path.resolve())
        found = shutil.which(value)
        if found:
            return str(pathlib.Path(found).resolve())
        raise ToolLookupError(
            f"{environment_name} is set but not executable: {override}"
        )

    for candidate in executable_names(name):
        found = shutil.which(candidate)
        if found:
            return str(pathlib.Path(found).resolve())
    for directory in known_tool_directories(tool):
        for candidate in executable_names(name):
            path = directory / candidate
            if executable_file(path):
                return str(path.resolve())
    searched = ", ".join(str(path) for path in known_tool_directories(tool))
    raise ToolLookupError(
        f"{name} not found; set {environment_name} or add it to PATH"
        + (f" (also searched {searched})" if searched else "")
    )


def resolve_tools(args):
    tools = {}
    errors = []
    for tool, name, argument in (
        ("qemu", "qemu-system-riscv32", "qemu"),
        ("llvm_mc", "llvm-mc", "llvm_mc"),
        ("llvm_objcopy", "llvm-objcopy", "objcopy"),
    ):
        supplied = getattr(args, argument)
        try:
            tools[tool] = locate_tool(tool, supplied, name)
        except ToolLookupError as error:
            errors.append(str(error))
    if errors:
        raise ToolLookupError("\n".join(errors))
    return tools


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
        .replace("@MEMORY_FILE@", pathlib.Path(memory_file).name)
    )


def run_checked(command, **kwargs):
    try:
        subprocess.run(command, check=True, **kwargs)
    except OSError as error:
        raise SystemExit(
            f"qemu-flat: cannot execute {command[0]}: {error}"
        )
    except subprocess.CalledProcessError as error:
        print(
            f"qemu-flat: {pathlib.Path(command[0]).name} exited "
            f"{error.returncode}",
            file=sys.stderr,
        )
        raise SystemExit(error.returncode)


def decoded_output(value):
    if value is None:
        return ""
    if isinstance(value, bytes):
        return value.decode(errors="replace")
    return value


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("image", nargs="?")
    parser.add_argument("--llvm-mc")
    parser.add_argument("--objcopy")
    parser.add_argument("--qemu")
    parser.add_argument("--check-tools", action="store_true")
    parser.add_argument("--timeout", type=float, default=30.0)
    parser.add_argument("--stdin")
    parser.add_argument("--arg", action="append", default=[])
    args = parser.parse_args()

    if not args.check_tools and not args.image:
        parser.error("an image is required unless --check-tools is used")
    try:
        tools = resolve_tools(args)
    except ToolLookupError as error:
        for line in str(error).splitlines():
            print(f"qemu-flat: {line}", file=sys.stderr)
        return 2
    if args.check_tools:
        print(f"qemu-flat: QEMU={tools['qemu']}")
        print(f"qemu-flat: LLVM_MC={tools['llvm_mc']}")
        print(f"qemu-flat: LLVM_OBJCOPY={tools['llvm_objcopy']}")
        return 0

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
        run_checked(
            [
                tools["llvm_mc"],
                "-triple=riscv32",
                "-mattr=+m",
                "-filetype=obj",
                "-o",
                obj.name,
                assembly.name,
            ],
            cwd=temp,
        )
        run_checked(
            [
                tools["llvm_objcopy"],
                "-O",
                "binary",
                "--only-section=.text",
                obj.name,
                binary.name,
            ],
            cwd=temp,
        )
        try:
            run = subprocess.run(
                [
                    tools["qemu"],
                    "-machine",
                    "virt",
                    "-nographic",
                    "-monitor",
                    "none",
                    "-bios",
                    str(binary),
                ],
                input=stdin_data,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                timeout=args.timeout,
            )
        except subprocess.TimeoutExpired as error:
            print(decoded_output(error.stdout), end="")
            print(decoded_output(error.stderr), end="", file=sys.stderr)
            print(
                f"qemu-flat: timed out after {args.timeout:.1f}s",
                file=sys.stderr,
            )
            return 1
        except OSError as error:
            raise SystemExit(
                f"qemu-flat: cannot execute {tools['qemu']}: {error}"
            )

    output = run.stdout.decode(errors="replace")
    print(output, end="")
    print(run.stderr.decode(errors="replace"), end="", file=sys.stderr)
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
