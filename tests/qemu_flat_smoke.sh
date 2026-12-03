#!/bin/sh
set -eu

: "${TCC:?}"
: "${ROOT:?}"
: "${QEMU:=$(command -v qemu-system-riscv32 || true)}"
: "${LLVM_MC:=$(command -v llvm-mc || true)}"
: "${LLVM_OBJCOPY:=$(command -v llvm-objcopy || true)}"

if [ -z "$LLVM_MC" ] &&
   [ -x /opt/homebrew/opt/llvm/bin/llvm-mc ]; then
    LLVM_MC=/opt/homebrew/opt/llvm/bin/llvm-mc
fi
if [ -z "$LLVM_OBJCOPY" ] &&
   [ -x /opt/homebrew/opt/llvm/bin/llvm-objcopy ]; then
    LLVM_OBJCOPY=/opt/homebrew/opt/llvm/bin/llvm-objcopy
fi

if [ -z "$QEMU" ] || [ -z "$LLVM_MC" ] || [ -z "$LLVM_OBJCOPY" ]; then
    echo "qemu-flat-smoke: QEMU or LLVM tools unavailable" >&2
    exit 2
fi

tmp="${TMPDIR:-/tmp}/oisc-qemu-flat.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

run_case() {
    name="$1"
    source="$2"
    expected="$3"
    input="$4"

    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
        "$source" -o "$tmp/$name.slexe"
    set +e
    if [ -n "$input" ]; then
        python3 "$ROOT/tools/qemu_flat.py" "$tmp/$name.slexe" \
            --qemu "$QEMU" --llvm-mc "$LLVM_MC" \
            --objcopy "$LLVM_OBJCOPY" --stdin "$input" \
            >"$tmp/$name.out"
    else
        python3 "$ROOT/tools/qemu_flat.py" "$tmp/$name.slexe" \
            --qemu "$QEMU" --llvm-mc "$LLVM_MC" \
            --objcopy "$LLVM_OBJCOPY" \
            >"$tmp/$name.out"
    fi
    rc=$?
    set -e
    if [ "$rc" -ne "$expected" ] ||
       ! grep -F -q "exit=$(printf '%02x' "$expected")" \
           "$tmp/$name.out"; then
        echo "FAIL qemu-flat-$name" >&2
        cat "$tmp/$name.out" >&2
        exit 1
    fi
}

run_case return42 "$ROOT/tests/cases/return42.c" 42 ""
run_case narrow_unaligned "$ROOT/tests/cases/narrow_unaligned.c" 42 ""
run_case qsort "$ROOT/tests/cases/qsort.c" 141 ""

printf 'abc\n' >"$tmp/input"
run_case input_echo "$ROOT/tests/cases/input_echo.c" 0 "$tmp/input"
if ! grep -F -q "abc" "$tmp/input_echo.out"; then
    echo "FAIL qemu-flat-input-echo" >&2
    cat "$tmp/input_echo.out" >&2
    exit 1
fi
run_case printf "$ROOT/tests/cases/printf.c" 0 ""
if ! grep -F -q "n=-42 u=42 x=0000002a c=A s=hi %" \
    "$tmp/printf.out"; then
    echo "FAIL qemu-flat-printf" >&2
    cat "$tmp/printf.out" >&2
    exit 1
fi

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/argv_sum.c" -o "$tmp/argv_sum.slexe"
set +e
python3 "$ROOT/tools/qemu_flat.py" "$tmp/argv_sum.slexe" \
    --qemu "$QEMU" --llvm-mc "$LLVM_MC" --objcopy "$LLVM_OBJCOPY" \
    --arg 20 --arg 22 >"$tmp/argv_sum.out"
argv_rc=$?
set -e
if [ "$argv_rc" -ne 42 ] ||
   ! grep -F -q "exit=2a" "$tmp/argv_sum.out"; then
    echo "FAIL qemu-flat-argv-sum" >&2
    cat "$tmp/argv_sum.out" >&2
    exit 1
fi

cat "$tmp/return42.out" "$tmp/narrow_unaligned.out"
cat "$tmp/qsort.out" "$tmp/input_echo.out" "$tmp/printf.out" \
    "$tmp/argv_sum.out"
echo "ok   qemu-flat-smoke"
