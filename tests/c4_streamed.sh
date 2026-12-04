#!/bin/sh
set -eu

: "${C4_SOURCE:?set C4_SOURCE to an upstream c4.c path}"
: "${TCC:?}"
: "${SQVM:?}"
: "${ROOT:?}"
PYTHON="${PYTHON:-python3}"

mode=${1:-smoke}
tmp="${TMPDIR:-/tmp}/oisc-c4-streamed-$mode.$$"
mkdir -p "$tmp"
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

"$PYTHON" "$ROOT/tests/prepare_c4.py" "$C4_SOURCE" "$tmp/c4.c"
"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$tmp/c4.c" -o "$tmp/c4-flat.slexe"
if [ "$mode" = context0 ]; then
    "$SQVM" wrap-streamed "$tmp/c4-flat.slexe" \
        -o "$tmp/c4-streamed.slexe" --streams 1 --context 0
else
    "$SQVM" wrap-streamed "$tmp/c4-flat.slexe" \
        -o "$tmp/c4-streamed.slexe" --streams 1
fi

case "$mode" in
smoke|context0)
    set +e
    printf 'int main() { return 42; }\n' |
        "$SQVM" run "$tmp/c4-streamed.slexe" \
            --max-steps 10000000000 --stats -- fake \
            >"$tmp/out" 2>"$tmp/err"
    rc=$?
    set -e
    if [ "$rc" -ne 42 ] ||
       ! grep -F -q "exit(42) cycle = 5" "$tmp/out"; then
        echo "FAIL c4-streamed-$mode" >&2
        cat "$tmp/out" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
    ;;
self)
    set +e
    cat "$C4_SOURCE" |
        "$SQVM" run "$tmp/c4-streamed.slexe" \
            --max-steps 50000000000 --stats -- -s fake \
            >"$tmp/out" 2>"$tmp/err"
    rc=$?
    set -e
    if [ "$rc" -ne 0 ]; then
        echo "FAIL c4-streamed-self: expected exit 0, got $rc" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
    ;;
bootstrap)
    "$PYTHON" - "$C4_SOURCE" <<'PY' >"$tmp/input"
import pathlib
import sys

source = pathlib.Path(sys.argv[1]).read_bytes()
program = b"int main() { return 42; }\n"
sys.stdout.buffer.write(source + b"\0" + program + b"\0")
PY
    set +e
    "$SQVM" run "$tmp/c4-streamed.slexe" \
        --max-steps 100000000000 --stats -- fake fake2 \
        <"$tmp/input" >"$tmp/out" 2>"$tmp/err"
    rc=$?
    set -e
    if [ "$rc" -ne 42 ] ||
       [ "$(grep -F -c 'exit(42)' "$tmp/out")" -ne 2 ]; then
        echo "FAIL c4-streamed-bootstrap" >&2
        cat "$tmp/out" >&2
        cat "$tmp/err" >&2
        exit 1
    fi
    ;;
*)
    echo "usage: c4_streamed.sh smoke|self|bootstrap" >&2
    exit 2
    ;;
esac

grep -E '^steps=[0-9]+$' "$tmp/err"
echo "ok   c4-streamed-$mode"
