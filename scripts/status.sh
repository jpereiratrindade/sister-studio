#!/usr/bin/env bash
set -euo pipefail

if curl -fsS "http://127.0.0.1:${SISTER_AUDIO_PORT:-18013}/api/health" >/dev/null 2>&1; then
  echo "Composição: disponível"
else
  echo "Composição: parada"
fi
if curl -kfsS "https://127.0.0.1:${PORT:-18043}/api/health" >/dev/null 2>&1; then
  echo "Voz: disponível"
else
  echo "Voz: parado"
fi
if [[ -S "var/run/voice_worker.sock" ]]; then
  echo "Inference Worker (GPU): ativo"
else
  echo "Inference Worker (GPU): inativo (modo fallback CLI)"
fi
if curl -fsS "http://127.0.0.1:${SISTER_VIDEO_PORT:-18014}/api/health" >/dev/null 2>&1; then
  echo "Vídeo: disponível"
else
  echo "Vídeo: parado"
fi
