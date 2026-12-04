# Changelog

## Unreleased

- Add measured-profile hardware projection, inverse zero-penalty resource
  envelopes, and an interactive file:// hardware design bench.
- Add ternary column, sparsity, lane-width, and mask no-op sweeps.
- Add a toy column-elision sweep comparing element and whole-column sparsity
  at 256--4096 columns without changing TinyCC.
- Add a TinyCC compiler-profile sweep that records image hashes and confirms
  the current SUBLEQ backend does not change images across `-O0/-O1/-O2`.
- Keep TinyCC as a fixed research surface; target optimizer development is
  explicitly outside the toy-project scope.
- Expand the LaTeX report with compiler limits, SIMD width tradeoffs,
  mask-only sparsity, hardware assumptions, and inverse resource bounds.
- Add generated research data to the unified `make report` pipeline.

## 0.7.0 - 2026-12-04

- Add SIMD ternary positive/negative mask controls for runtime 2-bit weight
  decoding, plus a four-lane packed-weight kernel and profile baseline.
- Make fully masked SIMD data operations deterministic no-ops.

## 0.6.0 - 2026-12-04

- Add a reproducible 1..64 lane SIMD sweep and include it in the hardware
  report.

## 0.5.0 - 2026-12-04

- Add machine-profile JSON with logical operand traffic, effective PC
  redirects, code writes and active lane operations.
- Add six deterministic compiler workloads and a reproducible scalar/MIMD/SIMD
  benchmark pipeline.
- Publish an eight-page LaTeX hardware-parameter report with generated data.

## 0.4.0 - 2026-12-04

- Add SIMD lane masks with set/get control ports, masked arithmetic, masked
  branch participation and explicit no-active-lane faults.
- Extend SIMD fuzzing with randomized lane masks.

## 0.3.0 - 2026-12-04

- Add SIMD signed-word output and a four-lane ternary matrix-vector kernel.

## 0.2.0 - 2026-12-04

- Add experimental SIMD model 4 with shared code, private lane data, uniform
  branch enforcement, broadcast input, per-lane output and divergence faults.
- Add SIMD assembler samples and randomized reference-model fuzzing.
- Extend the BitNet roadmap with the implemented `sqsimd` v1.

## 0.1.0 - 2026-12-04

Initial public research snapshot.

- TinyCC backend for byte-addressed, self-modifying SUBLEQ on model 0.
- Flat, banked, banked-MP and streamed model 3 runtimes.
- Deterministic multi-stream scheduling, blocking FIFO channels, strict channel
  topology, deadlock diagnostics, local/context banks and shared data banks.
- Machine-readable NDJSON stream traces and browser trace replay.
- Browser SUBLEQ assembler, debugger and semantic self-tests.
- Target-side Forth and C4 smoke/self/bootstrap validation.
- Independent RISC-V QEMU flat cross-execution backend.
- 2-bit packed ternary BitNet-style scalar and MIMD row-parallel kernels.
- Linux, macOS and Windows build/test tooling; manual cross-platform CI.
- MIT licensing for original code and explicit TinyCC third-party notices.
