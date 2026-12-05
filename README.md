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

Install devkitARM, Calico, libnds, libfat-nds, and ndstool. Then run:

```sh
make package
```

The build uses the checked-in int8 model files, creates
`ds-intelligence.nds`, and stages the flashcart layout in `build/package/`.
Install the `tokenizers` Python package to run host inference and tokenizer
parity smoke tests:

```sh
make host-smoke
```

Upstream checkpoints are not committed. To regenerate the checked-in runtime
models, install the Python packages in `requirements.txt` and run
`make regenerate-models`. The script downloads pinned checkpoints, verifies
their SHA-256 hashes, checks the bundled config/tokenizer files, and converts
the weights to int8.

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

Copy the contents of `build/package/` to the flashcart microSD card root.
`make package` stages the layout; `make models` stages only the checked-in
runtime model files in `build/models/`. The app loads one selected model from
`fat:/ds-intelligence/models/` at a time.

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
