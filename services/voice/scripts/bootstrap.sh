#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VENV_DIR="${VOICE_VENV_DIR:-$ROOT_DIR/../../var/venvs/voice}"
PYTHON_BIN="${PYTHON_BIN:-python3}"
cd "$ROOT_DIR"

command -v "$PYTHON_BIN" >/dev/null 2>&1 || {
  echo "Erro: Python 3 não foi encontrado." >&2
  exit 1
}

if [[ ! -x "$VENV_DIR/bin/python" ]]; then
  "$PYTHON_BIN" -m venv "$VENV_DIR"
fi

if ! "$VENV_DIR/bin/python" -c 'import fastapi, uvicorn, soundfile, multipart, pocket_tts, psycopg, argon2, qwen_tts; from importlib.metadata import version; assert version("transformers") == "4.57.3"; assert version("qwen-tts") == "0.1.1"' >/dev/null 2>&1; then
  "$VENV_DIR/bin/python" -m pip install --disable-pip-version-check -r requirements.txt
fi
