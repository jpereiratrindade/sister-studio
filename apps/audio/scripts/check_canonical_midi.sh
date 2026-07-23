#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-build}"
TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TEMP_DIR"' EXIT

"$ROOT_DIR/$BUILD_DIR/sister_audio" generate \
  --preset ambient --bpm 80 --duration 30 --seed 12345 \
  --output "$TEMP_DIR/canonical.mid" >/dev/null

EXPECTED="c41517043bc87e986f7ca6fb637490947095416f9304ebf126c88b05708e593a"
ACTUAL="$(sha256sum "$TEMP_DIR/canonical.mid" | awk '{print $1}')"
if [[ "$ACTUAL" != "$EXPECTED" ]]; then
  echo "Canonical MIDI changed: expected ${EXPECTED}, got ${ACTUAL}" >&2
  echo "Register intentional algorithm changes before updating the canonical hash." >&2
  exit 1
fi

echo "canonical MIDI hash ok"
