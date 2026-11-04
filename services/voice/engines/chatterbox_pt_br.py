#!/usr/bin/env python3
"""Isolated CLI boundary for the official Chatterbox V3 PT-BR model."""

import argparse
import contextlib
import json
import os
import sys
import time
from pathlib import Path


MODEL_ID = "ResembleAI/Chatterbox-Multilingual-pt-br"
SPACE_REVISION = "9e515821e826e207cd617a0fdd0223899ed108ea"


def parser() -> argparse.ArgumentParser:
    result = argparse.ArgumentParser()
    result.add_argument("--describe", action="store_true")
    result.add_argument("--request-json", type=Path)
    result.add_argument("--text")
    result.add_argument("--reference", type=Path)
    result.add_argument("--output", type=Path)
    result.add_argument("--device", choices=("auto", "cpu", "cuda"), default="auto")
    result.add_argument("--temperature", type=float, default=0.8)
    result.add_argument("--exaggeration", type=float, default=0.5)
    result.add_argument("--cfg-weight", type=float, default=0.5)
    return result


def describe() -> dict:
    return {
        "engine": "chatterbox-v3-pt-br",
        "model": MODEL_ID,
        "locale": "pt-BR",
        "language_id": "pt",
        "reference_audio_required": True,
        "reference_transcript_required": False,
        "watermarked_output": True,
        "space_revision": SPACE_REVISION,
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
    if request is None and (not args.text or not args.reference or not args.output):
        parser().error("--text, --reference e --output são obrigatórios")
    if request is None and len(args.text) > 300:
        parser().error("--text aceita no máximo 300 caracteres por segmento")
    if not args.reference.is_file():
        parser().error("arquivo de referência não encontrado")
    if not 0.05 <= args.temperature <= 5:
        parser().error("--temperature deve ficar entre 0.05 e 5")
    if not 0.25 <= args.exaggeration <= 2:
        parser().error("--exaggeration deve ficar entre 0.25 e 2")
    if not 0.2 <= args.cfg_weight <= 1:
        parser().error("--cfg-weight deve ficar entre 0.2 e 1")

    model_root = Path(
        os.getenv(
            "CHATTERBOX_PT_BR_ROOT",
            Path(__file__).resolve().parents[3] / "var/models/chatterbox-pt-br-space",
        )
    ).resolve()
    if not (model_root / "chatterbox/src/chatterbox/tts.py").is_file():
        raise SystemExit("Chatterbox PT-BR não preparado; execute scripts/bootstrap_chatterbox.sh")
    sys.path.insert(0, str(model_root))

    import soundfile as sf
    import torch
    from chatterbox.src.chatterbox.tts import ChatterboxTTS

    device = args.device
    if device == "auto":
        device = "cuda" if torch.cuda.is_available() else "cpu"
    started = time.monotonic()
    with contextlib.redirect_stdout(sys.stderr):
        model = ChatterboxTTS.from_pretrained(device)
    loaded = time.monotonic()
    items = request["items"] if request else [{"text": args.text, "output": str(args.output)}]
    durations = []
    for item in items:
        if not item["text"] or len(item["text"]) > 300:
            raise SystemExit("cada trecho deve conter entre 1 e 300 caracteres")
        with contextlib.redirect_stdout(sys.stderr):
            wav = model.generate(
                item["text"], audio_prompt_path=str(args.reference.resolve()),
                exaggeration=args.exaggeration, temperature=args.temperature,
                cfg_weight=args.cfg_weight, language_id="pt",
            )
        output = Path(item["output"])
        output.parent.mkdir(parents=True, exist_ok=True)
        sf.write(output, wav.squeeze(0).cpu().numpy(), model.sr, subtype="PCM_16")
        durations.append(sf.info(output).duration)
    finished = time.monotonic()
    duration = sum(durations)
    print(
        json.dumps(
            {
                **describe(),
                "device": device,
                "outputs": len(items),
                "audio_seconds": round(duration, 3),
                "load_seconds": round(loaded - started, 3),
                "generation_seconds": round(finished - loaded, 3),
                "realtime_factor": round((finished - loaded) / duration, 3),
            },
            ensure_ascii=False,
        )
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
