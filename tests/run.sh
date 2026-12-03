#!/bin/sh
set -eu

: "${SQVM:?}"
: "${TCC:?}"
: "${ROOT:?}"

tmp="${TMPDIR:-/tmp}/oisc-tests.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

compile() {
    out="$1"
    shift
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib "$@" -o "$out"
}

check_rc() {
    name="$1"
    expected="$2"
    source="$3"
    compile "$tmp/$name.slexe" "$source"
    set +e
    "$SQVM" run "$tmp/$name.slexe" >"$tmp/$name.out" 2>"$tmp/$name.err"
    actual=$?
    set -e
    if [ "$actual" -ne "$expected" ]; then
        echo "FAIL $name: expected exit $expected, got $actual" >&2
        cat "$tmp/$name.err" >&2
        exit 1
    fi
    echo "ok   $name"
}

check_output() {
    name="$1"
    expected="$2"
    source="$3"
    compile "$tmp/$name.slexe" "$source"
    "$SQVM" run "$tmp/$name.slexe" >"$tmp/$name.out"
    actual=$(cat "$tmp/$name.out")
    if [ "$actual" != "$expected" ]; then
        echo "FAIL $name: expected '$expected', got '$actual'" >&2
        exit 1
    fi
    echo "ok   $name"
}

check_rc return42 42 "$ROOT/tests/cases/return42.c"
check_rc loop 10 "$ROOT/tests/cases/loop.c"
check_rc function 42 "$ROOT/tests/cases/function.c"
check_rc pointer 42 "$ROOT/tests/cases/pointer.c"
check_rc arithmetic 52 "$ROOT/tests/cases/arithmetic.c"
check_rc comparison_dynamic 14 "$ROOT/tests/cases/comparison_dynamic.c"
check_rc bitwise 180 "$ROOT/tests/cases/bitwise.c"
check_rc bitwise_sign 170 "$ROOT/tests/cases/bitwise_sign.c"
check_rc bitwise_dynamic 254 "$ROOT/tests/cases/bitwise_dynamic.c"
check_rc shift_left 192 "$ROOT/tests/cases/shift_left.c"
check_rc shift_right 86 "$ROOT/tests/cases/shift_right.c"
check_rc shift_arithmetic 29 "$ROOT/tests/cases/shift_arithmetic.c"
check_rc function_pointer 42 "$ROOT/tests/cases/function_pointer.c"
check_rc recursion 120 "$ROOT/tests/cases/recursion.c"
check_rc recursion_fib 55 "$ROOT/tests/cases/recursion_fib.c"
check_rc signed_char 42 "$ROOT/tests/cases/signed_char.c"
check_rc short_memory 172 "$ROOT/tests/cases/short_memory.c"
check_rc byte_alias 102 "$ROOT/tests/cases/byte_alias.c"
check_rc bool_memory 42 "$ROOT/tests/cases/bool_memory.c"
check_output io "55" "$ROOT/tests/cases/io.c"
check_output char_array "AB" "$ROOT/tests/cases/char_array.c"
check_output string "Hi" "$ROOT/tests/cases/string.c"

compile "$tmp/multi.slexe" \
    "$ROOT/tests/cases/multi_main.c" \
    "$ROOT/tests/cases/multi_add.c"
set +e
"$SQVM" run "$tmp/multi.slexe"
multi_rc=$?
set -e
if [ "$multi_rc" -ne 42 ]; then
    echo "FAIL multi-source: expected exit 42, got $multi_rc" >&2
    exit 1
fi
echo "ok   multi-source"

"$SQVM" asm "$ROOT/tests/samples/hello.sq" -o "$tmp/hello.slexe"
"$SQVM" run "$tmp/hello.slexe" >"$tmp/hello.out"
hello=$(cat "$tmp/hello.out")
if [ "$hello" != "Hello" ]; then
    echo "FAIL hello.sq: unexpected output '$hello'" >&2
    exit 1
fi
echo "ok   hello.sq"

"$SQVM" asm "$ROOT/tests/samples/banked.sq" -o "$tmp/banked.slexe"
"$SQVM" run "$tmp/banked.slexe" >"$tmp/banked.out"
banked=$(cat "$tmp/banked.out")
if [ "$banked" != "HiSC" ]; then
    echo "FAIL banked.sq: unexpected output '$banked'" >&2
    exit 1
fi
echo "ok   banked.sq"
