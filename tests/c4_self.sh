#!/bin/sh
set -eu

: "${C4_SOURCE:?set C4_SOURCE to an upstream c4.c path}"
: "${TCC:?}"
: "${SQVM:?}"
: "${ROOT:?}"
PYTHON="${PYTHON:-python3}"

tmp="${TMPDIR:-/tmp}/oisc-c4-self.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

"$PYTHON" "$ROOT/tests/prepare_c4.py" "$C4_SOURCE" "$tmp/c4.c"
"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$tmp/c4.c" -o "$tmp/c4.slexe"

cat "$C4_SOURCE" |
    "$SQVM" run "$tmp/c4.slexe" --max-steps 50000000000 --stats \
        -- -s fake >"$tmp/out" 2>"$tmp/err"

grep -E '^steps=[0-9]+$' "$tmp/err"
echo "ok   c4-self"
