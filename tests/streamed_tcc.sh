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

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/static_state.c" -o "$tmp/static_state.slexe"
"$SQVM" wrap-streamed "$tmp/static_state.slexe" \
    -o "$tmp/static_state2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/static_state2.slexe" --stats \
    >"$tmp/static_state.out" 2>"$tmp/static_state.err"
static_rc=$?
set -e
if [ "$static_rc" -ne 30 ]; then
    echo "FAIL streamed-tcc-static: expected exit 30, got $static_rc" >&2
    cat "$tmp/static_state.err" >&2
    exit 1
fi
if ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/static_state.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/static_state.err"; then
    echo "FAIL streamed-tcc-static: both streams must make progress" >&2
    cat "$tmp/static_state.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-static"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/qsort.c" -o "$tmp/qsort.slexe"
"$SQVM" wrap-streamed "$tmp/qsort.slexe" -o "$tmp/qsort2.slexe" \
    --streams 2 --context 0
set +e
"$SQVM" run "$tmp/qsort2.slexe" --max-steps 10000000 --stats \
    >"$tmp/qsort.out" 2>"$tmp/qsort.err"
qsort_rc=$?
set -e
if [ "$qsort_rc" -ne 141 ]; then
    echo "FAIL streamed-tcc-qsort: expected exit 141, got $qsort_rc" >&2
    cat "$tmp/qsort.err" >&2
    exit 1
fi
if ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' "$tmp/qsort.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' "$tmp/qsort.err"; then
    echo "FAIL streamed-tcc-qsort: both streams must make progress" >&2
    cat "$tmp/qsort.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-qsort"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_id_roles.c" -o "$tmp/stream_id_roles.slexe"
"$SQVM" wrap-streamed "$tmp/stream_id_roles.slexe" \
    -o "$tmp/stream_id_roles2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_id_roles2.slexe" --max-steps 1000000 \
    >"$tmp/stream_id_roles.out" 2>"$tmp/stream_id_roles.err"
stream_id_rc=$?
set -e
if [ "$stream_id_rc" -ne 42 ] ||
   [ "$(cat "$tmp/stream_id_roles.out")" != "01" ]; then
    echo "FAIL streamed-tcc-stream-id: expected output 01 and exit 42" >&2
    cat "$tmp/stream_id_roles.out" >&2
    cat "$tmp/stream_id_roles.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-stream-id"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_id.c" -o "$tmp/stream_id.slexe"
"$SQVM" wrap-streamed "$tmp/stream_id.slexe" \
    -o "$tmp/stream_id2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_id2.slexe" --max-steps 1000000 --stats \
    >"$tmp/stream_id.out" 2>"$tmp/stream_id.err"
stream_id_worker_rc=$?
set -e
if [ "$stream_id_worker_rc" -ne 42 ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_id.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_id.err"; then
    echo "FAIL streamed-tcc-stream-worker: expected 42 and both streams" >&2
    cat "$tmp/stream_id.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-stream-worker"
echo "ok   streamed-tcc"
