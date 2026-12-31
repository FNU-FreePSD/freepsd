#!/bin/sh
# The RISC-V image is the kernel ELF with the embedded root filesystem.
set -eu
target=$2
kernel=$3
cp "$kernel" "$target.tmp"
mv "$target.tmp" "$target"
