#!/bin/sh
set -eu

HERE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT=$(CDPATH= cd -- "$HERE/../.." && pwd)
TCC=${TCC:-"$ROOT/build/tcc/subleq-tcc"}
SQVM=${SQVM:-"$ROOT/build/sqvm"}
OUT=$(mktemp -d "${TMPDIR:-/tmp}/oisc-workloads.XXXXXX")
trap 'rm -rf "$OUT"' EXIT HUP INT TERM

run_workload()
{
    name=$1
    expected_steps=$2
    source="$HERE/$name.c"
    image="$OUT/$name.slexe"
    stdout="$OUT/$name.out"
    stderr="$OUT/$name.err"

    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
        "$source" -o "$image"

    set +e
    "$SQVM" run "$image" --stats --max-steps 10000000 \
        >"$stdout" 2>"$stderr"
    status=$?
    set -e

    steps=$(sed -n 's/^steps=//p' "$stderr")
    if [ "$status" -ne 42 ]; then
        printf '%s: expected exit 42, got %s\n' "$name" "$status" >&2
        sed -n '1,12p' "$stderr" >&2
        return 1
    fi
    if [ -s "$stdout" ]; then
        printf '%s: expected empty stdout\n' "$name" >&2
        return 1
    fi
    if [ "$steps" != "$expected_steps" ]; then
        printf '%s: expected steps=%s, got %s\n' \
            "$name" "$expected_steps" "${steps:-missing}" >&2
        return 1
    fi

    printf '%-18s steps=%-10s exit=42 stdout=empty\n' "$name" "$steps"
}

run_workload arithmetic_loop 3783227
run_workload branch_control 525602
run_workload bitwise_shift 2827678
run_workload array_sieve 3191636
run_workload recursive_fib 1047778
run_workload insertion_sort 98188
