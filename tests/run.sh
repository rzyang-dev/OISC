#!/bin/sh
set -eu

: "${SQVM:?}"
: "${TCC:?}"
: "${ROOT:?}"
PYTHON="${PYTHON:-python3}"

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

check_output_runtime() {
    name="$1"
    expected="$2"
    source="$3"
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" "$source" \
        -o "$tmp/$name.slexe"
    "$SQVM" run "$tmp/$name.slexe" >"$tmp/$name.out"
    actual=$(cat "$tmp/$name.out")
    if [ "$actual" != "$expected" ]; then
        echo "FAIL $name: expected '$expected', got '$actual'" >&2
        exit 1
    fi
    echo "ok   $name"
}

check_fail() {
    name="$1"
    expected="$2"
    needle="$3"
    shift 3
    set +e
    "$@" >"$tmp/$name.out" 2>"$tmp/$name.err"
    actual=$?
    set -e
    if [ "$actual" -ne "$expected" ]; then
        echo "FAIL $name: expected exit $expected, got $actual" >&2
        cat "$tmp/$name.err" >&2
        exit 1
    fi
    if ! grep -F -q -- "$needle" "$tmp/$name.err" &&
       ! grep -F -q -- "$needle" "$tmp/$name.out"; then
        echo "FAIL $name: expected output containing '$needle'" >&2
        cat "$tmp/$name.err" >&2
        cat "$tmp/$name.out" >&2
        exit 1
    fi
    echo "ok   $name"
}

check_rc return42 42 "$ROOT/tests/cases/return42.c"
return42_size=$(wc -c <"$tmp/return42.slexe")
if [ "$return42_size" -ge 65536 ]; then
    echo "FAIL lazy-runtime: return42 image is $return42_size bytes" >&2
    exit 1
fi
echo "ok   lazy-runtime"
set +e
"$SQVM" run "$tmp/return42.slexe" --profile-json \
    >"$tmp/return42_profile.out" 2>"$tmp/return42_profile.err"
return42_profile_rc=$?
set -e
if [ "$return42_profile_rc" -ne 42 ] ||
   [ -s "$tmp/return42_profile.out" ]; then
    echo "FAIL profile-json-return42" >&2
    cat "$tmp/return42_profile.err" >&2
    exit 1
fi
"$PYTHON" "$ROOT/tests/check_profile_json.py" \
    "$tmp/return42_profile.err" --model 0 --instructions 160 --lanes 1
echo "ok   profile-json-return42"
check_fail profile-json-options 1 \
    "--profile-json cannot be combined with trace or stats" \
    "$SQVM" run "$tmp/return42.slexe" --profile-json --stats
"$SQVM" wrap-streamed "$tmp/return42.slexe" \
    -o "$tmp/return42_streamed.slexe"
set +e
"$SQVM" run "$tmp/return42_streamed.slexe" --stats \
    >"$tmp/return42_streamed.out" 2>"$tmp/return42_streamed.err"
return42_streamed_rc=$?
set -e
if [ "$return42_streamed_rc" -ne 42 ] ||
   ! grep -F -q "steps=160" "$tmp/return42_streamed.err"; then
    echo "FAIL streamed-flat-compat: expected exit 42 and steps=160" >&2
    cat "$tmp/return42_streamed.err" >&2
    exit 1
fi
echo "ok   streamed-flat-compat"

compile "$tmp/stream_strict_channels.slexe" \
    "$ROOT/tests/cases/stream_strict_channels.c"
"$SQVM" wrap-streamed "$tmp/stream_strict_channels.slexe" \
    -o "$tmp/stream_strict_channels_declared.slexe" \
    --streams 2 --context 0 --strict-channels --queue 1:0:1:2
"$SQVM" disasm "$tmp/stream_strict_channels_declared.slexe" \
    >"$tmp/stream_strict_channels_declared.dis"
if ! grep -F -q "strict channels" \
       "$tmp/stream_strict_channels_declared.dis" ||
   ! grep -F -q "queue 1->0 capacity=1 channel=2" \
       "$tmp/stream_strict_channels_declared.dis"; then
    echo "FAIL streamed-strict-channels-disasm: missing strict mode" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/stream_strict_channels_declared.slexe" \
    --max-steps 1000000 \
    >"$tmp/stream_strict_channels_declared.out" \
    2>"$tmp/stream_strict_channels_declared.err"
stream_strict_channels_declared_rc=$?
set -e
if [ "$stream_strict_channels_declared_rc" -ne 42 ] ||
   [ -s "$tmp/stream_strict_channels_declared.out" ] ||
   [ -s "$tmp/stream_strict_channels_declared.err" ]; then
    echo "FAIL streamed-strict-channels-declared: expected exit 42" >&2
    cat "$tmp/stream_strict_channels_declared.out" >&2
    cat "$tmp/stream_strict_channels_declared.err" >&2
    exit 1
fi
echo "ok   streamed-strict-channels-declared"

"$SQVM" wrap-streamed "$tmp/stream_strict_channels.slexe" \
    -o "$tmp/stream_strict_channels_undeclared.slexe" \
    --streams 2 --context 0 --strict-channels
check_fail streamed-strict-channels-undeclared-recv 1 \
    "strict channels: undeclared recv stream=0 peer=1 channel=2 pc=00:" \
    "$SQVM" run "$tmp/stream_strict_channels_undeclared.slexe" \
    --max-steps 1000000

"$SQVM" wrap-streamed "$tmp/stream_strict_channels.slexe" \
    -o "$tmp/stream_strict_channels_opposite.slexe" \
    --streams 2 --context 0 --strict-channels --queue 0:1:1:2
check_fail streamed-strict-channels-opposite-recv 1 \
    "strict channels: undeclared recv stream=0 peer=1 channel=2 pc=00:" \
    "$SQVM" run "$tmp/stream_strict_channels_opposite.slexe" \
    --max-steps 1000000

compile "$tmp/stream_strict_send_channels.slexe" \
    "$ROOT/tests/cases/stream_strict_send_channels.c"
"$SQVM" wrap-streamed "$tmp/stream_strict_send_channels.slexe" \
    -o "$tmp/stream_strict_send_channels_undeclared.slexe" \
    --streams 2 --context 0 --strict-channels
check_fail streamed-strict-channels-undeclared-send 1 \
    "strict channels: undeclared send stream=1 peer=0 channel=2 pc=00:" \
    "$SQVM" run "$tmp/stream_strict_send_channels_undeclared.slexe" \
    --max-steps 1000000

"$SQVM" wrap-streamed "$tmp/stream_strict_channels.slexe" \
    -o "$tmp/stream_strict_channels_legacy.slexe" \
    --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_strict_channels_legacy.slexe" \
    --max-steps 1000000 \
    >"$tmp/stream_strict_channels_legacy.out" \
    2>"$tmp/stream_strict_channels_legacy.err"
stream_strict_channels_legacy_rc=$?
set -e
if [ "$stream_strict_channels_legacy_rc" -ne 42 ] ||
   [ -s "$tmp/stream_strict_channels_legacy.out" ] ||
   [ -s "$tmp/stream_strict_channels_legacy.err" ]; then
    echo "FAIL streamed-strict-channels-legacy: expected exit 42" >&2
    cat "$tmp/stream_strict_channels_legacy.out" >&2
    cat "$tmp/stream_strict_channels_legacy.err" >&2
    exit 1
fi
echo "ok   streamed-strict-channels-legacy"

check_fail streamed-strict-channels-duplicate 1 \
    "duplicate wrapped queue" \
    "$SQVM" wrap-streamed "$tmp/return42.slexe" \
    -o "$tmp/stream_strict_channels_duplicate.slexe" \
    --streams 2 --context 0 --strict-channels \
    --queue 1:0:1:2 --queue 1:0:2:2

check_fail shared-second-requires-first 1 "second shared wrapping requires --shared" \
    "$SQVM" wrap-streamed "$tmp/return42.slexe" \
    -o "$tmp/shared2_without_shared.slexe" \
    --streams 2 --context 0 --shared2 4096
check_fail shared-second-alignment 1 "positive multiple of 4" \
    "$SQVM" wrap-streamed "$tmp/return42.slexe" \
    -o "$tmp/shared2_unaligned.slexe" \
    --streams 2 --context 0 --shared 4096 --shared2 4097
set +e
"$SQVM" run "$tmp/return42.slexe" --stats >"$tmp/stats.out" 2>"$tmp/stats.err"
stats_rc=$?
set -e
if [ "$stats_rc" -ne 42 ] || ! grep -E -q '^steps=[0-9]+$' "$tmp/stats.err"; then
    echo "FAIL stats" >&2
    cat "$tmp/stats.err" >&2
    exit 1
fi
echo "ok   stats"
check_rc loop 10 "$ROOT/tests/cases/loop.c"
check_rc function 42 "$ROOT/tests/cases/function.c"
check_rc pointer 42 "$ROOT/tests/cases/pointer.c"
check_rc arithmetic 52 "$ROOT/tests/cases/arithmetic.c"
check_rc helper_override 13 "$ROOT/tests/cases/helper_override.c"
check_rc helper_override_shr 42 "$ROOT/tests/cases/helper_override_shr.c"
check_fail helper-override-compare 1 "helper '__sq_eq' cannot be overridden" \
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    "$ROOT/tests/cases/helper_override_compare_unsupported.c" \
    -o "$tmp/helper_override_compare.slexe"
