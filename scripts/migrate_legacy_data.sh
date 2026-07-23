#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VOICE_DATA="$ROOT_DIR/var/pocket-tts"
VIDEO_DATA="$ROOT_DIR/var/video"
AUDIO_DATA="$ROOT_DIR/var/audio"
LEGACY_VOICE="$ROOT_DIR/../python/pocket-tts-web/pocket-tts-web"
LEGACY_VIDEO="$ROOT_DIR/../python/Sister-Video"
LEGACY_HF_HOME="${LEGACY_HF_HOME:-${XDG_CACHE_HOME:-$HOME/.cache}/huggingface}"
DB_CONTAINER="${DB_CONTAINER:-pocket_tts_postgres}"
DB_USER="${DB_USER:-pocket_tts}"
DB_NAME="${DB_NAME:-pocket_tts}"

mkdir -p \
  "$VOICE_DATA/legacy/outputs" \
  "$VOICE_DATA/legacy/voices" \
  "$VOICE_DATA/outputs" \
  "$VOICE_DATA/voices" \
  "$VIDEO_DATA/legacy-original/assets" \
  "$VIDEO_DATA/legacy-original/output" \
  "$AUDIO_DATA/generated" \
  "$ROOT_DIR/var/models/huggingface/hub"

if [[ -d "$LEGACY_VOICE/outputs" ]]; then
  cp -a --reflink=auto "$LEGACY_VOICE/outputs/." "$VOICE_DATA/legacy/outputs/"
fi
if [[ -d "$LEGACY_VOICE/voices" ]]; then
  cp -a --reflink=auto "$LEGACY_VOICE/voices/." "$VOICE_DATA/legacy/voices/"
fi
if [[ -d "$LEGACY_VIDEO/assets" ]]; then
  cp -a --reflink=auto "$LEGACY_VIDEO/assets/." "$VIDEO_DATA/legacy-original/assets/"
fi
if [[ -d "$LEGACY_VIDEO/output" ]]; then
  cp -a --reflink=auto "$LEGACY_VIDEO/output/." "$VIDEO_DATA/legacy-original/output/"
fi
shopt -s nullglob
model_caches=("$LEGACY_HF_HOME/hub/models--kyutai--pocket-tts"*)
if ((${#model_caches[@]})); then
  cp -a --reflink=auto "${model_caches[@]}" "$ROOT_DIR/var/models/huggingface/hub/"
fi

podman exec "$DB_CONTAINER" psql -U "$DB_USER" -d "$DB_NAME" -At -F '|' -c \
  "SELECT generation_id,user_id,audio_path,subtitle_path
   FROM generations
   WHERE audio_path NOT LIKE '$ROOT_DIR/%'" |
while IFS='|' read -r generation_id user_id old_audio old_subtitle; do
  [[ -n "$generation_id" ]] || continue
  destination_dir="$VOICE_DATA/outputs/$user_id"
  new_audio="$destination_dir/$generation_id.wav"
  new_subtitle="$destination_dir/$generation_id.srt"
  mkdir -p "$destination_dir"
  cp -a --reflink=auto "$old_audio" "$new_audio"
  cp -a --reflink=auto "$old_subtitle" "$new_subtitle"
  [[ -s "$new_audio" && -s "$new_subtitle" ]]
done

podman exec "$DB_CONTAINER" psql -U "$DB_USER" -d "$DB_NAME" -At -F '|' -c \
  "SELECT profile_id,file_path
   FROM voice_profiles
   WHERE file_path NOT LIKE '$ROOT_DIR/%'" |
while IFS='|' read -r profile_id old_profile; do
  [[ -n "$profile_id" ]] || continue
  new_profile="$VOICE_DATA/voices/$(basename "$old_profile")"
  cp -a --reflink=auto "$old_profile" "$new_profile"
  [[ -s "$new_profile" ]]
done

podman exec "$DB_CONTAINER" psql -v ON_ERROR_STOP=1 -U "$DB_USER" -d "$DB_NAME" -c \
  "BEGIN;
   UPDATE generations
   SET audio_path = '$VOICE_DATA/outputs/' || user_id || '/' || generation_id || '.wav',
       subtitle_path = '$VOICE_DATA/outputs/' || user_id || '/' || generation_id || '.srt'
   WHERE audio_path NOT LIKE '$ROOT_DIR/%';
   UPDATE voice_profiles
   SET file_path = '$VOICE_DATA/voices/' || regexp_replace(file_path, '^.*/', '')
   WHERE file_path NOT LIKE '$ROOT_DIR/%';
   COMMIT;"

generated_files=("$ROOT_DIR/apps/audio/generated/"*)
if ((${#generated_files[@]})); then
  mv -n -- "${generated_files[@]}" "$AUDIO_DATA/generated/"
fi

echo "Legacy media consolidated under $ROOT_DIR/var."
