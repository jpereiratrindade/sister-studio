#!/usr/bin/env bash
set -euo pipefail

PORT="${SISTER_AUDIO_PORT:-8013}"
BASE_URL="http://127.0.0.1:${PORT}"
TEST_USER_HEADER="X-Sister-User-Id: 00000000-0000-4000-8000-000000000001"
TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TEMP_DIR"' EXIT

curl -fsS "$BASE_URL/composition.html" >"$TEMP_DIR/index.html"
curl -fsS "$BASE_URL/app.js" >"$TEMP_DIR/app.js"
grep -q "Rede local · sem login" "$TEMP_DIR/index.html"
grep -q 'id="voice-module-link"' "$TEMP_DIR/index.html"
grep -q 'id="video-module-link"' "$TEMP_DIR/index.html"
grep -q 'id="ensemble"' "$TEMP_DIR/index.html"
grep -q 'id="progression"' "$TEMP_DIR/index.html"
grep -q 'id="harmonic-tension"' "$TEMP_DIR/index.html"
grep -q 'new Audio(state.generation.wav_url)' "$TEMP_DIR/app.js"
grep -q 'jazz: {drums: "Bateria jazz"' "$TEMP_DIR/app.js"
grep -q 'brazilian: {drums: "Bateria acústica"' "$TEMP_DIR/app.js"
grep -q 'percussion: "Bateria sintetizada"' "$TEMP_DIR/app.js"
grep -q 'texture: "Pad new age"' "$TEMP_DIR/app.js"
curl -fsS "$BASE_URL/api/health" | grep -q '"version":"0.3.0-alpha.10"'
curl -fsS "$BASE_URL/api/presets" | grep -q '"ambient"'
curl -fsS "$BASE_URL/api/ensembles" >"$TEMP_DIR/ensembles.json"
grep -q '"percussion":{"name":"Bateria sintetizada","program":118}' "$TEMP_DIR/ensembles.json"
grep -q '"texture":{"name":"Pad new age","program":88}' "$TEMP_DIR/ensembles.json"
INVALID_STATUS="$(
  curl -sS -o "$TEMP_DIR/invalid.json" -w '%{http_code}' \
    -H "$TEST_USER_HEADER" -H 'Content-Type: application/json' \
    -d '{"bpm":20,"duration_seconds":30,"style":"minimal","seed":1,"layers":{"drums":true}}' \
    "$BASE_URL/api/generations"
)"
test "$INVALID_STATUS" = "400"
grep -q '"INVALID_GENERATION_REQUEST"' "$TEMP_DIR/invalid.json"

REQUEST='{"bpm":80,"duration_seconds":30,"style":"ambient","intensity":0.35,"complexity":0.4,"key":"C","scale":"minor","progression":"cinematic","register":"middle","voicing":"open","harmonic_tension":0.55,"seed":12345,"layers":{"drums":true,"percussion":true,"bass":true,"harmony":true,"melody":true,"texture":true},"percussion_volume":0.72,"texture_volume":0.68}'
curl -fsS -H "$TEST_USER_HEADER" -H 'Content-Type: application/json' -d "$REQUEST" "$BASE_URL/api/generations" >"$TEMP_DIR/first.json"
curl -fsS -H "$TEST_USER_HEADER" -H 'Content-Type: application/json' -d "$REQUEST" "$BASE_URL/api/generations" >"$TEMP_DIR/second.json"
grep -q '"progression":"cinematic"' "$TEMP_DIR/first.json"
grep -q '"harmonic_tension":0.55' "$TEMP_DIR/first.json"

FIRST_ID="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["id"])' "$TEMP_DIR/first.json")"
SECOND_ID="$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["id"])' "$TEMP_DIR/second.json")"
curl -fsS -H "$TEST_USER_HEADER" "$BASE_URL/api/generations" | grep -q "\"id\":\"$FIRST_ID\""
OTHER_STATUS="$(curl -sS -o /dev/null -w '%{http_code}' \
  -H 'X-Sister-User-Id: 00000000-0000-4000-8000-000000000099' \
  "$BASE_URL/api/generations/$FIRST_ID/wav")"
test "$OTHER_STATUS" = "200"
curl -fsS -H "$TEST_USER_HEADER" "$BASE_URL/api/generations/$FIRST_ID/midi" >"$TEMP_DIR/first.mid"
curl -fsS -H "$TEST_USER_HEADER" "$BASE_URL/api/generations/$SECOND_ID/midi" >"$TEMP_DIR/second.mid"
curl -fsS -H "$TEST_USER_HEADER" "$BASE_URL/api/generations/$FIRST_ID/wav" >"$TEMP_DIR/first.wav"
curl -fsS -H "$TEST_USER_HEADER" "$BASE_URL/api/generations/$SECOND_ID/wav" >"$TEMP_DIR/second.wav"
curl -fsS -H "$TEST_USER_HEADER" "$BASE_URL/api/generations/$FIRST_ID/ogg" >"$TEMP_DIR/first.ogg"
curl -fsS -D "$TEMP_DIR/wav-headers.txt" -H "$TEST_USER_HEADER" -H 'Range: bytes=0-1023' \
  "$BASE_URL/api/generations/$FIRST_ID/wav" >"$TEMP_DIR/first-partial.wav"
grep -qi '^HTTP/1.1 206 Partial Content' "$TEMP_DIR/wav-headers.txt"
grep -qi '^Accept-Ranges: bytes' "$TEMP_DIR/wav-headers.txt"
grep -qi '^Content-Range: bytes 0-1023/' "$TEMP_DIR/wav-headers.txt"
grep -qi '^Content-Disposition: inline;' "$TEMP_DIR/wav-headers.txt"
test "$(wc -c <"$TEMP_DIR/first-partial.wav")" = "1024"
cmp "$TEMP_DIR/first.mid" "$TEMP_DIR/second.mid"
cmp "$TEMP_DIR/first.wav" "$TEMP_DIR/second.wav"
test "$(head -c 4 "$TEMP_DIR/first.mid")" = "MThd"
test "$(head -c 4 "$TEMP_DIR/first.wav")" = "RIFF"
ffprobe -v error -select_streams a:0 -show_entries stream=codec_name,sample_rate,channels \
  -of default=noprint_wrappers=1 "$TEMP_DIR/first.ogg" | grep -q 'codec_name=vorbis'

curl -fsS -H "$TEST_USER_HEADER" -X DELETE "$BASE_URL/api/generations/$FIRST_ID" >/dev/null
curl -fsS -H "$TEST_USER_HEADER" -X DELETE "$BASE_URL/api/generations/$SECOND_ID" >/dev/null
echo "Sister-Studio audio smoke and deterministic MIDI/WAV plus OGG checks passed."
