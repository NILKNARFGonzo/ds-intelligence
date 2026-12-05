#!/usr/bin/env python3
"""Quantize the pinned checkpoints into compact DS runtime files."""

import json
import struct
from pathlib import Path

import numpy as np
import torch
from safetensors import safe_open

from download_models import MODELS, MODEL_DIR


ROOT = Path(__file__).resolve().parent
OUTPUT_DIR = ROOT / "build" / "models"
MODEL_SETTINGS = {
    "microbanana": {
        "context": 256,
        "model_type": "microbanana",
        "qwen_norm": False,
        "digit_aware": True,
    },
    "supra2-nano": {
        "context": 256,
        "model_type": "qwen3",
        "qwen_norm": True,
        "digit_aware": True,
    },
    "supra-mini-v6-1m": {
        "context": 128,
        "model_type": "llama",
        "qwen_norm": False,
        "digit_aware": False,
    },
}


def bytelevel_map():
    visible = list(range(ord("!"), ord("~") + 1))
    visible += list(range(0xA1, 0xAD))
    visible += list(range(0xAE, 0x100))
    codepoints = visible[:]
    extra = 0
    for byte in range(256):
        if byte not in visible:
            visible.append(byte)
            codepoints.append(256 + extra)
            extra += 1
    return dict(zip(codepoints, visible))


def bytelevel_token(token, mapping):
    return bytes(mapping[ord(char)] for char in token)


def quantize_i8(tensor):
    tensor = tensor.detach().cpu().float()
    scale = tensor.abs().max().item() / 127.0
    if scale == 0:
        scale = 1.0
    values = torch.clamp(torch.round(tensor / scale), -127, 127).to(torch.int8)
    return values.numpy(), scale


def remap_name(name, model_type):
    if model_type == "microbanana":
        root = ""
    else:
        root = "model."
    if name == root + "embed_tokens.weight":
        return "transformer.wte.weight"
    if name == root + "norm.weight":
        return "transformer.ln_f.weight"
    if not name.startswith(root + "layers."):
        return None

    layer, suffix = name[len(root + "layers."):].split(".", 1)
    suffix_map = {
        "input_layernorm.weight": "ln_1.weight",
        "post_attention_layernorm.weight": "ln_2.weight",
        "self_attn.q_proj.weight": "attn.q_proj.weight",
        "self_attn.k_proj.weight": "attn.k_proj.weight",
        "self_attn.v_proj.weight": "attn.v_proj.weight",
        "self_attn.o_proj.weight": "attn.o_proj.weight",
        "self_attn.q_norm.weight": "attn.q_norm.weight",
        "self_attn.k_norm.weight": "attn.k_norm.weight",
        "mlp.gate_proj.weight": "mlp.w_gate.weight",
        "mlp.up_proj.weight": "mlp.w_up.weight",
        "mlp.down_proj.weight": "mlp.w_down.weight",
    }
    mapped_suffix = suffix_map.get(suffix)
    return f"transformer.h.{layer}.{mapped_suffix}" if mapped_suffix else None


def convert_weights(model_name, config, settings, output_path):
    model_type = settings["model_type"]
    if config["model_type"] != model_type:
        raise ValueError(f"Unexpected architecture {config['model_type']} for {model_name}")
    if config["num_attention_heads"] % config["num_key_value_heads"]:
        raise ValueError("Attention heads must be divisible by key/value heads")

    tensors = []
    with safe_open(MODEL_DIR / model_name / "model.safetensors",
                   framework="pt", device="cpu") as source:
        for source_name in source.keys():
            target_name = remap_name(source_name, model_type)
            if target_name is None:
                if source_name.endswith("lm_head.weight") and config.get(
                    "tie_word_embeddings", False
                ):
                    continue
                if source_name.endswith(".bias"):
                    raise ValueError(f"Unsupported bias tensor in {model_name}: {source_name}")
                continue
            tensor = source.get_tensor(source_name)
            if target_name.startswith("transformer.h.") and any(
                marker in target_name for marker in (
                    ".q_proj.", ".k_proj.", ".v_proj.", ".o_proj.",
                    ".w_gate.", ".w_up.", ".w_down.",
                )
            ):
                tensor = tensor.transpose(0, 1).contiguous()
            tensors.append((target_name, tensor))

    if not any(name == "transformer.wte.weight" for name, _ in tensors):
        raise ValueError(f"{model_name} is missing token embeddings")
    if not any(name == "transformer.ln_f.weight" for name, _ in tensors):
        raise ValueError(f"{model_name} is missing its final normalization")

    context = settings["context"]
    head_dim = config.get(
        "head_dim", config["hidden_size"] // config["num_attention_heads"]
    )
    version = 5 if model_type == "microbanana" else (
        4 if settings["qwen_norm"] else 3
    )
    with output_path.open("wb") as output:
        output.write(b"BNM1")
        output.write(struct.pack(
            ">9I2f3I",
            version,
            config["num_hidden_layers"],
            config["vocab_size"],
            context,
            config["hidden_size"],
            config["num_attention_heads"],
            config["num_key_value_heads"],
            config["intermediate_size"],
            head_dim,
            float(config.get(
                "rope_theta", config.get("rope_parameters", {}).get("rope_theta", 10000.0)
            )),
            float(config["rms_norm_eps"]),
            config["bos_token_id"],
            config["eos_token_id"],
            len(tensors),
        ))
        for name, tensor in tensors:
            is_norm = name.endswith((
                "ln_1.weight", "ln_2.weight", "ln_f.weight",
                "q_norm.weight", "k_norm.weight",
            ))
            if is_norm:
                dtype, scale = 1, 1.0
                values = tensor.detach().cpu().float().numpy().astype(">f4")
            else:
                dtype = 2
                values, scale = quantize_i8(tensor)
                values = values.astype(np.int8)
            name_bytes = name.encode("utf-8")
            raw = values.tobytes(order="C")
            output.write(struct.pack(">HBB", len(name_bytes), dtype, tensor.ndim))
            output.write(name_bytes)
            for dimension in tensor.shape:
                output.write(struct.pack(">I", dimension))
            output.write(struct.pack(">fI", scale, len(raw)))
            output.write(raw)
    return sum(tensor.numel() for _, tensor in tensors)


