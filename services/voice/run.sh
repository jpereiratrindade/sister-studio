#!/usr/bin/env bash
set -Eeuo pipefail

PROJECT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
VENV_DIR="${VOICE_VENV_DIR:-${PROJECT_DIR}/../../var/venvs/voice}"
PYTHON_BIN="${PYTHON_BIN:-python3}"
HOST="${HOST:-0.0.0.0}"
PORT="${PORT:-8443}"
CERT_HTTP_PORT="${CERT_HTTP_PORT:-8088}"
DB_HOST="${DB_HOST:-127.0.0.1}"
DB_PORT="${DB_PORT:-55433}"
DB_NAME="${DB_NAME:-pocket_tts}"
DB_USER="${DB_USER:-pocket_tts}"
DB_PASSWORD="${DB_PASSWORD:-pocket-tts-local}"
DB_CONTAINER="${DB_CONTAINER:-pocket_tts_postgres}"
DB_VOLUME="${DB_VOLUME:-pocket_tts_postgres_data}"
DATA_DIR="${POCKET_TTS_DATA_DIR:-${PROJECT_DIR}/var}"
CERT_DIR="${DATA_DIR}/certs"
VOICE_INTERNAL_HTTP="${VOICE_INTERNAL_HTTP:-false}"
export SISTER_STUDIO_LOCAL_USER_ID="${SISTER_STUDIO_LOCAL_USER_ID:-00000000-0000-4000-8000-000000000001}"
MODEL_DIR="${SISTER_STUDIO_MODEL_DIR:-${PROJECT_DIR}/../../var/models}"
export HF_HOME="${HF_HOME:-$MODEL_DIR/huggingface}"

cd "$PROJECT_DIR"

cmake -S "$PROJECT_DIR/../../apps/audio" -B "$PROJECT_DIR/../../apps/audio/build" -G Ninja
cmake --build "$PROJECT_DIR/../../apps/audio/build" --target sister_record_labels sister_voice_jobs sister_voice_quality sister_voice_execution sister_voice_fidelity sister_voice_reference sister_voice_speakers

port_is_available() {
  "$PYTHON_BIN" - "$1" <<'PY'
import socket, sys
sock = socket.socket()
try:
    sock.bind(("0.0.0.0", int(sys.argv[1])))
except OSError:
    raise SystemExit(1)
finally:
    sock.close()
PY
}

if ! command -v "$PYTHON_BIN" >/dev/null 2>&1; then
  echo "Erro: Python 3 não foi encontrado."
  exit 1
fi

for command_name in ffmpeg ffprobe; do
  if ! command -v "$command_name" >/dev/null 2>&1; then
    echo "Erro: '$command_name' é necessário para preparar amostras de voz."
    exit 1
  fi
done

VOICE_VENV_DIR="$VENV_DIR" PYTHON_BIN="$PYTHON_BIN" "$PROJECT_DIR/scripts/bootstrap.sh"

if command -v podman >/dev/null 2>&1; then
  CONTAINER_RUNTIME="podman"
elif command -v docker >/dev/null 2>&1; then
  CONTAINER_RUNTIME="docker"
else
  echo "Erro: Podman ou Docker é necessário para o PostgreSQL."
  exit 1
fi

# O banco permanece ativo ao parar o Studio. No systemd, mantenha também
# os auxiliares de rede do Podman fora do cgroup do serviço do produto.
DB_LAUNCH=("$CONTAINER_RUNTIME")
if [[ "$CONTAINER_RUNTIME" == "podman" && -n "${INVOCATION_ID:-}" ]]; then
  DB_LAUNCH=(systemd-run --user --scope --quiet "$CONTAINER_RUNTIME")
fi

if "$CONTAINER_RUNTIME" inspect "$DB_CONTAINER" >/dev/null 2>&1; then
  "${DB_LAUNCH[@]}" start "$DB_CONTAINER" >/dev/null
else
  echo "Criando PostgreSQL persistente..."
  "${DB_LAUNCH[@]}" run -d --name "$DB_CONTAINER" \
    -e POSTGRES_DB="$DB_NAME" -e POSTGRES_USER="$DB_USER" -e POSTGRES_PASSWORD="$DB_PASSWORD" \
    -p "${DB_HOST}:${DB_PORT}:5432" -v "${DB_VOLUME}:/var/lib/postgresql/data" \
    docker.io/library/postgres:17-alpine >/dev/null
fi

echo "Aguardando PostgreSQL..."
DB_READY=0
for _ in $(seq 1 30); do
  if "$CONTAINER_RUNTIME" exec "$DB_CONTAINER" pg_isready -U "$DB_USER" -d "$DB_NAME" >/dev/null 2>&1; then DB_READY=1; break; fi
  sleep 1
done
if [ "$DB_READY" -ne 1 ]; then
  echo "Erro: PostgreSQL não ficou pronto."
  exit 1
fi

export DATABASE_URL="postgresql://${DB_USER}:${DB_PASSWORD}@${DB_HOST}:${DB_PORT}/${DB_NAME}"
export COOKIE_SECURE="true"
"$VENV_DIR/bin/python" -m authdb migrate

