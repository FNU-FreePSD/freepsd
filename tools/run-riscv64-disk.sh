#!/bin/sh
# Publish a fully copied seed without ever replacing an existing disk.
set -eu
seed=$1
disk=$2
shift 2
case "$disk" in
  -*) disk=./$disk ;;
esac
if [ "${1:-}" = --installed ]; then
  shift
  test -s "$disk" || { echo "Missing installed disk: $disk" >&2; exit 1; }
elif [ "${1:-}" = --new ]; then
  size=$2
  shift 2
  case "$size" in ''|*[!0-9]*) exit 1 ;; esac
  tmp=$(mktemp "$disk.XXXXXX")
  trap 'rm -f "$tmp"' EXIT
  truncate -s "${size}M" "$tmp"
  ln -T "$tmp" "$disk"
  rm -f "$tmp"
  trap - EXIT
elif [ ! -e "$disk" ]; then
  tmp=$(mktemp "$disk.XXXXXX")
  trap 'rm -f "$tmp"' EXIT
  # New disks carry the same labels as the common filesystem table.
  swap=${RV_SWAP_MB:-64}
  case "$swap" in ''|*[!0-9]*) echo "invalid RV_SWAP_MB" >&2; exit 1 ;; esac
  if [ "$swap" -gt 0 ]; then
    bytes=$(wc -c <"$seed")
    sectors=$(((bytes + 511) / 512))
    start=2048
    boot=
    if [ -n "${RV_BOOT_IMAGE:-}" ]; then
      count=$((($(wc -c <"$RV_BOOT_IMAGE") + 1048575) / 1048576 * 2048))
      boot="start=2048, size=$count, type=83BD6B9D-7F41-11DC-BE0B-001560B84F0F, name=fnu-boot"
      start=$((start + count))
    fi
    truncate -s "$(((sectors + start + 2048 + swap * 2048) * 512))" "$tmp"
    sfdisk --quiet "$tmp" <<PARTITIONS
label: gpt
$boot
start=$start, size=$sectors, type=516E7CB6-6ECF-11D6-8FF8-00022D09712B, name="fnu-root"
start=$((start + sectors)), size=$((swap * 2048)), type=516E7CB5-6ECF-11D6-8FF8-00022D09712B, name="fnu-swap"
PARTITIONS
    if [ -n "$boot" ]; then
      dd if="$RV_BOOT_IMAGE" of="$tmp" bs=1048576 seek=1 conv=notrunc 2>/dev/null
    fi
    dd if="$seed" of="$tmp" bs=1048576 seek=$((start / 2048)) conv=notrunc 2>/dev/null
  else
    cat "$seed" >"$tmp"
  fi
  ln -T "$tmp" "$disk"
  rm -f "$tmp"
  trap - EXIT
fi
if [ ! -f "$disk" ] || [ "$seed" -ef "$disk" ]; then
  echo "Expected a regular disk distinct from the build image" >&2
  exit 1
fi
[ "$#" -gt 0 ] || exit 0
file=$(printf '%s' "$disk" | sed 's/,/,,/g')
exec "$@" -drive "if=none,id=rootfs,format=raw,file=$file"