check_fail helper-direct-compare 1 "internal calling convention" \
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    "$ROOT/tests/cases/helper_direct_compare_unsupported.c" \
    -o "$tmp/helper_direct_compare.slexe"
check_fail helper-direct-narrow 1 "internal calling convention" \
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    "$ROOT/tests/cases/helper_direct_narrow_unsupported.c" \
    -o "$tmp/helper_direct_narrow.slexe"
check_rc comparison_dynamic 14 "$ROOT/tests/cases/comparison_dynamic.c"
check_fail long-long-unsupported 1 "64-bit integer operations" \
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    -c "$ROOT/tests/cases/long_long_unsupported.c" -o "$tmp/long_long.o"
check_fail long-long-compare-unsupported 1 "64-bit integer comparisons" \
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    -c "$ROOT/tests/cases/long_long_compare_unsupported.c" \
    -o "$tmp/long_long_compare.o"
check_rc comparison_boundary 42 "$ROOT/tests/cases/comparison_boundary.c"
check_rc comparison_materialize 42 "$ROOT/tests/cases/comparison_materialize.c"
check_rc unsigned_compare 15 "$ROOT/tests/cases/unsigned_compare.c"
check_rc unsigned_division_boundary 42 "$ROOT/tests/cases/unsigned_division_boundary.c"
check_output_runtime codeopt "okay
okay
okay: 42 1" "$ROOT/vendor/tinycc/tests/tests2/88_codeopt.c"
"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/examples/bitnet/ternary_dot.c" -o "$tmp/bitnet_ternary.slexe"
set +e
"$SQVM" run "$tmp/bitnet_ternary.slexe" --stats \
    >"$tmp/bitnet_ternary.out" 2>"$tmp/bitnet_ternary.err"
bitnet_ternary_rc=$?
set -e
if [ "$bitnet_ternary_rc" -ne 42 ] ||
   [ "$(cat "$tmp/bitnet_ternary.out")" != \
       "bitnet ternary dot: -21 0 -8 9" ] ||
   ! grep -E -q '^steps=[0-9]+$' "$tmp/bitnet_ternary.err"; then
    echo "FAIL bitnet-ternary-dot" >&2
    cat "$tmp/bitnet_ternary.out" >&2
    cat "$tmp/bitnet_ternary.err" >&2
    exit 1
fi
"$SQVM" wrap-streamed "$tmp/bitnet_ternary.slexe" \
    -o "$tmp/bitnet_ternary_streamed.slexe" --context 0
set +e
"$SQVM" run "$tmp/bitnet_ternary_streamed.slexe" --stats \
    >"$tmp/bitnet_ternary_streamed.out" \
    2>"$tmp/bitnet_ternary_streamed.err"
bitnet_ternary_streamed_rc=$?
set -e
if [ "$bitnet_ternary_streamed_rc" -ne 42 ] ||
   ! diff -u "$tmp/bitnet_ternary.out" \
       "$tmp/bitnet_ternary_streamed.out" >/dev/null; then
    echo "FAIL bitnet-ternary-dot-streamed" >&2
    cat "$tmp/bitnet_ternary_streamed.out" >&2
    cat "$tmp/bitnet_ternary_streamed.err" >&2
    exit 1
fi
echo "ok   bitnet-ternary-dot"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/examples/bitnet/ternary_rows_mimd.c" \
    -o "$tmp/bitnet_rows_mimd.slexe"
"$SQVM" wrap-streamed "$tmp/bitnet_rows_mimd.slexe" \
    -o "$tmp/bitnet_rows_mimd.sl3" \
    --streams 4 --context 0 --strict-channels \
    --queue 1:0:1:0 --queue 2:0:1:0 --queue 3:0:1:0
set +e
"$SQVM" run "$tmp/bitnet_rows_mimd.sl3" --stats \
    >"$tmp/bitnet_rows_mimd.out" 2>"$tmp/bitnet_rows_mimd.err"
bitnet_rows_mimd_rc=$?
set -e
if [ "$bitnet_rows_mimd_rc" -ne 42 ] ||
   [ "$(cat "$tmp/bitnet_rows_mimd.out")" != \
       "bitnet mimd rows: -21 0 -8 9" ] ||
   ! grep -F -q "stream=3 stream-steps=" \
       "$tmp/bitnet_rows_mimd.err"; then
    echo "FAIL bitnet-ternary-rows-mimd" >&2
    cat "$tmp/bitnet_rows_mimd.out" >&2
    cat "$tmp/bitnet_rows_mimd.err" >&2
    exit 1
fi
echo "ok   bitnet-ternary-rows-mimd"
set +e
"$SQVM" run "$tmp/bitnet_rows_mimd.sl3" --profile-json \
    >"$tmp/bitnet_rows_profile.out" 2>"$tmp/bitnet_rows_profile.err"
bitnet_rows_profile_rc=$?
set -e
if [ "$bitnet_rows_profile_rc" -ne 42 ] ||
   [ "$(cat "$tmp/bitnet_rows_profile.out")" != \
       "bitnet mimd rows: -21 0 -8 9" ]; then
    echo "FAIL profile-json-mimd" >&2
    cat "$tmp/bitnet_rows_profile.err" >&2
    exit 1
fi
"$PYTHON" "$ROOT/tests/check_profile_json.py" \
    "$tmp/bitnet_rows_profile.err" --model 3 --lanes 4 \
    --instructions 1051910
echo "ok   profile-json-mimd"
check_rc signed_arithmetic 42 "$ROOT/tests/cases/signed_arithmetic.c"
check_rc signed_division_boundary 42 "$ROOT/tests/cases/signed_division_boundary.c"
check_rc bitwise 180 "$ROOT/tests/cases/bitwise.c"
check_rc bitwise_sign 170 "$ROOT/tests/cases/bitwise_sign.c"
check_rc bitwise_dynamic 254 "$ROOT/tests/cases/bitwise_dynamic.c"
check_rc bitwise_dynamic_ops 7 "$ROOT/tests/cases/bitwise_dynamic_ops.c"
check_rc bitwise_dynamic_pair 64 "$ROOT/tests/cases/bitwise_dynamic_pair.c"
check_rc bitwise_dynamic_sum 254 "$ROOT/tests/cases/bitwise_dynamic_sum.c"
check_rc bitwise_high 42 "$ROOT/tests/cases/bitwise_high.c"
check_rc shift_left 192 "$ROOT/tests/cases/shift_left.c"
check_rc shift_right 86 "$ROOT/tests/cases/shift_right.c"
check_rc shift_arithmetic 29 "$ROOT/tests/cases/shift_arithmetic.c"
check_rc shift_dynamic 42 "$ROOT/tests/cases/shift_dynamic.c"
check_rc function_pointer 42 "$ROOT/tests/cases/function_pointer.c"
check_rc recursion 120 "$ROOT/tests/cases/recursion.c"
check_rc recursion_fib 55 "$ROOT/tests/cases/recursion_fib.c"
check_rc signed_char 42 "$ROOT/tests/cases/signed_char.c"
check_rc short_memory 172 "$ROOT/tests/cases/short_memory.c"
check_rc byte_alias 102 "$ROOT/tests/cases/byte_alias.c"
check_rc bool_memory 42 "$ROOT/tests/cases/bool_memory.c"
check_rc narrow_endian 42 "$ROOT/tests/cases/narrow_endian.c"
check_rc narrow_unaligned 42 "$ROOT/tests/cases/narrow_unaligned.c"
check_rc narrow_signed 42 "$ROOT/tests/cases/narrow_signed.c"
check_rc bool_store 42 "$ROOT/tests/cases/bool_store.c"
check_rc narrow_call_args 42 "$ROOT/tests/cases/narrow_call_args.c"
check_rc call_oldstyle_narrow 42 "$ROOT/tests/cases/call_oldstyle_narrow.c"
check_rc call_vararg_narrow 42 "$ROOT/tests/cases/call_vararg_narrow.c"
check_rc bitfield 22 "$ROOT/tests/cases/bitfield.c"
check_rc switch 42 "$ROOT/tests/cases/switch.c"
check_rc switch_continue 3 "$ROOT/tests/cases/switch_continue.c"
check_rc control_flow 42 "$ROOT/tests/cases/control_flow.c"
check_rc logical_short_circuit 42 "$ROOT/tests/cases/logical_short_circuit.c"
check_rc static_state 30 "$ROOT/tests/cases/static_state.c"
check_output io "55" "$ROOT/tests/cases/io.c"
check_output char_array "AB" "$ROOT/tests/cases/char_array.c"
check_output string "Hi" "$ROOT/tests/cases/string.c"
compile "$tmp/input_echo.slexe" "$ROOT/tests/cases/input_echo.c"
printf 'OISC\n' | "$SQVM" run "$tmp/input_echo.slexe" >"$tmp/input_echo.out"
input_echo=$(cat "$tmp/input_echo.out")
if [ "$input_echo" != "OISC" ]; then
    echo "FAIL input-echo: unexpected output '$input_echo'" >&2
    exit 1
fi
echo "ok   input-echo"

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

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    -c "$ROOT/tests/cases/object_lib.c" -o "$tmp/object_lib.o"
compile "$tmp/object_link.slexe" \
    "$ROOT/tests/cases/object_main.c" \
    "$tmp/object_lib.o"
