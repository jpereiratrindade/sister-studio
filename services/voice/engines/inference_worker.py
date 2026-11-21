#!/usr/bin/env python3
"""Persistent inference worker daemon for Sister-Studio neural voice engines.

Eliminates cold-start model loading overhead across syntheses by keeping
one Qwen3-TTS variant and evaluation models in memory. Communicates via
UNIX Domain Socket (default: var/run/voice_worker.sock).
"""

import argparse
import contextlib
import hashlib
import importlib.metadata
import os
import platform
# HTTP chunk callbacks allow downloads to honor the current inference cancellation.
os.environ.setdefault("HF_HUB_DISABLE_XET", "1")
import signal
import sys
import threading
import time
from pathlib import Path
from typing import Any

import soundfile as sf
import uvicorn
from fastapi import FastAPI, HTTPException
from pydantic import BaseModel, Field

try:
    from .inference_progress import QwenProgress
    from .model_download import resolve_qwen_snapshot
except ImportError:
    from inference_progress import QwenProgress
    from model_download import resolve_qwen_snapshot

ROOT_DIR = Path(__file__).resolve().parents[3]
_ADAPTER_SHA256 = hashlib.sha256(Path(__file__).read_bytes()).hexdigest()
DEFAULT_SOCKET = ROOT_DIR / "var/run/voice_worker.sock"

app = FastAPI(title="Sister-Studio Voice Inference Worker", version="1.0.0")

# In-memory model registry
_MODELS: dict[str, Any] = {}
_MODEL_LOAD_TIMES: dict[str, float] = {}
_MODEL_METADATA: dict[str, dict] = {}
_SYNTHESIS_LOCK = threading.Lock()


class SynthesisItem(BaseModel):
    text: str
    output: str


class SynthesisRequest(BaseModel):
    engine: str = Field(..., description="Engine ID: qwen3-tts-1.7b-base or chatterbox-v3-pt-br")
    reference: str = Field(..., description="Absolute path to canonical reference WAV")
    reference_text: str = Field("", description="Exact reference transcript (mandatory for Qwen)")
    temperature: float = Field(0.7, ge=0.05, le=5.0)
    non_streaming_mode: bool = Field(False, description="Present the complete text before decoding instead of simulated streaming")
    cfg_weight: float = Field(0.5, ge=0.2, le=1.0)
    exaggeration: float = Field(0.5, ge=0.25, le=2.0)
    items: list[SynthesisItem]
    cancel_file: str = ""


class TranscribeRequest(BaseModel):
    audio_path: str = Field(..., description="Absolute path to WAV audio file")
    language: str = Field("portuguese", description="Spoken language ID")
    word_timestamps: bool = False


class QualityRequest(BaseModel):
    reference: str
    candidate: str
    transcribe: bool = False


