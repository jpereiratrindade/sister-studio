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
    from .hardware import detect_hardware_profile, apply_runtime_tuning, get_gpu_info
    from .inference_progress import QwenProgress
    from .transcription_progress import TranscriptionProgress
    from .model_download import resolve_qwen_snapshot, local_qwen_snapshot
    from .gpu_control import GpuControl, configuration as gpu_control_configuration
    from .gpu_control import before_step as gpu_before_step, after_step as gpu_after_step
except ImportError:
    from hardware import detect_hardware_profile, apply_runtime_tuning, get_gpu_info
    from inference_progress import QwenProgress
    from transcription_progress import TranscriptionProgress
    from model_download import resolve_qwen_snapshot, local_qwen_snapshot
    from gpu_control import GpuControl, configuration as gpu_control_configuration
    from gpu_control import before_step as gpu_before_step, after_step as gpu_after_step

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
    engine: str = Field(..., description="Engine ID: qwen3-tts-*")
    reference: str = Field(..., description="Absolute path to canonical reference WAV")
    reference_text: str = Field("", description="Exact reference transcript (mandatory for Qwen)")
    temperature: float = Field(0.7, ge=0.05, le=5.0)
    non_streaming_mode: bool = Field(True, description="Present the complete text before decoding instead of simulated streaming")
    reference_confirmed: bool = False
    cfg_weight: float = Field(0.5, ge=0.2, le=1.0)
    exaggeration: float = Field(0.5, ge=0.25, le=2.0)
    items: list[SynthesisItem]
    cancel_file: str = ""


class CustomVoiceItem(BaseModel):
    text: str
    output: str
    instruct: str = ""


class CustomVoiceRequest(BaseModel):
    engine: str = Field("qwen3-tts-0.6b-customvoice", description="CustomVoice engine ID")
    speaker: str = Field("Serena", description="Preset speaker name (Serena, Vivian, Uncle_Fu)")
    language: str = Field("Chinese", description="Target language (e.g. Chinese)")
    temperature: float = Field(0.7, ge=0.05, le=5.0)
    non_streaming_mode: bool = Field(True, description="Present the complete text before decoding instead of simulated streaming")
    items: list[CustomVoiceItem]
    cancel_file: str = ""


class TranscribeRequest(BaseModel):
    cancel_file: str = ""
    audio_path: str = Field(..., description="Absolute path to WAV audio file")
    language: str = Field("portuguese", description="Spoken language ID")
    word_timestamps: bool = False


class QualityRequest(BaseModel):
    reference: str
    candidate: str
    transcribe: bool = False


class SpeakerWindow(BaseModel):
    start_seconds: float | None = Field(None, ge=0, le=10800)
    end_seconds: float | None = Field(None, ge=0, le=10800)


class SpeakerFeaturesRequest(BaseModel):
    cancel_file: str = ""
    audio_path: str
    references: list[str] = Field(max_length=12)
    windows: list[SpeakerWindow] = Field(max_length=12000)


