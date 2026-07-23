#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

./scripts/bootstrap.sh
./scripts/run_quality.sh
./scripts/serve.sh
./scripts/smoke.sh

echo "Sister-Video is ready at http://127.0.0.1:${SISTER_VIDEO_PORT:-8014}"
