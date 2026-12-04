#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"
PID_FILE="$ROOT_DIR/var/run/voice_worker.pid"
SOCK_FILE="$ROOT_DIR/var/run/voice_worker.sock"
CONTAINER_NAME="sister_voice_worker"
IMAGE="${VOICE_ROCM_IMAGE:-localhost/sister-studio-voice-rocm:7.2.1}"

mkdir -p "$ROOT_DIR/var/run" "$ROOT_DIR/.run"

# Opt-in only after isolated validation and a drained production queue.
if [[ "${SISTER_GPU_CONTROL_ENABLED:-0}" == "1" ]]; then
  [[ "${SISTER_GPU_DRM_CARD:-}" =~ ^card[0-9]+$ ]] || { echo "Configure SISTER_GPU_DRM_CARD antes de ativar controle GPU." >&2; exit 1; }
  "$ROOT_DIR/scripts/setup_gpu_control.sh"
fi

# Interrompe qualquer instância anterior
"$ROOT_DIR/services/voice/scripts/stop_worker.sh" >/dev/null 2>&1 || true

echo "Iniciando Sister-Studio Voice Inference Worker..."

if command -v podman >/dev/null 2>&1 && [[ -e /dev/kfd ]] && podman image exists "$IMAGE" 2>/dev/null; then
  # Execução containerizada com aceleração GPU AMD ROCm (RX 7900 XTX)
  podman run -d \
    --name "$CONTAINER_NAME" \
    --rm \
    --device=/dev/kfd --device=/dev/dri \
    --group-add keep-groups --security-opt=label=disable --ipc=host \
    -e HIP_VISIBLE_DEVICES="${HIP_VISIBLE_DEVICES:-0}" \
    -e SISTER_GPU_CONTROL_ENABLED="${SISTER_GPU_CONTROL_ENABLED:-0}" \
    -e SISTER_GPU_DRM_CARD="${SISTER_GPU_DRM_CARD:-}" \
    -e SISTER_GPU_DUTY_PERCENT="${SISTER_GPU_DUTY_PERCENT:-80}" \
    -e SISTER_GPU_RESERVE_MIB="${SISTER_GPU_RESERVE_MIB:-2048}" \
    -e SISTER_GPU_ADMIT_BELOW_PERCENT="${SISTER_GPU_ADMIT_BELOW_PERCENT:-90}" \
    -e HF_HOME="$ROOT_DIR/var/models/huggingface" \
    -e CHATTERBOX_PT_BR_ROOT="$ROOT_DIR/var/models/chatterbox-pt-br-space" \
    -v "$ROOT_DIR:$ROOT_DIR" -w "$ROOT_DIR" \
    "$IMAGE" \
    python3 "$ROOT_DIR/services/voice/engines/inference_worker.py" --uds "$SOCK_FILE" \
    >.run/voice-worker-container.log 2>&1

  # Grava identificador
  echo "$CONTAINER_NAME" > "$PID_FILE"
else
  # Execução local direta via venv do host (CPU/APU fallback para laptops e servidores sem GPU dedicada)
  PYTHON="$ROOT_DIR/var/venvs/voice/bin/python3"
  if [[ ! -x "$PYTHON" ]]; then
    PYTHON="python3"
  fi
  export PATH="$ROOT_DIR/var/venvs/voice/bin:$ROOT_DIR/var/bin:$PATH"
  export LD_LIBRARY_PATH="$ROOT_DIR/var/lib64:${LD_LIBRARY_PATH:-}"
  setsid "$PYTHON" "$ROOT_DIR/services/voice/engines/inference_worker.py" --uds "$SOCK_FILE" \
    >.run/voice-worker.log 2>&1 &
  echo "$!" > "$PID_FILE"
fi

# Aguarda o worker responder no socket UNIX
PYTHON_HOST="$ROOT_DIR/var/venvs/voice/bin/python3"
[[ -x "$PYTHON_HOST" ]] || PYTHON_HOST="python3"

for _ in $(seq 1 40); do
  if [[ -S "$SOCK_FILE" ]] && "$PYTHON_HOST" -c "
import httpx, sys
try:
    transport = httpx.HTTPTransport(uds='$SOCK_FILE')
    with httpx.Client(transport=transport, timeout=1.0) as client:
        r = client.get('http://worker/health')
        if r.status_code == 200:
            sys.exit(0)
except Exception:
    pass
sys.exit(1)
" >/dev/null 2>&1; then
    echo "Inference Worker operacional em $SOCK_FILE"
    exit 0
  fi
  sleep 0.5
done

echo "Erro: Inference Worker não respondeu; Qwen3-TTS permanece indisponível até o worker estar pronto." >&2
exit 1