@app.post("/speaker-features")
def speaker_features(req: SpeakerFeaturesRequest):
    """Inference only: selection, segmentation and identity suggestions belong to C++."""
    if not _SYNTHESIS_LOCK.acquire(blocking=False):
        raise HTTPException(status_code=503, detail="Motor ocupado; tente novamente após a síntese.")
    try:
        import numpy as np
        import torch
        from scipy.signal import resample_poly
        from math import gcd
        from transformers import Wav2Vec2FeatureExtractor, WavLMForXVector
        progress = TranscriptionProgress(req.cancel_file, ROOT_DIR / "var/run/transcription_jobs")
        model_id = "microsoft/wavlm-base-plus-sv"
        if "speaker-wavlm" not in _MODELS:
            _MODELS["speaker-wavlm"] = (
                Wav2Vec2FeatureExtractor.from_pretrained(model_id),
                WavLMForXVector.from_pretrained(model_id).eval(),
            )
        extractor, encoder = _MODELS["speaker-wavlm"]

        def extract(path, start, end):
            progress.check()
            if start is None or end is None or not 1.5 <= end - start <= 20:
                return {"available": False}
            try:
                info = sf.info(path)
                if end > info.duration + .001:
                    return {"available": False}
                audio, rate = sf.read(path, start=int(start * info.samplerate),
                                      frames=int((end - start) * info.samplerate),
                                      dtype="float32", always_2d=True)
                audio = audio.mean(axis=1)
                if len(audio) < rate * 1.5 or not np.all(np.isfinite(audio)) or float(np.sqrt(np.mean(audio ** 2))) < 1e-5:
                    return {"available": False}
                factor = gcd(rate, 16000)
                audio = resample_poly(audio, 16000 // factor, rate // factor)
                inputs = extractor(audio, sampling_rate=16000, return_tensors="pt")
                with torch.inference_mode():
                    embedding = encoder(**inputs).embeddings[0].cpu().tolist()
                return {"available": True, "embedding": embedding}
            except Exception as exc:
                print(f"Speaker features unavailable: {type(exc).__name__}", file=sys.stderr)
                return {"available": False}

        references = []
        for path in req.references:
            progress.check()
            try:
                references.append(extract(path, 0, min(20, sf.info(path).duration)))
            except Exception:
                references.append({"available": False})
        windows = []
        total = len(req.windows)
        progress.update("speakers", 0, total)
        for index, window in enumerate(req.windows):
            progress.check()
            windows.append(extract(req.audio_path, window.start_seconds, window.end_seconds)
                           if window.start_seconds is not None and window.end_seconds is not None
                           and window.end_seconds - window.start_seconds <= 4 else {"available": False})
            progress.update("speakers", index + 1, total)
        return {"model": model_id, "revision": getattr(encoder.config, "_commit_hash", None),
                "references": references, "windows": windows}
    finally:
        _SYNTHESIS_LOCK.release()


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


def load_qwen_models_registry() -> dict[str, str]:
    models = {
        "qwen3-tts-1.7b-base": "Qwen/Qwen3-TTS-12Hz-1.7B-Base",
        "qwen3-tts-0.6b-base": "Qwen/Qwen3-TTS-12Hz-0.6B-Base",
    }
    config_file = ROOT_DIR / "config/voice_models.json"
    if config_file.is_file():
        try:
            import json
            cfg = json.loads(config_file.read_text(encoding="utf-8"))
            for entry in cfg.get("models", []):
                mid = entry.get("id")
                repo = entry.get("repo")
                if mid and repo and entry.get("engine_family") == "qwen3-tts":
                    models[mid] = repo
        except Exception:
            pass

    env_models = os.environ.get("SISTER_VOICE_MODELS", "").strip()
    if env_models:
        try:
            import json
            parsed = json.loads(env_models)
            if isinstance(parsed, dict):
                models.update(parsed)
        except Exception:
            for item in env_models.split(","):
                if "=" in item:
                    k, v = item.split("=", 1)
                    models[k.strip()] = v.strip()

    return models


QWEN_MODELS = load_qwen_models_registry()
_HARDWARE_PROFILE = detect_hardware_profile()
apply_runtime_tuning(_HARDWARE_PROFILE)


def get_qwen_model(engine="qwen3-tts-1.7b-base", progress=None):
    global QWEN_MODELS
    if engine not in QWEN_MODELS:
        QWEN_MODELS = load_qwen_models_registry()
    if engine not in QWEN_MODELS:
        raise HTTPException(status_code=400, detail=f"Modelo Qwen3-TTS não suportado: {engine}")

    if engine not in _MODELS:
        import gc
        import torch

        has_cuda = torch.cuda.is_available()
        allow_residency = _HARDWARE_PROFILE.get("allow_model_residency", False)
        free_vram_mb = 0.0
        if has_cuda:
            props = torch.cuda.get_device_properties(0)
            reserved = torch.cuda.memory_reserved(0)
            free_vram_mb = (props.total_memory - reserved) / (1024 * 1024)

        if not allow_residency or free_vram_mb < 3500:
            for other in list(_MODELS.keys()):
                if other != engine:
                    _MODELS.pop(other, None)
            gc.collect()
            if has_cuda:
                torch.cuda.empty_cache()

        started = time.monotonic()
        with contextlib.redirect_stdout(sys.stderr):
            from qwen_tts import Qwen3TTSModel

            snapshot = resolve_qwen_snapshot(QWEN_MODELS[engine], progress)
            if progress:
                progress.update("loading")

            device = "cuda:0" if has_cuda else "cpu"
            if has_cuda:
                target_dtype = _HARDWARE_PROFILE.get("default_dtype", "bfloat16")
                dtype = torch.bfloat16 if target_dtype == "bfloat16" else torch.float16
            else:
                dtype = torch.float32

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


def get_whisper_pipeline():
    default_whisper = _HARDWARE_PROFILE.get("recommended_asr", "openai/whisper-large-v3-turbo")
    model_name = os.environ.get("WHISPER_MODEL", default_whisper)
    if "whisper" not in _MODELS:
        import gc
        import torch

        allow_residency = _HARDWARE_PROFILE.get("allow_model_residency", False)
        if not allow_residency:
            for engine in list(_MODELS.keys()):
                _MODELS.pop(engine, None)
            gc.collect()
            if torch.cuda.is_available():
                torch.cuda.empty_cache()

        started = time.monotonic()
        with contextlib.redirect_stdout(sys.stderr):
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
    gpu_data = get_gpu_info()
    return {
        "status": "ok",
        "service": "voice-inference-worker",
        "loaded_models": list(_MODELS.keys()),
        "gpu_available": gpu_data["available"],
        "device": gpu_data["name"] if gpu_data["available"] else "cpu",
        "vram_allocated_mb": gpu_data["vram_allocated_mb"],
        "hardware_profile": _HARDWARE_PROFILE,
        "busy": _SYNTHESIS_LOCK.locked(),
        "gpu_control": gpu_control_configuration(),
    }


@app.get("/hardware")
def hardware_status():
    gpu_data = get_gpu_info()
    profile = dict(_HARDWARE_PROFILE)
    profile["gpu"] = gpu_data
    return profile


@app.get("/models")
def list_supported_models():
    models_registry = load_qwen_models_registry()
    items = []
    for model_id, repo in models_registry.items():
        cached = local_qwen_snapshot(repo) is not None
        items.append({
            "id": model_id,
            "repo": repo,
            "engine_family": "qwen3-tts",
            "downloaded": cached,
            "loaded": model_id in _MODELS,
            "load_time_seconds": _MODEL_LOAD_TIMES.get(model_id),
        })
    return {"models": items, "hardware_profile": _HARDWARE_PROFILE}


@app.post("/synthesize")
def synthesize(req: SynthesisRequest):
    # Model initialization, RNG state and inference are shared within the worker.
    if not _SYNTHESIS_LOCK.acquire(blocking=False):
        raise HTTPException(status_code=503, detail="Motor ocupado com outra síntese. Aguarde a conclusão.")
    try:
        with GpuControl(_HARDWARE_PROFILE.get('gpu', {}).get('available', False)):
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
        # The product reviews this exact pair; never replace it with a legacy ASR crop.
        actual_ref, actual_txt = ref_path, req.reference_text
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
                                        "selection": "full_reference",
                                        "confirmation": "user_reported_audio_text_match" if req.reference_confirmed else "not_confirmed",
                                        "transcript_source": "user_confirmed_for_generation" if req.reference_confirmed else "profile_transcript_provenance_unknown"},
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


