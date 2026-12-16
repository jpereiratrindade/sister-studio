#!/usr/bin/env python3
"""CLI boundary for Qwen3-TTS CustomVoice preset-speaker synthesis (e.g. Mandarin)."""

from __future__ import annotations

import argparse
import contextlib
import json
import os
import sys
import time
from pathlib import Path
from typing import Any

ROOT_DIR = Path(__file__).resolve().parents[3]
DEFAULT_SOCKET = ROOT_DIR / "var/run/voice_worker.sock"
DEFAULT_MODELS = {
    "qwen3-tts-0.6b-customvoice": {
        "id": "qwen3-tts-0.6b-customvoice",
        "label": "Qwen3-TTS 0.6B CustomVoice · Mandarim",
        "repo": "Qwen/Qwen3-TTS-12Hz-0.6B-CustomVoice",
        "languages": ["chinese", "english"],
        "speakers": ["Serena", "Vivian", "Uncle_Fu"],
    },
    "qwen3-tts-1.7b-customvoice": {
        "id": "qwen3-tts-1.7b-customvoice",
        "label": "Qwen3-TTS 1.7B CustomVoice · Mandarim",
        "repo": "Qwen/Qwen3-TTS-12Hz-1.7B-CustomVoice",
        "languages": ["chinese", "english"],
        "speakers": ["Serena", "Vivian", "Uncle_Fu"],
    },
}


def load_custom_models() -> dict[str, dict[str, Any]]:
    """Load CustomVoice entries from config/voice_models.json with safe defaults."""
    models = {k: dict(v) for k, v in DEFAULT_MODELS.items()}
    cfg_path = ROOT_DIR / "config/voice_models.json"
    if cfg_path.is_file():
        try:
            cfg = json.loads(cfg_path.read_text(encoding="utf-8"))
            for entry in cfg.get("models", []):
                mid = entry.get("id")
                if mid and entry.get("synthesis_mode") == "custom_voice":
                    models[mid] = entry
        except Exception:
            pass
    return models


def describe() -> dict[str, Any]:
    """Return metadata about available CustomVoice Mandarin models and speakers."""
    models = load_custom_models()
    return {
        "mode": "custom_voice",
        "models": list(models.values()),
        "recommended_speakers": ["Serena", "Vivian", "Uncle_Fu"],
        "languages": ["Chinese"],
    }


def _try_worker(payload: dict[str, Any], socket_path: Path) -> dict[str, Any] | None:
    if not socket_path.is_socket():
        return None
    try:
        import httpx
        transport = httpx.HTTPTransport(uds=str(socket_path))
        with httpx.Client(transport=transport, timeout=None) as client:
            health = client.get("http://worker/health", timeout=2.0)
            if health.status_code != 200:
                return None
            resp = client.post("http://worker/synthesize_custom_voice", json=payload, timeout=1200.0)
            if resp.status_code == 200:
                return resp.json()
            detail = resp.text
            try:
                detail = resp.json().get("detail", detail)
            except Exception:
                pass
            raise SystemExit(detail)
    except SystemExit:
        raise
    except Exception:
        return None


