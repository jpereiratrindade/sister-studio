"""Private EXP01-B worker. C++ owns IPC, job admission and lifecycle."""
import ctypes
import gc
import hashlib
import json
import os
from pathlib import Path
import signal
import sys
import time
from urllib.parse import unquote
import wave

ROOT = Path(__file__).resolve().parents[2]
MODEL = "Qwen/Qwen2-Audio-7B-Instruct"
MAX_SECONDS = 30
IDLE_SECONDS = 180

def measure(path):
    import numpy as np
    with wave.open(str(path), "rb") as wav:
        channels, width, rate, frames = (wav.getnchannels(), wav.getsampwidth(),
                                        wav.getframerate(), wav.getnframes())
        if channels not in (1, 2) or width != 2 or not 8000 <= rate <= 96000:
            raise ValueError("WAV PCM16 mono/stereo, 8–96 kHz required")
        if not 0 < frames <= rate * MAX_SECONDS:
            raise ValueError("duration outside 0–30 seconds")
        raw = wav.readframes(frames)
    if len(raw) != frames * channels * width:
        raise ValueError("truncated WAV")
    samples = np.frombuffer(raw, dtype="<i2").astype(np.float64).reshape(-1, channels) / 32768

    absolute = np.abs(samples)
    rms = float(np.sqrt(np.mean(samples ** 2)))
    clipping_ratio = float(np.mean(absolute >= 0.999))
    silence_ratio = float(np.mean(absolute < 0.01))

    mono = samples.mean(axis=1)
    envelope = np.abs(mono)

    smooth_size = max(1, int(rate * 0.010))
    smooth = np.convolve(
        envelope,
        np.ones(smooth_size) / smooth_size,
        mode="same"
    )

    threshold = max(
        float(np.percentile(smooth, 85)) * 0.45,
        0.03
    )

    refractory = max(1, int(rate * 0.080))
    transient_count = 0
    last_transient = -refractory

    for index in range(1, len(smooth)):
        rising = smooth[index] >= threshold
        previous = smooth[index - 1] < threshold

        if rising and previous and index - last_transient >= refractory:
            transient_count += 1
            last_transient = index

    rms_db = 20 * np.log10(max(float(np.sqrt(np.mean(mono ** 2))), 1e-9))
    peak_db = 20 * np.log10(max(float(np.max(envelope)), 1e-9))
    dynamic_range_db = max(0.0, peak_db - rms_db)

    power = np.mean(abs(np.fft.rfft((samples - samples.mean(axis=0)) *
                                   np.hanning(frames)[:, None], axis=0)) ** 2, axis=1)
    freq = np.fft.rfftfreq(frames, 1 / rate)
    total = float(power.sum())
    peaks = [
        float(np.max(np.abs(block)))
        for block in np.array_split(samples, min(240, frames))
    ]

    spectrum = np.mean(
        abs(np.fft.rfft(
            (samples - samples.mean(axis=0)) *
            np.hanning(frames)[:, None],
            axis=0
        )) ** 2,
        axis=1
    )

    bands = {}
    for name, low, high in (
        ("sub_bass", 20, 60),
        ("bass", 60, 250),
        ("low_mid", 250, 500),
        ("mid", 500, 2000),
        ("high_mid", 2000, 4000),
        ("presence", 4000, 6000),
        ("brilliance", 6000, rate / 2),
    ):
        mask = (freq >= low) & (freq < high)
        bands[name] = float(spectrum[mask].sum()) if mask.any() else 0.0

    total_band_energy = sum(bands.values()) or 1.0
    bands = {
        name: value / total_band_energy
        for name, value in bands.items()
    }

    return {
        "sample_rate_hz": rate, "channels": channels, "duration_s": frames / rate,
        "rms_linear": rms, "peak_linear": float(np.max(np.abs(samples))),
        "dominant_hz": float(freq[int(np.argmax(power))]) if total > 1e-15 else None,
        "centroid_hz": float(np.dot(freq, power) / total) if total > 1e-15 else None,
        "fft_bin_hz": rate / frames,
        "waveform_peak": peaks,
        "energy_bands": bands,
        "diagnostics": {
            "clipping_ratio": clipping_ratio,
            "silence_ratio": silence_ratio,
            "transient_count": transient_count,
            "dynamic_range_db": dynamic_range_db,
            "method": "PCM16 threshold diagnostics; no modification",
        },
        "method": "PCM16, channel power average, DC removal, Hann, FFT",
    }

