#!/usr/bin/env bash
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
RUNTIME_DIR="$ROOT_DIR/var/tools/nemo-speech"
MODEL_DIR="${SISTER_STUDIO_MODEL_DIR:-$ROOT_DIR/var/models}/nemotron-diarization"
[[ "$(uname -s)-$(uname -m)" == Linux-x86_64 ]] || { echo 'Este instalador nativo requer Linux x86_64.' >&2; exit 1; }
mkdir -p "$RUNTIME_DIR" "$MODEL_DIR"
download() {
  local target="$1" url="$2" digest="$3"
  if [[ -f "$target" ]] && printf '%s  %s\n' "$digest" "$target" | sha256sum -c - >/dev/null 2>&1; then return; fi
  curl --fail --location --silent --show-error --retry 2 "$url" -o "$target.part"
  printf '%s  %s\n' "$digest" "$target.part" | sha256sum -c -
  mv "$target.part" "$target"
}
download "$RUNTIME_DIR/runtime.tar.gz" \
  https://github.com/NVIDIA/NeMo-Speech.cpp/releases/download/v0.3.0/nemo-speech-0.3.0-linux-x86_64-cpu.tar.gz \
  255f12b722ab15b2a38a51cf125d56e3fa97058b528f7e895b39d6a473deb06e
download "$MODEL_DIR/model.gguf" \
  https://huggingface.co/nvidia/Nemotron-3-Diarization/resolve/52a432672732425e4c19765b9fec9b5810e6f4ba/Nemotron-3-Diarization.q8_0.gguf \
  08456d9e22cd9a323c0364d98375f3746d6e68507ebb705cd46438c534c7a3a1
# Product helpers use the compiler's C++ runtime; bundled compatibility libstdc++
# predates the C++20 toolchain and must not shadow it through the SDK runpath.
tar -xzf "$RUNTIME_DIR/runtime.tar.gz" -C "$RUNTIME_DIR" --strip-components=1 --exclude='*/lib/libstdc++.so.6'
cmake -S "$ROOT_DIR/apps/audio" -B "$ROOT_DIR/apps/audio/build" -G Ninja
cmake --build "$ROOT_DIR/apps/audio/build" --target sister_voice_speakers -j2
echo 'Separação neural local instalada. Não exige amostras nomeadas, cadastro ou envio de áudio.'
