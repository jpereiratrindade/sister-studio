#!/usr/bin/env bash
set -euo pipefail

PORT="${SISTER_STUDIO_PORT:-8443}"
BASE_URL="https://127.0.0.1:${PORT}"
TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TEMP_DIR"' EXIT

ROOT_STATUS="$(curl -ksS -o /dev/null -w '%{http_code}' "$BASE_URL/")"
API_STATUS="$(curl -ksS -o "$TEMP_DIR/api.json" -w '%{http_code}' "$BASE_URL/api/project")"
LOGIN_STATUS="$(curl -ksS -o "$TEMP_DIR/login.html" -w '%{http_code}' "$BASE_URL/login")"

test "$ROOT_STATUS" = "303"
test "$API_STATUS" = "401"
test "$LOGIN_STATUS" = "200"
grep -q "Sister-Studio" "$TEMP_DIR/login.html"
grep -q "Autenticação do Sister-Studio necessária" "$TEMP_DIR/api.json"

echo "Sister-Studio gateway authentication boundary checks passed."
