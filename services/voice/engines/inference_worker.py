#!/usr/bin/env python3
"""Persistent inference worker daemon for Sister-Studio neural voice engines.

Eliminates cold-start model loading overhead across syntheses by keeping
Qwen3-TTS 1.7B and Chatterbox PT-BR in GPU/VRAM memory. Communicates via
UNIX Domain Socket (default: var/run/voice_worker.sock).
"""

import argparse
import contextlib
import os
import signal
import sys
import time
from pathlib import Path
from typing import Any

import soundfile as sf
import uvicorn
from fastapi import FastAPI, HTTPException
from pydantic import BaseModel, Field

ROOT_DIR = Path(__file__).resolve().parents[3]
DEFAULT_SOCKET = ROOT_DIR / "var/run/voice_worker.sock"

app = FastAPI(title="Sister-Studio Voice Inference Worker", version="1.0.0")

# In-memory model registry
_MODELS: dict[str, Any] = {}
_MODEL_LOAD_TIMES: dict[str, float] = {}


class SynthesisItem(BaseModel):
    text: str
    output: str


class SynthesisRequest(BaseModel):
    engine: str = Field(..., description="Engine ID: qwen3-tts-1.7b-base, f5-tts-base or chatterbox-v3-pt-br")
    reference: str = Field(..., description="Absolute path to canonical reference WAV")
    reference_text: str = Field("", description="Exact reference transcript (mandatory for Qwen)")
    temperature: float = Field(0.7, ge=0.05, le=5.0)
    cfg_weight: float = Field(0.5, ge=0.2, le=1.0)
    exaggeration: float = Field(0.5, ge=0.25, le=2.0)
    items: list[SynthesisItem]


class TranscribeRequest(BaseModel):
    audio_path: str = Field(..., description="Absolute path to WAV audio file")
    language: str = Field("portuguese", description="Spoken language ID")


def get_qwen_model():
    if "qwen3-tts-1.7b-base" not in _MODELS:
        started = time.monotonic()
        with contextlib.redirect_stdout(sys.stderr):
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

            has_cuda = torch.cuda.is_available()
            device = "cuda:0" if has_cuda else "cpu"
            dtype = torch.bfloat16 if has_cuda else torch.float32
            model = Qwen3TTSModel.from_pretrained(
                "Qwen/Qwen3-TTS-12Hz-1.7B-Base",
                device_map=device,
                dtype=dtype,
                attn_implementation="sdpa",
            )
            _MODELS["qwen3-tts-1.7b-base"] = model
            _MODEL_LOAD_TIMES["qwen3-tts-1.7b-base"] = time.monotonic() - started
    return _MODELS["qwen3-tts-1.7b-base"]


def get_chatterbox_model():
    if "chatterbox-v3-pt-br" not in _MODELS:
        started = time.monotonic()
        with contextlib.redirect_stdout(sys.stderr):
            import torch

            model_root = Path(
                os.environ.get(
                    "CHATTERBOX_PT_BR_ROOT",
                    ROOT_DIR / "var/models/chatterbox-pt-br-space",
                )
            ).resolve()
            if not (model_root / "chatterbox/src/chatterbox/tts.py").is_file():
                raise HTTPException(status_code=503, detail="Chatterbox PT-BR não preparado no disco.")
            if str(model_root) not in sys.path:
                sys.path.insert(0, str(model_root))

            from chatterbox.src.chatterbox.tts import ChatterboxTTS

            device = "cuda" if torch.cuda.is_available() else "cpu"
            model = ChatterboxTTS.from_pretrained(device)
            _MODELS["chatterbox-v3-pt-br"] = model
            _MODEL_LOAD_TIMES["chatterbox-v3-pt-br"] = time.monotonic() - started
    return _MODELS["chatterbox-v3-pt-br"]


def get_f5_model():
    if "f5-tts-base" not in _MODELS:
        started = time.monotonic()
        with contextlib.redirect_stdout(sys.stderr):
            import torch
            from f5_tts.api import F5TTS

            device = "cuda" if torch.cuda.is_available() else "cpu"
            model = F5TTS(device=device)
            _MODELS["f5-tts-base"] = model
            _MODEL_LOAD_TIMES["f5-tts-base"] = time.monotonic() - started
    return _MODELS["f5-tts-base"]


