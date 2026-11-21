#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

echo "=========================================================="
echo "          Sister-Studio · Atualização do Sistema          "
echo "=========================================================="

# 1. Verifica se a árvore de trabalho possui modificações não salvas
if ! git diff --quiet || ! git diff --cached --quiet; then
  echo "⚠️  Existem alterações locais não comitadas no repositório."
  echo "   Faça commit ou stash antes de atualizar para evitar conflitos:"
  git status -s
  exit 1
fi

# 2. Verifica se serviços estão ativos no momento
SERVICES_WERE_RUNNING=false
if curl -fsS "http://127.0.0.1:${SISTER_AUDIO_PORT:-18013}/api/health" >/dev/null 2>&1 || \
   curl -kfsS "https://127.0.0.1:${PORT:-18043}/api/health" >/dev/null 2>&1; then
  SERVICES_WERE_RUNNING=true
fi

# 3. Atualiza do GitHub
PREV_COMMIT="$(git rev-parse --short HEAD)"
echo "Buscando atualizações e releases no GitHub..."
git fetch --tags origin
git pull --ff-only origin main
NEW_COMMIT="$(git rev-parse --short HEAD)"

if [[ "$PREV_COMMIT" == "$NEW_COMMIT" ]]; then
  echo "✅ O Sister-Studio já está no commit mais recente ($NEW_COMMIT)."
else
  echo "⬇️  Atualizado do commit $PREV_COMMIT para $NEW_COMMIT."
fi

# 4. Reconstrói binários C++ se apps/audio tiver sido modificado
if git diff --name-only "$PREV_COMMIT" "$NEW_COMMIT" 2>/dev/null | grep -q "^apps/audio/"; then
  echo "Compilando módulo de áudio (C++20)..."
  cmake --build apps/audio/build --parallel
fi

# 5. Executa migrações/bootstraps se necessário
if git diff --name-only "$PREV_COMMIT" "$NEW_COMMIT" 2>/dev/null | grep -qE "requirements\.txt|bootstrap"; then
  echo "Atualizando dependências de serviços..."
  ./services/voice/scripts/bootstrap.sh
  ./services/video/scripts/bootstrap.sh
fi

# 6. Reinicia serviços se estavam ativos
if [[ "$SERVICES_WERE_RUNNING" == "true" ]]; then
  echo "Reiniciando os serviços do Sister-Studio..."
  ./scripts/stop_all.sh >/dev/null 2>&1 || true
  ./scripts/run_all.sh --fast
else
  echo "Os serviços estavam parados. Para iniciar agora: ./sister start"
fi

CURRENT_VER="v$(tr -d ' \r\n' < "$ROOT_DIR/VERSION" 2>/dev/null || echo "0.3.0")"
echo "=========================================================="
echo "✅ Sister-Studio atualizado com sucesso para $CURRENT_VER ($NEW_COMMIT)!"
echo "=========================================================="
