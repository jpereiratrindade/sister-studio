#!/usr/bin/env python3
"""Hardware auto-profiling and adaptive scaling for Sister-Studio.

Detects available compute resources (AMD ROCm / Nvidia CUDA / CPU, VRAM,
system RAM, CPU cores) and dynamically selects the execution policy:
  - high_performance: Large VRAM (>12GB) and RAM (>24GB), enables model residency,
                      bfloat16 precision, and high-fidelity models (Qwen 1.7B, Whisper Large).
  - balanced: Mid-range GPU (4-12GB VRAM) or desktop CPU with 16-32GB RAM.
  - constrained: Laptops, low-RAM (<16GB) or pure CPU environments.
                 Enforces thread limits to prevent desktop freezing, aggressively
                 releases memory, and recommends lightweight models (Qwen 0.6B, Pocket-TTS).
"""

from __future__ import annotations

import os
import platform
from pathlib import Path
from typing import Any


def get_system_ram_mb() -> int:
    """Read total system RAM in Megabytes from /proc/meminfo or system fallback."""
    try:
        meminfo = Path("/proc/meminfo")
        if meminfo.is_file():
            for line in meminfo.read_text(encoding="utf-8", errors="ignore").splitlines():
                if line.startswith("MemTotal:"):
                    parts = line.split()
                    if len(parts) >= 2:
                        return int(parts[1]) // 1024
    except Exception:
        pass
    return 8192  # Conservative fallback: 8GB


def get_gpu_info() -> dict[str, Any]:
    """Inspect GPU hardware via PyTorch CUDA/ROCm abstraction."""
    gpu_data: dict[str, Any] = {
        "available": False,
        "name": "none",
        "backend": "none",
        "device_count": 0,
        "vram_total_mb": 0.0,
        "vram_allocated_mb": 0.0,
        "vram_free_mb": 0.0,
    }
    try:
        import torch

        if torch.cuda.is_available():
            count = torch.cuda.device_count()
            name = torch.cuda.get_device_name(0)
            props = torch.cuda.get_device_properties(0)
            total_mb = round(props.total_memory / (1024 * 1024), 1)
            allocated_mb = round(torch.cuda.memory_allocated(0) / (1024 * 1024), 1)
            reserved_mb = round(torch.cuda.memory_reserved(0) / (1024 * 1024), 1)
            free_mb = max(0.0, round(total_mb - reserved_mb, 1))

            backend = "rocm" if any(k in name.upper() for k in ("RADEON", "AMD", "GFX")) else "cuda"

            gpu_data.update(
                available=True,
                name=name,
                backend=backend,
                device_count=count,
                vram_total_mb=total_mb,
                vram_allocated_mb=allocated_mb,
                vram_free_mb=free_mb,
            )
    except Exception:
        pass
    return gpu_data


def detect_hardware_profile() -> dict[str, Any]:
    """Compute adaptive execution profile for the current machine."""
    cpu_cores = os.cpu_count() or 4
    system_ram_mb = get_system_ram_mb()
    gpu = get_gpu_info()

    if gpu["available"] and gpu["vram_total_mb"] >= 12000 and system_ram_mb >= 24000:
        profile_key = "high_performance"
        profile_label = "Alto Desempenho (Aceleração por GPU com VRAM Ampla)"
        recommended_tts = "qwen3-tts-1.7b-base"
        recommended_asr = "openai/whisper-large-v3-turbo"
        allow_residency = True
        torch_dtype = "bfloat16" if gpu["backend"] == "rocm" or "RTX" in gpu["name"] else "float16"
        cpu_threads = min(16, max(4, cpu_cores // 2))
    elif gpu["available"] and gpu["vram_total_mb"] >= 4000:
        profile_key = "balanced"
        profile_label = "Equilibrado (GPU Intermediária)"
        recommended_tts = "qwen3-tts-1.7b-base"
        recommended_asr = "openai/whisper-large-v3-turbo"
        allow_residency = False
        torch_dtype = "float16"
        cpu_threads = min(8, max(2, cpu_cores // 2))
    elif system_ram_mb >= 24000 and cpu_cores >= 8:
        profile_key = "balanced"
        profile_label = "Equilibrado (CPU Potente com Alta RAM)"
        recommended_tts = "qwen3-tts-0.6b-base"
        recommended_asr = "openai/whisper-base"
        allow_residency = False
        torch_dtype = "float32"
        cpu_threads = min(12, max(4, cpu_cores - 2))
    else:
        profile_key = "constrained"
        profile_label = "Modo Adaptativo Leve (Otimizado para CPU e Memória Limitada)"
        recommended_tts = "qwen3-tts-0.6b-base"
        recommended_asr = "openai/whisper-base"
        allow_residency = False
        torch_dtype = "float32"
        cpu_threads = max(1, min(4, cpu_cores - 1))

    return {
        "profile": profile_key,
        "label": profile_label,
        "gpu": gpu,
        "system_ram_mb": system_ram_mb,
        "cpu_cores": cpu_cores,
        "cpu_threads": cpu_threads,
        "recommended_tts": recommended_tts,
        "recommended_asr": recommended_asr,
        "allow_model_residency": allow_residency,
        "default_dtype": torch_dtype,
        "architecture": platform.machine(),
    }


def apply_runtime_tuning(profile: dict[str, Any]) -> None:
    """Apply safe thread and memory limits according to the detected profile."""
    try:
        import torch

        threads = profile.get("cpu_threads", 4)
        torch.set_num_threads(threads)
    except Exception:
        pass
