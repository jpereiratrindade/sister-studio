#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

PYTHON="${SISTER_VIDEO_PYTHON:-${SISTER_VIDEO_VENV_DIR:-../../var/venvs/video}/bin/python}"
if [[ ! -x "$PYTHON" ]]; then
  PYTHON=python3
fi

"$PYTHON" -m py_compile app.py gerar_video.py production.py
if command -v node >/dev/null 2>&1; then
    node --check static/video-editor.js
    node --check static/video-home.js
    node --check static/video-production.js
    node --check static/record-tools.js
fi
bash -n iniciar.sh scripts/*.sh
"$PYTHON" -m unittest discover -s tests -v
python3 -m json.tool ../../contracts/system_manifest.json >/dev/null
python3 -m json.tool ../../contracts/video_production_v1.json >/dev/null
python3 -m json.tool project.example.json >/dev/null

echo "Sister-Video quality checks passed."