@app.post("/quality-features")
def quality_features(req: QualityRequest):
    if not _SYNTHESIS_LOCK.acquire(blocking=False):
        raise HTTPException(status_code=503, detail="Motor ocupado; aguarde a síntese terminar.")
    try:
        import numpy as np
        import torch
        import gc
        for engine in QWEN_MODELS:
            _MODELS.pop(engine, None)
        gc.collect()
        if torch.cuda.is_available():
            torch.cuda.empty_cache()
        from scipy.signal import resample_poly
        from math import gcd
        result = {"speaker": {"available": False}, "transcription": {"available": False}}
        try:
            from transformers import Wav2Vec2FeatureExtractor, WavLMForXVector
            model_id = "microsoft/wavlm-base-plus-sv"
            if "speaker-wavlm" not in _MODELS:
                _MODELS["speaker-wavlm"] = (
                    Wav2Vec2FeatureExtractor.from_pretrained(model_id),
                    WavLMForXVector.from_pretrained(model_id).eval(),
                )
            extractor, encoder = _MODELS["speaker-wavlm"]
            embeddings = []
            for path in (req.reference, req.candidate):
                info = sf.info(path)
                audio, rate = sf.read(path, frames=info.samplerate * 20, dtype="float32", always_2d=True)
                audio = audio.mean(axis=1)
                if len(audio) < rate or float(np.sqrt(np.mean(audio ** 2))) < 1e-5:
                    raise ValueError("Insufficient speaker signal")
                factor = gcd(rate, 16000)
                audio = resample_poly(audio, 16000 // factor, rate // factor)
                inputs = extractor(audio, sampling_rate=16000, return_tensors="pt")
                with torch.inference_mode():
                    embedding = encoder(**inputs).embeddings[0].cpu().tolist()
                embeddings.append(embedding)
            result["speaker"] = {
                "available": True, "model": model_id,
                "revision": getattr(encoder.config, "_commit_hash", None),
                "reference_embedding": embeddings[0], "candidate_embedding": embeddings[1],
            }
        except Exception as exc:
            print(f"Speaker evaluation unavailable: {type(exc).__name__}", file=sys.stderr)
        if req.transcribe:
            try:
                transcript = _transcribe(TranscribeRequest(audio_path=req.candidate))
                result["transcription"] = {"available": True, "text": transcript["text"],
                    "model": os.environ.get("WHISPER_MODEL", "openai/whisper-large-v3-turbo")}
            except Exception as exc:
                print(f"Transcription evaluation unavailable: {type(exc).__name__}", file=sys.stderr)
        return result
    finally:
        _SYNTHESIS_LOCK.release()


QWEN_MODELS = {
    "qwen3-tts-1.7b-base": "Qwen/Qwen3-TTS-12Hz-1.7B-Base",
    "qwen3-tts-0.6b-base": "Qwen/Qwen3-TTS-12Hz-0.6B-Base",
}


def get_qwen_model(engine="qwen3-tts-1.7b-base", progress=None):
    if engine not in _MODELS:
        # Keep only one synthesis variant resident on machines with limited RAM.
        import gc
        for other in QWEN_MODELS:
            if other != engine:
                _MODELS.pop(other, None)
        _MODELS.pop("speaker-wavlm", None)
        _MODELS.pop("whisper", None)
        gc.collect()
        started = time.monotonic()
        with contextlib.redirect_stdout(sys.stderr):
            import torch
            from qwen_tts import Qwen3TTSModel

            snapshot = resolve_qwen_snapshot(QWEN_MODELS[engine], progress)
            if progress:
                progress.update("loading")

            has_cuda = torch.cuda.is_available()
            device = "cuda:0" if has_cuda else "cpu"
            dtype = torch.bfloat16 if has_cuda else torch.float32
            model = Qwen3TTSModel.from_pretrained(
                snapshot,
                local_files_only=True,
                device_map=device,
                dtype=dtype,
                attn_implementation="sdpa",
            )
            _MODELS[engine] = model
            _MODEL_METADATA[engine] = {
                "repository": QWEN_MODELS[engine],
                "revision": Path(snapshot).name if Path(snapshot).parent.name == "snapshots" else None,
                "device": device, "dtype": str(dtype), "attention": "sdpa",
            }
            _MODEL_LOAD_TIMES[engine] = time.monotonic() - started
    return _MODELS[engine]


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


def get_whisper_pipeline():
    model_name = os.environ.get("WHISPER_MODEL", "openai/whisper-large-v3-turbo")
    if "whisper" not in _MODELS:
        import gc
        for engine in QWEN_MODELS:
            _MODELS.pop(engine, None)
        gc.collect()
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
    # Model initialization, RNG state and inference are shared within the worker.
    if not _SYNTHESIS_LOCK.acquire(blocking=False):
        raise HTTPException(status_code=503, detail="Motor ocupado com outra síntese. Aguarde a conclusão.")
    try:
        return _synthesize(req)
    finally:
        _SYNTHESIS_LOCK.release()


def _synthesize(req: SynthesisRequest):
    ref_path = Path(req.reference)
    if not ref_path.is_file():
        raise HTTPException(status_code=400, detail="Arquivo de referência não encontrado.")

    was_cached = req.engine in _MODELS
    durations = []
    execution = None
    started_gen = time.monotonic()

    if req.engine in QWEN_MODELS:
        if not req.reference_text.strip():
            raise HTTPException(status_code=400, detail="Qwen exige transcrição da referência.")
        ref_stem = ref_path.stem.split(".")[0]
        qwen_wav = ref_path.with_name(f"{ref_stem}.qwen.wav")
        qwen_txt = ref_path.with_name(f"{ref_stem}.qwen.txt")
        use_crop = qwen_wav.is_file() and qwen_txt.is_file() and bool(qwen_txt.read_text(encoding="utf-8").strip())
        actual_ref = qwen_wav if use_crop else ref_path
        actual_txt = qwen_txt.read_text(encoding="utf-8").strip() if use_crop else req.reference_text
        progress = QwenProgress(req.cancel_file, ROOT_DIR / "var/run/voice_jobs", len(req.items))
        model = get_qwen_model(req.engine, progress)
        # Resolve the installed runtime's defaults, rather than guessing them.
        merge = getattr(model, "_merge_generate_kwargs", None)
        generation_parameters = merge(temperature=req.temperature) if callable(merge) else {"temperature": req.temperature}
        versions = {}
        for package in ("torch", "transformers", "qwen-tts", "soundfile"):
            try:
                versions[package] = importlib.metadata.version(package)
            except importlib.metadata.PackageNotFoundError:
                versions[package] = None
        def reference_metadata(path, transcript):
            with path.open("rb") as source:
                digest = hashlib.file_digest(source, "sha256").hexdigest()
            return {"audio_sha256": digest, "duration_seconds": sf.info(path).duration,
                    "transcript": transcript}
        execution = {
            "model": _MODEL_METADATA.get(req.engine, {"repository": QWEN_MODELS[req.engine], "revision": None}),
            "runtime_versions": versions,
            "python_version": platform.python_version(),
            "adapter_sha256": _ADAPTER_SHA256,
            "requested": {"reference": reference_metadata(ref_path, req.reference_text),
                          "parameters": {"temperature": req.temperature,
                                         **({"non_streaming_mode": req.non_streaming_mode}
                                            if "non_streaming_mode" in req.model_fields_set else {})}},
            "effective": {"reference": {**reference_metadata(actual_ref, actual_txt),
                                        "selection": "automatic_asr_crop" if use_crop else "full_reference",
                                        "transcript_source": "automatic_asr_crop" if use_crop else "profile_transcript_provenance_unknown"},
                          "parameters": {**generation_parameters, "language": "Portuguese",
                                         "seed_per_segment": 42, "x_vector_only_mode": False,
                                         "non_streaming_mode": req.non_streaming_mode},
                          "defaults_resolved": callable(merge)},
        }
        talker = model.model.talker
        hooks = [talker.register_forward_pre_hook(progress.before_step),
                 talker.register_forward_hook(progress.after_step)]
        try:
            for index, item in enumerate(req.items):
                progress.begin(index)
                import torch
                torch.manual_seed(42)
                with contextlib.redirect_stdout(sys.stderr):
                    wavs, sample_rate = model.generate_voice_clone(
                        text=item.text, language="Portuguese", ref_audio=str(actual_ref.resolve()), ref_text=actual_txt,
                        x_vector_only_mode=False, non_streaming_mode=req.non_streaming_mode,
                        **generation_parameters,
                    )
                progress.check()
                out_path = Path(item.output)
                out_path.parent.mkdir(parents=True, exist_ok=True)
                sf.write(out_path, wavs[0], sample_rate, subtype="PCM_16")
                durations.append(sf.info(out_path).duration)
                progress.finish_item(index)
            execution["observed_forward_calls"] = progress.completed
        except HTTPException:
            for item in req.items:
                Path(item.output).unlink(missing_ok=True)
            raise
        finally:
            for hook in hooks:
                hook.remove()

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
        "execution": execution,
    }


