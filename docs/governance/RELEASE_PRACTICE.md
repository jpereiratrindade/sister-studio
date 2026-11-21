# Práxis de Versionamento e Releases do Sister-Studio

Este documento estabelece a governança formal para o versionamento semântico, criação de tags anotadas, publicação de releases no GitHub e ciclo de atualização do Sister-Studio.

---

## 1. Versionamento Semântico (SemVer)

O Sister-Studio adota estritamente a especificação [SemVer 2.0.0](https://semver.org/lang/pt-BR/):

```
v<MAJOR>.<MINOR>.<PATCH>[-<PRERELEASE>]
```

- **MAJOR (Maior)**: Modificações incompatíveis na arquitetura dos módulos (ex.: alteração nas fronteiras C++/Python, quebra de contratos de API REST ou UDS, reestruturação profunda de dados em `var/`).
- **MINOR (Menor)**: Novas funcionalidades com compatibilidade reversa (ex.: integração de novo motor como F5-TTS, novas ferramentas de montagem de podcast, novos algoritmos de síntese musical procedural).
- **PATCH (Correção)**: Correções de bugs, compatibilidade de pacotes (ex.: compatibilidade com `transformers 5.x`), melhorias de desempenho ou ajustes no CSS/HTML sem quebra de contrato.
- **PRERELEASE (Pré-lançamento)**: Identificado por sufixos como `-alpha.N` ou `-beta.N` durante etapas de desenvolvimento ou testes de campo antes da estabilização de uma versão.

---

## 2. Fonte Canônica de Versão

1. **`VERSION`**: Arquivo texto na raiz do monorepo contendo a versão atual sem o prefixo `v` (ex.: `0.3.0-alpha.11`).
2. **`contracts/system_manifest.json`**: Campo `"system_version"`.
3. **Git Tags**: A tag anotada correspondente no formato `v<VERSION>` (ex.: `v0.3.0-alpha.11`).

---

## 3. Práxis Profissional de Release

Toda nova versão deve seguir o seguinte rito:

### 3.1 Pré-requisitos de Qualidade
Nenhuma tag ou release pode ser criada se qualquer teste falhar. É obrigatória a execução com 100% de sucesso de:
```bash
./scripts/run_quality.sh
```
Isso valida:
- Compilação limpa em C++20 e todos os testes unitários (`sister_audio_tests`, `sister_podcast_tests`, `sister_voice_quality_tests`).
- Testes unitários dos módulos Python (`voice` e `video`).
- Validação estrita dos contratos de governança (`validate_tool_contracts.py` e `validate_governance_repo.py`).
- Integridade do hash canônico MIDI.

### 3.2 Criação da Tag Anotada
Tags devem ser sempre anotadas (`git tag -a`), nunca leves (*lightweight*), registrando autor, data e mensagem descritiva:
```bash
git tag -a v0.3.0 -m "Sister-Studio v0.3.0: Release estável"
```

### 3.3 Publicação no GitHub
O envio da tag e a criação da GitHub Release documentam o changelog de forma pública e rastreável:
```bash
git push origin v0.3.0
gh release create v0.3.0 --title "Sister-Studio v0.3.0" --generate-notes
```

---

## 4. Ferramentas Automatizadas no Repositório

Para simplificar a rotina do desenvolvedor e operador, o Sister-Studio fornece scripts integrados:

1. **Criar Release (`scripts/create_release.sh` ou `./sister release`)**:
   - Valida que a árvore de trabalho está limpa e no branch `main`.
   - Executa automaticamente todos os testes de qualidade.
   - Atualiza `VERSION` e `contracts/system_manifest.json`.
   - Cria o commit de versão e a tag anotada.
   - Envia para o GitHub e cria a Release via `gh`.

2. **Verificar Atualizações (`scripts/check_updates.sh` ou `./sister check-updates`)**:
   - Consulta o GitHub (usando `gh release view` ou `git ls-remote --tags origin`).
   - Compara a versão instalada localmente com a última release remota.
   - Suporta saída em texto amigável ou formato JSON (`--json`).

3. **Atualizar Sistema (`scripts/update.sh` ou `./sister update`)**:
   - Atualiza o código via `git pull --ff-only origin main`.
   - Recompila binários C++ se houver alterações de código.
   - Aplica migrações ou bootstraps necessários nos venvs.
   - Executa os testes de sanidade e reinicia os serviços ativos.
