# Sister-Studio v0.3.0-alpha.12

Esta versão marca um grande avanço na experiência do usuário, na automação do ciclo de vida
do sistema e na expansão das capacidades de clonagem e pós-produção audiovisual:

## Destaques da Versão

- **Interface de Montagem de Podcasts Harmonizada:**
  Redesign completo de `podcast.html` e `podcast.css` totalmente integrado ao design system
  Sister-Studio: barra lateral unificada, topbar de status, etapas `01`, `02`, `03`, cards de clipes
  e controles precisos de harmonização de volume LUFS, fades e crossfades.

- **CLI Unificado `./sister`:**
  Gerenciamento simplificado e centralizado de todo o ambiente Sister-Studio através de um único comando:
  `./sister start`, `./sister stop`, `./sister restart`, `./sister status`, `./sister urls`,
  `./sister check-updates`, `./sister update`, `./sister test` e `./sister logs`.

- **Verificação Automática de Atualizações:**
  Novo endpoint `/api/system/update` e badges visuais na interface com indicadores pulsantes
  notificando a disponibilidade de novas releases no GitHub.
  Ferramentas de linha de comando `scripts/check_updates.sh` e `scripts/update.sh` para atualização
  segura em um comando.

- **Prática Profissional de Releases e Tags:**
  Governança de versionamento SemVer formalizada (`docs/governance/RELEASE_PRACTICE.md`),
  arquivo raiz `VERSION`, sincronismo de contratos e script de release automatizado (`scripts/create_release.sh`).

- **Suporte ao Motor F5-TTS:**
  Integração do motor de clonagem ultrarrápido F5-TTS para síntese e clonagem vocal com fidelidade prosódica.

- **Qualidade e Contratos C++20 / Python:**
  100% de aprovação na suíte de testes de composição C++20, motores de voz, contratos e integridade de workspace.