@app.post("/transcribe")
def transcribe(req: TranscribeRequest):
    if not _SYNTHESIS_LOCK.acquire(blocking=False):
        raise HTTPException(status_code=503, detail="Motor ocupado; aguarde a inferência terminar.")
    try:
        return _transcribe(req)
    finally:
        _SYNTHESIS_LOCK.release()


def _transcribe(req: TranscribeRequest):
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
            return_timestamps="word" if req.word_timestamps else True,
            chunk_length_s=30,
            batch_size=batch_size,
        )
    elapsed = round(time.monotonic() - started, 3)
    duration = round(sf.info(str(audio_path)).duration, 3)

    return {
        "text": res["text"].strip(),
        "chunks": res.get("chunks", []),
        "model": os.environ.get("WHISPER_MODEL", "openai/whisper-large-v3-turbo"),
        "revision": getattr(asr.model.config, "_commit_hash", None)
        if isinstance(getattr(asr.model.config, "_commit_hash", None), str) else None,
        "timestamp_granularity": "word" if req.word_timestamps else "segment",
        "audio_seconds": duration,
        "transcription_seconds": elapsed,
        "realtime_factor": round(elapsed / max(0.001, duration), 3),
    }


def cleanup_socket(socket_path: Path):
    socket_path.unlink(missing_ok=True)


def main():
    parser = argparse.ArgumentParser(description="Sister-Studio Voice Inference Worker")
    parser.add_argument("--uds", type=Path, default=DEFAULT_SOCKET, help="Path to UNIX Domain Socket")
    parser.add_argument("--preload", choices=("none", "qwen", "chatterbox", "all"), default="none")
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
    print(f"Inference Worker pronto no socket: {args.uds}", file=sys.stderr)
    try:
        uvicorn.run(app, uds=str(args.uds), log_level="warning")
    finally:
        cleanup_socket(args.uds)


if __name__ == "__main__":
    main()
