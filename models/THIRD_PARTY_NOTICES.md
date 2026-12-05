# Model notices

Quantized runtime weights are included in [`runtime/`](runtime/) and are
derived from the pinned Hugging Face model revisions below. Model files and
the bundled configs and tokenizers are distributed under Apache License 2.0
by their respective publishers. The pinned `config.json` and `tokenizer.json`
files are included in [`upstream/`](upstream/) and verified by SHA-256 during
model regeneration.

| Model | Revision | Parameters | Architecture |
|---|---|---:|---|
| [BananaMind/MicroBananaMind-v1](https://huggingface.co/BananaMind/MicroBananaMind-v1) | `2dd299a219ffabc05bfcd39862e9293c68d3ef92` | 902,272 | Custom Llama-style |
| [SupraLabs/Supra2-Nano](https://huggingface.co/SupraLabs/Supra2-Nano) | `b27a9cc4c50b8a8ed63a6608d581c6309036e88f` | 799,776 | Qwen3 |
| [SupraLabs/Supra-Mini-v6-1M](https://huggingface.co/SupraLabs/Supra-Mini-v6-1M) | `a74c1fc033761d5bbed1b31d7e90d9c9f0715dcf` | 1,410,688 | Llama |

These are base continuation models, not instruction-tuned assistants. Their
publishers describe them as experimental and warn that outputs may be
incoherent or inaccurate. Consult each linked model card for its full license
and usage terms.
