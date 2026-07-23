#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

./scripts/run_quality.sh
./scripts/serve.sh
./scripts/smoke.sh

echo "Sister-Audio is ready at http://127.0.0.1:${SISTER_AUDIO_PORT:-8013}"