class Lease:
    """Reuse existing C ABI, only when operator enables cooperative control."""
    def __init__(self):
        self.lib = None
        self.handle = None
        if os.getenv("SISTER_GPU_CONTROL_ENABLED") != "1":
            return
        card = os.getenv("SISTER_GPU_DRM_CARD", "")
        if not card.startswith("card") or not card[4:].isdigit():
            raise RuntimeError("Select dedicated DRM card")
        drm = Path("/sys/class/drm") / card / "device"
        if (drm / "vendor").read_text().strip() != "0x1002" or (
            drm / "device").read_text().strip() != "0x744c":
            raise RuntimeError("DRM card not Navi31")
        default = ROOT / "var/tools/gpu/lib/libsister_gpu_control.so"
        if not default.is_file():
            default = ROOT / "apps/audio/build/libsister_gpu_control.so"
        self.lib = ctypes.CDLL(os.getenv("SISTER_GPU_CONTROL_LIBRARY", str(default)))
        self.lib.sister_gpu_acquire.argtypes = [ctypes.c_char_p, ctypes.c_char_p]
        self.lib.sister_gpu_acquire.restype = ctypes.c_void_p
        for name in ("step_begin", "step_end", "resume", "release"):
            fn = getattr(self.lib, "sister_gpu_" + name)
            fn.argtypes = [ctypes.c_void_p]
            fn.restype = ctypes.c_longlong if name == "step_end" else (
                None if name == "release" else ctypes.c_int)
        self.handle = self.lib.sister_gpu_acquire(b"/sys/class/drm",
                                                  os.fsencode(ROOT / "var/run/gpu"))
        if not self.handle:
            raise RuntimeError("GPU admission denied")
    def begin(self):
        if self.handle and self.lib.sister_gpu_step_begin(self.handle):
            raise RuntimeError("GPU step denied")
    def end(self):
        if self.handle:
            pause = self.lib.sister_gpu_step_end(self.handle)
            if pause < 0:
                raise RuntimeError("GPU step failed")
            time.sleep(pause / 1_000_000)
            if self.lib.sister_gpu_resume(self.handle):
                raise RuntimeError("GPU resume failed")
    def close(self):
        if self.handle:
            self.lib.sister_gpu_release(self.handle)
            self.handle = None

class Runtime:
    def __init__(self):
        self.engine = None
        self.lease = None
    def close(self):
        if self.engine is not None or self.lease is not None:
            import torch
            # If sync fails, do not release the lease while work may be active.
            try:
                torch.cuda.synchronize()
            except Exception:
                # Process exit is the safe fallback; the OS releases the lease.
                os._exit(2)
            self.engine = None
            gc.collect()
            torch.cuda.empty_cache()
            if self.lease:
                self.lease.close()
                self.lease = None
    def semantic(self, path, prompt):
        import torch
        if torch.__version__ != "2.10.0+rocm7.1" or not torch.version.hip or torch.version.cuda:
            raise RuntimeError("ROCm version mismatch")
        if self.engine is None:
            from engine import AudioEngine
            self.lease = Lease()
            self.engine = AudioEngine()
        self.lease.begin()
        torch.cuda.reset_peak_memory_stats(self.engine.gpu)
        start = time.perf_counter()
        response = self.engine.analyze(path, prompt)
        elapsed = time.perf_counter() - start
        self.lease.end()
        if not response.strip():
            raise RuntimeError("empty response")
        return {"state": "complete", "model": MODEL, "text": response,
                "prompt": prompt, "precision": "fp16", "architecture": "gfx1100",
                "elapsed_s": elapsed,
                "peak_allocated_gib": torch.cuda.max_memory_allocated(self.engine.gpu)/1024**3,
                "cooperative_lease": bool(self.lease.handle),
                "classification": "unverified_interpretation"}

def analyze(runtime, directory, mode):
    path = directory / "audio.wav"
    prompt = unquote((directory / "prompt").read_text(), errors="strict")
    if len(prompt) > 1000 or not prompt.strip():
        raise ValueError("invalid prompt")
    with path.open("rb") as stream:
        sha = hashlib.file_digest(stream, "sha256").hexdigest()
    evidence = measure(path)
    result = {
        "schema": "sis.audio-ir/1.0", "source_sha256": sha,
        "evidence": evidence, "semantic": {"state": "not_requested"},
        "uncertainties": [
            "FFT peak is not necessarily pitch or sound-source identity.",
            "Semantic interpretation is a hypothesis, not a verified acoustic measurement."
        ],
        "extensions": {"voice": "reserved", "music": "reserved"},
    }
    if mode == "semantic":
        try:
            result["semantic"] = runtime.semantic(path, prompt)
        except Exception as exc:
            # Do not leak paths, prompt, or audio to server logs.
            result["semantic"] = {"state": "error", "code": type(exc).__name__}
            runtime.close()
    return result

def main():
    directory = Path(sys.argv[1])
    parent = int(sys.argv[2])
    # Linux: a server crash must not leave the GPU worker alive.
    libc = ctypes.CDLL(None, use_errno=True)
    if libc.prctl(1, signal.SIGTERM, 0, 0, 0) or os.getppid() != parent:
        raise SystemExit(1)
    os.umask(0o077)
    os.environ.pop("HSA_OVERRIDE_GFX_VERSION", None)
    os.environ["HF_HUB_OFFLINE"] = "1"
    os.environ["TRANSFORMERS_OFFLINE"] = "1"
    os.environ.setdefault("HF_HOME", str(ROOT.parent.parent / "transformers_cache"))
    runtime = Runtime()
    deadline = None
    try:
        while True:
            request = directory / "request"
            if not request.exists():
                if deadline is not None and time.monotonic() >= deadline:
                    runtime.close()
                    deadline = None
                time.sleep(.1)
                continue
            mode = request.read_text()
            request.unlink()
            signal.alarm(600)
            try:
                result = analyze(runtime, directory, mode)
            except Exception as exc:
                result = {"error": "ANALYSIS_FAILED", "code": type(exc).__name__}
            finally:
                for name in ("audio.wav", "prompt"):
                    (directory / name).unlink(missing_ok=True)
            temp = directory / "result.tmp"
            temp.write_text(json.dumps(result, ensure_ascii=False, allow_nan=False))
            temp.replace(directory / "result.json")
            signal.alarm(0)
            deadline = time.monotonic() + IDLE_SECONDS
    finally:
        runtime.close()

if __name__ == "__main__":
    main()
