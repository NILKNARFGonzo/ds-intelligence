#!/usr/bin/env python3
"""Verify that every checked-in runtime model is embedded in an NDS ROM."""

import struct
import sys
from pathlib import Path


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: verify_rom.py ROM.nds")

    rom_path = Path(sys.argv[1])
    rom = rom_path.read_bytes()
    if len(rom) < 0x50:
        raise SystemExit("ROM is too small to contain an NDS header")

    fnt_offset, fnt_size, fat_offset, fat_size = struct.unpack_from(
        "<IIII", rom, 0x40
    )
    if not fnt_offset or not fnt_size or not fat_offset or not fat_size:
        raise SystemExit("ROM has no NitroFS file or allocation tables")
    if fnt_offset + fnt_size > len(rom) or fat_offset + fat_size > len(rom):
        raise SystemExit("NitroFS table extends beyond the ROM")
    if fat_size % 8:
        raise SystemExit("NitroFS allocation table has an invalid size")

    files = []
    for offset in range(fat_offset, fat_offset + fat_size, 8):
        start, end = struct.unpack_from("<II", rom, offset)
        if start > end or end > len(rom):
            raise SystemExit("NitroFS file entry extends beyond the ROM")
        files.append(rom[start:end])

    for model_path in sorted(Path("models/runtime").glob("*.bin")):
        expected = model_path.read_bytes()
        try:
            files.remove(expected)
        except ValueError:
            raise SystemExit(f"{model_path.name} is not embedded in {rom_path}")

    print(f"Verified all runtime models are embedded in {rom_path}")


if __name__ == "__main__":
    main()
