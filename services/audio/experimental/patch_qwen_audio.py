#!/usr/bin/env python3
"""
Patch automático para Qwen2-Audio local
- Gera áudio de teste sintético (tom 440Hz + ruído)
- Corrige caminho do arquivo
- Adiciona compatibilidade ROCm/AMD
- Valida todo o pipeline end-to-end
"""

import os
import sys
import numpy as np
import wave

# === CONFIGURAÇÃO ===
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
TEST_AUDIO_PATH = os.path.join(SCRIPT_DIR, "teste_qwen_sintetico.wav")
MODEL_ID = "Qwen/Qwen2-Audio-7B-Instruct"
HF_CACHE = "/run/media/jpereiratrindade/labeco10T/transformers_cache"

# === 1. GERAR ÁUDIO DE TESTE ===
def generate_test_audio(path: str):
    """Gera WAV 16kHz mono: tom 440Hz + ruído branco (3s)"""
    sr, duration = 16000, 3.0
    t = np.linspace(0, duration, int(sr * duration), dtype=np.float32)
    signal = 0.5 * np.sin(2 * np.pi * 440 * t) + 0.1 * np.random.randn(len(t)).astype(np.float32)
    signal = (signal / np.max(np.abs(signal)) * 0.9 * 32767).astype(np.int16)

    with wave.open(path, 'w') as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(signal.tobytes())

    size_kb = os.path.getsize(path) / 1024
    print(f"✅ Áudio de teste gerado: {path} ({size_kb:.1f} KB)")

# === 2. VALIDAR AMBIENTE ===
def validate_environment():
    errors = []
    try:
        import torch
        if not torch.cuda.is_available():
            errors.append("⚠️  CUDA/ROCm não detectado. Modelo rodará em CPU (lento).")
        else:
            print(f"✅ GPU detectada: {torch.cuda.get_device_name(0)}")
    except ImportError:
        errors.append("❌ PyTorch não instalado.")

    try:
        from transformers import Qwen2AudioForConditionalGeneration
        print("✅ transformers com Qwen2-Audio OK")
    except ImportError as e:
        errors.append(f"❌ transformers incompleto: {e}")

    try:
        import librosa, soundfile
        print("✅ librosa + soundfile OK")
    except ImportError as e:
        errors.append(f"❌ Dependência de áudio faltando: {e}")

    if errors:
        for e in errors:
            print(e)
        sys.exit(1)

# === 3. PIPELINE COMPLETO ===
def run_inference():
    os.environ["HF_HOME"] = HF_CACHE
    os.environ.setdefault("HSA_OVERRIDE_GFX_VERSION", "11.0.0")  # ROCm RX 7900 XTX

    import torch
    import librosa
    from transformers import Qwen2AudioForConditionalGeneration, AutoProcessor

    print(f"\n🔄 Carregando modelo {MODEL_ID}...")
    processor = AutoProcessor.from_pretrained(MODEL_ID)
    model = Qwen2AudioForConditionalGeneration.from_pretrained(
        MODEL_ID,
        torch_dtype=torch.float16,
        device_map="auto",
        trust_remote_code=True
    )

    print(f"🎧 Processando áudio: {TEST_AUDIO_PATH}")
    audio, _ = librosa.load(TEST_AUDIO_PATH, sr=16000)

    prompt = "<|AUDIO|> Descreva em português o que você ouve neste áudio. Identifique tons, ruídos e características."
    inputs = processor(text=prompt, audios=[audio], return_tensors="pt").to(model.device)

    print("🧠 Gerando resposta...")
    with torch.no_grad():
        output_ids = model.generate(**inputs, max_new_tokens=512)

    response = processor.batch_decode(output_ids, skip_special_tokens=True)[0]
    print("\n" + "="*60)
    print("🎙️ RESPOSTA DO MODELO:")
    print("="*60)
    print(response)
    print("="*60)

# === MAIN ===
if __name__ == "__main__":
    print("🔧 Patch Qwen2-Audio - Diagnóstico + Teste Automático\n")
    generate_test_audio(TEST_AUDIO_PATH)
    validate_environment()
    run_inference()