mkdir -p "$DATA_DIR/voices" "$DATA_DIR/outputs" "$CERT_DIR"
LAN_IPS="$(hostname -I 2>/dev/null | xargs)"
LAN_IP="$(printf '%s\n' "$LAN_IPS" | awk '{print $1}')"
CERT_HOST="${LAN_IP:-127.0.0.1}"
CERT_VERSION="2"
CERT_SIGNATURE="${CERT_VERSION}|${LAN_IPS}"

if [ ! -f "$CERT_DIR/ca.crt" ] || [ ! -f "$CERT_DIR/.cert_signature" ] || [ "$(<"$CERT_DIR/.cert_signature")" != "$CERT_SIGNATURE" ]; then
  echo "Criando autoridade certificadora local..."
  openssl req -x509 -newkey rsa:3072 -sha256 -days 3650 -nodes \
    -keyout "$CERT_DIR/ca.key" -out "$CERT_DIR/ca.crt" \
    -subj "/CN=Pocket TTS Local CA" \
    -addext "basicConstraints=critical,CA:TRUE,pathlen:0" \
    -addext "keyUsage=critical,keyCertSign,cRLSign" \
    -addext "subjectKeyIdentifier=hash" >/dev/null 2>&1
fi

if [ ! -f "$CERT_DIR/server.crt" ] || [ ! -f "$CERT_DIR/.cert_signature" ] || [ "$(<"$CERT_DIR/.cert_signature")" != "$CERT_SIGNATURE" ]; then
  echo "Criando certificado HTTPS para ${CERT_HOST}..."
  SAN="DNS:localhost,DNS:$(hostname),IP:127.0.0.1"
  for address in $LAN_IPS; do SAN="${SAN},IP:${address}"; done
  openssl req -new -newkey rsa:3072 -nodes -keyout "$CERT_DIR/server.key" \
    -out "$CERT_DIR/server.csr" -subj "/CN=${CERT_HOST}" \
    -addext "subjectAltName=${SAN}" >/dev/null 2>&1
  openssl x509 -req -in "$CERT_DIR/server.csr" -CA "$CERT_DIR/ca.crt" -CAkey "$CERT_DIR/ca.key" \
    -CAcreateserial -out "$CERT_DIR/server.crt" -days 825 -sha256 -copy_extensions copy \
    -extfile <(printf '%s\n' 'basicConstraints=critical,CA:FALSE' 'keyUsage=critical,digitalSignature,keyEncipherment' 'extendedKeyUsage=serverAuth') >/dev/null 2>&1
  printf '%s' "$CERT_SIGNATURE" > "$CERT_DIR/.cert_signature"
  rm -f -- "$CERT_DIR/server.csr"
fi

# Encerra um auxiliar órfão deixado por versões anteriores do script.
while read -r old_pid; do
  [ -n "$old_pid" ] && kill "$old_pid" >/dev/null 2>&1 || true
done < <(pgrep -f "${PROJECT_DIR}/cert_server.py" 2>/dev/null || true)

if ! port_is_available "$CERT_HTTP_PORT"; then
  ORIGINAL_CERT_HTTP_PORT="$CERT_HTTP_PORT"
  for candidate in $(seq $((CERT_HTTP_PORT + 1)) $((CERT_HTTP_PORT + 20))); do
    if port_is_available "$candidate"; then CERT_HTTP_PORT="$candidate"; break; fi
  done
  if [ "$CERT_HTTP_PORT" = "$ORIGINAL_CERT_HTTP_PORT" ]; then
    echo "Erro: não foi encontrada uma porta livre para a página de certificado."
    exit 1
  fi
  echo "Porta ${ORIGINAL_CERT_HTTP_PORT} ocupada; usando ${CERT_HTTP_PORT} para preparar os navegadores."
fi

export HTTPS_PORT="${VOICE_PUBLIC_HTTPS_PORT:-$PORT}" CERT_HTTP_PORT
"$VENV_DIR/bin/python" "$PROJECT_DIR/cert_server.py" &
CERT_SERVER_PID=$!
cleanup() {
  kill "$CERT_SERVER_PID" >/dev/null 2>&1 || true
  wait "$CERT_SERVER_PID" 2>/dev/null || true
}
trap cleanup EXIT
sleep 0.2
if ! kill -0 "$CERT_SERVER_PID" >/dev/null 2>&1; then
  echo "Erro: a página auxiliar de certificado não pôde ser iniciada."
  exit 1
fi

echo
echo "Estúdio Pocket TTS local sem autenticação"
echo "Módulo de voz: ${HOST}:${PORT}"
if [ -n "$LAN_IP" ]; then echo "Preparar navegador remoto: http://${LAN_IP}:${CERT_HTTP_PORT}"; fi
echo "CA local: $CERT_DIR/ca.crt"
echo "Pressione Ctrl+C para encerrar a aplicação; o PostgreSQL permanecerá ativo."
echo

if [ "$VOICE_INTERNAL_HTTP" = "true" ]; then
  "$VENV_DIR/bin/python" -m uvicorn app:app --host "$HOST" --port "$PORT"
else
  "$VENV_DIR/bin/python" -m uvicorn app:app --host "$HOST" --port "$PORT" \
    --ssl-keyfile "$CERT_DIR/server.key" --ssl-certfile "$CERT_DIR/server.crt"
fi
