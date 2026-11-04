#!/usr/bin/env python3
"""Automated and parameterized voice comparison between reference and cloned speech."""

import argparse
import json
import os
import sys
from pathlib import Path

ROOT_DIR = Path(__file__).resolve().parent.parent
CHATTERBOX_SRC = ROOT_DIR / "var/models/chatterbox-pt-br-space/chatterbox/src"
if str(CHATTERBOX_SRC) not in sys.path:
    sys.path.insert(0, str(CHATTERBOX_SRC))

import librosa
import numpy as np
import soundfile as sf
import torch

from chatterbox.models.voice_encoder.voice_encoder import VoiceEncoder


def find_ve_weights() -> Path:
    candidates = list((ROOT_DIR / "var/models/huggingface/hub").glob("**/ve.pt"))
    if not candidates:
        raise FileNotFoundError("Pesos do VoiceEncoder (ve.pt) não encontrados em var/models.")
    return candidates[0]


def extract_f0_stats(y: np.ndarray, sr: int) -> dict:
    f0, voiced_flag, _ = librosa.pyin(y, fmin=50, fmax=400, sr=sr)
    clean_f0 = f0[~np.isnan(f0)] if f0 is not None else np.array([])
    if len(clean_f0) == 0:
        return {"mean_hz": 0.0, "median_hz": 0.0, "std_hz": 0.0, "min_hz": 0.0, "max_hz": 0.0}
    return {
        "mean_hz": round(float(np.mean(clean_f0)), 1),
        "median_hz": round(float(np.median(clean_f0)), 1),
        "std_hz": round(float(np.std(clean_f0)), 1),
        "min_hz": round(float(np.min(clean_f0)), 1),
        "max_hz": round(float(np.max(clean_f0)), 1),
    }


def extract_spectral_stats(y: np.ndarray, sr: int) -> dict:
    centroid = librosa.feature.spectral_centroid(y=y, sr=sr)
    rolloff = librosa.feature.spectral_rolloff(y=y, sr=sr)
    return {
        "centroid_mean_hz": round(float(np.mean(centroid)), 1),
        "rolloff_mean_hz": round(float(np.mean(rolloff)), 1),
    }


def extract_temporal_and_energy(y: np.ndarray, sr: int) -> dict:
    duration = float(len(y) / sr)
    absolute = np.abs(y)
    peak = float(np.max(absolute)) if len(absolute) else 0.0
    rms = float(np.sqrt(np.mean(np.square(y)))) if len(y) else 0.0
    peak_dbfs = 20 * np.log10(max(peak, 1e-12))
    rms_dbfs = 20 * np.log10(max(rms, 1e-12))

    silence_threshold = 10 ** (-40 / 20)
    silence_frames = np.sum(absolute < silence_threshold)
    silence_seconds = float(silence_frames / sr)
    speech_seconds = max(0.0, duration - silence_seconds)
    pause_ratio = (silence_seconds / duration * 100) if duration > 0 else 0.0

    return {
        "duration_seconds": round(duration, 2),
        "speech_seconds": round(speech_seconds, 2),
        "silence_seconds": round(silence_seconds, 2),
        "pause_ratio_percent": round(pause_ratio, 1),
        "peak_dbfs": round(float(peak_dbfs), 1),
        "rms_dbfs": round(float(rms_dbfs), 1),
    }


def compute_mcd(y_ref: np.ndarray, y_cand: np.ndarray, sr: int, n_mfcc: int = 13) -> float:
    """Computes Mel-Cepstral Distortion (MCD) using Dynamic Time Warping (DTW).
    Best interpreted when both reference and candidate read the exact same text.
    """
    S_ref = librosa.feature.melspectrogram(y=y_ref, sr=sr, n_mels=80)
    S_cand = librosa.feature.melspectrogram(y=y_cand, sr=sr, n_mels=80)

    log_ref = np.log(np.maximum(S_ref, 1e-5))
    log_cand = np.log(np.maximum(S_cand, 1e-5))

    import scipy.fftpack as fft
    cep_ref = fft.dct(log_ref, type=2, axis=0, norm="ortho")[1:n_mfcc]
    cep_cand = fft.dct(log_cand, type=2, axis=0, norm="ortho")[1:n_mfcc]

    _, wp = librosa.sequence.dtw(X=cep_ref, Y=cep_cand, metric="euclidean")
    diff = cep_ref[:, wp[:, 0]] - cep_cand[:, wp[:, 1]]
    dist = np.sqrt(np.sum(diff ** 2, axis=0))
    mcd = float((10.0 * np.sqrt(2.0) / np.log(10.0)) * np.mean(dist))
    return round(mcd, 2)


def analyze_audio(path: Path, encoder: VoiceEncoder) -> dict:
    y, sr = sf.read(str(path), dtype="float32", always_2d=False)
    if y.ndim > 1:
        y = y.mean(axis=1)

    embed = encoder.embeds_from_wavs([y], sr, as_spk=True)
    f0 = extract_f0_stats(y, sr)
    spectral = extract_spectral_stats(y, sr)
    temporal = extract_temporal_and_energy(y, sr)

    return {
        "path": str(path.resolve()),
        "name": path.name,
        "sample_rate": sr,
        "temporal": temporal,
        "pitch": f0,
        "spectral": spectral,
        "_embed": embed,
        "_y": y,
    }


