#!/usr/bin/env bash
set -euo pipefail

if curl -kfsS "https://127.0.0.1:${SISTER_STUDIO_PORT:-8443}/api/health" >/dev/null 2>&1; then
  echo "Sister-Studio: disponível em uma única porta"
else
  echo "Sister-Studio: parado"
fi
if curl -fsS "http://127.0.0.1:${PORT:-18043}/api/health" >/dev/null 2>&1; then
  echo "Voz: disponível"
else
  echo "Voz: parado"
fi
if curl -fsS "http://127.0.0.1:${SISTER_VIDEO_PORT:-18014}/api/health" >/dev/null 2>&1; then
  echo "Vídeo: disponível"
else
  echo "Vídeo: parado"
fi
