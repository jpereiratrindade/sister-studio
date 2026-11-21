#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

if [[ $# -lt 1 ]]; then
  echo "Uso: $0 <versão-tag> [mensagem-descritiva]"
  echo "Exemplo: $0 v0.3.0 \"Sister-Studio v0.3.0: Release estável com Podcasts harmonizados e launcher unificado\""
  exit 1
fi

TAG="$1"
if [[ ! "$TAG" =~ ^v[0-9]+\.[0-9]+\.[0-9]+(-[a-zA-Z0-9.]+)?$ ]]; then
  echo "Erro: A tag '$TAG' não segue o padrão SemVer v<MAJOR>.<MINOR>.<PATCH>[-PRERELEASE]."
  echo "Exemplos válidos: v0.3.0, v0.3.0-alpha.12, v0.3.1"
  exit 1
fi

RAW_VERSION="${TAG#v}"
MESSAGE="${2:-Sister-Studio $TAG}"

# 1. Checa branch e git status
CURRENT_BRANCH="$(git rev-parse --abbrev-ref HEAD)"
if [[ "$CURRENT_BRANCH" != "main" ]]; then
  echo "Aviso: você está na branch '$CURRENT_BRANCH'. Releases devem ser feitas a partir da branch 'main'."
  read -p "Deseja continuar mesmo assim? (s/N) " -n 1 -r
  echo
  [[ $REPLY =~ ^[Ss]$ ]] || exit 1
fi

if git rev-parse "$TAG" >/dev/null 2>&1; then
  echo "Erro: A tag '$TAG' já existe neste repositório."
  exit 1
fi

echo "=========================================================="
echo "    Criando release do Sister-Studio: $TAG ($RAW_VERSION) "
echo "=========================================================="

# 2. Atualiza VERSION e contratos
echo "$RAW_VERSION" > "$ROOT_DIR/VERSION"
python3 -c "
import json
p = '$ROOT_DIR/contracts/system_manifest.json'
with open(p, 'r') as f: data = json.load(f)
data['system_version'] = '$RAW_VERSION'
with open(p, 'w') as f: json.dump(data, f, indent=2); f.write('\n')
"

# 3. Executa testes de qualidade completos
echo "Executando suíte completa de qualidade e testes..."
./scripts/run_quality.sh

# 4. Commit do bump de versão
git add "$ROOT_DIR/VERSION" "$ROOT_DIR/contracts/system_manifest.json"
if ! git diff --cached --quiet; then
  git commit -m "chore(release): bump version to $TAG"
fi

# 5. Criação da tag anotada
echo "Criando tag anotada $TAG..."
git tag -a "$TAG" -m "$MESSAGE"

# 6. Push local -> remoto
echo "Enviando commit e tag para o GitHub..."
git push origin "$CURRENT_BRANCH"
git push origin "$TAG"

# 7. Criação da GitHub Release via gh CLI se disponível
if command -v gh >/dev/null 2>&1 && gh auth status >/dev/null 2>&1; then
  PRERELEASE_FLAG=""
  if [[ "$TAG" =~ -(alpha|beta|rc) ]]; then
    PRERELEASE_FLAG="--prerelease"
  fi
  echo "Publicando release no GitHub via gh CLI..."
  gh release create "$TAG" \
    --title "Sister-Studio $TAG" \
    --notes "$MESSAGE" \
    $PRERELEASE_FLAG \
    --generate-notes || true
  echo "Release no GitHub publicada com sucesso!"
fi

echo "=========================================================="
echo "🎉 Release $TAG publicada com sucesso local e remotamente!"
echo "=========================================================="

