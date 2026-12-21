#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
HEALTH="$ROOT_DIR/apps/audio/build/sister_studio_health"
if [[ ! -x "$HEALTH" ]]; then
  echo "Verificador ausente. Execute ./sister start para compilar e validar todos os módulos." >&2
  exit 1
fi
exec "$HEALTH" "$ROOT_DIR"
