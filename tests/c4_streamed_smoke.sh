#!/bin/sh
set -eu

: "${C4_SOURCE:?set C4_SOURCE to an upstream c4.c path}"
: "${TCC:?}"
: "${SQVM:?}"
: "${ROOT:?}"

tmp="${TMPDIR:-/tmp}/oisc-c4-streamed.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

python3 "$ROOT/tests/prepare_c4.py" "$C4_SOURCE" "$tmp/c4.c"
"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$tmp/c4.c" -o "$tmp/c4-flat.slexe"
"$SQVM" wrap-streamed "$tmp/c4-flat.slexe" \
    -o "$tmp/c4-streamed.slexe" --streams 1

set +e
printf 'int main() { return 42; }\n' |
    "$SQVM" run "$tmp/c4-streamed.slexe" \
        --max-steps 10000000000 --stats -- fake \
        >"$tmp/out" 2>"$tmp/err"
rc=$?
set -e

if [ "$rc" -ne 42 ] || ! grep -F -q "exit(42) cycle = 5" "$tmp/out"; then
    echo "FAIL c4-streamed-smoke" >&2
    cat "$tmp/out" >&2
    cat "$tmp/err" >&2
    exit 1
fi
grep -E '^steps=[0-9]+$' "$tmp/err"
echo "ok   c4-streamed-smoke"
