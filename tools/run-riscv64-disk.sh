#!/bin/sh
# Publish a fully copied seed without ever replacing an existing disk.
set -eu
seed=$1
disk=$2
shift 2
case "$disk" in
  -*) disk=./$disk ;;
esac
if [ ! -e "$disk" ]; then
  tmp=$(mktemp "$disk.XXXXXX")
  trap 'rm -f "$tmp"' EXIT
  # New disks carry the same labels as the common filesystem table.
  swap=${RV_SWAP_MB:-64}
  case "$swap" in ''|*[!0-9]*) echo "invalid RV_SWAP_MB" >&2; exit 1 ;; esac
  if [ "$swap" -gt 0 ]; then
    bytes=$(wc -c <"$seed")
    sectors=$(((bytes + 511) / 512))
    truncate -s "$(((sectors + 4096 + swap * 2048) * 512))" "$tmp"
    sfdisk --quiet "$tmp" <<PARTITIONS
label: gpt
start=2048, size=$sectors, type=516E7CB6-6ECF-11D6-8FF8-00022D09712B, name="fnu-root"
start=$((2048 + sectors)), size=$((swap * 2048)), type=516E7CB5-6ECF-11D6-8FF8-00022D09712B, name="fnu-swap"
PARTITIONS
    dd if="$seed" of="$tmp" bs=1048576 seek=1 conv=notrunc 2>/dev/null
  else
    cat "$seed" >"$tmp"
  fi
  ln "$tmp" "$disk"
  rm -f "$tmp"
  trap - EXIT
fi
if [ ! -f "$disk" ] || [ "$seed" -ef "$disk" ]; then
  echo "Expected a regular disk distinct from the build image" >&2
  exit 1
fi
file=$(printf '%s' "$disk" | sed 's/,/,,/g')
exec "$@" -drive "if=none,id=rootfs,format=raw,file=$file"
