#!/usr/bin/env python3
"""SIS AUDIO ENGINE — EXP01-A."""

import os
import sys
import time
from pathlib import Path

os.environ["HF_HUB_OFFLINE"] = "1"
os.environ["TRANSFORMERS_OFFLINE"] = "1"
os.environ.pop("HSA_OVERRIDE_GFX_VERSION", None)

import torch
import librosa
from transformers import (
    Qwen2AudioForConditionalGeneration,
    AutoProcessor,
)

MODEL = "Qwen/Qwen2-Audio-7B-Instruct"

ROOT = Path(__file__).resolve().parents[2]
RUNTIME = ROOT / "var/audio/intelligence"


def select_gpu():
    if not torch.version.hip or not torch.cuda.is_available():
        raise RuntimeError("ROCm unavailable")

    devices = [
        i for i in range(torch.cuda.device_count())
        if torch.cuda.get_device_properties(i)
        .gcnArchName.split(":")[0] == "gfx1100"
    ]

    if len(devices) != 1:
        raise RuntimeError("Expected exactly one gfx1100 GPU")

    return devices[0]


class AudioEngine:

    def __init__(self):
        self.gpu = select_gpu()
        self.device = f"cuda:{self.gpu}"

        torch.cuda.set_device(self.gpu)

        free, total = torch.cuda.mem_get_info(self.gpu)

        print("GPU:", self.device, flush=True)
        print("ARCH: gfx1100", flush=True)
        print("FREE VRAM GiB:", round(free / 1024**3, 2))

        if free < 18 * 1024**3:
            raise RuntimeError("Insufficient free VRAM")

        start = time.perf_counter()

        self.processor = AutoProcessor.from_pretrained(
            MODEL,
            local_files_only=True,
        )

        self.model = (
            Qwen2AudioForConditionalGeneration.from_pretrained(
                MODEL,
                dtype=torch.float16,
                device_map={"": self.gpu},
                attn_implementation="eager",
                use_kernels=False,
                local_files_only=True,
            ).eval()
        )

        print("LOAD TIME:", round(time.perf_counter() - start, 2))

    def analyze(self, path, prompt):
        sr = self.processor.feature_extractor.sampling_rate

        audio, _ = librosa.load(path, sr=sr)

        conversation = [{
            "role": "user",
            "content": [
                {"type": "audio", "audio": audio},
                {"type": "text", "text": prompt},
            ],
        }]

        text = self.processor.apply_chat_template(
            conversation,
            add_generation_prompt=True,
            tokenize=False,
        )

        inputs = self.processor(
            text=text,
            audio=[audio],
            sampling_rate=sr,
            return_tensors="pt",
            padding=True,
        ).to(self.device)

        torch.cuda.synchronize(self.gpu)
        start = time.perf_counter()

        with torch.inference_mode():
            output = self.model.generate(
                **inputs,
                max_new_tokens=128,
                do_sample=False,
            )

        torch.cuda.synchronize(self.gpu)

        generated = output[:, inputs.input_ids.shape[1]:]

        response = self.processor.batch_decode(
            generated,
            skip_special_tokens=True,
        )[0]

        print("INFERENCE TIME:",
              round(time.perf_counter() - start, 2))

        print("PEAK VRAM GiB:",
              round(torch.cuda.max_memory_allocated(self.gpu)
                    / 1024**3, 2))

        return response


if __name__ == "__main__":
    path = (
        Path(sys.argv[1])
        if len(sys.argv) > 1
        else RUNTIME / "samples/teste_qwen_sintetico.wav"
    )

    if not path.is_file():
        raise FileNotFoundError(path)

    print("===== SIS AUDIO ENGINE EXP01-A =====")

    engine = AudioEngine()

    response = engine.analyze(
        path,
        "Descreva em português o som que você ouve.",
    )

    if not response.strip():
        raise RuntimeError("Empty model response")

    print("RESPONSE:", response)
    print("===== SIS AUDIO ENGINE: PASS =====")
