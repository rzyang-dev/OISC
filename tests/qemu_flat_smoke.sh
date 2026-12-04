#!/bin/sh
set -eu

: "${ROOT:?}"

check_python()
{
    candidate="$1"
    candidate_arg="${2:-}"
    if [ -n "$candidate_arg" ]; then
        "$candidate" $candidate_arg \
            -c 'import sys; raise SystemExit(sys.version_info < (3, 6))' \
            >/dev/null 2>&1
    else
        "$candidate" \
            -c 'import sys; raise SystemExit(sys.version_info < (3, 6))' \
            >/dev/null 2>&1
    fi
}

find_windows_python()
{
    if [ -z "${LOCALAPPDATA:-}" ]; then
        return 1
    fi
    python_base="$LOCALAPPDATA"
    if command -v cygpath >/dev/null 2>&1; then
        python_base="$(cygpath -u "$LOCALAPPDATA")"
    fi
    launcher="$python_base/Programs/Python/Launcher/py.exe"
    if [ -x "$launcher" ] && check_python "$launcher" -3; then
        PYTHON="$launcher"
        PYTHON_ARGS=-3
        return 0
    fi
    for python_path in "$python_base"/Programs/Python/Python*/python.exe; do
        if [ -x "$python_path" ] && check_python "$python_path"; then
            PYTHON="$python_path"
            PYTHON_ARGS=
            return 0
        fi
    done
    return 1
}

if [ -n "${PYTHON:-}" ]; then
    if ! check_python "$PYTHON" "${PYTHON_ARGS:-}"; then
        echo "qemu-flat-smoke: PYTHON is not usable: $PYTHON" >&2
        exit 2
    fi
else
    PYTHON=
    PYTHON_ARGS=
    for candidate in python3 python; do
        path="$(command -v "$candidate" 2>/dev/null || true)"
        if [ -n "$path" ] && check_python "$path"; then
            PYTHON="$path"
            break
        fi
    done
    if [ -z "$PYTHON" ]; then
        path="$(command -v py 2>/dev/null || true)"
        if [ -n "$path" ] && check_python "$path" -3; then
            PYTHON="$path"
            PYTHON_ARGS=-3
        fi
    fi
    if [ -z "$PYTHON" ]; then
        find_windows_python || true
    fi
    if [ -z "$PYTHON" ]; then
        echo "qemu-flat-smoke: Python 3 is unavailable; set PYTHON" >&2
        exit 2
    fi
fi

python_command()
{
    if [ -n "${PYTHON_ARGS:-}" ]; then
        "$PYTHON" $PYTHON_ARGS "$@"
    else
        "$PYTHON" "$@"
    fi
}

if [ "${1:-}" = "--check-tools" ]; then
    python_command "$ROOT/tools/qemu_flat.py" --check-tools
    exit $?
fi

: "${TCC:?}"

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
        python_command "$ROOT/tools/qemu_flat.py" "$tmp/$name.slexe" \
            --stdin "$input" \
            >"$tmp/$name.out"
    else
        python_command "$ROOT/tools/qemu_flat.py" "$tmp/$name.slexe" \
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
python_command "$ROOT/tools/qemu_flat.py" "$tmp/argv_sum.slexe" \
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