def convert_tokenizer(model_name, config, settings, output_path):
    tokenizer_data = json.loads(
        (MODEL_DIR / model_name / "tokenizer.json").read_text(encoding="utf-8")
    )
    model = tokenizer_data["model"]
    if model.get("type") != "BPE":
        raise ValueError(f"Expected a BPE tokenizer for {model_name}")
    vocab = model["vocab"]
    if len(vocab) != config["vocab_size"]:
        raise ValueError(f"Tokenizer/config vocab size mismatch for {model_name}")
    id_to_text = [None] * len(vocab)
    for token, token_id in vocab.items():
        id_to_text[token_id] = token
    special_ids = {
        item["id"] for item in tokenizer_data.get("added_tokens", [])
        if item.get("special")
    }
    special_ids.update(
        token_id for token, token_id in vocab.items()
        if token.startswith("<|") and token.endswith("|>")
    )
    token_to_id = {token: token_id for token, token_id in vocab.items()}
    merges = []
    for merge in model["merges"]:
        if isinstance(merge, str):
            left, right = merge.split(" ", 1)
        else:
            left, right = merge
        result = left + right
        if left not in token_to_id or right not in token_to_id or result not in token_to_id:
            raise ValueError(f"Invalid BPE merge in {model_name}: {merge!r}")
        merges.append((token_to_id[left], token_to_id[right], token_to_id[result]))

    mapping = bytelevel_map()
    with output_path.open("wb") as output:
        output.write(b"TKB3")
        output.write(struct.pack(
            ">5I", len(id_to_text), len(merges), len(special_ids),
            config["eos_token_id"], int(settings["digit_aware"]),
        ))
        for token_id, token in enumerate(id_to_text):
            if token is None:
                raise ValueError(f"Tokenizer has a missing id: {model_name}:{token_id}")
            is_special = token_id in special_ids
            token_bytes = token.encode("utf-8") if is_special else bytelevel_token(
                token, mapping
            )
            if len(token_bytes) > 0xFFFF:
                raise ValueError(f"Tokenizer token too long: {model_name}:{token_id}")
            output.write(struct.pack(">BH", int(is_special), len(token_bytes)))
            output.write(token_bytes)
        for left, right, result in merges:
            output.write(struct.pack(">HHH", left, right, result))


def main():
    OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
    for model_name, settings in MODEL_SETTINGS.items():
        config = json.loads(
            (MODEL_DIR / model_name / "config.json").read_text(encoding="utf-8")
        )
        weight_path = OUTPUT_DIR / f"{model_name}-weights.bin"
        tokenizer_path = OUTPUT_DIR / f"{model_name}-tokenizer.bin"
        parameter_count = convert_weights(model_name, config, settings, weight_path)
        convert_tokenizer(model_name, config, settings, tokenizer_path)
        print(
            f"{model_name}: {parameter_count:,} parameters, "
            f"context {settings['context']}, "
            f"weights {weight_path.stat().st_size:,} bytes, "
            f"tokenizer {tokenizer_path.stat().st_size:,} bytes"
        )


if __name__ == "__main__":
    main()
