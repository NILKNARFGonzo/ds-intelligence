#!/usr/bin/env python3
"""Append raw, aligned model payloads to a standard Nintendo DS ROM image."""

import json
import struct
import sys
from pathlib import Path


def nds_crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ (0xA001 if crc & 1 else 0)
    return crc


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: pack_rom.py ROM.nds MANIFEST_PATH")

    rom_path = Path(sys.argv[1])
    manifest = json.loads(Path(sys.argv[2]).read_text(encoding="utf-8"))
    rom = bytearray(rom_path.read_bytes())
    if len(rom) < 0x200:
        raise SystemExit("ndstool produced an invalid NDS header")
    fnt_offset, fnt_size, fat_offset, fat_size = struct.unpack_from("<IIII", rom, 0x40)
    if not fnt_offset or fnt_size != 9 or not fat_offset or fat_size:
        raise SystemExit("Base ROM contains more than ndstool's empty root directory")
    if fnt_offset + fnt_size > len(rom):
        raise SystemExit("Base ROM's empty directory table is out of bounds")
    root_offset, first_file_id, parent_id = struct.unpack_from("<IHH", rom, fnt_offset)
    if (root_offset, first_file_id, parent_id, rom[fnt_offset + 8]) != (8, 0, 1, 0):
        raise SystemExit("Base ROM has unexpected files in its directory table")
    rom[fnt_offset:fnt_offset + fnt_size] = b"\xFF" * fnt_size
    struct.pack_into("<IIII", rom, 0x40, 0, 0, 0, 0)

    asset_base = manifest["asset_base"]
    if len(rom) > asset_base:
        raise SystemExit(
            f"Base ROM ends at 0x{len(rom):X}, overlapping asset area 0x{asset_base:X}"
        )
    rom.extend(b"\xFF" * (asset_base - len(rom)))
    used_end = asset_base
    for asset in manifest["assets"]:
        offset = asset["offset"]
        data = Path(asset["path"]).read_bytes()
        if len(data) != asset["size"] or offset < used_end or offset % 0x200:
            raise SystemExit(f"Invalid cartridge asset layout for {asset['name']}")
        rom.extend(b"\xFF" * (offset - len(rom)))
        rom.extend(data)
        used_end = offset + len(data)

    capacity = max(0x20000, 1 << (used_end - 1).bit_length())
    if capacity & (capacity - 1):
        raise SystemExit("Cartridge capacity must be a power of two")
    rom.extend(b"\xFF" * (capacity - len(rom)))

    rom[0x14] = capacity.bit_length() - 1 - 17
    struct.pack_into("<I", rom, 0x80, used_end)
    struct.pack_into("<H", rom, 0x15E, nds_crc16(rom[:0x15E]))
    rom_path.write_bytes(rom)
    print(
        f"Appended {len(manifest['assets'])} raw ROM assets; "
        f"used 0x{used_end:X} bytes, cartridge image 0x{capacity:X} bytes"
    )


if __name__ == "__main__":
    main()