def get_whisper_pipeline():
    model_name = os.environ.get("WHISPER_MODEL", "openai/whisper-large-v3-turbo")
    if "whisper" not in _MODELS:
        started = time.monotonic()
        with contextlib.redirect_stdout(sys.stderr):
            import torch
            from transformers import pipeline

            device = "cuda:0" if torch.cuda.is_available() else "cpu"
            torch_dtype = torch.float16 if torch.cuda.is_available() else torch.float32
            _MODELS["whisper"] = pipeline(
                "automatic-speech-recognition",
                model=model_name,
                device=device,
                torch_dtype=torch_dtype,
                chunk_length_s=30,
            )
            _MODEL_LOAD_TIMES["whisper"] = time.monotonic() - started
    return _MODELS["whisper"]


@app.get("/health")
def health():
    gpu_ok = False
    device_name = "cpu"
    vram_used_mb = 0.0
    try:
        import torch

        gpu_ok = torch.cuda.is_available()
        if gpu_ok:
            device_name = torch.cuda.get_device_name(0)
            vram_used_mb = round(torch.cuda.memory_allocated(0) / (1024 * 1024), 1)
    except Exception:
        pass

    return {
        "status": "ok",
        "service": "voice-inference-worker",
        "loaded_models": list(_MODELS.keys()),
        "gpu_available": gpu_ok,
        "device": device_name,
        "vram_allocated_mb": vram_used_mb,
    }


@app.post("/synthesize")
def synthesize(req: SynthesisRequest):
    ref_path = Path(req.reference)
    if not ref_path.is_file():
        raise HTTPException(status_code=400, detail="Arquivo de referência não encontrado.")

    was_cached = req.engine in _MODELS
    durations = []
    started_gen = time.monotonic()

    if req.engine == "qwen3-tts-1.7b-base":
        if not req.reference_text.strip():
            raise HTTPException(status_code=400, detail="Qwen exige transcrição da referência.")
        ref_stem = ref_path.stem.split(".")[0]
        qwen_wav = ref_path.with_name(f"{ref_stem}.qwen.wav")
        qwen_txt = ref_path.with_name(f"{ref_stem}.qwen.txt")
        actual_ref = str(qwen_wav.resolve()) if qwen_wav.is_file() else str(ref_path.resolve())
        actual_txt = qwen_txt.read_text(encoding="utf-8").strip() if (qwen_wav.is_file() and qwen_txt.is_file()) else req.reference_text
        model = get_qwen_model()
        for item in req.items:
            with contextlib.redirect_stdout(sys.stderr):
                wavs, sample_rate = model.generate_voice_clone(
                    text=item.text,
                    language="Portuguese",
                    ref_audio=actual_ref,
                    ref_text=actual_txt,
                )
            out_path = Path(item.output)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            sf.write(out_path, wavs[0], sample_rate, subtype="PCM_16")
            durations.append(sf.info(out_path).duration)

    elif req.engine == "chatterbox-v3-pt-br":
        model = get_chatterbox_model()
        for item in req.items:
            if not item.text or len(item.text) > 300:
                raise HTTPException(status_code=400, detail="Cada trecho no Chatterbox aceita até 300 caracteres.")
            with contextlib.redirect_stdout(sys.stderr):
                wav = model.generate(
                    item.text,
                    audio_prompt_path=str(ref_path.resolve()),
                    exaggeration=req.exaggeration,
                    temperature=req.temperature,
                    cfg_weight=req.cfg_weight,
                    language_id="pt",
                )
            out_path = Path(item.output)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            sf.write(out_path, wav.squeeze(0).cpu().numpy(), model.sr, subtype="PCM_16")
            durations.append(sf.info(out_path).duration)
    elif req.engine == "f5-tts-base":
        ref_stem = ref_path.stem.split(".")[0]
        qwen_wav = ref_path.with_name(f"{ref_stem}.qwen.wav")
        qwen_txt = ref_path.with_name(f"{ref_stem}.qwen.txt")
        actual_ref = str(qwen_wav.resolve()) if qwen_wav.is_file() else str(ref_path.resolve())
        actual_txt = (
            qwen_txt.read_text(encoding="utf-8").strip()
            if (qwen_wav.is_file() and qwen_txt.is_file())
            else req.reference_text
        )
        model = get_f5_model()
        import torch

        nfe = 16 if not torch.cuda.is_available() else 32
        for item in req.items:
            out_path = Path(item.output)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            with contextlib.redirect_stdout(sys.stderr):
                model.infer(
                    ref_file=actual_ref,
                    ref_text=actual_txt,
                    gen_text=item.text,
                    file_wave=str(out_path),
                    nfe_step=nfe,
                    seed=42,
                )
            durations.append(sf.info(out_path).duration)
    else:
        raise HTTPException(status_code=400, detail=f"Motor {req.engine} não suportado pelo worker.")

    finished = time.monotonic()
    total_audio_seconds = sum(durations)
    gen_seconds = round(finished - started_gen, 3)
    load_seconds = 0.0 if was_cached else round(_MODEL_LOAD_TIMES.get(req.engine, 0.0), 3)

    return {
        "engine": req.engine,
        "outputs": len(req.items),
        "audio_seconds": round(total_audio_seconds, 3),
        "load_seconds": load_seconds,
        "generation_seconds": gen_seconds,
        "realtime_factor": round(gen_seconds / max(0.001, total_audio_seconds), 3),
        "cached_model": was_cached,
    }


