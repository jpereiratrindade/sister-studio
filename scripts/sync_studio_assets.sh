#!/usr/bin/env bash
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
for directory in apps/audio/web services/voice/static services/video/static; do
  if [[ "${1:-}" == "--check" ]]; then
    cmp "$ROOT_DIR/packages/ui/studio-system.css" "$ROOT_DIR/$directory/studio-system.css"
    cmp "$ROOT_DIR/packages/ui/studio-navigation.js" "$ROOT_DIR/$directory/studio-navigation.js"
    cmp "$ROOT_DIR/packages/ui/record-tools.js" "$ROOT_DIR/$directory/record-tools.js"
  else
    mkdir -p "$ROOT_DIR/$directory"
    cp "$ROOT_DIR/packages/ui/studio-system.css" "$ROOT_DIR/$directory/studio-system.css"
    cp "$ROOT_DIR/packages/ui/studio-navigation.js" "$ROOT_DIR/$directory/studio-navigation.js"
    cp "$ROOT_DIR/packages/ui/record-tools.js" "$ROOT_DIR/$directory/record-tools.js"
  fi
done
