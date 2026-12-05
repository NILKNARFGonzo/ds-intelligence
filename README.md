# DS Intelligence

DS Intelligence is an experimental Nintendo DS text-generation app with a
model picker for three compact, locally-run base language models:

- BananaMind/MicroBananaMind-v1 (902,272 parameters)
- SupraLabs/Supra2-Nano (799,776 parameters)
- SupraLabs/Supra-Mini-v6-1M (1,410,688 parameters)

**These are base continuation models, not chat-tuned assistants.** Their
publishers warn that output quality is unreliable; this is a hobby/educational
port, not a dependable assistant.

## Build

Install devkitARM, Calico, libnds, libfat-nds, ndstool, and the Python
packages in `requirements.txt`. Then run:

```sh
make package
```

The build downloads the pinned Hugging Face weights, verifies their SHA-256,
checks the bundled config/tokenizer files against their pinned hashes,
quantizes the weights to int8, creates `ds-intelligence.nds`, and stages the
flashcart layout in `build/package/`. A host inference smoke test can be run
with:

```sh
make host-smoke
```

Conversion temporarily requires Python, NumPy, PyTorch, and safetensors. The
upstream checkpoints and converted model files are not committed to this
repository.

## Flashcart setup

Copy the output ROM and converted files to a flashcart microSD card:

```text
ds-intelligence.nds
ds-intelligence/
└── models/
    ├── microbanana-weights.bin
    ├── microbanana-tokenizer.bin
    ├── supra2-nano-weights.bin
    ├── supra2-nano-tokenizer.bin
    ├── supra-mini-v6-1m-weights.bin
    └── supra-mini-v6-1m-tokenizer.bin
```

`make package` stages this directory layout under `build/package/`. To generate
only the model files, run `make models`; they appear in `build/models/`. The
app loads one selected model from `fat:/ds-intelligence/models/` at a time.

## Controls

- Model picker: D-pad to select, A to load, B to exit
- Prompt: D-pad + A to type, B to delete, X for one shifted character, Y for
  caps lock, Select for a space
- R generates a continuation; L returns to model selection
- Touchscreen: type on the lower-screen keyboard or tap its Generate, Delete,
  Space, and Models actions

The model context is capped at 256 tokens for MicroBananaMind and Supra2-Nano,
and 128 tokens for Supra Mini. Replies are limited to 24, 24, and 16 tokens,
respectively, to bound the key/value cache and generation time in DS memory.
Model storage is int8-quantized; activations and the KV cache use float32.

## Validation notes

The project includes host-side inference smoke tests and a native DS build
target. The app has not been validated on physical DS hardware.

## License

The app is provided under Apache-2.0. Model-specific notices and pinned source
revisions are listed in [`models/THIRD_PARTY_NOTICES.md`](models/THIRD_PARTY_NOTICES.md).
