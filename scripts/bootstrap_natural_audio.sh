#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CONTAINER="${SISTER_AUDIO_TOOLBOX_CONTAINER:-sister-studio-media}"
MODEL_DIR="${SISTER_STUDIO_MODEL_DIR:-$ROOT_DIR/var/models}"
SOUNDFONT_DIR="$MODEL_DIR/soundfonts"
SOUNDFONT="$SOUNDFONT_DIR/FluidR3_GM.sf2"

if ! toolbox list --containers | awk 'NR > 1 {print $2}' | grep -Fxq "$CONTAINER"; then
  toolbox create --distro fedora --release 44 "$CONTAINER"
fi

toolbox run --container "$CONTAINER" sudo dnf install -y fluidsynth fluid-soundfont-gm
mkdir -p "$SOUNDFONT_DIR"
podman cp "$CONTAINER:/usr/share/soundfonts/FluidR3_GM.sf2" "$SOUNDFONT"

echo "Áudio natural preparado."
echo "  FluidSynth: $ROOT_DIR/scripts/fluidsynth-toolbox"
echo "  SoundFont:  $SOUNDFONT"