def _run_standalone(payload: dict[str, Any], models: dict[str, dict[str, Any]]) -> dict[str, Any]:
    engine = payload.get("engine", "qwen3-tts-0.6b-customvoice")
    if engine not in models:
        raise SystemExit(f"Modelo CustomVoice desconhecido: {engine}")
    repo = models[engine]["repo"]
    speaker = payload.get("speaker", "Serena")
    language = payload.get("language", "Chinese")
    temperature = float(payload.get("temperature", 0.7))
    non_streaming = bool(payload.get("non_streaming_mode", True))
    items = payload.get("items") or []
    if not items:
        raise SystemExit("Nenhum item informado para síntese.")

    sys.path.insert(0, str(Path(__file__).resolve().parent))
    from hardware import detect_hardware_profile, apply_runtime_tuning
    from inference_progress import QwenProgress
    from model_download import resolve_qwen_snapshot

    os.environ.setdefault("HF_HOME", str(ROOT_DIR / "var/models/huggingface"))
    os.environ.setdefault("HF_HUB_DISABLE_XET", "1")
    hw = detect_hardware_profile()
    apply_runtime_tuning(hw)
    progress = QwenProgress(
        payload.get("cancel_file", ""),
        (ROOT_DIR / "var/run/voice_jobs", ROOT_DIR / "var/learning/tmp"),
        len(items),
    )

    with contextlib.redirect_stdout(sys.stderr):
        import soundfile as sf
        import torch
        from qwen_tts import Qwen3TTSModel

        snapshot = resolve_qwen_snapshot(repo, progress)
        progress.update("loading")
        has_cuda = torch.cuda.is_available()
        device = "cuda:0" if has_cuda else "cpu"
        if has_cuda:
            dtype = torch.bfloat16 if hw.get("default_dtype") == "bfloat16" else torch.float16
        else:
            dtype = torch.float32

        started = time.monotonic()
        model = Qwen3TTSModel.from_pretrained(
            snapshot,
            local_files_only=True,
            device_map=device,
            dtype=dtype,
            attn_implementation="sdpa",
        )
        loaded = time.monotonic()

    supported_fn = getattr(model, "get_supported_speakers", None)
    if callable(supported_fn):
        supported = [str(s) for s in (supported_fn() or [])]
        mapping = {s.lower(): s for s in supported}
        if supported and speaker.strip().lower() not in mapping:
            raise SystemExit(f"Locutor '{speaker}' indisponível no modelo. Opções: {', '.join(supported)}")
        if supported:
            speaker = mapping[speaker.strip().lower()]

    merge = getattr(model, "_merge_generate_kwargs", None)
    gen_params = merge(temperature=temperature) if callable(merge) else {"temperature": temperature}
    talker = model.model.talker
    hooks = [
        talker.register_forward_pre_hook(progress.before_step),
        talker.register_forward_hook(progress.after_step),
    ]
    durations = []
    try:
        for idx, item in enumerate(items):
            progress.begin(idx)
            torch.manual_seed(42)
            instruct_value = str(item.get("instruct", "")).strip() or None
            with contextlib.redirect_stdout(sys.stderr):
                wavs, sample_rate = model.generate_custom_voice(
                    text=item["text"],
                    speaker=speaker,
                    language=language,
                    instruct=instruct_value,
                    non_streaming_mode=non_streaming,
                    **gen_params,
                )
            progress.check()
            out_path = Path(item["output"])
            out_path.parent.mkdir(parents=True, exist_ok=True)
            sf.write(out_path, wavs[0], sample_rate, subtype="PCM_16")
            durations.append(sf.info(out_path).duration)
            progress.finish_item(idx)
    except Exception:
        for item in items:
            Path(item["output"]).unlink(missing_ok=True)
        raise
    finally:
        for hook in hooks:
            hook.remove()

    finished = time.monotonic()
    return {
        "engine": engine,
        "speaker": speaker,
        "language": language,
        "model": {"repository": repo, "device": device, "dtype": str(dtype)},
        "outputs": len(items),
        "audio_seconds": round(sum(durations), 3),
        "load_seconds": round(loaded - started, 3),
        "generation_seconds": round(finished - loaded, 3),
        "cached_model": False,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Qwen3-TTS CustomVoice Mandarin CLI")
    ap.add_argument("--describe", action="store_true")
    ap.add_argument("--request-json", type=Path)
    ap.add_argument("--uds", type=Path, default=DEFAULT_SOCKET)
    args = ap.parse_args()

    if args.describe:
        print(json.dumps(describe(), ensure_ascii=False))
        return 0
    if not args.request_json or not args.request_json.is_file():
        ap.error("--request-json é obrigatório")

    payload = json.loads(args.request_json.read_text(encoding="utf-8"))
    models = load_custom_models()
    result = _try_worker(payload, args.uds)
    if result is None:
        result = _run_standalone(payload, models)
    print(json.dumps(result, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

