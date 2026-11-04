#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PYTHON_BIN="${CHATTERBOX_PYTHON_BIN:-python3.12}"
VENV_DIR="${CHATTERBOX_VENV_DIR:-$ROOT_DIR/var/venvs/chatterbox-pt-br}"
MODEL_ROOT="${CHATTERBOX_PT_BR_ROOT:-$ROOT_DIR/var/models/chatterbox-pt-br-space}"
SPACE_URL="https://huggingface.co/spaces/ResembleAI/Chatterbox-Multilingual-TTS-pt-br"
SPACE_REVISION="9e515821e826e207cd617a0fdd0223899ed108ea"

command -v "$PYTHON_BIN" >/dev/null 2>&1 || {
  echo "Erro: Python 3.12 é necessário para Chatterbox PT-BR." >&2
  exit 1
}

mkdir -p "$(dirname "$MODEL_ROOT")" "$(dirname "$VENV_DIR")"
if [ ! -d "$MODEL_ROOT/.git" ]; then
  GIT_LFS_SKIP_SMUDGE=1 git clone "$SPACE_URL" "$MODEL_ROOT"
fi
git -C "$MODEL_ROOT" fetch --depth 1 origin "$SPACE_REVISION"
git -C "$MODEL_ROOT" checkout --detach "$SPACE_REVISION"

if [ ! -x "$VENV_DIR/bin/python" ]; then
  "$PYTHON_BIN" -m venv "$VENV_DIR"
fi
"$VENV_DIR/bin/python" -m pip install --upgrade pip
"$VENV_DIR/bin/python" -m pip install \
  torch==2.8.0 torchaudio==2.8.0 --index-url https://download.pytorch.org/whl/cpu
"$VENV_DIR/bin/python" -m pip install \
  numpy==1.26.0 soundfile resampy==0.4.3 librosa==0.10.0 s3tokenizer \
  transformers==4.46.3 diffusers==0.29.0 omegaconf==2.3.0 \
  resemble-perth==1.0.1 silero-vad==5.1.2 conformer==0.3.2 safetensors

export HF_HOME="${HF_HOME:-$ROOT_DIR/var/models/huggingface}"
export CHATTERBOX_PT_BR_ROOT="$MODEL_ROOT"
"$VENV_DIR/bin/python" "$ROOT_DIR/services/voice/engines/chatterbox_pt_br.py" \
  --describe
echo "Chatterbox PT-BR preparado. Pesos serão baixados na primeira inferência."
