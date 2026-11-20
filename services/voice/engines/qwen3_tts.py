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
    result.add_argument("--request-json", type=Path)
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
    request = None
    if args.request_json:
        request = json.loads(args.request_json.read_text(encoding="utf-8"))
        args.reference = Path(request["reference"])
        args.reference_text = request["reference_text"]
    if request is None and not all((args.text, args.reference, args.reference_text, args.output)):
        parser().error(
            "--text, --reference, --reference-text e --output são obrigatórios"
        )
    if not args.reference.is_file():
        parser().error("arquivo de referência não encontrado")

    with contextlib.redirect_stdout(sys.stderr):
        import soundfile as sf
        import torch
        import transformers.utils.generic as generic
        if hasattr(generic, "check_model_inputs"):
            _orig_cmi = generic.check_model_inputs
            def _compat_check_model_inputs(*args_cmi, **kwargs_cmi):
                if len(args_cmi) == 1 and callable(args_cmi[0]):
                    return _orig_cmi(args_cmi[0])
                return lambda fn: _orig_cmi(fn)
            generic.check_model_inputs = _compat_check_model_inputs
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
    items = request["items"] if request else [{"text": args.text, "output": str(args.output)}]
    durations = []
    for item in items:
        with contextlib.redirect_stdout(sys.stderr):
            wavs, sample_rate = model.generate_voice_clone(
                text=item["text"], language="Portuguese",
                ref_audio=str(args.reference.resolve()), ref_text=args.reference_text,
            )
        output = Path(item["output"])
        output.parent.mkdir(parents=True, exist_ok=True)
        sf.write(output, wavs[0], sample_rate, subtype="PCM_16")
        durations.append(sf.info(output).duration)
    finished = time.monotonic()
    duration = sum(durations)
    print(json.dumps({
        **describe(),
        "device": args.device,
        "outputs": len(items),
        "audio_seconds": round(duration, 3),
        "load_seconds": round(loaded - started, 3),
        "generation_seconds": round(finished - loaded, 3),
        "realtime_factor": round((finished - loaded) / duration, 3),
    }, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
