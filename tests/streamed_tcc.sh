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
    "$ROOT/tests/cases/stream_mailbox.c" -o "$tmp/stream_mailbox.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox.slexe" \
    -o "$tmp/stream_mailbox2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox2.slexe" --max-steps 1000000 --stats \
    >"$tmp/stream_mailbox.out" 2>"$tmp/stream_mailbox.err"
stream_mailbox_rc=$?
set -e
if [ "$stream_mailbox_rc" -ne 42 ] ||
   [ "$(cat "$tmp/stream_mailbox.out")" != "01" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox.err"; then
    echo "FAIL streamed-tcc-mailbox" >&2
    cat "$tmp/stream_mailbox.out" >&2
    cat "$tmp/stream_mailbox.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_sequence.c" \
    -o "$tmp/stream_mailbox_sequence.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_sequence.slexe" \
    -o "$tmp/stream_mailbox_sequence2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox_sequence2.slexe" --max-steps 1000000 \
    --stats >"$tmp/stream_mailbox_sequence.out" \
    2>"$tmp/stream_mailbox_sequence.err"
stream_mailbox_sequence_rc=$?
set -e
if [ "$stream_mailbox_sequence_rc" -ne 42 ] ||
   [ -s "$tmp/stream_mailbox_sequence.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_sequence.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_sequence.err"; then
    echo "FAIL streamed-tcc-mailbox-sequence" >&2
    cat "$tmp/stream_mailbox_sequence.out" >&2
    cat "$tmp/stream_mailbox_sequence.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-sequence"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_bad_target.c" \
    -o "$tmp/stream_mailbox_bad_target.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_bad_target.slexe" \
    -o "$tmp/stream_mailbox_bad_target2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox_bad_target2.slexe" --max-steps 100000 \
    >"$tmp/stream_mailbox_bad_target.out" \
    2>"$tmp/stream_mailbox_bad_target.err"
stream_mailbox_bad_target_rc=$?
set -e
if [ "$stream_mailbox_bad_target_rc" -eq 0 ] ||
   ! grep -F -q "send target stream 2 out of range" \
       "$tmp/stream_mailbox_bad_target.err"; then
    echo "FAIL streamed-tcc-mailbox-bad-target" >&2
    cat "$tmp/stream_mailbox_bad_target.out" >&2
    cat "$tmp/stream_mailbox_bad_target.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-bad-target"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_bad_port.c" \
    -o "$tmp/stream_mailbox_bad_port.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_bad_port.slexe" \
    -o "$tmp/stream_mailbox_bad_port2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox_bad_port2.slexe" --max-steps 100000 \
    >"$tmp/stream_mailbox_bad_port.out" \
    2>"$tmp/stream_mailbox_bad_port.err"
stream_mailbox_bad_port_rc=$?
set -e
if [ "$stream_mailbox_bad_port_rc" -eq 0 ] ||
   ! grep -F -q "invalid stream control address" \
       "$tmp/stream_mailbox_bad_port.err"; then
    echo "FAIL streamed-tcc-mailbox-bad-port" >&2
    cat "$tmp/stream_mailbox_bad_port.out" >&2
    cat "$tmp/stream_mailbox_bad_port.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-bad-port"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" -DTEST_RECV -DBAD_PORT=-1 \
    "$ROOT/tests/cases/stream_mailbox_bad_port.c" \
    -o "$tmp/stream_mailbox_bad_port_recv.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_bad_port_recv.slexe" \
    -o "$tmp/stream_mailbox_bad_port_recv2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox_bad_port_recv2.slexe" --max-steps 100000 \
    >"$tmp/stream_mailbox_bad_port_recv.out" \
    2>"$tmp/stream_mailbox_bad_port_recv.err"
stream_mailbox_bad_port_recv_rc=$?
set -e
if [ "$stream_mailbox_bad_port_recv_rc" -eq 0 ] ||
   ! grep -F -q "invalid stream control address" \
       "$tmp/stream_mailbox_bad_port_recv.err"; then
    echo "FAIL streamed-tcc-mailbox-bad-port-recv" >&2
    cat "$tmp/stream_mailbox_bad_port_recv.out" >&2
    cat "$tmp/stream_mailbox_bad_port_recv.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-bad-port-recv"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_bad_channel.c" \
    -o "$tmp/stream_mailbox_bad_channel.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_bad_channel.slexe" \
    -o "$tmp/stream_mailbox_bad_channel2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox_bad_channel2.slexe" --max-steps 100000 \
    >"$tmp/stream_mailbox_bad_channel.out" \
    2>"$tmp/stream_mailbox_bad_channel.err"
stream_mailbox_bad_channel_rc=$?
set -e
if [ "$stream_mailbox_bad_channel_rc" -eq 0 ] ||
   ! grep -F -q "invalid stream control address" \
       "$tmp/stream_mailbox_bad_channel.err"; then
    echo "FAIL streamed-tcc-mailbox-bad-channel" >&2
    cat "$tmp/stream_mailbox_bad_channel.out" >&2
    cat "$tmp/stream_mailbox_bad_channel.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-bad-channel"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_channels.c" \
    -o "$tmp/stream_mailbox_channels.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_channels.slexe" \
    -o "$tmp/stream_mailbox_channels2.slexe" --streams 2 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox_channels2.slexe" --max-steps 1000000 \
    --stats >"$tmp/stream_mailbox_channels.out" \
    2>"$tmp/stream_mailbox_channels.err"
stream_mailbox_channels_rc=$?
set -e
if [ "$stream_mailbox_channels_rc" -ne 42 ] ||
   [ -s "$tmp/stream_mailbox_channels.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_channels.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_channels.err"; then
    echo "FAIL streamed-tcc-mailbox-channels" >&2
    cat "$tmp/stream_mailbox_channels.out" >&2
    cat "$tmp/stream_mailbox_channels.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-channels"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_strict_channels.c" \
    -o "$tmp/stream_strict_channels.slexe"
"$SQVM" wrap-streamed "$tmp/stream_strict_channels.slexe" \
    -o "$tmp/stream_strict_channels_declared.slexe" \
    --streams 2 --context 0 --strict-channels --queue 1:0:1:2
"$SQVM" disasm "$tmp/stream_strict_channels_declared.slexe" \
    >"$tmp/stream_strict_channels_declared.dis"
if ! grep -F -q "strict channels" \
       "$tmp/stream_strict_channels_declared.dis" ||
   ! grep -F -q "queue 1->0 capacity=1 channel=2" \
       "$tmp/stream_strict_channels_declared.dis"; then
    echo "FAIL streamed-tcc-strict-channels: missing strict declaration" >&2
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
    echo "FAIL streamed-tcc-strict-channels-declared: expected exit 42" >&2
    cat "$tmp/stream_strict_channels_declared.out" >&2
    cat "$tmp/stream_strict_channels_declared.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-strict-channels-declared"

"$SQVM" wrap-streamed "$tmp/stream_strict_channels.slexe" \
    -o "$tmp/stream_strict_channels_undeclared.slexe" \
    --streams 2 --context 0 --strict-channels
set +e
"$SQVM" run "$tmp/stream_strict_channels_undeclared.slexe" \
    --max-steps 1000000 \
    >"$tmp/stream_strict_channels_undeclared.out" \
    2>"$tmp/stream_strict_channels_undeclared.err"
stream_strict_channels_undeclared_rc=$?
set -e
if [ "$stream_strict_channels_undeclared_rc" -eq 0 ] ||
   ! grep -F -q \
       "strict channels: undeclared recv stream=0 peer=1 channel=2 pc=00:" \
       "$tmp/stream_strict_channels_undeclared.err"; then
    echo "FAIL streamed-tcc-strict-channels-undeclared" >&2
    cat "$tmp/stream_strict_channels_undeclared.out" >&2
    cat "$tmp/stream_strict_channels_undeclared.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-strict-channels-undeclared"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_strict_send_channels.c" \
    -o "$tmp/stream_strict_send_channels.slexe"
"$SQVM" wrap-streamed "$tmp/stream_strict_send_channels.slexe" \
    -o "$tmp/stream_strict_send_channels_undeclared.slexe" \
    --streams 2 --context 0 --strict-channels
set +e
"$SQVM" run "$tmp/stream_strict_send_channels_undeclared.slexe" \
    --max-steps 1000000 \
    >"$tmp/stream_strict_send_channels_undeclared.out" \
    2>"$tmp/stream_strict_send_channels_undeclared.err"
stream_strict_send_channels_undeclared_rc=$?
set -e
if [ "$stream_strict_send_channels_undeclared_rc" -eq 0 ] ||
   ! grep -F -q \
       "strict channels: undeclared send stream=1 peer=0 channel=2 pc=00:" \
       "$tmp/stream_strict_send_channels_undeclared.err"; then
    echo "FAIL streamed-tcc-strict-send-channels-undeclared" >&2
    cat "$tmp/stream_strict_send_channels_undeclared.out" >&2
    cat "$tmp/stream_strict_send_channels_undeclared.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-strict-send-channels-undeclared"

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
    echo "FAIL streamed-tcc-strict-channels-legacy: expected exit 42" >&2
    cat "$tmp/stream_strict_channels_legacy.out" >&2
    cat "$tmp/stream_strict_channels_legacy.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-strict-channels-legacy"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_fifo.c" \
    -o "$tmp/stream_mailbox_fifo.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_fifo.slexe" \
    -o "$tmp/stream_mailbox_fifo2.slexe" --streams 2 --context 0 \
    --queue 1:0:3
"$SQVM" disasm "$tmp/stream_mailbox_fifo2.slexe" \
    >"$tmp/stream_mailbox_fifo.dis"
if ! grep -F -q "queue 1->0 capacity=3" \
       "$tmp/stream_mailbox_fifo.dis"; then
    echo "FAIL streamed-tcc-mailbox-fifo: missing queue configuration" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/stream_mailbox_fifo2.slexe" --max-steps 1000000 \
    --stats >"$tmp/stream_mailbox_fifo.out" \
    2>"$tmp/stream_mailbox_fifo.err"
stream_mailbox_fifo_rc=$?
set -e
if [ "$stream_mailbox_fifo_rc" -ne 42 ] ||
   [ -s "$tmp/stream_mailbox_fifo.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_fifo.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_fifo.err"; then
    echo "FAIL streamed-tcc-mailbox-fifo" >&2
    cat "$tmp/stream_mailbox_fifo.out" >&2
    cat "$tmp/stream_mailbox_fifo.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-fifo"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_fifo_channel.c" \
    -o "$tmp/stream_mailbox_fifo_channel.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_fifo_channel.slexe" \
    -o "$tmp/stream_mailbox_fifo_channel2.slexe" \
    --streams 2 --context 0 --queue 1:0:3:3
"$SQVM" disasm "$tmp/stream_mailbox_fifo_channel2.slexe" \
    >"$tmp/stream_mailbox_fifo_channel.dis"
if ! grep -F -q "queue 1->0 capacity=3 channel=3" \
       "$tmp/stream_mailbox_fifo_channel.dis"; then
    echo "FAIL streamed-tcc-mailbox-fifo-channel: missing queue" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/stream_mailbox_fifo_channel2.slexe" \
    --max-steps 1000000 --stats \
    >"$tmp/stream_mailbox_fifo_channel.out" \
    2>"$tmp/stream_mailbox_fifo_channel.err"
stream_mailbox_fifo_channel_rc=$?
set -e
if [ "$stream_mailbox_fifo_channel_rc" -ne 42 ] ||
   [ -s "$tmp/stream_mailbox_fifo_channel.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_fifo_channel.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_fifo_channel.err"; then
    echo "FAIL streamed-tcc-mailbox-fifo-channel" >&2
    cat "$tmp/stream_mailbox_fifo_channel.out" >&2
    cat "$tmp/stream_mailbox_fifo_channel.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-fifo-channel"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_mailbox_three.c" \
    -o "$tmp/stream_mailbox_three.slexe"
"$SQVM" wrap-streamed "$tmp/stream_mailbox_three.slexe" \
    -o "$tmp/stream_mailbox_three2.slexe" --streams 3 --context 0
set +e
"$SQVM" run "$tmp/stream_mailbox_three2.slexe" --max-steps 1000000 \
    --stats >"$tmp/stream_mailbox_three.out" \
    2>"$tmp/stream_mailbox_three.err"
stream_mailbox_three_rc=$?
set -e
if [ "$stream_mailbox_three_rc" -ne 42 ] ||
   [ -s "$tmp/stream_mailbox_three.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_three.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_three.err" ||
   ! grep -E -q '^stream=2 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_mailbox_three.err"; then
    echo "FAIL streamed-tcc-mailbox-three" >&2
    cat "$tmp/stream_mailbox_three.out" >&2
    cat "$tmp/stream_mailbox_three.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-mailbox-three"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_shared.c" -o "$tmp/stream_shared.slexe"
"$SQVM" wrap-streamed "$tmp/stream_shared.slexe" \
    -o "$tmp/stream_shared2.slexe" --streams 2 --context 0 --shared 4096
"$SQVM" disasm "$tmp/stream_shared2.slexe" \
    >"$tmp/stream_shared.dis"
if ! grep -F -q "shared bank=3 size=4096" "$tmp/stream_shared.dis"; then
    echo "FAIL streamed-tcc-shared: missing shared bank" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/stream_shared2.slexe" --max-steps 1000000 --stats \
    >"$tmp/stream_shared.out" 2>"$tmp/stream_shared.err"
stream_shared_rc=$?
set -e
if [ "$stream_shared_rc" -ne 42 ] ||
   [ -s "$tmp/stream_shared.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared.err"; then
    echo "FAIL streamed-tcc-shared" >&2
    cat "$tmp/stream_shared.out" >&2
    cat "$tmp/stream_shared.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-shared"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_shared_sequence.c" \
    -o "$tmp/stream_shared_sequence.slexe"
"$SQVM" wrap-streamed "$tmp/stream_shared_sequence.slexe" \
    -o "$tmp/stream_shared_sequence2.slexe" \
    --streams 2 --context 0 --shared 4096
set +e
"$SQVM" run "$tmp/stream_shared_sequence2.slexe" \
    --max-steps 1000000 --stats \
    >"$tmp/stream_shared_sequence.out" \
    2>"$tmp/stream_shared_sequence.err"
stream_shared_sequence_rc=$?
set -e
if [ "$stream_shared_sequence_rc" -ne 42 ] ||
   [ -s "$tmp/stream_shared_sequence.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_sequence.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_sequence.err"; then
    echo "FAIL streamed-tcc-shared-sequence" >&2
    cat "$tmp/stream_shared_sequence.out" >&2
    cat "$tmp/stream_shared_sequence.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-shared-sequence"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_shared_bytes.c" \
    -o "$tmp/stream_shared_bytes.slexe"
"$SQVM" wrap-streamed "$tmp/stream_shared_bytes.slexe" \
    -o "$tmp/stream_shared_bytes2.slexe" \
    --streams 2 --context 0 --shared 4096
set +e
"$SQVM" run "$tmp/stream_shared_bytes2.slexe" \
    --max-steps 1000000 --stats \
    >"$tmp/stream_shared_bytes.out" \
    2>"$tmp/stream_shared_bytes.err"
stream_shared_bytes_rc=$?
set -e
if [ "$stream_shared_bytes_rc" -ne 42 ] ||
   [ -s "$tmp/stream_shared_bytes.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_bytes.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_bytes.err"; then
    echo "FAIL streamed-tcc-shared-bytes" >&2
    cat "$tmp/stream_shared_bytes.out" >&2
    cat "$tmp/stream_shared_bytes.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-shared-bytes"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_shared_two_banks.c" \
    -o "$tmp/stream_shared_two_banks.slexe"
"$SQVM" wrap-streamed "$tmp/stream_shared_two_banks.slexe" \
    -o "$tmp/stream_shared_two_banks2.slexe" \
    --streams 2 --context 0 --shared 4096 --shared2 2048
"$SQVM" disasm "$tmp/stream_shared_two_banks2.slexe" \
    >"$tmp/stream_shared_two_banks.dis"
if ! grep -F -q "shared bank=3 size=4096" \
       "$tmp/stream_shared_two_banks.dis" ||
   ! grep -F -q "shared index=1 bank=5 size=2048" \
       "$tmp/stream_shared_two_banks.dis"; then
    echo "FAIL streamed-tcc-shared-two-banks: missing shared banks" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/stream_shared_two_banks2.slexe" \
    --max-steps 2000000 --stats \
    >"$tmp/stream_shared_two_banks.out" \
    2>"$tmp/stream_shared_two_banks.err"
stream_shared_two_banks_rc=$?
set -e
if [ "$stream_shared_two_banks_rc" -ne 42 ] ||
   [ -s "$tmp/stream_shared_two_banks.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_two_banks.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_two_banks.err"; then
    echo "FAIL streamed-tcc-shared-two-banks" >&2
    cat "$tmp/stream_shared_two_banks.out" >&2
    cat "$tmp/stream_shared_two_banks.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-shared-two-banks"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_shared_unconfigured.c" \
    -o "$tmp/stream_shared_unconfigured.slexe"
"$SQVM" wrap-streamed "$tmp/stream_shared_unconfigured.slexe" \
    -o "$tmp/stream_shared_unconfigured2.slexe" \
    --streams 2 --context 0 --shared 4096
set +e
"$SQVM" run "$tmp/stream_shared_unconfigured2.slexe" \
    --max-steps 1000000 --stats \
    >"$tmp/stream_shared_unconfigured.out" \
    2>"$tmp/stream_shared_unconfigured.err"
stream_shared_unconfigured_rc=$?
set -e
if [ "$stream_shared_unconfigured_rc" -ne 42 ] ||
   [ -s "$tmp/stream_shared_unconfigured.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_unconfigured.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_unconfigured.err"; then
    echo "FAIL streamed-tcc-shared-unconfigured" >&2
    cat "$tmp/stream_shared_unconfigured.out" >&2
    cat "$tmp/stream_shared_unconfigured.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-shared-unconfigured"

"$TCC" -B"$ROOT/build/tcc" -I"$ROOT/include" \
    "$ROOT/tests/cases/stream_shared_ring.c" \
    -o "$tmp/stream_shared_ring.slexe"
"$SQVM" wrap-streamed "$tmp/stream_shared_ring.slexe" \
    -o "$tmp/stream_shared_ring2.slexe" \
    --streams 2 --context 0 --shared 4096 \
    --queue 1:0:4:0 --queue 0:1:8:1
"$SQVM" disasm "$tmp/stream_shared_ring2.slexe" \
    >"$tmp/stream_shared_ring.dis"
if ! grep -F -q "queue 1->0 capacity=4" \
       "$tmp/stream_shared_ring.dis" ||
   ! grep -F -q "queue 0->1 capacity=8 channel=1" \
       "$tmp/stream_shared_ring.dis"; then
    echo "FAIL streamed-tcc-shared-ring: missing queues" >&2
    exit 1
fi
set +e
"$SQVM" run "$tmp/stream_shared_ring2.slexe" \
    --max-steps 5000000 --stats \
    >"$tmp/stream_shared_ring.out" \
    2>"$tmp/stream_shared_ring.err"
stream_shared_ring_rc=$?
set -e
if [ "$stream_shared_ring_rc" -ne 42 ] ||
   [ -s "$tmp/stream_shared_ring.out" ] ||
   ! grep -E -q '^stream=0 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_ring.err" ||
   ! grep -E -q '^stream=1 stream-steps=[1-9][0-9]*$' \
       "$tmp/stream_shared_ring.err" ||
   ! grep -F -q \
       "stream=0 send-waits=0 recv-waits=1 wakeups=1" \
       "$tmp/stream_shared_ring.err" ||
   ! grep -F -q \
       "stream=1 send-waits=0 recv-waits=2 wakeups=2" \
       "$tmp/stream_shared_ring.err" ||
   ! grep -F -q "ipc-queue-high-water=4" \
       "$tmp/stream_shared_ring.err"; then
    echo "FAIL streamed-tcc-shared-ring" >&2
    cat "$tmp/stream_shared_ring.out" >&2
    cat "$tmp/stream_shared_ring.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-shared-ring"

"$SQVM" wrap-streamed "$tmp/stream_shared_ring.slexe" \
    -o "$tmp/stream_shared_ring_deadlock.slexe" \
    --streams 2 --context 0 --shared 4096 \
    --queue 1:0:4:0 --queue 0:1:2:1
set +e
"$SQVM" run "$tmp/stream_shared_ring_deadlock.slexe" \
    --max-steps 1000000 \
    >"$tmp/stream_shared_ring_deadlock.out" \
    2>"$tmp/stream_shared_ring_deadlock.err"
stream_shared_ring_deadlock_rc=$?
set -e
if [ "$stream_shared_ring_deadlock_rc" -eq 0 ] ||
   ! grep -F -q "streamed scheduler deadlock" \
       "$tmp/stream_shared_ring_deadlock.err" ||
   ! grep -F -q \
       "wait stream=0 direction=send peer=1 channel=1" \
       "$tmp/stream_shared_ring_deadlock.err" ||
   ! grep -F -q \
       "wait stream=1 direction=send peer=0 channel=0" \
       "$tmp/stream_shared_ring_deadlock.err"; then
    echo "FAIL streamed-tcc-shared-ring-deadlock" >&2
    cat "$tmp/stream_shared_ring_deadlock.out" >&2
    cat "$tmp/stream_shared_ring_deadlock.err" >&2
    exit 1
fi
echo "ok   streamed-tcc-shared-ring-deadlock"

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
