# Machine Profiling

`sqvm` can emit a one-line JSON profile for model 0, model 3 and model 4:

```sh
build/sqvm run image.slexe --profile-json >program.out 2>profile.json
```

Program stdout remains separate from the profile line. `--profile-json` cannot
be combined with `--trace`, `--trace-json` or `--stats`.

## Fields

| Field | Meaning |
| --- | --- |
| `model` | SUBLEQ model number |
| `instructions` | Retired instructions, including control pseudo-ops |
| `lanes` | Streams for model 3, lanes for model 4, 1 for model 0 |
| `word_reads`, `word_writes` | Logical 32-bit operand reads and writes |
| `code_writes` | Model 0 writes below the loaded image boundary |
| `branch_taken` | SUBLEQ result `<= 0` |
| `branch_not_taken` | SUBLEQ result `> 0` |
| `pc_redirects` | Taken branch whose physical target differs from the next PC |
| `control_ops` | I/O, mailbox, mask, stream-id and shared-metadata operations |
| `lane_ops` | Scalar instructions or active SIMD lane data operations |
| `code_bytes` | Executable image size |
| `memory_bytes` | Logical address-space or model-specific memory footprint |

The distinction between `branch_taken` and `pc_redirects` is important:
two-operand SUBLEQ often branches to the next instruction, and context-bank
remapping can make two different raw addresses resolve to the same physical PC.

## Benchmark Pipeline

```sh
make profile-bench
make lane-sweep
```

This runs deterministic C workloads plus the BitNet scalar/MIMD/SIMD paths,
records median VM time, native reference time and profile counters, then writes:

- `benchmarks/results/profile_bench.csv`
- `benchmarks/results/profile_bench.json`
- `benchmarks/results/simd_lane_sweep.csv`
- `paper/data/workloads.dat`
- `paper/data/bitnet.dat`
- `paper/data/lane_sweep.dat`

The JSON records the measured host environment. Host timings are implementation
observations, not cycle-accurate hardware estimates.

## Evidence Levels

- Measured: instruction, logical memory, control, footprint and host timing.
- Projected: hardware cycle/bandwidth/SRAM estimates under explicit assumptions.
- RTL: cycle, power and area claims after synthesis or cycle-accurate simulation.

Do not promote a projected number to a measured chip result.
