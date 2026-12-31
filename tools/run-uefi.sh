#!/bin/sh
# Boot the image interactively through OVMF.
#
#   run-uefi.sh QEMU IMAGE [extra qemu options...]
set -eu

qemu=${1:?usage: run-uefi.sh QEMU IMAGE [options...]}
image=${2:?usage: run-uefi.sh QEMU IMAGE [options...]}
shift 2

# OVMF_CODE and OVMF_VARS can point at a custom firmware pair.
code=${OVMF_CODE:-}
vars=${OVMF_VARS:-}
if [ -z "$code$vars" ]; then
	oldifs=$IFS
	IFS=:
	for root in ${XDG_DATA_DIRS:-/usr/local/share:/usr/share}; do
		IFS=$oldifs
		[ -n "$root" ] || continue
		for pair in \
			qemu/ovmf-x86_64-4m-code.bin:qemu/ovmf-x86_64-4m-vars.bin \
			OVMF/OVMF_CODE_4M.fd:OVMF/OVMF_VARS_4M.fd \
			OVMF/OVMF_CODE.fd:OVMF/OVMF_VARS.fd \
			edk2/x64/OVMF_CODE.4m.fd:edk2/x64/OVMF_VARS.4m.fd \
			edk2/x64/OVMF_CODE.fd:edk2/x64/OVMF_VARS.fd \
			edk2-ovmf/x64/OVMF_CODE.fd:edk2-ovmf/x64/OVMF_VARS.fd
		do
			if [ -r "$root/${pair%%:*}" ] && [ -r "$root/${pair#*:}" ]; then
				code=$root/${pair%%:*}
				vars=$root/${pair#*:}
				break 2
			fi
		done
	done
	IFS=$oldifs
fi
if [ ! -r "$code" ] || [ ! -r "$vars" ]; then
	echo "run-uefi: set OVMF_CODE and OVMF_VARS to a readable firmware pair" >&2
	exit 1
fi

nvram=$(mktemp "${TMPDIR:-/tmp}/proninx-vars.XXXXXX")
trap 'rm -f "$nvram"' EXIT HUP INT TERM
cp "$vars" "$nvram"

"$qemu" -machine q35 \
	-drive "if=pflash,format=raw,readonly=on,file=$code" \
	-drive "if=pflash,format=raw,file=$nvram" \
	-drive "file=$image,index=0,media=disk,format=raw" \
	"$@" -serial mon:stdio
