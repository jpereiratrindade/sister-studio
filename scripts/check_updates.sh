#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
JSON_MODE=false
QUIET_MODE=false
STARTUP_MODE=false

for arg in "$@"; do
  case "$arg" in
    --json) JSON_MODE=true ;;
    --quiet|-q) QUIET_MODE=true ;;
    --startup) STARTUP_MODE=true ;;
  esac
done

# 1. Versão local
CURRENT_VERSION="unknown"
if [[ -f "$ROOT_DIR/VERSION" ]]; then
  CURRENT_VERSION="v$(tr -d ' \r\n' < "$ROOT_DIR/VERSION")"
elif git -C "$ROOT_DIR" describe --tags --always >/dev/null 2>&1; then
  CURRENT_VERSION="$(git -C "$ROOT_DIR" describe --tags --always)"
fi
CURRENT_COMMIT="$(git -C "$ROOT_DIR" rev-parse --short HEAD 2>/dev/null || echo "unknown")"

# 2. Consulta a releases/tags remotas no GitHub
LATEST_RELEASE_TAG=""
LATEST_RELEASE_NAME=""
LATEST_RELEASE_DATE=""
LATEST_RELEASE_URL=""
COMMITS_BEHIND=0

# Tentativa 1: gh CLI com timeout defensivo
if command -v gh >/dev/null 2>&1 && gh auth status >/dev/null 2>&1; then
  RELEASE_JSON="$(timeout 4 gh release list --repo jpereiratrindade/sister-studio --limit 1 --json tagName,name,publishedAt,url 2>/dev/null || true)"
  if [[ -n "$RELEASE_JSON" && "$RELEASE_JSON" != "[]" ]]; then
    LATEST_RELEASE_TAG="$(python3 -c "import sys, json; data=json.loads(sys.argv[1]); print(data[0]['tagName'] if data else '')" "$RELEASE_JSON" 2>/dev/null || true)"
    LATEST_RELEASE_NAME="$(python3 -c "import sys, json; data=json.loads(sys.argv[1]); print(data[0].get('name') or data[0]['tagName'] if data else '')" "$RELEASE_JSON" 2>/dev/null || true)"
    LATEST_RELEASE_DATE="$(python3 -c "import sys, json; data=json.loads(sys.argv[1]); print(data[0].get('publishedAt','') if data else '')" "$RELEASE_JSON" 2>/dev/null || true)"
    LATEST_RELEASE_URL="$(python3 -c "import sys, json; data=json.loads(sys.argv[1]); print(data[0].get('url','') if data else '')" "$RELEASE_JSON" 2>/dev/null || true)"
  fi
fi

# Tentativa 2: fallback via git ls-remote se gh não encontrou release
if [[ -z "$LATEST_RELEASE_TAG" ]]; then
  REMOTE_TAGS="$(timeout 4 git -C "$ROOT_DIR" ls-remote --tags origin 2>/dev/null || true)"
  if [[ -n "$REMOTE_TAGS" ]]; then
    LATEST_RELEASE_TAG="$(echo "$REMOTE_TAGS" | grep -v '\^{}' | awk '{print $2}' | sed 's#refs/tags/##' | sort -V | tail -n 1)"
    LATEST_RELEASE_NAME="Tag $LATEST_RELEASE_TAG"
    LATEST_RELEASE_URL="https://github.com/jpereiratrindade/sister-studio/releases/tag/$LATEST_RELEASE_TAG"
  fi
fi

# Checa commits atrás em relação a origin/main se disponível
if git -C "$ROOT_DIR" rev-parse origin/main >/dev/null 2>&1; then
  COMMITS_BEHIND="$(git -C "$ROOT_DIR" rev-list "HEAD..origin/main" --count 2>/dev/null || echo "0")"
fi

# Comparação
UPDATE_AVAILABLE=false
if [[ -n "$LATEST_RELEASE_TAG" ]]; then
  # Normaliza para comparação (remove 'v' inicial)
  CUR_NORM="${CURRENT_VERSION#v}"
  LAT_NORM="${LATEST_RELEASE_TAG#v}"
  if [[ "$CUR_NORM" != "$LAT_NORM" ]]; then
    # Verifica ordenação de versão
    HIGHER="$(printf '%s\n%s\n' "$CUR_NORM" "$LAT_NORM" | sort -V | tail -n 1)"
    if [[ "$HIGHER" == "$LAT_NORM" ]]; then
      UPDATE_AVAILABLE=true
    fi
  fi
