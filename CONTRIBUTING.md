# Contributing

OISC Lab is an experimental compiler and machine-semantics repository. Small,
well-tested changes are preferred over broad rewrites that mix compiler ABI,
VM semantics and presentation at once.

## Setup

Linux and macOS:

```sh
make demo
make test
make web-test
```

Windows uses MSYS2 `MINGW64`:

```sh
make CC=gcc demo
make CC=gcc test
make web-test
```

`make web-test` requires Node.js. QEMU and LLVM tools are only needed for
`make qemu-flat-smoke`.

## Before Sending A Change

Run the narrowest relevant test first, then:

```sh
make test
make web-test
```

Changes to scheduling, queues, bank permissions, loader validation or runtime
memory should also run:

```sh
make fuzz
make sanitize-streamed-tcc-test
```

Add a test that fails without the change. Prefer extending an existing sample
or case over adding a one-off script.

## Code Map

- `vendor/tinycc/subleq-gen.c`: TinyCC value stack to SUBLEQ code generation.
- `vendor/tinycc/subleq-link.c`: image, relocation and helper output.
- `runtime/oisc.c`: target-side freestanding C runtime.
- `tools/sqvm.c`: assembler, loader, model 0/1/2/3 execution and trace output.
- `tests/`: compiler, VM, scheduling, fuzz, C4 and Forth validation.
- `web/`: zero-dependency browser lab and trace visualizers.

The current support matrix is in [docs/status.md](docs/status.md). Design notes
explain why the implementation looks the way it does:

- [docs/design.md](docs/design.md)
- [docs/multi-stream.md](docs/multi-stream.md)
- [docs/trace.md](docs/trace.md)

## Good First Projects

- Add a small assembly or C example with an exact expected trace.
- Improve a diagnostic without changing machine behavior.
- Add a random case to the scheduler, mailbox, shared-bank or ring fuzzers.
- Improve browser accessibility, keyboard navigation or mobile presentation.
- Compare browser model 0 behavior against `sqvm` with a new conformance case.

## Licensing

Original code is MIT licensed. Files under `vendor/tinycc/` remain under TinyCC's
upstream licensing terms. See [LICENSE](LICENSE) and
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
