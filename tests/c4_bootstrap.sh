#!/bin/sh
set -eu

: "${C4_SOURCE:?set C4_SOURCE to an upstream c4.c path}"
: "${TCC:?}"
: "${SQVM:?}"
: "${ROOT:?}"
PYTHON="${PYTHON:-python3}"

tmp="${TMPDIR:-/tmp}/oisc-c4-bootstrap.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

"$PYTHON" "$ROOT/tests/prepare_c4.py" "$C4_SOURCE" "$tmp/c4.c"
"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$tmp/c4.c" -o "$tmp/c4.slexe"

"$PYTHON" - "$C4_SOURCE" <<'PY' >"$tmp/input"
import pathlib
import sys

source = pathlib.Path(sys.argv[1]).read_bytes()
program = b"int main() { return 42; }\n"
sys.stdout.buffer.write(source + b"\0" + program + b"\0")
PY

set +e
"$SQVM" run "$tmp/c4.slexe" --max-steps 100000000000 --stats \
    -- fake fake2 <"$tmp/input" >"$tmp/out" 2>"$tmp/err"
rc=$?
set -e

if [ "$rc" -ne 42 ] || [ "$(grep -F -c 'exit(42)' "$tmp/out")" -ne 2 ]; then
    echo "FAIL c4-bootstrap" >&2
    cat "$tmp/out" >&2
    cat "$tmp/err" >&2
    exit 1
fi
grep -E '^steps=[0-9]+$' "$tmp/err"
echo "ok   c4-bootstrap"