def _resolve_custom_speaker(model: Any, requested: str) -> str:
    supported_fn = getattr(model, "get_supported_speakers", None)
    if not callable(supported_fn):
        return requested
    supported = [str(s) for s in (supported_fn() or [])]
    if not supported:
        return requested
    mapping = {name.lower(): name for name in supported}
    resolved = mapping.get(requested.strip().lower())
    if resolved is None:
        raise HTTPException(
            status_code=400,
            detail=f"Locutor '{requested}' indisponível no modelo. Opções: {', '.join(supported)}",
        )
    return resolved


@app.post("/synthesize_custom_voice")
def synthesize_custom_voice(req: CustomVoiceRequest):
    """Synthesize preset-speaker speech (e.g., native Mandarin) without voice cloning."""
    if not _SYNTHESIS_LOCK.acquire(blocking=False):
        raise HTTPException(status_code=503, detail="Motor ocupado com outra síntese. Aguarde a conclusão.")
    try:
        with GpuControl(_HARDWARE_PROFILE.get('gpu', {}).get('available', False)):
            return _synthesize_custom_voice(req)
    finally:
        _SYNTHESIS_LOCK.release()


def _synthesize_custom_voice(req: CustomVoiceRequest):
    if req.engine not in QWEN_MODELS:
        raise HTTPException(status_code=400, detail=f"Motor {req.engine} não suportado pelo worker.")
    if not req.items:
        raise HTTPException(status_code=400, detail="Nenhum item informado para síntese.")

    was_cached = req.engine in _MODELS
    started_gen = time.monotonic()
    progress = QwenProgress(
        req.cancel_file,
        (ROOT_DIR / "var/run/voice_jobs", ROOT_DIR / "var/learning/tmp"),
        len(req.items),
    )
    model = get_qwen_model(req.engine, progress)
    if not callable(getattr(model, "generate_custom_voice", None)):
        raise HTTPException(status_code=400, detail=f"Modelo {req.engine} não suporta CustomVoice.")

    resolved_speaker = _resolve_custom_speaker(model, req.speaker)
    merge = getattr(model, "_merge_generate_kwargs", None)
    generation_parameters = merge(temperature=req.temperature) if callable(merge) else {"temperature": req.temperature}
    talker = model.model.talker
    hooks = [talker.register_forward_pre_hook(progress.before_step),
             talker.register_forward_hook(progress.after_step)]
    durations = []
    try:
        for index, item in enumerate(req.items):
            progress.begin(index)
            import torch
            torch.manual_seed(42)
            instruct_value = item.instruct.strip() or None
            with contextlib.redirect_stdout(sys.stderr):
                wavs, sample_rate = model.generate_custom_voice(
                    text=item.text,
                    speaker=resolved_speaker,
                    language=req.language,
                    instruct=instruct_value,
                    non_streaming_mode=req.non_streaming_mode,
                    **generation_parameters,
                )
            progress.check()
            out_path = Path(item.output)
            out_path.parent.mkdir(parents=True, exist_ok=True)
            sf.write(out_path, wavs[0], sample_rate, subtype="PCM_16")
            durations.append(sf.info(out_path).duration)
            progress.finish_item(index)
    except HTTPException:
        for item in req.items:
            Path(item.output).unlink(missing_ok=True)
        raise
    finally:
        for hook in hooks:
            hook.remove()

    finished = time.monotonic()
    total_audio_seconds = sum(durations)
    gen_seconds = round(finished - started_gen, 3)
    load_seconds = 0.0 if was_cached else round(_MODEL_LOAD_TIMES.get(req.engine, 0.0), 3)
    return {
        "engine": req.engine,
        "speaker": resolved_speaker,
        "language": req.language,
        "model": _MODEL_METADATA.get(req.engine, {"repository": QWEN_MODELS[req.engine], "revision": None}),
        "outputs": len(req.items),
        "audio_seconds": round(total_audio_seconds, 3),
        "load_seconds": load_seconds,
        "generation_seconds": gen_seconds,
        "cached_model": was_cached,
    }


