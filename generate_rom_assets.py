#!/usr/bin/env python3
"""Generate fixed cartridge offsets for the DS runtime model payloads."""

import json
import sys
from pathlib import Path


ROM_ASSET_BASE = 0x00100000
ROM_ALIGNMENT = 0x200
MODEL_ASSETS = (
    ("microbanana", "microbanana-weights.bin", "microbanana-tokenizer.bin"),
    ("supra2-nano", "supra2-nano-weights.bin", "supra2-nano-tokenizer.bin"),
    ("supra-mini-v6-1m", "supra-mini-v6-1m-weights.bin",
     "supra-mini-v6-1m-tokenizer.bin"),
)


def align(value):
    return (value + ROM_ALIGNMENT - 1) & ~(ROM_ALIGNMENT - 1)


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: generate_rom_assets.py HEADER_PATH MANIFEST_PATH")

    header_path = Path(sys.argv[1])
    manifest_path = Path(sys.argv[2])
    assets = []
    offset = ROM_ASSET_BASE
    defines = []

    for model, weights_name, tokenizer_name in MODEL_ASSETS:
        for kind, filename in (("WEIGHTS", weights_name),
                               ("TOKENIZER", tokenizer_name)):
            path = Path("models/runtime") / filename
            if not path.is_file():
                raise SystemExit(f"Missing runtime model asset: {path}")
            offset = align(offset)
            size = path.stat().st_size
            name = filename
            assets.append({
                "name": name,
                "path": str(path),
                "offset": offset,
                "size": size,
            })
            symbol = model.replace("-", "_").upper()
            if model == "microbanana":
                symbol = "MICROBANANA"
            defines.append(f"#define DS_ROM_{symbol}_{kind}_OFFSET {offset}u")
            defines.append(f"#define DS_ROM_{symbol}_{kind}_SIZE {size}u")
            offset += size

    header = [
        "#ifndef DS_INTELLIGENCE_ROM_ASSETS_H",
        "#define DS_INTELLIGENCE_ROM_ASSETS_H",
        "",
        "#include <stdint.h>",
        "",
        *defines,
        "",
        "#endif",
        "",
    ]
    header_path.parent.mkdir(parents=True, exist_ok=True)
    header_path.write_text("\n".join(header), encoding="utf-8")
    manifest_path.parent.mkdir(parents=True, exist_ok=True)
    manifest_path.write_text(
        json.dumps({"asset_base": ROM_ASSET_BASE, "assets": assets}, indent=2) + "\n",
        encoding="utf-8",
    )


if __name__ == "__main__":
    main()
