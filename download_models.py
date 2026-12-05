#!/usr/bin/env python3
"""Download pinned source files for the three DS model options."""

import hashlib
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
    },
    "supra2-nano": {
        "repo": "SupraLabs/Supra2-Nano",
        "revision": "b27a9cc4c50b8a8ed63a6608d581c6309036e88f",
        "weights_sha256": "a917a7df94eedb8914563ee509c757ef1c256069a1485679cd895ef01b5475cd",
    },
    "supra-mini-v6-1m": {
        "repo": "SupraLabs/Supra-Mini-v6-1M",
        "revision": "a74c1fc033761d5bbed1b31e7d90d9c9f0715dcf",
        "weights_sha256": "ed4646083a35c14a4186af234b7bcd45da8d7b272690786069b6c5fcb5e9051e",
    },
}
FILES = ("config.json", "model.safetensors", "tokenizer.json")


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as source:
        for chunk in iter(lambda: source.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def download(model_name, model):
    model_dir = MODEL_DIR / model_name
    model_dir.mkdir(parents=True, exist_ok=True)
    for filename in FILES:
        target = model_dir / filename
        endpoint = "resolve" if filename == "model.safetensors" else "raw"
        url = (
            f"https://huggingface.co/{model['repo']}/{endpoint}/"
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
