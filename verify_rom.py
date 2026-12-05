#!/usr/bin/env python3
"""Verify raw model payloads and cartridge metadata in an NDS ROM image."""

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
        raise SystemExit("usage: verify_rom.py ROM.nds MANIFEST_PATH")

    rom_path = Path(sys.argv[1])
    rom = rom_path.read_bytes()
    manifest = json.loads(Path(sys.argv[2]).read_text(encoding="utf-8"))
    if len(rom) < 0x200:
        raise SystemExit("ROM is too small to contain an NDS header")

    fnt_offset, fnt_size, fat_offset, fat_size = struct.unpack_from("<IIII", rom, 0x40)
    if any((fnt_offset, fnt_size, fat_offset, fat_size)):
        raise SystemExit("ROM contains FNT/FAT filesystem tables")

    used_end = manifest["asset_base"]
    for asset in manifest["assets"]:
        offset = asset["offset"]
        expected = Path(asset["path"]).read_bytes()
        if len(expected) != asset["size"] or rom[offset:offset + len(expected)] != expected:
            raise SystemExit(f"{asset['name']} is missing or corrupted in {rom_path}")
        used_end = max(used_end, offset + len(expected))

    capacity = len(rom)
    if capacity & (capacity - 1):
        raise SystemExit("ROM image is not padded to a cartridge power-of-two capacity")
    if rom[0x14] != capacity.bit_length() - 1 - 17:
        raise SystemExit("ROM header device capacity does not match the image size")
    if struct.unpack_from("<I", rom, 0x80)[0] != used_end:
        raise SystemExit("ROM header application end offset is incorrect")
    if struct.unpack_from("<H", rom, 0x15E)[0] != nds_crc16(rom[:0x15E]):
        raise SystemExit("ROM header CRC is invalid")
    if any(byte != 0xFF for byte in rom[used_end:]):
        raise SystemExit("Cartridge padding is not erased (0xFF)")

    print(f"Verified raw ROM assets and cartridge header in {rom_path}")


if __name__ == "__main__":
    main()
