#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VENV_PYTHON="$ROOT_DIR/var/venvs/chatterbox-pt-br/bin/python"

if [ ! -x "$VENV_PYTHON" ]; then
  echo "Erro: ambiente com ferramentas de áudio não encontrado em $VENV_PYTHON" >&2
  exit 1
fi

exec "$VENV_PYTHON" "$ROOT_DIR/scripts/compare_voice_profiles.py" "$@"
