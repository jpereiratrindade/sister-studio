# Sister-Studio v0.3.0-alpha.12

Esta versão consolida a experiência de uso, automatiza o ciclo de vida do sistema
e refina a arquitetura audiovisual do monorepo com governança e foco estrito na língua portuguesa:

## Destaques da Versão

- **Interface de Montagem de Podcasts Harmonizada:**
  Redesign completo de `podcast.html` e `podcast.css` totalmente integrado ao design system
  Sister-Studio: barra lateral unificada, topbar com badge de versão, etapas `01`, `02`, `03`,
  cards de clipes organizados e controles de harmonização de volume em duas passagens LUFS,
  fades e crossfades com exportação WAV, MP3 e OGG.

- **CLI Unificado `./sister`:**
  Gerenciamento centralizado de todo o ambiente Sister-Studio na raiz do repositório:
  `./sister start` (início rápido sem repetição de testes), `./sister stop`, `./sister restart`,
  `./sister status`, `./sister urls`, `./sister check-updates`, `./sister update`,
  `./sister release` e `./sister logs`.

- **Verificação Automática de Atualizações no GitHub:**
  Endpoint `/api/system/update` com cache de 10 minutos e badges visuais nas interfaces
  (Voz, Composição e Podcast) com indicador pulsante quando novas releases estiverem disponíveis.
  Utilitários de terminal `scripts/check_updates.sh` e `scripts/update.sh` para verificação
  e atualização automatizadas.

- **Prática Formal de Releases e Versionamento SemVer:**
  Governança de versionamento formalizada em `docs/governance/RELEASE_PRACTICE.md`,
  arquivo raiz `VERSION`, sincronismo de contratos e script de release automatizado (`scripts/create_release.sh`).

- **Catálogo de Síntese Vocal Focado em Português:**
  Foco estrito em fidelidade prosódica em língua portuguesa (Pocket-TTS, Chatterbox Multilingual V3 PT-BR
  e Qwen3-TTS 0.6B/1.7B com aceleração AMD ROCm / CPU). Motores não-lusófonos ou sem prosódia nativa
  (como F5-TTS) permanecem expressamente removidos do catálogo de inferência e barrados por contrato de testes.

- **Qualidade e Contratos C++20 / Python:**
  100% de aprovação na suíte de testes de composição C++20, motores de voz, testes de isolamento
  de catálogo, renderização de vídeo e governança de workspace.
