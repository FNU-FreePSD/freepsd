"""Wrap a flat RISC-V kernel in a sector-aligned boot partition."""
import struct
import sys
import zlib
from pathlib import Path

data = Path(sys.argv[1]).read_bytes()
with open(sys.argv[2], "wb") as out:
    out.write(struct.pack("<8sII496x", b"FREEPSDR", len(data), zlib.crc32(data)))
    out.write(data)
    out.truncate((out.tell() + 511) & ~511)
