#!/usr/bin/env bash
set -euo pipefail

PORT="${SISTER_VIDEO_PORT:-8014}"
BASE_URL="http://127.0.0.1:${PORT}"
USER_HEADER="X-Sister-User-Id: 00000000-0000-4000-8000-000000000002"
TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TEMP_DIR"' EXIT

curl -fsS -H "$USER_HEADER" "$BASE_URL/" >"$TEMP_DIR/index.html"
curl -fsS "$BASE_URL/api/health" >"$TEMP_DIR/health.json"
curl -fsS -H "$USER_HEADER" "$BASE_URL/api/project" >"$TEMP_DIR/project.json"
grep -q "Sister-Studio" "$TEMP_DIR/index.html"
grep -q '"audio_internal":"wav-pcm-s16le-44100-stereo"' "$TEMP_DIR/health.json"
grep -q '"scenes"' "$TEMP_DIR/project.json"

ffmpeg -hide_banner -loglevel error -f lavfi -i "sine=frequency=440:duration=0.25" \
  -c:a libvorbis "$TEMP_DIR/source.ogg"
curl -fsS -H "$USER_HEADER" -F "file=@$TEMP_DIR/source.ogg" "$BASE_URL/api/audio/music" >"$TEMP_DIR/upload.json"
grep -q '"source_format":"ogg"' "$TEMP_DIR/upload.json"
curl -fsS -H "$USER_HEADER" "$BASE_URL/api/audio/music" >"$TEMP_DIR/music.wav"
ffprobe -v error -select_streams a:0 -show_entries stream=codec_name,sample_rate,channels \
  -of default=noprint_wrappers=1 "$TEMP_DIR/music.wav" | grep -q 'codec_name=pcm_s16le'
curl -fsS -H "$USER_HEADER" -X DELETE "$BASE_URL/api/audio/music" >/dev/null

echo "Sister-Studio Video API and OGG-to-WAV integration checks passed."
