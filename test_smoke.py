#!/usr/bin/env python3
"""Host-side package and inference smoke tests for the pinned DS models."""

import subprocess
from pathlib import Path

from tokenizers import Tokenizer

from download_models import MODELS


ROOT = Path(__file__).resolve().parent
HOST_APP = ROOT / "build" / "ds-intelligence-host"
MODEL_DIR = ROOT / "build" / "models"
PROMPT = ROOT / "build" / "smoke-prompt.txt"


def main():
    PROMPT.parent.mkdir(parents=True, exist_ok=True)
    prompts = ("A banana is", "numbers 123 and punctuation?!", "Hello, world.")
    for model_name in MODELS:
        weights = MODEL_DIR / f"{model_name}-weights.bin"
        tokenizer = MODEL_DIR / f"{model_name}-tokenizer.bin"
        reference = Tokenizer.from_file(
            str(ROOT / "models" / "upstream" / model_name / "tokenizer.json")
        )
        for prompt in prompts:
            PROMPT.write_text(prompt, encoding="utf-8")
            encoded = subprocess.run(
                [
                    str(HOST_APP), str(weights), str(tokenizer),
                    str(PROMPT), "0", "--encode",
                ],
                check=True,
                capture_output=True,
                text=True,
                timeout=30,
            ).stdout.strip()
            actual_ids = [int(token) for token in encoded.split(",") if token]
            expected_ids = reference.encode(prompt).ids
            if actual_ids != expected_ids:
                raise AssertionError(
                    f"{model_name} tokenizer mismatch for {prompt!r}: "
                    f"runtime={actual_ids}, reference={expected_ids}"
                )
        PROMPT.write_text(prompts[0], encoding="utf-8")
        result = subprocess.run(
            [str(HOST_APP), str(weights), str(tokenizer), str(PROMPT), "4", "0"],
            check=True, capture_output=True, text=True, timeout=120,
        )
        print(f"{model_name}: inference exited 0 ({len(result.stdout.strip())} output chars)")


if __name__ == "__main__":
    main()
