#!/bin/sh
set -eu

: "${TCC:?}"
: "${SQVM:?}"
: "${ROOT:?}"

tmp="${TMPDIR:-/tmp}/oisc-streamed-tcc.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/recursion_fib.c" -o "$tmp/fib.slexe"
"$SQVM" wrap-streamed "$tmp/fib.slexe" -o "$tmp/fib2.slexe" \
    --streams 2 --context 0

set +e
"$SQVM" run "$tmp/fib2.slexe" --max-steps 100000000 --stats \
    >"$tmp/out" 2>"$tmp/err"
rc=$?
set -e
if [ "$rc" -ne 55 ]; then
    echo "FAIL streamed-tcc: expected exit 55, got $rc" >&2
    cat "$tmp/err" >&2
    exit 1
fi
if ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' "$tmp/err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' "$tmp/err"; then
    echo "FAIL streamed-tcc: both streams must make progress" >&2
    cat "$tmp/err" >&2
    exit 1
fi
grep -E '^(steps=|stream=)' "$tmp/err"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/argv_sum.c" -o "$tmp/argv_sum.slexe"
"$SQVM" wrap-streamed "$tmp/argv_sum.slexe" -o "$tmp/argv_sum2.slexe" \
    --streams 2 --context 0
set +e
"$SQVM" run "$tmp/argv_sum2.slexe" 20 22 --stats \
    >"$tmp/argv.out" 2>"$tmp/argv.err"
argv_rc=$?
set -e
if [ "$argv_rc" -ne 42 ]; then
    echo "FAIL streamed-tcc-argv: expected exit 42, got $argv_rc" >&2
    cat "$tmp/argv.err" >&2
    exit 1
fi
if ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' "$tmp/argv.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' "$tmp/argv.err"; then
    echo "FAIL streamed-tcc-argv: both streams must make progress" >&2
    cat "$tmp/argv.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-argv"
echo "ok   streamed-tcc"
