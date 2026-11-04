#!/usr/bin/env python3
"""CLI inference boundary for Qwen3-TTS 1.7B Base voice cloning."""

import argparse
import contextlib
import json
import sys
import time
from pathlib import Path


MODEL_ID = "Qwen/Qwen3-TTS-12Hz-1.7B-Base"


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser()
    result.add_argument("--describe", action="store_true")
    result.add_argument("--text")
    result.add_argument("--reference", type=Path)
    result.add_argument("--reference-text")
    result.add_argument("--output", type=Path)
    result.add_argument("--device", choices=("cpu", "cuda"), default="cuda")
    return result


def describe() -> dict:
    return {
        "engine": "qwen3-tts-1.7b-base",
        "model": MODEL_ID,
        "locale": "pt",
        "reference_audio_required": True,
        "reference_transcript_required": True,
        "watermarked_output": False,
    }


def main() -> int:
    args = parser().parse_args()
    if args.describe:
        print(json.dumps(describe(), ensure_ascii=False))
        return 0
    if not all((args.text, args.reference, args.reference_text, args.output)):
        parser().error(
            "--text, --reference, --reference-text e --output são obrigatórios"
        )
    if not args.reference.is_file():
        parser().error("arquivo de referência não encontrado")

    import soundfile as sf
    import torch
    from qwen_tts import Qwen3TTSModel

    if args.device == "cuda" and not torch.cuda.is_available():
        raise SystemExit("GPU ROCm/CUDA indisponível")
    dtype = torch.bfloat16 if args.device == "cuda" else torch.float32
    started = time.monotonic()
    with contextlib.redirect_stdout(sys.stderr):
        model = Qwen3TTSModel.from_pretrained(
            MODEL_ID,
            device_map="cuda:0" if args.device == "cuda" else "cpu",
            dtype=dtype,
            attn_implementation="sdpa",
        )
    loaded = time.monotonic()
    with contextlib.redirect_stdout(sys.stderr):
        wavs, sample_rate = model.generate_voice_clone(
            text=args.text,
            language="Portuguese",
            ref_audio=str(args.reference.resolve()),
            ref_text=args.reference_text,
        )
    args.output.parent.mkdir(parents=True, exist_ok=True)
    sf.write(args.output, wavs[0], sample_rate, subtype="PCM_16")
    finished = time.monotonic()
    duration = sf.info(args.output).duration
    print(json.dumps({
        **describe(),
        "device": args.device,
        "output": str(args.output.resolve()),
        "audio_seconds": round(duration, 3),
        "load_seconds": round(loaded - started, 3),
        "generation_seconds": round(finished - loaded, 3),
        "realtime_factor": round((finished - loaded) / duration, 3),
    }, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
