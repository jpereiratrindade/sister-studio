#!/usr/bin/env bash
set -euo pipefail

PORT="${SISTER_STUDIO_PORT:-8443}"
BASE_URL="https://127.0.0.1:${PORT}"
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
TOKEN_FILE="${SISTER_STUDIO_INTEGRATION_TOKEN_FILE:-$ROOT_DIR/var/run/sister-integration.token}"
TEMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TEMP_DIR"' EXIT

ROOT_STATUS="$(curl -ksS -o /dev/null -w '%{http_code}' "$BASE_URL/")"
API_STATUS="$(curl -ksS -o "$TEMP_DIR/api.json" -w '%{http_code}' "$BASE_URL/api/project")"
LOGIN_STATUS="$(curl -ksS -o "$TEMP_DIR/login.html" -w '%{http_code}' "$BASE_URL/login")"
INTEGRATION_STATUS="$(curl -ksS -o /dev/null -w '%{http_code}' "$BASE_URL/api/sister/v1/capabilities")"
TOKEN="$(<"$TOKEN_FILE")"
CAPABILITIES_STATUS="$(curl -ksS -o "$TEMP_DIR/capabilities.json" -w '%{http_code}' \
  -H "Authorization: Bearer $TOKEN" "$BASE_URL/api/sister/v1/capabilities")"
HEALTH_STATUS="$(curl -ksS -o "$TEMP_DIR/health.json" -w '%{http_code}' \
  -H "Authorization: Bearer $TOKEN" "$BASE_URL/api/sister/v1/health")"

test "$ROOT_STATUS" = "303"
test "$API_STATUS" = "401"
test "$LOGIN_STATUS" = "200"
test "$INTEGRATION_STATUS" = "401"
test "$CAPABILITIES_STATUS" = "200"
test "$HEALTH_STATUS" = "200"
grep -q "Sister-Studio" "$TEMP_DIR/login.html"
grep -q "Autenticação do Sister-Studio necessária" "$TEMP_DIR/api.json"
grep -q '"content_included":false' "$TEMP_DIR/capabilities.json"
grep -q '"modules":' "$TEMP_DIR/health.json"

echo "Sister-Studio gateway authentication and integration boundary checks passed."
