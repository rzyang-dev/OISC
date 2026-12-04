# OISC/SUBLEQ workload set

Six deterministic C workloads exercise distinct parts of the `subleq-tcc`
backend and the flat SUBLEQ machine. Every program validates its own result,
prints nothing, and exits with status `42`; a failed check returns a small
nonzero diagnostic code instead.

Run the complete set with:

```sh
./benchmarks/workloads/run.sh
```

The runner compiles each source with `build/tcc/subleq-tcc`, executes it with
`build/sqvm run ... --stats`, rejects nonempty stdout or a wrong exit status,
and compares retired steps with the values below.

Set `TCC`, `SQVM`, or `TMPDIR` to override the default compiler, VM, or
temporary-output location.

| Workload | Category | What it exercises | Expected steps |
|---|---|---|---:|
| `arithmetic_loop.c` | arithmetic loop | Addition, multiplication, division, remainder, and loop-carried state | 3783227 |
| `branch_control.c` | control flow | Data-dependent branches through the 111-step Collatz trajectory of 27 | 525602 |
| `bitwise_shift.c` | bitwise/shift | Dynamic rotates, masks, XOR, and unsigned overflow | 2827678 |
| `array_sieve.c` | array/memory | Byte-array reads, writes, pointer-indexed updates, and a prime sieve | 3191636 |
| `recursive_fib.c` | recursion/functions | Recursive frames, calls, returns, and additions | 1047778 |
| `insertion_sort.c` | sorting | Nested loops, indexed loads/stores, and signed comparisons | 98188 |

Expected stdout is empty for all six workloads. The step counts were measured
with the repository's current `build/tcc/subleq-tcc` and `build/sqvm`; they are
the compatibility baseline for this workload set, not a cross-platform
performance claim.
