#!/usr/bin/env bash
# Run each QEMU test image. Pass = QEMU exits 0 (semihosting ApplicationExit)
# and the output has the expected PASS line.
#
# test_uart runs twice with the same image:
#   early  the RX payload is a file on stdin, readable before the guest has
#          even run uart_init(). This is the case that used to deadlock (see
#          docs/RESULTS.md, "the lost first byte").
#   late   the payload is piped in 1 s after boot.
# Both must also echo the 300-byte TX line back intact.
set -u
QEMU=${QEMU:-qemu-system-arm}
B=build
fails=0
runs=0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

payload() {  # byte i = 'A' + (i*7 % 26), matches tests/target/test_uart.c
    python3 -c "import sys; sys.stdout.write(''.join(chr(65 + (i*7) % 26) for i in range($1)))"
}
payload 2048 > "$tmp/rx"

run_one() {  # name image mode
    local name=$1 img=$2 mode=$3 out rc ok start secs
    local args=(-M lm3s6965evb -display none -monitor none -serial stdio
                -semihosting-config enable=on,target=native -kernel "$B/$img.elf")
    runs=$((runs + 1))
    start=$(date +%s.%N)
    case $mode in
        early) out=$(timeout 60 "$QEMU" "${args[@]}" < "$tmp/rx" 2>&1); rc=$? ;;
        late)  out=$( (sleep 1; cat "$tmp/rx") | timeout 60 "$QEMU" "${args[@]}" 2>&1); rc=$? ;;
        *)     out=$(timeout 60 "$QEMU" "${args[@]}" < /dev/null 2>&1); rc=$? ;;
    esac
    secs=$(echo "$(date +%s.%N) - $start" | bc)
    ok=1
    [ $rc -eq 0 ] || ok=0
    echo "$out" | grep -q "^PASS" || ok=0
    if [ "$img" = test_uart ]; then
        echo "$out" | tr -d '\r' | grep -qx "TX:$(payload 300)" || { ok=0; echo "  TX line missing/corrupt"; }
    fi
    if [ $ok -eq 1 ]; then
        printf "ok    %-20s (%.1fs)\n" "$name" "$secs"
    else
        printf "FAIL  %-20s rc=%d\n" "$name" "$rc"; fails=$((fails + 1))
    fi
    # "Timer with period zero" is printed by QEMU's lm3s6965evb board model at
    # reset, even for an image that touches no timer; it is not ours.
    echo "$out" | tr -d '\r' | grep -v -e "^TX:" -e "Timer with period zero" -e "^$" \
        | sed 's/^/      | /'
}

for t in "$@"; do
    if [ "$t" = test_uart ]; then
        run_one "test_uart (early)" test_uart early
        run_one "test_uart (late)" test_uart late
    else
        run_one "$t" "$t" none
    fi
done
[ $fails -eq 0 ] && echo "all $runs QEMU test runs passed" || echo "$fails of $runs QEMU test runs FAILED"
exit $fails
