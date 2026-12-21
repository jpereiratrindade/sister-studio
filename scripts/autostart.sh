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

  local template unit
  for unit in sister-studio.service sister-studio-health.service sister-studio-health.timer sister-studio-recover.service; do
    template="$(cat "$ROOT_DIR/config/systemd/$unit.template")"
    printf '%s\n' "${template//__SISTER_ROOT__/$ROOT_DIR}" > "$SYSTEMD_USER_DIR/$unit"
  done

  systemctl --user daemon-reload
  systemctl --user enable "$SERVICE_NAME"
  if systemctl --user is-active --quiet "$SERVICE_NAME"; then
    systemctl --user start sister-studio-health.timer
  fi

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
  systemctl --user stop sister-studio-health.timer sister-studio-health.service sister-studio-recover.service 2>/dev/null || true
  if systemctl --user is-enabled "$SERVICE_NAME" >/dev/null 2>&1; then
    systemctl --user disable "$SERVICE_NAME"
  fi

  if [[ -f "$SERVICE_DEST" ]]; then
    rm -f "$SERVICE_DEST"
    echo "Arquivo $SERVICE_DEST removido."
  fi

  rm -f "$SYSTEMD_USER_DIR/sister-studio-health.timer" "$SYSTEMD_USER_DIR/sister-studio-health.service" \
    "$SYSTEMD_USER_DIR/sister-studio-recover.service"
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
