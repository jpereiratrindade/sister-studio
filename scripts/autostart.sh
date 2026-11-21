#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SYSTEMD_USER_DIR="${HOME}/.config/systemd/user"
SERVICE_NAME="sister-studio.service"
SERVICE_DEST="${SYSTEMD_USER_DIR}/${SERVICE_NAME}"

usage() {
  echo "Uso: $0 {enable|disable|status}"
  echo
  echo "Comandos:"
  echo "  enable   Configura o Sister-Studio para iniciar automaticamente com o sistema (boot/login)"
  echo "  disable  Desativa a inicialização automática com o sistema"
  echo "  status   Verifica o estado atual da inicialização automática no systemd"
  exit 1
}

cmd_enable() {
  echo "Configurando inicialização automática do Sister-Studio via systemd user service..."
  mkdir -p "$SYSTEMD_USER_DIR"

  cat > "$SERVICE_DEST" <<EOF
[Unit]
Description=Sister-Studio - Estúdio Audiovisual Local
Documentation=https://github.com/jpereiratrindade/sister-studio
After=network.target network-online.target
Wants=network-online.target

[Service]
Type=oneshot
RemainAfterExit=yes
WorkingDirectory=$ROOT_DIR
ExecStart=$ROOT_DIR/scripts/run_all.sh --fast
ExecStop=$ROOT_DIR/scripts/stop_all.sh
TimeoutStartSec=180
KillMode=mixed

[Install]
WantedBy=default.target
EOF

  systemctl --user daemon-reload
  systemctl --user enable "$SERVICE_NAME"

  echo
  echo "=========================================================="
  echo "✅ Inicialização automática ativada com sucesso!"
  echo "Arquivo criado: $SERVICE_DEST"
  echo "Estado systemd: $(systemctl --user is-enabled "$SERVICE_NAME")"
  
  local linger_status
  linger_status="$(loginctl show-user "$USER" --property=Linger 2>/dev/null || echo "Linger=no")"
  if [[ "$linger_status" == *"Linger=yes"* ]]; then
    echo "Linger do usuário: Ativo (o sistema subirá no boot mesmo sem login gráfico)."
  else
    echo "💡 Dica: para subir no boot mesmo sem login interativo, execute: loginctl enable-linger"
  fi
  echo "=========================================================="
}

cmd_disable() {
  echo "Desativando inicialização automática do Sister-Studio..."
  if systemctl --user is-enabled "$SERVICE_NAME" >/dev/null 2>&1; then
    systemctl --user disable "$SERVICE_NAME"
  fi

  if [[ -f "$SERVICE_DEST" ]]; then
    rm -f "$SERVICE_DEST"
    echo "Arquivo $SERVICE_DEST removido."
  fi

  systemctl --user daemon-reload
  echo "✅ Inicialização automática desativada."
}

cmd_status() {
  echo "=========================================================="
  echo "   Sister-Studio · Status da Inicialização Automática     "
  echo "=========================================================="
  if [[ -f "$SERVICE_DEST" ]]; then
    local enabled_state active_state
    enabled_state="$(systemctl --user is-enabled "$SERVICE_NAME" 2>/dev/null || echo "não")"
    active_state="$(systemctl --user is-active "$SERVICE_NAME" 2>/dev/null || true)"
    [[ -z "$active_state" ]] && active_state="inativo"

    echo "Serviço configurado: Sim ($SERVICE_DEST)"
    echo "Habilitado no boot:  $enabled_state"
    echo "Estado da unidade:   $active_state"
  else
    echo "Serviço configurado: Não (inicialização automática desligada)"
  fi

  local linger_status
  linger_status="$(loginctl show-user "$USER" --property=Linger 2>/dev/null || echo "Linger=no")"
  echo "Linger de usuário:   $linger_status"
  echo "=========================================================="
}

ACTION="${1:-}"
case "$ACTION" in
  enable)
    cmd_enable
    ;;
  disable)
    cmd_disable
    ;;
  status)
    cmd_status
    ;;
  *)
    usage
    ;;
esac