fi

if [[ "$COMMITS_BEHIND" -gt 0 ]]; then
  UPDATE_AVAILABLE=true
fi

# Saída
if [[ "$JSON_MODE" == "true" ]]; then
  python3 -c "
import json, sys
data = {
    'current_version': sys.argv[1],
    'current_commit': sys.argv[2],
    'latest_release_tag': sys.argv[3],
    'latest_release_name': sys.argv[4],
    'latest_release_date': sys.argv[5],
    'latest_release_url': sys.argv[6],
    'commits_behind': int(sys.argv[7]),
    'update_available': sys.argv[8] == 'true'
}
print(json.dumps(data, ensure_ascii=False))
" "$CURRENT_VERSION" "$CURRENT_COMMIT" "${LATEST_RELEASE_TAG:-unknown}" "${LATEST_RELEASE_NAME:-unknown}" "$LATEST_RELEASE_DATE" "${LATEST_RELEASE_URL:-https://github.com/jpereiratrindade/sister-studio/releases}" "$COMMITS_BEHIND" "$UPDATE_AVAILABLE"
  exit 0
fi

if [[ "$QUIET_MODE" == "true" ]]; then
  [[ "$UPDATE_AVAILABLE" == "true" ]] && exit 1 || exit 0
fi

if [[ "$STARTUP_MODE" == "true" ]]; then
  echo "----------------------------------------------------------"
  echo "📦 Sister-Studio $CURRENT_VERSION ($CURRENT_COMMIT) · Verificação GitHub"
  if [[ -n "$LATEST_RELEASE_TAG" ]]; then
    if [[ "$UPDATE_AVAILABLE" == "true" ]]; then
      echo "⚠️  NOVA VERSÃO DISPONÍVEL NO GITHUB!"
      echo "   Versão no GitHub: $LATEST_RELEASE_TAG ($LATEST_RELEASE_NAME)"
      if [[ "$COMMITS_BEHIND" -gt 0 ]]; then
        echo "   Seu repositório está $COMMITS_BEHIND commit(s) atrás de origin/main."
      fi
      echo "   Execute './sister update' para atualizar automaticamente."
    else
      echo "✅ Sistema atualizado com a versão mais recente ($LATEST_RELEASE_TAG)."
    fi
  else
    echo "ℹ️  Não foi possível verificar atualizações no GitHub (offline ou timeout)."
  fi
  echo "----------------------------------------------------------"
  exit 0
fi

echo "=========================================================="
echo "   Sister-Studio · Verificação de Atualização no GitHub   "
echo "=========================================================="
echo "Versão local atual:   $CURRENT_VERSION ($CURRENT_COMMIT)"
if [[ -n "$LATEST_RELEASE_TAG" ]]; then
  echo "Última release GitHub: $LATEST_RELEASE_TAG ($LATEST_RELEASE_NAME)"
  if [[ -n "$LATEST_RELEASE_URL" ]]; then
    echo "Link da release:       $LATEST_RELEASE_URL"
  fi
else
  echo "Última release GitHub: Não identificada (sem conexão remota)"
fi

echo "----------------------------------------------------------"
if [[ "$UPDATE_AVAILABLE" == "true" ]]; then
  echo "⚠️  ATUALIZAÇÃO DISPONÍVEL!"
  if [[ "$COMMITS_BEHIND" -gt 0 ]]; then
    echo "   Seu repositório local está $COMMITS_BEHIND commit(s) atrás de origin/main."
  fi
  if [[ -n "$LATEST_RELEASE_TAG" && "$CURRENT_VERSION" != "$LATEST_RELEASE_TAG" ]]; then
    echo "   Nova versão disponível: $LATEST_RELEASE_TAG (atual: $CURRENT_VERSION)"
  fi
  echo
  echo "   Para atualizar agora de forma segura, execute:"
  echo "     ./sister update"
  echo "   ou:"
  echo "     ./scripts/update.sh"
else
  echo "✅ O Sister-Studio está atualizado com a versão mais recente!"
fi
echo "=========================================================="
