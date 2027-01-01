#!/bin/sh
# Use only disposable guest disks, including for the second boot.
set -eu
work=$(mktemp -d "${TMPDIR:-/tmp}/freepsd-rv.XXXXXX")
trap 'rm -rf "$work"' EXIT
if [ "$1" = --disk ]; then
  seed=$2
  shift 2
  for phase in create verify; do
    sh "$0" --phase "$phase" sh tools/run-riscv64-disk.sh "$seed" "$work/disk.img" "$@"
  done
  echo 'smoke (riscv64 persistent UFS2): ok'
  exit 0
fi
phase=ram
if [ "$1" = --phase ]; then phase=$2; shift 2; fi
mkfifo "$work/input"
timeout -k 5 240 "$@" <"$work/input" >"$work/log" 2>&1 &
pid=$!
exec 3>"$work/input"
trap 'kill "$pid" 2>/dev/null || true; rm -rf "$work"' EXIT
fail() {
  echo "riscv64 $phase: $1" >&2
  tail -45 "$work/log"
  exit 1
}
expect() {
  n=0
  until grep -aEq "$1" "$work/log"; do
    kill -0 "$pid" 2>/dev/null && [ "$n" -lt 600 ] || fail "missing $1"
    n=$((n+1))
    sleep .2
  done
}
say() { printf '%s\n' "$1" >&3; sleep .4; }
expect 'OpenProninx login:'
say root
expect 'Password:'
say root
expect 'ROOT LOGIN ON ttyu0'
expect "${RV_TEST_NIC:-vtnet0}: inet .*leased"
expect 'vtgpu: [0-9]+x[0-9]+, 32 bit'
expect "SCHED: ${RV_TEST_CPUS:-2} cpus"
say 'echo shell-pipe | tr a-z A-Z'
expect 'SHELL-PIPE'
say '/usr/tests/pipetest'
expect 'pipetest: all ok'
say '/usr/tests/exectest'
expect 'exectest: ok'
say '/usr/tests/inettest'
expect 'inettest: ok'
if [ "$phase" = ram ]; then
  expect 'FNU Root: ufs2 on ramdisk'
else
  expect 'FNU Root: ufs2 on partition'
  expect 'swap: [1-9][0-9]* pages on device'
  if [ "$phase" = create ]; then
    say 'echo persistent-data > /persist'
    say sync
    if [ "${RV_STRESS_SWAP:-0}" = 1 ]; then
      say '/usr/tests/swaptest 2'
      expect 'swaptest: .*pages out, [1-9][0-9]* in: ok'
    fi
  else
    say 'cat /persist'
    expect 'persistent-data'
  fi
fi
say poweroff
expect 'Powering system off'
wait "$pid" || fail 'QEMU did not exit cleanly'
trap 'rm -rf "$work"' EXIT
if grep -aEq 'panic:|FAILED|queue timeout' "$work/log"; then fail 'guest error'; fi
grep -aE 'vtgpu:|swap: .*pages|swaptest:|inettest: ok|pipetest: all ok' "$work/log"
echo "smoke (riscv64 $phase): ok"