set +e
"$SQVM" run "$tmp/object_link.slexe"
object_rc=$?
set -e
if [ "$object_rc" -ne 55 ]; then
    echo "FAIL object-link: expected exit 55, got $object_rc" >&2
    exit 1
fi
echo "ok   object-link"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    -c "$ROOT/tests/cases/object_wrap.c" -o "$tmp/object_wrap.o"
compile "$tmp/object_multi.slexe" \
    "$ROOT/tests/cases/object_main_multi.c" \
    "$tmp/object_wrap.o" \
    "$tmp/object_lib.o"
set +e
"$SQVM" run "$tmp/object_multi.slexe"
object_multi_rc=$?
set -e
if [ "$object_multi_rc" -ne 30 ]; then
    echo "FAIL object-multi: expected exit 30, got $object_multi_rc" >&2
    exit 1
fi
echo "ok   object-multi"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    -c "$ROOT/tests/cases/object_data_def.c" -o "$tmp/object_data_def.o"
"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    -c "$ROOT/tests/cases/object_data_use.c" -o "$tmp/object_data_use.o"
"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -nostdlib \
    -c "$ROOT/tests/cases/object_data_main.c" -o "$tmp/object_data_main.o"
compile "$tmp/object_data_a.slexe" \
    "$tmp/object_data_main.o" \
    "$tmp/object_data_use.o" \
    "$tmp/object_data_def.o"
compile "$tmp/object_data_b.slexe" \
    "$tmp/object_data_main.o" \
    "$tmp/object_data_def.o" \
    "$tmp/object_data_use.o"
for object_data_image in "$tmp/object_data_a.slexe" "$tmp/object_data_b.slexe"; do
    set +e
    "$SQVM" run "$object_data_image"
    object_data_rc=$?
    set -e
    if [ "$object_data_rc" -ne 30 ]; then
        echo "FAIL object-data-reloc: expected exit 30, got $object_data_rc" >&2
        exit 1
    fi