@app.post("/transcribe")
def transcribe(req: TranscribeRequest):
    if not _SYNTHESIS_LOCK.acquire(blocking=False):
        raise HTTPException(status_code=503, detail="Motor ocupado; aguarde a inferência terminar.")
    try:
        with GpuControl(_HARDWARE_PROFILE.get('gpu', {}).get('available', False)):
            return _transcribe(req)
    finally:
        _SYNTHESIS_LOCK.release()


def _transcribe(req: TranscribeRequest):
    # Also cover quality evaluation, which calls this helper directly.
    with GpuControl(_HARDWARE_PROFILE.get('gpu', {}).get('available', False)):
        return _transcribe_inference(req)


def _transcribe_inference(req: TranscribeRequest):
    audio_path = Path(req.audio_path)
    if not audio_path.is_file():
        raise HTTPException(status_code=400, detail="Arquivo de áudio não encontrado.")

    started = time.monotonic()
    progress = TranscriptionProgress(req.cancel_file, ROOT_DIR / "var/run/transcription_jobs")
    asr = get_whisper_pipeline()
    import torch

    gen_kwargs = {"task": "transcribe"}
    if req.language and req.language not in ("auto", "detect"):
        gen_kwargs["language"] = req.language

    # Eager Whisper attention (especially word alignment) can exhaust a 24 GB
    # GPU with eight 30-second windows. Keep inference memory bounded per window.
    batch_size = 1
    # Decode locally with libsndfile: the isolated inference image need not ship
    # FFmpeg. Passing a filename delegates decoding to transformers' FFmpeg CLI.
    from math import gcd
    from scipy.signal import resample_poly
    audio, rate = sf.read(str(audio_path), dtype="float32", always_2d=True)
    audio = audio.mean(axis=1)
    target_rate = asr.feature_extractor.sampling_rate
    if rate != target_rate:
        factor = gcd(rate, target_rate)
        audio = resample_poly(audio, target_rate // factor, rate // factor)
    progress.update("transcribing")
    # Pacing also applies to calls without a cancellation/progress file.
    original_forward = asr._forward
    completed = 0
    def monitored_forward(*args, **kwargs):
        nonlocal completed
        progress.check()
        gpu_before_step(progress.check)
        result = original_forward(*args, **kwargs)
        gpu_after_step(progress.check)
        completed += 1
        progress.update("transcribing", completed)
        return result
    hook = None
    try:
        asr._forward = monitored_forward
        if req.cancel_file:
            hook = asr.model.get_decoder().register_forward_pre_hook(progress.check)
        with contextlib.redirect_stdout(sys.stderr):
            res = asr(
                {"raw": audio, "sampling_rate": target_rate},
                generate_kwargs=gen_kwargs,
                return_timestamps="word" if req.word_timestamps else True,
                chunk_length_s=30,
                batch_size=batch_size,
            )
    finally:
        if original_forward is not None:
            asr._forward = original_forward
        if hook is not None:
            hook.remove()
    progress.update("finalizing")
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