@app.post("/transcribe")
def transcribe(req: TranscribeRequest):
    audio_path = Path(req.audio_path)
    if not audio_path.is_file():
        raise HTTPException(status_code=400, detail="Arquivo de áudio não encontrado.")

    started = time.monotonic()
    asr = get_whisper_pipeline()
    import torch

    gen_kwargs = {"task": "transcribe"}
    if req.language and req.language not in ("auto", "detect"):
        gen_kwargs["language"] = req.language

    batch_size = 8 if torch.cuda.is_available() else 4
    with contextlib.redirect_stdout(sys.stderr):
        res = asr(
            str(audio_path),
            generate_kwargs=gen_kwargs,
            return_timestamps=True,
            chunk_length_s=30,
            batch_size=batch_size,
        )
    elapsed = round(time.monotonic() - started, 3)
    duration = round(sf.info(str(audio_path)).duration, 3)

    return {
        "text": res["text"].strip(),
        "chunks": res.get("chunks", []),
        "audio_seconds": duration,
        "transcription_seconds": elapsed,
        "realtime_factor": round(elapsed / max(0.001, duration), 3),
    }


def cleanup_socket(socket_path: Path):
    socket_path.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description="Sister-Studio Voice Inference Worker")
    parser.add_argument("--uds", type=Path, default=DEFAULT_SOCKET, help="Path to UNIX Domain Socket")
    parser.add_argument("--preload", choices=("none", "qwen", "chatterbox", "f5", "all"), default="none")
    args = parser.parse_args()

    args.uds.parent.mkdir(parents=True, exist_ok=True)
    cleanup_socket(args.uds)

    def handle_signal(_sig, _frame):
        cleanup_socket(args.uds)
        sys.exit(0)

    signal.signal(signal.SIGINT, handle_signal)
    signal.signal(signal.SIGTERM, handle_signal)

    if args.preload in ("qwen", "all"):
        print("Pré-carregando Qwen3-TTS 1.7B...", file=sys.stderr)
        get_qwen_model()
    if args.preload in ("chatterbox", "all"):
        print("Pré-carregando Chatterbox PT-BR...", file=sys.stderr)
        get_chatterbox_model()
    if args.preload in ("f5", "all"):
        print("Pré-carregando F5-TTS Base...", file=sys.stderr)
        get_f5_model()

    print(f"Inference Worker pronto no socket: {args.uds}", file=sys.stderr)
    try:
        uvicorn.run(app, uds=str(args.uds), log_level="warning")
    finally:
        cleanup_socket(args.uds)


if __name__ == "__main__":
    main()