done
echo "ok   object-data-reloc"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/runtime.c" -o "$tmp/runtime.slexe"
"$SQVM" run "$tmp/runtime.slexe" >"$tmp/runtime.out"
runtime=$(cat "$tmp/runtime.out")
if [ "$runtime" != "runtime
42" ]; then
    echo "FAIL runtime: unexpected output '$runtime'" >&2
    exit 1
fi
echo "ok   runtime"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/struct_return.c" -o "$tmp/struct_return.slexe"
set +e
"$SQVM" run "$tmp/struct_return.slexe"
struct_return_rc=$?
set -e
if [ "$struct_return_rc" -ne 42 ]; then
    echo "FAIL struct-return: expected exit 42, got $struct_return_rc" >&2
    exit 1
fi
echo "ok   struct-return"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/struct_param.c" -o "$tmp/struct_param.slexe"
set +e
"$SQVM" run "$tmp/struct_param.slexe"
struct_param_rc=$?
set -e
if [ "$struct_param_rc" -ne 45 ]; then
    echo "FAIL struct-param: expected exit 45, got $struct_param_rc" >&2
    exit 1
fi
echo "ok   struct-param"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/struct_param_small.c" -o "$tmp/struct_param_small.slexe"
set +e
"$SQVM" run "$tmp/struct_param_small.slexe"
struct_param_small_rc=$?
set -e
if [ "$struct_param_small_rc" -ne 41 ]; then
    echo "FAIL struct-param-small: expected exit 41, got $struct_param_small_rc" >&2
    exit 1
fi
echo "ok   struct-param-small"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/printf.c" -o "$tmp/printf.slexe"
"$SQVM" run "$tmp/printf.slexe" >"$tmp/printf.out"
printf_out=$(cat "$tmp/printf.out")
if [ "$printf_out" != "n=-42 u=42 x=0000002a c=A s=hi %" ]; then
    echo "FAIL printf: unexpected output '$printf_out'" >&2
    exit 1
fi
echo "ok   printf"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/runtime_heap.c" -o "$tmp/runtime_heap.slexe"
set +e
"$SQVM" run "$tmp/runtime_heap.slexe"
runtime_heap_rc=$?
set -e
if [ "$runtime_heap_rc" -ne 42 ]; then
    echo "FAIL runtime-heap: expected exit 42, got $runtime_heap_rc" >&2
    exit 1
fi
echo "ok   runtime-heap"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/sort_heap.c" -o "$tmp/sort_heap.slexe"
set +e
"$SQVM" run "$tmp/sort_heap.slexe"
sort_heap_rc=$?
set -e
if [ "$sort_heap_rc" -ne 141 ]; then
    echo "FAIL sort-heap: expected exit 141, got $sort_heap_rc" >&2
    exit 1
fi
echo "ok   sort-heap"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/qsort.c" -o "$tmp/qsort.slexe"
set +e
"$SQVM" run "$tmp/qsort.slexe"
qsort_rc=$?
set -e
if [ "$qsort_rc" -ne 141 ]; then
    echo "FAIL qsort: expected exit 141, got $qsort_rc" >&2
    exit 1
fi
echo "ok   qsort"

compile "$tmp/args.slexe" "$ROOT/tests/cases/args.c"
set +e
"$SQVM" run "$tmp/args.slexe" a b
args_rc=$?
set -e
if [ "$args_rc" -ne 42 ]; then
    echo "FAIL args: expected exit 42, got $args_rc" >&2
    exit 1
fi
echo "ok   args"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/argv_sum.c" -o "$tmp/argv_sum.slexe"
set +e
"$SQVM" run "$tmp/argv_sum.slexe" 20 22
argv_sum_rc=$?
set -e
if [ "$argv_sum_rc" -ne 42 ]; then
    echo "FAIL argv-sum: expected exit 42, got $argv_sum_rc" >&2
    exit 1
fi
echo "ok   argv-sum"
"$SQVM" wrap-streamed "$tmp/argv_sum.slexe" \
    -o "$tmp/argv_sum_streamed.slexe"
set +e
"$SQVM" run "$tmp/argv_sum_streamed.slexe" 20 22
argv_sum_streamed_rc=$?
set -e
if [ "$argv_sum_streamed_rc" -ne 42 ]; then
    echo "FAIL streamed-argv: expected exit 42, got $argv_sum_streamed_rc" >&2
    exit 1
fi
echo "ok   streamed-argv"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/apps/forth/oisc-forth.c" -o "$tmp/oisc-forth.slexe"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 200000000 \
    <"$ROOT/tests/forth/smoke.fs" >"$tmp/forth-smoke.out"
if ! diff -u "$ROOT/tests/forth/smoke.expect" "$tmp/forth-smoke.out" >/dev/null; then
    echo "FAIL forth-smoke" >&2
    diff -u "$ROOT/tests/forth/smoke.expect" "$tmp/forth-smoke.out" >&2 || true
    exit 1
fi
echo "ok   forth-smoke"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 200000000 \
    <"$ROOT/tests/forth/advanced.fs" >"$tmp/forth-advanced.out"
if ! diff -u "$ROOT/tests/forth/advanced.expect" "$tmp/forth-advanced.out" >/dev/null; then
    echo "FAIL forth-advanced" >&2
    diff -u "$ROOT/tests/forth/advanced.expect" "$tmp/forth-advanced.out" >&2 || true
    exit 1
fi
echo "ok   forth-advanced"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 200000000 \
    <"$ROOT/tests/forth/threaded.fs" >"$tmp/forth-threaded.out"
if ! diff -u "$ROOT/tests/forth/threaded.expect" "$tmp/forth-threaded.out" >/dev/null; then
    echo "FAIL forth-threaded" >&2
    diff -u "$ROOT/tests/forth/threaded.expect" "$tmp/forth-threaded.out" >&2 || true
    exit 1
fi
echo "ok   forth-threaded"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 200000000 \
    <"$ROOT/tests/forth/expression.fs" >"$tmp/forth-expression.out"
if ! diff -u "$ROOT/tests/forth/expression.expect" "$tmp/forth-expression.out" >/dev/null; then
    echo "FAIL forth-expression" >&2
    diff -u "$ROOT/tests/forth/expression.expect" "$tmp/forth-expression.out" >&2 || true
    exit 1
fi
echo "ok   forth-expression"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 200000000 \
    <"$ROOT/tests/forth/selfhost.fs" >"$tmp/forth-selfhost.out"
if ! diff -u "$ROOT/tests/forth/selfhost.expect" "$tmp/forth-selfhost.out" >/dev/null; then
    echo "FAIL forth-selfhost" >&2
    diff -u "$ROOT/tests/forth/selfhost.expect" "$tmp/forth-selfhost.out" >&2 || true
    exit 1
fi
echo "ok   forth-selfhost"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 1000000000 \
    <"$ROOT/tests/forth/selfhost_control.fs" >"$tmp/forth-selfhost-control.out"
if ! diff -u "$ROOT/tests/forth/selfhost_control.expect" "$tmp/forth-selfhost-control.out" >/dev/null; then
    echo "FAIL forth-selfhost-control" >&2
    diff -u "$ROOT/tests/forth/selfhost_control.expect" "$tmp/forth-selfhost-control.out" >&2 || true
    exit 1
fi
echo "ok   forth-selfhost-control"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 1000000000 \
    <"$ROOT/tests/forth/selfhost_loop.fs" >"$tmp/forth-selfhost-loop.out"
if ! diff -u "$ROOT/tests/forth/selfhost_loop.expect" "$tmp/forth-selfhost-loop.out" >/dev/null; then
    echo "FAIL forth-selfhost-loop" >&2
    diff -u "$ROOT/tests/forth/selfhost_loop.expect" "$tmp/forth-selfhost-loop.out" >&2 || true
    exit 1
fi
echo "ok   forth-selfhost-loop"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 100000000 \
    <"$ROOT/tests/forth/exec_xt.fs" >"$tmp/forth-exec-xt.out"
if ! diff -u "$ROOT/tests/forth/exec_xt.expect" "$tmp/forth-exec-xt.out" >/dev/null; then
    echo "FAIL forth-exec-xt" >&2
    diff -u "$ROOT/tests/forth/exec_xt.expect" "$tmp/forth-exec-xt.out" >&2 || true
    exit 1
fi
echo "ok   forth-exec-xt"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 500000000 \
    <"$ROOT/tests/forth/threaded_compile.fs" >"$tmp/forth-threaded-compile.out"
if ! diff -u "$ROOT/tests/forth/threaded_compile.expect" "$tmp/forth-threaded-compile.out" >/dev/null; then
    echo "FAIL forth-threaded-compile" >&2
    diff -u "$ROOT/tests/forth/threaded_compile.expect" "$tmp/forth-threaded-compile.out" >&2 || true
    exit 1
fi
echo "ok   forth-threaded-compile"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 200000000 \
    <"$ROOT/tests/forth/dynamic_word.fs" >"$tmp/forth-dynamic-word.out"
if ! diff -u "$ROOT/tests/forth/dynamic_word.expect" "$tmp/forth-dynamic-word.out" >/dev/null; then
    echo "FAIL forth-dynamic-word" >&2
    diff -u "$ROOT/tests/forth/dynamic_word.expect" "$tmp/forth-dynamic-word.out" >&2 || true
    exit 1
fi
echo "ok   forth-dynamic-word"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 200000000 \
    <"$ROOT/tests/forth/selfhost_compile_word.fs" >"$tmp/forth-selfhost-compile-word.out"
if ! diff -u "$ROOT/tests/forth/selfhost_compile_word.expect" \
    "$tmp/forth-selfhost-compile-word.out" >/dev/null; then
    echo "FAIL forth-selfhost-compile-word" >&2
    diff -u "$ROOT/tests/forth/selfhost_compile_word.expect" \
        "$tmp/forth-selfhost-compile-word.out" >&2 || true
    exit 1
fi
echo "ok   forth-selfhost-compile-word"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 500000000 \
    <"$ROOT/tests/forth/text_compile.fs" >"$tmp/forth-text-compile.out"
if ! diff -u "$ROOT/tests/forth/text_compile.expect" \
    "$tmp/forth-text-compile.out" >/dev/null; then
    echo "FAIL forth-text-compile" >&2
    diff -u "$ROOT/tests/forth/text_compile.expect" \
        "$tmp/forth-text-compile.out" >&2 || true
    exit 1
fi
echo "ok   forth-text-compile"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 5500000000 \
    <"$ROOT/tests/forth/text_key_compile.fs" >"$tmp/forth-text-key-compile.out"
if ! diff -u "$ROOT/tests/forth/text_key_compile.expect" \
    "$tmp/forth-text-key-compile.out" >/dev/null; then
    echo "FAIL forth-text-key-compile" >&2
    diff -u "$ROOT/tests/forth/text_key_compile.expect" \
        "$tmp/forth-text-key-compile.out" >&2 || true
    exit 1
fi
echo "ok   forth-text-key-compile"
make_key_error() {
    key_name="$1"
    key_source="$2"
    {
        awk '/^\\ END KEY COMPILER$/ { print; exit } { print }' \
            "$ROOT/tests/forth/text_key_compile.fs"
        printf '107 make-target constant t\nt compile-key-stream\n'
        printf '%s\n' "$key_source"
        printf 'bye\n'
    } >"$tmp/$key_name.fs"
}
make_key_error forth-key-token-overflow \
    '40 abcdefghijklmnop 2 + ;'
check_fail forth-key-token-overflow 1 "forth: error" \
    "$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 4000000000 \
    <"$tmp/forth-key-token-overflow.fs"
make_key_error forth-key-unknown-token '40 bogus 2 + ;'
check_fail forth-key-unknown-token 1 "forth: error" \
    "$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 4000000000 \
    <"$tmp/forth-key-unknown-token.fs"
make_key_error forth-key-unclosed '1 if 2 ;'
check_fail forth-key-unclosed 1 "forth: error" \
    "$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 4000000000 \
    <"$tmp/forth-key-unclosed.fs"
make_key_error forth-key-orphan-else 'else ;'
check_fail forth-key-orphan-else 1 "forth: error" \
    "$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 4000000000 \
    <"$tmp/forth-key-orphan-else.fs"
make_key_error forth-key-orphan-repeat 'repeat ;'
check_fail forth-key-orphan-repeat 1 "forth: error" \
    "$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 4000000000 \
    <"$tmp/forth-key-orphan-repeat.fs"
key_nested=''
key_i=0
while [ "$key_i" -lt 17 ]; do
    key_nested="$key_nested if"
    key_i=$((key_i + 1))
done
make_key_error forth-key-control-overflow "$key_nested ;"
check_fail forth-key-control-overflow 1 "forth: error" \
    "$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 4000000000 \
    <"$tmp/forth-key-control-overflow.fs"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 2000000000 \
    <"$ROOT/tests/forth/text_control_compile.fs" \
    >"$tmp/forth-text-control-compile.out"
if ! diff -u "$ROOT/tests/forth/text_control_compile.expect" \
    "$tmp/forth-text-control-compile.out" >/dev/null; then
    echo "FAIL forth-text-control-compile" >&2
    diff -u "$ROOT/tests/forth/text_control_compile.expect" \
        "$tmp/forth-text-control-compile.out" >&2 || true
    exit 1
fi
echo "ok   forth-text-control-compile"
"$SQVM" run "$tmp/oisc-forth.slexe" --max-steps 2500000000 \
    <"$ROOT/tests/forth/text_loop_compile.fs" \
    >"$tmp/forth-text-loop-compile.out"
if ! diff -u "$ROOT/tests/forth/text_loop_compile.expect" \
    "$tmp/forth-text-loop-compile.out" >/dev/null; then
    echo "FAIL forth-text-loop-compile" >&2
    diff -u "$ROOT/tests/forth/text_loop_compile.expect" \
        "$tmp/forth-text-loop-compile.out" >&2 || true
    exit 1
fi
echo "ok   forth-text-loop-compile"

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

"$SQVM" disasm "$tmp/banked.slexe" >"$tmp/banked.dis"
if ! grep -q '^01:000000: subleq' "$tmp/banked.dis"; then
    echo "FAIL banked-disasm: expected code-bank-1 instructions" >&2
    exit 1
fi
echo "ok   banked-disasm"

for banked_case in cross bounds short; do
    "$SQVM" asm "$ROOT/tests/samples/banked_$banked_case.sq" \
        -o "$tmp/banked_$banked_case.slexe"
    set +e
    "$SQVM" run "$tmp/banked_$banked_case.slexe" \
        >"$tmp/banked_$banked_case.out"
    banked_rc=$?
    set -e
    if [ "$banked_rc" -ne 7 ] && [ "$banked_case" = cross ]; then
        echo "FAIL banked-$banked_case: expected exit 7, got $banked_rc" >&2
        exit 1
    fi
    if [ "$banked_rc" -ne 42 ] && [ "$banked_case" != cross ]; then
        echo "FAIL banked-$banked_case: expected exit 42, got $banked_rc" >&2
        exit 1
    fi
    echo "ok   banked-$banked_case"
done

"$SQVM" asm "$ROOT/tests/samples/simd_exit.sq" \
    -o "$tmp/simd_exit.slexe"
"$SQVM" disasm "$tmp/simd_exit.slexe" >"$tmp/simd_exit.dis"
if ! grep -F -q "simd lanes=4 code=64 data=32" \
       "$tmp/simd_exit.dis"; then
    echo "FAIL simd-exit-disasm" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/simd_exit.slexe" --stats \
    >"$tmp/simd_exit.out" 2>"$tmp/simd_exit.err"
simd_exit_rc=$?
set -e
if [ "$simd_exit_rc" -ne 42 ] ||
   ! grep -F -q "steps=1" "$tmp/simd_exit.err" ||
   ! grep -F -q "lanes=4" "$tmp/simd_exit.err" ||
   ! grep -F -q "simd-step-lanes=4" "$tmp/simd_exit.err"; then
    echo "FAIL simd-exit" >&2
    cat "$tmp/simd_exit.err" >&2
    exit 1
fi
echo "ok   simd-exit"

"$SQVM" asm "$ROOT/tests/samples/simd_halt.sq" \
    -o "$tmp/simd_halt.slexe"
set +e
"$SQVM" run "$tmp/simd_halt.slexe" --stats \
    >"$tmp/simd_halt.out" 2>"$tmp/simd_halt.err"
simd_halt_rc=$?
set -e
if [ "$simd_halt_rc" -ne 0 ] ||
   ! grep -F -q "steps=2" "$tmp/simd_halt.err"; then
    echo "FAIL simd-halt" >&2
    cat "$tmp/simd_halt.err" >&2
    exit 1
fi
echo "ok   simd-halt"

"$SQVM" asm "$ROOT/tests/samples/simd_echo.sq" \
    -o "$tmp/simd_echo.slexe"
printf 'A' | "$SQVM" run "$tmp/simd_echo.slexe" >"$tmp/simd_echo.out"
if [ "$(cat "$tmp/simd_echo.out")" != "AAAA" ]; then
    echo "FAIL simd-echo" >&2
    cat "$tmp/simd_echo.out" >&2
    exit 1
fi
echo "ok   simd-echo"

"$SQVM" asm "$ROOT/tests/samples/simd_bitnet_dot.sq" \
    -o "$tmp/simd_bitnet_dot.slexe"
set +e
"$SQVM" run "$tmp/simd_bitnet_dot.slexe" --stats \
    >"$tmp/simd_bitnet_dot.out" 2>"$tmp/simd_bitnet_dot.err"
simd_bitnet_dot_rc=$?
set -e
if [ "$simd_bitnet_dot_rc" -ne 42 ] ||
   [ "$(cat "$tmp/simd_bitnet_dot.out")" != "-21 0 -8 9" ] ||
   ! grep -F -q "steps=10" "$tmp/simd_bitnet_dot.err" ||
   ! grep -F -q "simd-step-lanes=40" \
       "$tmp/simd_bitnet_dot.err"; then
    echo "FAIL simd-bitnet-dot" >&2
    cat "$tmp/simd_bitnet_dot.out" >&2
    cat "$tmp/simd_bitnet_dot.err" >&2
    exit 1
fi
echo "ok   simd-bitnet-dot"

set +e
"$SQVM" run "$tmp/simd_bitnet_dot.slexe" --profile-json \
    >"$tmp/simd_bitnet_profile.out" 2>"$tmp/simd_bitnet_profile.err"
simd_bitnet_profile_rc=$?
set -e
if [ "$simd_bitnet_profile_rc" -ne 42 ] ||
   [ "$(cat "$tmp/simd_bitnet_profile.out")" != "-21 0 -8 9" ]; then
    echo "FAIL profile-json-simd" >&2
    cat "$tmp/simd_bitnet_profile.err" >&2
    exit 1
fi
"$PYTHON" "$ROOT/tests/check_profile_json.py" \
    "$tmp/simd_bitnet_profile.err" --model 4 --instructions 10 --lanes 4
echo "ok   profile-json-simd"

"$SQVM" asm "$ROOT/tests/samples/simd_bitnet_runtime_decode.sq" \
    -o "$tmp/simd_bitnet_runtime_decode.slexe"
set +e
"$SQVM" run "$tmp/simd_bitnet_runtime_decode.slexe" --stats \
    >"$tmp/simd_bitnet_runtime_decode.out" \
    2>"$tmp/simd_bitnet_runtime_decode.err"
simd_bitnet_runtime_decode_rc=$?
set -e
if [ "$simd_bitnet_runtime_decode_rc" -ne 42 ] ||
   [ "$(cat "$tmp/simd_bitnet_runtime_decode.out")" != "-21 0 -8 9" ] ||
   ! grep -F -q "steps=34" "$tmp/simd_bitnet_runtime_decode.err" ||
   ! grep -F -q "simd-active-lane-ops=21" \
       "$tmp/simd_bitnet_runtime_decode.err"; then
    echo "FAIL simd-bitnet-runtime-decode" >&2
    cat "$tmp/simd_bitnet_runtime_decode.out" >&2
    cat "$tmp/simd_bitnet_runtime_decode.err" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/simd_bitnet_runtime_decode.slexe" --profile-json \
    >"$tmp/simd_bitnet_runtime_decode_profile.out" \
    2>"$tmp/simd_bitnet_runtime_decode_profile.err"
simd_bitnet_runtime_decode_profile_rc=$?
set -e
if [ "$simd_bitnet_runtime_decode_profile_rc" -ne 42 ] ||
   [ "$(cat "$tmp/simd_bitnet_runtime_decode_profile.out")" != \
       "-21 0 -8 9" ]; then
    echo "FAIL profile-json-bitnet-runtime-decode" >&2
    cat "$tmp/simd_bitnet_runtime_decode_profile.err" >&2
    exit 1
fi
"$PYTHON" "$ROOT/tests/check_profile_json.py" \
    "$tmp/simd_bitnet_runtime_decode_profile.err" \
    --model 4 --lanes 4 --instructions 34
echo "ok   simd-bitnet-runtime-decode"

"$SQVM" asm "$ROOT/tests/samples/simd_mask.sq" \
    -o "$tmp/simd_mask.slexe"
set +e
"$SQVM" run "$tmp/simd_mask.slexe" --stats \
    >"$tmp/simd_mask.out" 2>"$tmp/simd_mask.err"
simd_mask_rc=$?
set -e
if [ "$simd_mask_rc" -ne 42 ] ||
   [ "$(cat "$tmp/simd_mask.out")" != "1 0 1 0" ] ||
   ! grep -F -q "simd-active-lane-ops=2" \
       "$tmp/simd_mask.err"; then
    echo "FAIL simd-mask" >&2
    cat "$tmp/simd_mask.out" >&2
    cat "$tmp/simd_mask.err" >&2
    exit 1
fi
echo "ok   simd-mask"

"$SQVM" asm "$ROOT/tests/samples/simd_no_active.sq" \
    -o "$tmp/simd_no_active.slexe"
set +e
"$SQVM" run "$tmp/simd_no_active.slexe" \
    >"$tmp/simd_no_active.out" 2>"$tmp/simd_no_active.err"
simd_no_active_rc=$?
set -e
if [ "$simd_no_active_rc" -ne 42 ] ||
   [ "$(cat "$tmp/simd_no_active.out")" != "0 0 0 0" ]; then
    echo "FAIL simd-no-active" >&2
    cat "$tmp/simd_no_active.out" >&2
    cat "$tmp/simd_no_active.err" >&2
    exit 1
fi
echo "ok   simd-no-active"

"$SQVM" asm "$ROOT/tests/samples/simd_divergent.sq" \
    -o "$tmp/simd_divergent.slexe"
check_fail simd-divergent 1 "divergent branch across 4 lanes" \
    "$SQVM" run "$tmp/simd_divergent.slexe"
check_fail simd-bad-values 1 "needs one value per lane" \
    "$SQVM" asm "$ROOT/tests/samples/simd_bad_values.sq" \
    -o "$tmp/simd_bad_values.slexe"

for streamed_case in basic selfmod; do
    "$SQVM" asm "$ROOT/tests/samples/streamed_$streamed_case.sq" \
        -o "$tmp/streamed_$streamed_case.slexe"
    set +e
    "$SQVM" run "$tmp/streamed_$streamed_case.slexe" --stats \
        >"$tmp/streamed_$streamed_case.out" \
        2>"$tmp/streamed_$streamed_case.err"
    streamed_rc=$?
    set -e
    if [ "$streamed_rc" -ne 42 ]; then
        echo "FAIL streamed-$streamed_case: expected exit 42, got $streamed_rc" >&2
        cat "$tmp/streamed_$streamed_case.err" >&2
        exit 1
    fi
    if [ "$streamed_case" = basic ] &&
       ! grep -F -q "steps=2" "$tmp/streamed_$streamed_case.err"; then
        echo "FAIL streamed-basic: expected steps=2" >&2
        cat "$tmp/streamed_$streamed_case.err" >&2
        exit 1
    fi
    if [ "$streamed_case" = selfmod ] &&
       ! grep -F -q "steps=3" "$tmp/streamed_$streamed_case.err"; then
        echo "FAIL streamed-selfmod: expected steps=3" >&2
        cat "$tmp/streamed_$streamed_case.err" >&2
        exit 1
    fi
    echo "ok   streamed-$streamed_case"
done

set +e
SQVM_TRACE_WRITES=1 "$SQVM" run "$tmp/streamed_selfmod.slexe" --trace \
    >/dev/null 2>"$tmp/streamed_write_trace.err"
streamed_write_trace_rc=$?
set -e
if [ "$streamed_write_trace_rc" -ne 42 ] ||
   ! grep -F -q "write stream=0" "$tmp/streamed_write_trace.err"; then
    echo "FAIL streamed-write-trace" >&2
    cat "$tmp/streamed_write_trace.err" >&2
    exit 1
fi
echo "ok   streamed-write-trace"

"$SQVM" disasm "$tmp/streamed_basic.slexe" >"$tmp/streamed_basic.dis"
if ! grep -F -q "stream 0 pc=00:000000" "$tmp/streamed_basic.dis" ||
   ! grep -F -q "bank 01 size=64 perms=rwx" "$tmp/streamed_basic.dis"; then
    echo "FAIL streamed-disasm" >&2
    exit 1
fi
echo "ok   streamed-disasm"

"$SQVM" asm "$ROOT/tests/samples/streamed_pc4.sq" \
    -o "$tmp/streamed_pc4.slexe"
set +e
"$SQVM" run "$tmp/streamed_pc4.slexe"
streamed_pc4_rc=$?
set -e
if [ "$streamed_pc4_rc" -ne 0 ]; then
    echo "FAIL streamed-pc4: expected exit 0, got $streamed_pc4_rc" >&2
    exit 1
fi
"$SQVM" disasm "$tmp/streamed_pc4.slexe" >"$tmp/streamed_pc4.dis"
if ! grep -F -q "  00:000004: subleq" "$tmp/streamed_pc4.dis"; then
    echo "FAIL streamed-pc4-disasm" >&2
    exit 1
fi
echo "ok   streamed-pc4"

check_fail streamed-bank254 1 "bad streamed bank number" \
    "$SQVM" asm "$ROOT/tests/samples/streamed_bank254.sq" \
    -o "$tmp/streamed_bank254.slexe"

"$SQVM" asm "$ROOT/tests/samples/unaligned_flat.sq" \
    -o "$tmp/unaligned_flat.slexe"
check_fail streamed-unaligned-flat 1 "must be 4-byte aligned" \
    "$SQVM" wrap-streamed "$tmp/unaligned_flat.slexe" \
    -o "$tmp/unaligned_flat.sl3"

"$SQVM" asm "$ROOT/tests/samples/streamed_permissions.sq" \
    -o "$tmp/streamed_permissions.slexe"
set +e
"$SQVM" run "$tmp/streamed_permissions.slexe"
streamed_permissions_rc=$?
set -e
if [ "$streamed_permissions_rc" -ne 42 ]; then
    echo "FAIL streamed-permissions: expected exit 42, got $streamed_permissions_rc" >&2
    exit 1
fi
echo "ok   streamed-permissions"

"$SQVM" asm "$ROOT/tests/samples/streamed_write_ro.sq" \
    -o "$tmp/streamed_write_ro.slexe"
check_fail streamed-write-ro 1 "read-modify-write denied for bank 1" \
    "$SQVM" run "$tmp/streamed_write_ro.slexe"

"$SQVM" asm "$ROOT/tests/samples/streamed_end_fallthrough.sq" \
    -o "$tmp/streamed_end_fallthrough.slexe"
check_fail streamed-end-fallthrough 1 "sequential instruction fetch out of range" \
    "$SQVM" run "$tmp/streamed_end_fallthrough.slexe"

check_fail streamed-bad-offset 1 "banked offset out of range" \
    "$SQVM" asm "$ROOT/tests/samples/streamed_bad_offset.sq" \
    -o "$tmp/streamed_bad_offset.slexe"
check_fail streamed-overflow-expr 1 "integer overflow in expression" \
    "$SQVM" asm "$ROOT/tests/samples/streamed_overflow_expr.sq" \
    -o "$tmp/streamed_overflow_expr.slexe"
check_fail streamed-bad-local-source 1 "must map every stream" \
    "$SQVM" asm "$ROOT/tests/samples/streamed_bad_local.sq" \
    -o "$tmp/streamed_bad_local.slexe"
check_fail streamed-bad-context-source 1 "requires .local mappings" \
    "$SQVM" asm "$ROOT/tests/samples/streamed_bad_context.sq" \
    -o "$tmp/streamed_bad_context.slexe"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_mailbox.sq" \
    -o "$tmp/streamed_mp_mailbox.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_mailbox.slexe" --stats \
    >"$tmp/streamed_mp_mailbox.out" 2>"$tmp/streamed_mp_mailbox.err"
streamed_mp_mailbox_rc=$?
set -e
if [ "$streamed_mp_mailbox_rc" -ne 42 ] ||
   ! grep -F -q "steps=4" "$tmp/streamed_mp_mailbox.err"; then
    echo "FAIL streamed-mp-mailbox: expected exit 42 and steps=4" >&2
    cat "$tmp/streamed_mp_mailbox.err" >&2
    exit 1
fi
if ! grep -F -q "stream=0 stream-steps=2" "$tmp/streamed_mp_mailbox.err" ||
   ! grep -F -q "stream=1 stream-steps=2" "$tmp/streamed_mp_mailbox.err"; then
    echo "FAIL streamed-mp-mailbox: unexpected per-stream steps" >&2
    exit 1
fi
echo "ok   streamed-mp-mailbox"

"$SQVM" asm "$ROOT/tests/samples/streamed_strict_channels.sq" \
    -o "$tmp/streamed_strict_channels.slexe"
set +e
"$SQVM" run "$tmp/streamed_strict_channels.slexe" --stats \
    >"$tmp/streamed_strict_channels.out" \
    2>"$tmp/streamed_strict_channels.err"
streamed_strict_channels_rc=$?
set -e
if [ "$streamed_strict_channels_rc" -ne 42 ] ||
   ! grep -F -q "steps=4" "$tmp/streamed_strict_channels.err"; then
    echo "FAIL streamed-strict-channels: expected exit 42 and steps=4" >&2
    cat "$tmp/streamed_strict_channels.err" >&2
    exit 1
fi
"$SQVM" disasm "$tmp/streamed_strict_channels.slexe" \
    >"$tmp/streamed_strict_channels.dis"
if ! grep -F -q "strict channels" \
       "$tmp/streamed_strict_channels.dis" ||
   ! grep -F -q "queue 1->0 capacity=1" \
       "$tmp/streamed_strict_channels.dis"; then
    echo "FAIL streamed-strict-channels-disasm" >&2
    exit 1
fi
echo "ok   streamed-strict-channels"

"$SQVM" asm "$ROOT/tests/samples/streamed_strict_undeclared.sq" \
    -o "$tmp/streamed_strict_undeclared.slexe"
check_fail streamed-strict-undeclared 1 \
    "strict channels: undeclared recv stream=0 peer=1 channel=0 pc=00:" \
    "$SQVM" run "$tmp/streamed_strict_undeclared.slexe"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_id.sq" \
    -o "$tmp/streamed_mp_id.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_id.slexe" --stats \
    >"$tmp/streamed_mp_id.out" 2>"$tmp/streamed_mp_id.err"
streamed_mp_id_rc=$?
set -e
if [ "$streamed_mp_id_rc" -ne 42 ] ||
   ! grep -F -q "steps=6" "$tmp/streamed_mp_id.err"; then
    echo "FAIL streamed-mp-id: expected exit 42 and steps=6" >&2
    cat "$tmp/streamed_mp_id.err" >&2
    exit 1
fi
echo "ok   streamed-mp-id"
check_fail streamed-mp-step-limit 1 \
    "stream 0 pc=00:000000: instruction limit reached" \
    "$SQVM" run "$tmp/streamed_mp_mailbox.slexe" --max-steps 1

set +e
"$SQVM" run "$tmp/streamed_mp_mailbox.slexe" --trace \
    >/dev/null 2>"$tmp/streamed_mp_mailbox.trace1"
streamed_trace1_rc=$?
"$SQVM" run "$tmp/streamed_mp_mailbox.slexe" --trace \
    >/dev/null 2>"$tmp/streamed_mp_mailbox.trace2"
streamed_trace2_rc=$?
set -e
if [ "$streamed_trace1_rc" -ne 42 ] ||
   [ "$streamed_trace2_rc" -ne 42 ] ||
   ! diff -u "$tmp/streamed_mp_mailbox.trace1" \
    "$tmp/streamed_mp_mailbox.trace2" >/dev/null; then
    echo "FAIL streamed-mp-determinism: traces differ" >&2
    exit 1
fi
echo "ok   streamed-mp-determinism"

"$SQVM" disasm "$tmp/streamed_mp_mailbox.slexe" \
    >"$tmp/streamed_mp_mailbox.dis"
if ! grep -F -q "stream 1 pc=01:000000" \
    "$tmp/streamed_mp_mailbox.dis"; then
    echo "FAIL streamed-mp-disasm" >&2
    exit 1
fi
echo "ok   streamed-mp-disasm"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_backpressure.sq" \
    -o "$tmp/streamed_mp_backpressure.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_backpressure.slexe" --stats \
    >"$tmp/streamed_mp_backpressure.out" \
    2>"$tmp/streamed_mp_backpressure.err"
streamed_mp_backpressure_rc=$?
set -e
if [ "$streamed_mp_backpressure_rc" -ne 42 ] ||
   ! grep -F -q "steps=8" "$tmp/streamed_mp_backpressure.err"; then
    echo "FAIL streamed-mp-backpressure: expected exit 42 and steps=8" >&2
    cat "$tmp/streamed_mp_backpressure.err" >&2
    exit 1
fi
if ! grep -F -q \
    "stream=1 send-waits=1 recv-waits=0 wakeups=1" \
    "$tmp/streamed_mp_backpressure.err" ||
   ! grep -F -q "ipc-queue-high-water=1" \
       "$tmp/streamed_mp_backpressure.err"; then
    echo "FAIL streamed-mp-backpressure: unexpected wait stats" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/streamed_mp_backpressure.slexe" --trace \
    >/dev/null 2>"$tmp/streamed_mp_backpressure.trace"
streamed_backpressure_trace_rc=$?
set -e
if ! grep -F -q "event=send-wait stream=1" \
       "$tmp/streamed_mp_backpressure.trace" ||
   ! grep -F -q "event=send-wake stream=1" \
       "$tmp/streamed_mp_backpressure.trace" ||
   [ "$streamed_backpressure_trace_rc" -ne 42 ]; then
    echo "FAIL streamed-mp-backpressure: missing wait/wake trace" >&2
    exit 1
fi
echo "ok   streamed-mp-backpressure"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_fifo.sq" \
    -o "$tmp/streamed_mp_fifo.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_fifo.slexe" --stats \
    >"$tmp/streamed_mp_fifo.out" 2>"$tmp/streamed_mp_fifo.err"
streamed_mp_fifo_rc=$?
set -e
if [ "$streamed_mp_fifo_rc" -ne 42 ] ||
   ! grep -F -q "steps=10" "$tmp/streamed_mp_fifo.err"; then
    echo "FAIL streamed-mp-fifo: expected exit 42 and steps=10" >&2
    cat "$tmp/streamed_mp_fifo.err" >&2
    exit 1
fi
if ! grep -F -q "stream=0 stream-steps=6" "$tmp/streamed_mp_fifo.err" ||
   ! grep -F -q "stream=1 stream-steps=4" "$tmp/streamed_mp_fifo.err" ||
   ! grep -F -q "stream=1 send-waits=0 recv-waits=0 wakeups=0" \
       "$tmp/streamed_mp_fifo.err" ||
   ! grep -F -q "ipc-queue-high-water=2" \
       "$tmp/streamed_mp_fifo.err"; then
    echo "FAIL streamed-mp-fifo: unexpected per-stream steps" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/streamed_mp_fifo.slexe" --trace \
    >/dev/null 2>"$tmp/streamed_mp_fifo.trace"
streamed_fifo_trace_rc=$?
set -e
if [ "$streamed_fifo_trace_rc" -ne 42 ] ||
   ! awk '
       /stream=1 pc=01:000000/ { send1 = NR }
       /stream=1 pc=01:00000c/ { send2 = NR }
       /stream=0 pc=00:000018/ { recv1 = NR }
       END { exit !(send1 && send2 && recv1 && send2 < recv1) }
   ' "$tmp/streamed_mp_fifo.trace"; then
    echo "FAIL streamed-mp-fifo: capacity-2 did not queue ahead" >&2
    exit 1
fi
"$SQVM" disasm "$tmp/streamed_mp_fifo.slexe" >"$tmp/streamed_mp_fifo.dis"
if ! grep -F -q "queue 1->0 capacity=2" "$tmp/streamed_mp_fifo.dis"; then
    echo "FAIL streamed-mp-fifo-disasm" >&2
    exit 1
fi
echo "ok   streamed-mp-fifo"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_fifo_channel.sq" \
    -o "$tmp/streamed_mp_fifo_channel.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_fifo_channel.slexe" --stats \
    >"$tmp/streamed_mp_fifo_channel.out" \
    2>"$tmp/streamed_mp_fifo_channel.err"
streamed_mp_fifo_channel_rc=$?
set -e
if [ "$streamed_mp_fifo_channel_rc" -ne 42 ] ||
   ! grep -F -q "steps=4" "$tmp/streamed_mp_fifo_channel.err"; then
    echo "FAIL streamed-mp-fifo-channel: expected exit 42 and steps=4" >&2
    cat "$tmp/streamed_mp_fifo_channel.err" >&2
    exit 1
fi
"$SQVM" disasm "$tmp/streamed_mp_fifo_channel.slexe" \
    >"$tmp/streamed_mp_fifo_channel.dis"
if ! grep -F -q "queue 1->0 capacity=3 channel=3" \
    "$tmp/streamed_mp_fifo_channel.dis"; then
    echo "FAIL streamed-mp-fifo-channel-disasm" >&2
    exit 1
fi
echo "ok   streamed-mp-fifo-channel"

set +e
"$SQVM" run "$tmp/streamed_mp_fifo_channel.slexe" --trace-json \
    >"$tmp/streamed_trace_json.out" 2>"$tmp/streamed_trace_json.err"
streamed_trace_json_rc=$?
set -e
if [ "$streamed_trace_json_rc" -ne 42 ] ||
   [ -s "$tmp/streamed_trace_json.out" ]; then
    echo "FAIL streamed-trace-json: expected exit 42" >&2
    cat "$tmp/streamed_trace_json.err" >&2
    exit 1
fi
"$PYTHON" "$ROOT/tests/check_trace_json.py" \
    "$tmp/streamed_trace_json.err" \
    --require step --require wait --require wake --require transfer \
    --require halt --require exit
echo "ok   streamed-trace-json"

check_fail streamed-trace-json-options 1 \
    "--trace-json cannot be combined with --stats" \
    "$SQVM" run "$tmp/streamed_mp_fifo_channel.slexe" \
    --trace-json --stats

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_deadlock.sq" \
    -o "$tmp/streamed_trace_deadlock.slexe"
set +e
"$SQVM" run "$tmp/streamed_trace_deadlock.slexe" --trace-json \
    >"$tmp/streamed_trace_deadlock.out" \
    2>"$tmp/streamed_trace_deadlock.err"
streamed_trace_deadlock_rc=$?
set -e
if [ "$streamed_trace_deadlock_rc" -ne 1 ] ||
   [ -s "$tmp/streamed_trace_deadlock.out" ]; then
    echo "FAIL streamed-trace-json-deadlock: expected exit 1" >&2
    cat "$tmp/streamed_trace_deadlock.err" >&2
    exit 1
fi
"$PYTHON" "$ROOT/tests/check_trace_json.py" \
    "$tmp/streamed_trace_deadlock.err" \
    --require step --require wait --require deadlock-wait \
    --require deadlock
echo "ok   streamed-trace-json-deadlock"

set +e
"$SQVM" run-source "$ROOT/tests/samples/streamed_strict_undeclared.sq" \
    --trace-json >"$tmp/streamed_trace_error.out" \
    2>"$tmp/streamed_trace_error.err"
streamed_trace_error_rc=$?
set -e
if [ "$streamed_trace_error_rc" -ne 1 ] ||
   [ -s "$tmp/streamed_trace_error.out" ]; then
    echo "FAIL streamed-trace-json-error: expected exit 1" >&2
    cat "$tmp/streamed_trace_error.err" >&2
    exit 1
fi
"$PYTHON" "$ROOT/tests/check_trace_json.py" \
    "$tmp/streamed_trace_error.err" --require step --require error
echo "ok   streamed-trace-json-error"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_selfmod.sq" \
    -o "$tmp/streamed_mp_selfmod.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_selfmod.slexe" --stats \
    >"$tmp/streamed_mp_selfmod.out" 2>"$tmp/streamed_mp_selfmod.err"
streamed_mp_selfmod_rc=$?
set -e
if [ "$streamed_mp_selfmod_rc" -ne 42 ] ||
   ! grep -F -q "steps=5" "$tmp/streamed_mp_selfmod.err"; then
    echo "FAIL streamed-mp-selfmod: expected exit 42 and steps=5" >&2
    cat "$tmp/streamed_mp_selfmod.err" >&2
    exit 1
fi
echo "ok   streamed-mp-selfmod"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_three.sq" \
    -o "$tmp/streamed_mp_three.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_three.slexe" --stats \
    >"$tmp/streamed_mp_three.out" 2>"$tmp/streamed_mp_three.err"
streamed_mp_three_rc=$?
set -e
if [ "$streamed_mp_three_rc" -ne 42 ] ||
   ! grep -F -q "steps=8" "$tmp/streamed_mp_three.err"; then
    echo "FAIL streamed-mp-three: expected exit 42 and steps=8" >&2
    cat "$tmp/streamed_mp_three.err" >&2
    exit 1
fi
echo "ok   streamed-mp-three"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_local.sq" \
    -o "$tmp/streamed_mp_local.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_local.slexe" --stats \
    >"$tmp/streamed_mp_local.out" 2>"$tmp/streamed_mp_local.err"
streamed_mp_local_rc=$?
set -e
if [ "$streamed_mp_local_rc" -ne 42 ] ||
   ! grep -F -q "steps=6" "$tmp/streamed_mp_local.err"; then
    echo "FAIL streamed-mp-local: expected exit 42 and steps=6" >&2
    cat "$tmp/streamed_mp_local.err" >&2
    exit 1
fi
"$SQVM" disasm "$tmp/streamed_mp_local.slexe" \
    >"$tmp/streamed_mp_local.dis"
if ! grep -F -q "local stream 0 bank=1" "$tmp/streamed_mp_local.dis" ||
   ! grep -F -q "local stream 1 bank=2" "$tmp/streamed_mp_local.dis"; then
    echo "FAIL streamed-mp-local-disasm" >&2
    exit 1
fi
echo "ok   streamed-mp-local"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_context.sq" \
    -o "$tmp/streamed_mp_context.slexe"
set +e
"$SQVM" run "$tmp/streamed_mp_context.slexe" --stats \
    >"$tmp/streamed_mp_context.out" 2>"$tmp/streamed_mp_context.err"
streamed_mp_context_rc=$?
set -e
if [ "$streamed_mp_context_rc" -ne 42 ] ||
   ! grep -F -q "steps=6" "$tmp/streamed_mp_context.err"; then
    echo "FAIL streamed-mp-context: expected exit 42 and steps=6" >&2
    cat "$tmp/streamed_mp_context.err" >&2
    exit 1
fi
"$SQVM" disasm "$tmp/streamed_mp_context.slexe" \
    >"$tmp/streamed_mp_context.dis"
if ! grep -F -q "context base=001000" \
    "$tmp/streamed_mp_context.dis"; then
    echo "FAIL streamed-mp-context-disasm" >&2
    exit 1
fi
echo "ok   streamed-mp-context"

"$SQVM" asm "$ROOT/tests/samples/streamed_mp_deadlock.sq" \
    -o "$tmp/streamed_mp_deadlock.slexe"
check_fail streamed-mp-deadlock 1 "streamed scheduler deadlock" \
    "$SQVM" run "$tmp/streamed_mp_deadlock.slexe"
if ! grep -F -q \
    "wait stream=0 direction=recv peer=1 channel=0" \
    "$tmp/streamed-mp-deadlock.err" ||
   ! grep -F -q \
    "wait stream=1 direction=recv peer=0 channel=0" \
    "$tmp/streamed-mp-deadlock.err"; then
    echo "FAIL streamed-mp-deadlock: missing wait directions" >&2
    exit 1
fi

for streamed_bad in zero-streams bad-entry bad-perms bad-queue bad-local \
    bad-context \
    truncated-bank trailing-bytes; do
    "$PYTHON" "$ROOT/tests/make_bad_streamed.py" "$streamed_bad" \
        "$tmp/streamed_bad_$streamed_bad.slexe"
done
check_fail streamed-zero-streams 1 "stream count 0" \
    "$SQVM" run "$tmp/streamed_bad_zero-streams.slexe"
check_fail streamed-bad-entry 1 "invalid streamed 0 entry" \
    "$SQVM" run "$tmp/streamed_bad_bad-entry.slexe"
check_fail streamed-bad-perms 1 "is not executable" \
    "$SQVM" run "$tmp/streamed_bad_bad-perms.slexe"
check_fail streamed-bad-queue 1 "invalid streamed queue configuration" \
    "$SQVM" run "$tmp/streamed_bad_bad-queue.slexe"
check_fail streamed-bad-local 1 "invalid streamed local bank" \
    "$SQVM" run "$tmp/streamed_bad_bad-local.slexe"
check_fail streamed-bad-context 1 "invalid streamed context window" \
    "$SQVM" run "$tmp/streamed_bad_bad-context.slexe"
check_fail streamed-truncated 1 "truncated streamed bank" \
    "$SQVM" run "$tmp/streamed_bad_truncated-bank.slexe"
check_fail streamed-trailing 1 "trailing bytes in streamed image" \
    "$SQVM" run "$tmp/streamed_bad_trailing-bytes.slexe"

"$SQVM" asm "$ROOT/tests/samples/banked_pc_oob.sq" \
    -o "$tmp/banked_pc_oob.slexe"
check_fail banked-pc-oob 1 "banked pc out of range" \
    "$SQVM" run "$tmp/banked_pc_oob.slexe"

"$SQVM" asm "$ROOT/tests/samples/banked_data_oob.sq" \
    -o "$tmp/banked_data_oob.slexe"
check_fail banked-data-oob 1 "data operand out of range" \
    "$SQVM" run "$tmp/banked_data_oob.slexe"

"$SQVM" asm "$ROOT/tests/samples/banked_output_oob.sq" \
    -o "$tmp/banked_output_oob.slexe"
check_fail banked-output-oob 1 "output source out of range" \
    "$SQVM" run "$tmp/banked_output_oob.slexe"

"$SQVM" asm "$ROOT/tests/samples/banked_mp_mailbox.sq" \
    -o "$tmp/banked_mp_mailbox.slexe"
set +e
"$SQVM" run "$tmp/banked_mp_mailbox.slexe"
banked_mp_mailbox_rc=$?
set -e
if [ "$banked_mp_mailbox_rc" -ne 42 ]; then
    echo "FAIL banked-mp-mailbox: expected exit 42, got $banked_mp_mailbox_rc" >&2
    exit 1
fi
echo "ok   banked-mp-mailbox"
"$SQVM" disasm "$tmp/banked_mp_mailbox.slexe" >"$tmp/banked_mp_mailbox.dis"
if ! grep -F -q "scheduler flags=0 cores=2" "$tmp/banked_mp_mailbox.dis"; then
    echo "FAIL banked-mp-disasm" >&2
    exit 1
fi
echo "ok   banked-mp-disasm"

"$SQVM" asm "$ROOT/tests/samples/banked_mp_halt.sq" \
    -o "$tmp/banked_mp_halt.slexe"
set +e
"$SQVM" run "$tmp/banked_mp_halt.slexe"
banked_mp_halt_rc=$?
set -e
if [ "$banked_mp_halt_rc" -ne 0 ]; then
    echo "FAIL banked-mp-halt: expected exit 0, got $banked_mp_halt_rc" >&2
    exit 1
fi
echo "ok   banked-mp-halt"

"$SQVM" asm "$ROOT/tests/samples/banked_mp_conditional_halt.sq" \
    -o "$tmp/banked_mp_conditional_halt.slexe"
set +e
"$SQVM" run "$tmp/banked_mp_conditional_halt.slexe"
banked_mp_conditional_halt_rc=$?
set -e
if [ "$banked_mp_conditional_halt_rc" -ne 42 ]; then
    echo "FAIL banked-mp-conditional-halt: expected exit 42, got $banked_mp_conditional_halt_rc" >&2
    exit 1
fi
echo "ok   banked-mp-conditional-halt"

"$SQVM" asm "$ROOT/tests/samples/banked_mp_backpressure.sq" \
    -o "$tmp/banked_mp_backpressure.slexe"
set +e
"$SQVM" run "$tmp/banked_mp_backpressure.slexe" --stats \
    >"$tmp/banked_mp_backpressure.out" 2>"$tmp/banked_mp_backpressure.err"
banked_mp_backpressure_rc=$?
set -e
if [ "$banked_mp_backpressure_rc" -ne 42 ] ||
   ! grep -F -q "steps=10" "$tmp/banked_mp_backpressure.err"; then
    echo "FAIL banked-mp-backpressure" >&2
    cat "$tmp/banked_mp_backpressure.err" >&2
    exit 1
fi
echo "ok   banked-mp-backpressure"

"$SQVM" asm "$ROOT/tests/samples/banked_mp_deadlock.sq" \
    -o "$tmp/banked_mp_deadlock.slexe"
check_fail banked-mp-deadlock 1 "scheduler deadlock" \
    "$SQVM" run "$tmp/banked_mp_deadlock.slexe"

"$SQVM" asm "$ROOT/tests/samples/banked_mp_ro.sq" \
    -o "$tmp/banked_mp_ro.slexe"
check_fail banked-mp-ro 1 "write denied" \
    "$SQVM" run "$tmp/banked_mp_ro.slexe"

"$PYTHON" "$ROOT/tests/make_bad_banked.py" huge-code-size \
    "$tmp/banked_bad_disasm.slexe"
check_fail banked-bad-disasm 1 "truncated code bank" \
    "$SQVM" disasm "$tmp/banked_bad_disasm.slexe"

for bad_mode in core-count-zero bad-entry bad-code-perms trailing-bytes; do
    "$PYTHON" "$ROOT/tests/make_bad_banked.py" "$bad_mode" \
        "$tmp/banked_bad_$bad_mode.slexe"
    case "$bad_mode" in
    core-count-zero)
        bad_message="unsupported core count"
        ;;
    bad-entry)
        bad_message="invalid core 0 entry"
        ;;
    bad-code-perms)
        bad_message="invalid code permissions"
        ;;
    trailing-bytes)
        bad_message="trailing bytes in banked-mp image"
        ;;
    esac
    check_fail "banked-$bad_mode" 1 "$bad_message" \
        "$SQVM" run "$tmp/banked_bad_$bad_mode.slexe"
