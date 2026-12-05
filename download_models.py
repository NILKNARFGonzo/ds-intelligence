#!/usr/bin/env python3
"""Download pinned source files for the three DS model options."""

import hashlib
import shutil
import subprocess
import time
import urllib.error
import urllib.request
from pathlib import Path


ROOT = Path(__file__).resolve().parent
MODEL_DIR = ROOT / "source-models"
MODELS = {
    "microbanana": {
        "repo": "BananaMind/MicroBananaMind-v1",
        "revision": "2dd299a219ffabc05bfcd39862e9293c68d3ef92",
        "weights_sha256": "e9f668ca3b41a72c884df2496017ce8af815d1f6bc1ce4a32d23e8d0f5f2e07d",
        "config_sha256": "79ee947909e7a91c749f318508e458a0295173e1da3ddde43189c3f75d6511b6",
        "tokenizer_sha256": "2374a07f099f16a8431d888cc65d632372e026edee9de0866081083453595f9e",
    },
    "supra2-nano": {
        "repo": "SupraLabs/Supra2-Nano",
        "revision": "b27a9cc4c50b8a8ed63a6608d581c6309036e88f",
        "weights_sha256": "a917a7df94eedb8914563ee509c757ef1c256069a1485679cd895ef01b5475cd",
        "config_sha256": "1abf2981655c03ff3848d3b85ff8d15b8b6633a893cdffe2b2c05115f3ad6bfd",
        "tokenizer_sha256": "7d195c224dab1e37ab688f310e9b90f6bb83c24d2cc52223e94dd8d58a928701",
    },
    "supra-mini-v6-1m": {
        "repo": "SupraLabs/Supra-Mini-v6-1M",
        "revision": "a74c1fc033761d5bbed1b31e7d90d9c9f0715dcf",
        "weights_sha256": "ed4646083a35c14a4186af234b7bcd45da8d7b272690786069b6c5fcb5e9051e",
        "config_sha256": "8749f90e4e1397ed4ee38e329140ca7ee85158a998fbc9f91a5ee8ab2eccd2f9",
        "tokenizer_sha256": "fafb22b7c5d52d721a55a276bc5a0553aedbdb6446112477c99f64a3a4e65862",
    },
}
FILES = ("model.safetensors",)
UPSTREAM_DIR = ROOT / "models" / "upstream"
ASSET_HASHES = {
    "config.json": "config_sha256",
    "tokenizer.json": "tokenizer_sha256",
}


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def download(model_name, model):
    model_dir = MODEL_DIR / model_name
    model_dir.mkdir(parents=True, exist_ok=True)
    for filename, hash_key in ASSET_HASHES.items():
        source = UPSTREAM_DIR / model_name / filename
        expected = model[hash_key]
        if not source.is_file() or sha256(source) != expected:
            raise ValueError(f"Bundled {model_name} {filename} failed SHA-256 verification")
        target = model_dir / filename
        if target.is_file() and sha256(target) == expected:
            print(f"Using {target}")
            continue
        shutil.copyfile(source, target)
        print(f"Copied pinned {model_name} {filename}")

    for filename in FILES:
        target = model_dir / filename
        url = (
            f"https://huggingface.co/{model['repo']}/resolve/"
            f"{model['revision']}/{filename}"
        )
        if target.is_file():
            if filename == "model.safetensors" and sha256(target) != model["weights_sha256"]:
                target.unlink()
            else:
                print(f"Using {target}")
                continue
        temporary = target.with_suffix(target.suffix + ".part")
        request = urllib.request.Request(
            url, headers={"User-Agent": "ds-intelligence-model-fetch/1.0"}
        )
        print(f"Downloading {model['repo']}@{model['revision']}:{filename}")
        try:
            for attempt in range(2):
                try:
                    with urllib.request.urlopen(request) as response, temporary.open("wb") as out:
                        while True:
                            chunk = response.read(1024 * 1024)
                            if not chunk:
                                break
                            out.write(chunk)
                    break
                except (urllib.error.HTTPError, urllib.error.URLError):
                    temporary.unlink(missing_ok=True)
                    if attempt == 1:
                        print("Python downloader failed; retrying with curl")
                        subprocess.run(
                            [
                                "curl", "-fLsS", "--retry", "3",
                                "--retry-all-errors", url, "-o", str(temporary),
                            ],
                            check=True,
                        )
                    else:
                        time.sleep(1)
            if filename == "model.safetensors":
                actual = sha256(temporary)
                if actual != model["weights_sha256"]:
                    raise ValueError(f"SHA-256 mismatch for {model['repo']} weights")
            temporary.replace(target)
        except Exception:
            temporary.unlink(missing_ok=True)
            raise


def main():
    for name, metadata in MODELS.items():
        download(name, metadata)


if __name__ == "__main__":
    main()
