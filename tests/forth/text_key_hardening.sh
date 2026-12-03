#!/bin/sh
set -eu

: "${TCC:?}"
: "${SQVM:?}"
: "${ROOT:?}"

tmp="${TMPDIR:-/tmp}/oisc-forth-hardening.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/apps/forth/oisc-forth.c" -o "$tmp/forth.slexe"

awk '/^\\ END KEY COMPILER$/ { print; exit } { print }' \
    "$ROOT/tests/forth/text_key_compile.fs" >"$tmp/prefix.fs"

run_case() {
    name="$1"
    expected="$2"
    needle="$3"
    source="$4"
    file="$tmp/$name.fs"
    {
        cat "$tmp/prefix.fs"
        printf '%s\n' "$source"
    } >"$file"
    set +e
    "$SQVM" run "$tmp/forth.slexe" --max-steps 5000000000 \
        <"$file" >"$tmp/$name.out" 2>"$tmp/$name.err"
    actual=$?
    set -e
    if [ "$actual" -ne "$expected" ]; then
        echo "FAIL forth-hardening/$name: expected $expected, got $actual" >&2
        cat "$tmp/$name.out" >&2
        cat "$tmp/$name.err" >&2
        exit 1
    fi
    if [ -n "$needle" ] &&
       ! grep -F -q "$needle" "$tmp/$name.out" &&
       ! grep -F -q "$needle" "$tmp/$name.err"; then
        echo "FAIL forth-hardening/$name: missing '$needle'" >&2
        cat "$tmp/$name.out" >&2
        cat "$tmp/$name.err" >&2
        exit 1
    fi
    echo "ok   forth-hardening/$name"
}

{
    printf '1 allot 2147483647 allot here @ print cr bye\n'
} >"$tmp/allot-overflow.fs"
set +e
"$SQVM" run "$tmp/forth.slexe" <"$tmp/allot-overflow.fs" \
    >"$tmp/allot-overflow.out" 2>"$tmp/allot-overflow.err"
allot_rc=$?
set -e
if [ "$allot_rc" -ne 1 ] ||
   ! grep -F -q "allot out of range" "$tmp/allot-overflow.out"; then
    echo "FAIL forth-hardening/allot-overflow" >&2
    exit 1
fi
echo "ok   forth-hardening/allot-overflow"

run_case eight-character-word 0 "42" \
'compile-program
: vvvvvvvv 42 ;
: use-v vvvvvvvv ;
}
use-v print cr
bye'

run_case duplicate-word 1 "forth: error" \
'compile-program
: duplicate-word 1 ;
: duplicate-word 2 ;
}
bye'

run_case nested-colon 1 "forth: error" \
'compile-program
: outer 1 : inner 2 ;
}
bye'

run_case missing-semicolon 1 "forth: error" \
'107 make-target constant t
t compile-key-stream
42
bye'

run_case missing-brace 1 "forth: error" \
'compile-program
: t 42 ;
bye'

run_case unclosed-paren 1 "forth: error" \
'107 make-target constant t
t compile-key-stream
( never closed
bye'

nested=''
i=0
while [ "$i" -lt 16 ]; do
    nested="$nested if"
    i=$((i + 1))
done
run_case sixteen-control-levels 0 "" \
"107 make-target constant t
t compile-key-stream
$nested then then then then then then then then then then then then then then then then ;
bye"