def compare_profiles(ref_data: dict, cand_data: dict, sr: int = 24000) -> dict:
    embed_ref = ref_data["_embed"]
    embed_cand = cand_data["_embed"]
    cos_sim = float(
        np.dot(embed_ref, embed_cand) / (np.linalg.norm(embed_ref) * np.linalg.norm(embed_cand))
    )

    mcd = compute_mcd(ref_data["_y"], cand_data["_y"], sr)

    f0_diff_mean = round(cand_data["pitch"]["mean_hz"] - ref_data["pitch"]["mean_hz"], 1)
    f0_diff_std = round(cand_data["pitch"]["std_hz"] - ref_data["pitch"]["std_hz"], 1)
    centroid_diff = round(
        cand_data["spectral"]["centroid_mean_hz"] - ref_data["spectral"]["centroid_mean_hz"], 1
    )

    if cos_sim >= 0.85:
        identity_verdict = "Alta fidelidade biométrica (timbre preservado)"
    elif cos_sim >= 0.75:
        identity_verdict = "Fidelidade moderada (timbre aproximado)"
    else:
        identity_verdict = "Baixa fidelidade (desvio vocal sensível)"

    if abs(f0_diff_mean) <= 20.0:
        pitch_verdict = "Pitch compatível com o registro natural"
    elif f0_diff_mean > 20.0:
        pitch_verdict = "Pitch agudizado em relação ao original"
    else:
        pitch_verdict = "Pitch mais grave em relação ao original"

    return {
        "candidate": cand_data["name"],
        "candidate_path": cand_data["path"],
        "metrics": {
            "speaker_similarity_percent": round(cos_sim * 100, 2),
            "speaker_similarity_score": round(cos_sim, 4),
            "mcd_distortion_db": mcd,
            "f0_diff_mean_hz": f0_diff_mean,
            "f0_diff_std_hz": f0_diff_std,
            "spectral_centroid_diff_hz": centroid_diff,
            "pause_ratio_diff_percent": round(
                cand_data["temporal"]["pause_ratio_percent"]
                - ref_data["temporal"]["pause_ratio_percent"],
                1,
            ),
        },
        "verdict": {
            "identity": identity_verdict,
            "pitch": pitch_verdict,
        },
        "candidate_profile": {
            "temporal": cand_data["temporal"],
            "pitch": cand_data["pitch"],
            "spectral": cand_data["spectral"],
        },
    }


def format_report_console(report: dict) -> None:
    ref = report["reference"]
    print("=" * 72)
    print(" SISTER-STUDIO · ANÁLISE COMPARATIVA PARAMETRIZADA DE VOZ")
    print("=" * 72)
    print(f"Referência : {ref['name']}")
    print(f"  Duração  : {ref['temporal']['duration_seconds']}s (fala: {ref['temporal']['speech_seconds']}s, silêncio: {ref['temporal']['silence_seconds']}s, {ref['temporal']['pause_ratio_percent']}%)")
    print(f"  Pitch F0 : Média {ref['pitch']['mean_hz']} Hz (±{ref['pitch']['std_hz']} Hz, mediana {ref['pitch']['median_hz']} Hz)")
    print(f"  Brilho   : Centroide {ref['spectral']['centroid_mean_hz']} Hz · Volume {ref['temporal']['rms_dbfs']} dBFS")
    print("-" * 72)

    for item in report["comparisons"]:
        m = item["metrics"]
        v = item["verdict"]
        c = item["candidate_profile"]
        print(f"\nCandidato  : {item['candidate']}")
        print(f"  Similaridade Biométrica : {m['speaker_similarity_percent']}% (score {m['speaker_similarity_score']}) -> {v['identity']}")
        print(f"  Distorção Espectral MCD : {m['mcd_distortion_db']} dB (menor é melhor; ideal < 8 dB)")
        print(f"  F0 Médio (Pitch)        : {c['pitch']['mean_hz']} Hz (desvio de {m['f0_diff_mean_hz']:+0.1f} Hz) -> {v['pitch']}")
        print(f"  Dinâmica de F0 (Std)    : ±{c['pitch']['std_hz']} Hz (desvio de {m['f0_diff_std_hz']:+0.1f} Hz)")
        print(f"  Pausas e Ritmo          : {c['temporal']['pause_ratio_percent']}% silêncio (desvio de {m['pause_ratio_diff_percent']:+0.1f}%)")
        print(f"  Brilho Espectral        : {c['spectral']['centroid_mean_hz']} Hz (desvio de {m['spectral_centroid_diff_hz']:+0.1f} Hz)")

    print("\n" + "=" * 72)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Comparação parametrizada automatizada e reprodutível de perfis de voz."
    )
    parser.add_argument("--reference", "-r", type=Path, required=True, help="Áudio de referência WAV original")
    parser.add_argument(
        "--candidates", "-c", type=Path, nargs="+", required=True, help="Áudios clonados sintetizados para avaliar"
    )
    parser.add_argument("--json", action="store_true", help="Retorna somente o payload JSON estruturado")
    args = parser.parse_args()

    if not args.reference.is_file():
        sys.stderr.write(f"Erro: arquivo de referência não encontrado: {args.reference}\n")
        return 1

    for cand in args.candidates:
        if not cand.is_file():
            sys.stderr.write(f"Erro: arquivo candidato não encontrado: {cand}\n")
            return 1

    ve_path = find_ve_weights()
    encoder = VoiceEncoder()
    encoder.load_state_dict(torch.load(ve_path, map_location="cpu", weights_only=True))
    encoder.eval()

    ref_data = analyze_audio(args.reference, encoder)

    comparisons = []
    for cand in args.candidates:
        cand_data = analyze_audio(cand, encoder)
        comp = compare_profiles(ref_data, cand_data, sr=ref_data["sample_rate"])
        comparisons.append(comp)

    clean_ref = {k: v for k, v in ref_data.items() if not k.startswith("_")}
    report = {
        "reference": clean_ref,
        "comparisons": comparisons,
    }

    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
    else:
        format_report_console(report)

    return 0


if __name__ == "__main__":
    sys.exit(main())