done

"$SQVM" asm "$ROOT/tests/samples/infinite.sq" -o "$tmp/infinite.slexe"
check_fail step-limit 1 "instruction limit reached" \
    "$SQVM" run "$tmp/infinite.slexe" --max-steps 8

upstream_tests="
    00_assignment
    01_comment
    02_printf
    04_for
    05_array
    06_case
    07_function
    08_while
    09_do_while
    10_pointer
    11_precedence
    12_hashdefine
    13_integer_literals
    14_if
    15_recursion
    16_nesting
    17_enum
    18_include
    19_pointer_arithmetic
    20_pointer_comparison
    21_char_array
    25_quicksort
    26_character_constants
    27_sizeof
    28_strings
    29_array_address
    30_hanoi
    32_led
    35_sizeof
    36_array_initialisers
    39_typedef
    41_hashif
    43_void_param
    44_scoped_declarations
    45_empty_for
    47_switch_return
    48_nested_break
    50_logical_second_arg
    51_static
    52_unnamed_enum
    54_goto
    55_lshift_type
    61_integers
    64_macro_nesting
    67_macro_concat
    77_push_pop_macro
    80_flexarray
    81_types
    82_attribs_position
    86_memory-model
    92_enum_bitfield
    103_implicit_memmove
    105_local_extern
    135_func_arg_struct_compare
    143_void_expr
    149_parameter_qualifiers
    152_designator_chain
"

for test_name in $upstream_tests; do
    source="$ROOT/vendor/tinycc/tests/tests2/$test_name.c"
    expected="$ROOT/vendor/tinycc/tests/tests2/$test_name.expect"
    "$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
        "$source" -o "$tmp/upstream_$test_name.slexe"
    "$SQVM" run "$tmp/upstream_$test_name.slexe" \
        >"$tmp/upstream_$test_name.out"
    if ! diff -u "$expected" "$tmp/upstream_$test_name.out" >/dev/null; then
        echo "FAIL upstream/$test_name" >&2
        diff -u "$expected" "$tmp/upstream_$test_name.out" >&2 || true
        exit 1
    fi
    echo "ok   upstream/$test_name"
done
