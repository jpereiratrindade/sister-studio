# Sister-Studio

Estúdio audiovisual para rede local, sem usuário e senha, com composição
procedural, síntese e clonagem de voz e produção de vídeo. Os três módulos usam
um workspace local compartilhado e são acessados diretamente em suas portas.

## Capacidades

- composição procedural determinística com exportação MIDI, WAV e OGG;
- renderização instrumental opcional com FluidSynth e SoundFont;
- síntese e clonagem local de voz com Pocket TTS;
- geração de legendas SRT sincronizadas;
- editor de cenas com imagens, narração, trilha e legendas;
- renderização MP4 com FFmpeg e perfil experimental de acabamento e movimento;
- biblioteca local de arquivos gerados e carregados;
- download, reutilização e exclusão no workspace compartilhado da instalação.

## Arquitetura

O runtime principal é C++20:

- `apps/audio`: shell web, composição e API;
- `services/voice`: adaptador isolado Python/PyTorch para Pocket TTS;
- `services/video`: adaptador isolado Python/FFmpeg para renderização;
- PostgreSQL: metadados de voz e auditoria técnica local.

Não existe gateway no modo operacional. Composição, Voz e Vídeo escutam na LAN
e usam o mesmo identificador técnico local. O Studio não consulta, inicia nem
reutiliza sessão do SisTer.

```text
Navegador
   |-- Composição C++20 HTTP :18013
   |-- Voz/Pocket TTS HTTPS :18043
   `-- Vídeo/FFmpeg HTTP :18014

Metadados de voz -> PostgreSQL local :55433
```

Detalhes: [arquitetura](docs/architecture.md) e
[governança de engenharia](docs/governance/ENGINEERING.md). Integrações que
tratem dados também seguem a
[governança LGPD](docs/governance/DATA_PROTECTION.md).

## Requisitos

- Linux com Bash;
- compilador C++20, CMake e Ninja;
- Python 3 e suporte a ambientes virtuais;
- FFmpeg e FFprobe;
- Podman ou Docker;
- OpenSSL.

O Pocket TTS e seus modelos podem exigir recursos consideráveis de CPU, memória
e armazenamento.

Os recursos experimentais de mídia são opt-in. Consulte
[o experimento de mídia natural](docs/experiments/natural-media.md) antes de
ativá-los; o comportamento estável permanece como padrão.

## Executar o Studio completo

```bash
./scripts/run_all.sh
```

O comando prepara os ambientes, valida o workspace, executa os testes, inicia
os módulos do Studio e publica o estado pronto somente após os smoke tests.
Esse fluxo não inicia nem consulta o SisTer e não solicita login.

Acesse:

- composição: `http://<ip-da-maquina>:18013`;
- montagem de podcast: `http://<ip-da-maquina>:18013/podcast.html`;
- voz: `https://<ip-da-maquina>:18043`;
- vídeo: `http://<ip-da-maquina>:18014`;
- preparação do certificado local: `http://<ip-da-maquina>:8088`.

Para gravação pelo microfone em outro computador, instale o certificado local
oferecido na porta `8088` antes de abrir o módulo de Voz.

Para consultar ou encerrar:

```bash
./scripts/status.sh
./scripts/stop_all.sh
```

## Dados e privacidade

Este modo confia na rede local: qualquer dispositivo que alcance as portas do
Studio pode consultar, criar e excluir conteúdo do workspace compartilhado. Não
publique essas portas na internet; use firewall ou uma VLAN confiável.

Dados de execução nunca devem ser versionados. Eles permanecem sob `var/`:

- `var/audio/generated/<local_id>/`: composições e metadados;
- `var/pocket-tts/voices/<local_id>/`: perfis vocais;
- `var/pocket-tts/outputs/<local_id>/`: locuções e legendas;
- `var/video/users/<local_id>/`: projeto, uploads, áudio, SRT e renders;
- `var/models/`: modelos de inferência;
- `var/venvs/`: ambientes Python;
- `var/run/` e `**/.run/`: processos e logs.

Os serviços ignoram identidades fornecidas pelo cliente e usam somente o
identificador técnico configurado no processo. Veja
[acesso e arquivos](docs/access-and-files.md).

A montagem reúne contribuições por participante/bloco, com cortes, pausas,
harmonização de volume e exportação WAV/MP3/OGG. Veja
[o módulo de áudio](apps/audio/README.md#montar-podcast-a-partir-de-contribuições).

## Desenvolvimento e testes

```bash
./scripts/run_quality.sh
```

O pipeline valida o workspace, normalização de mídia, testes do editor de vídeo,
build e testes C++20, determinismo MIDI e contratos de governança.

Consulte [CONTRIBUTING.md](CONTRIBUTING.md) antes de enviar mudanças e
[SECURITY.md](SECURITY.md) para reportar vulnerabilidades.

Antes da primeira publicação, use o
[checklist de publicação](docs/publication-checklist.md) e revise
[os componentes de terceiros](THIRD_PARTY_NOTICES.md).

Histórico de versões: [CHANGELOG.md](CHANGELOG.md).

## Migração

As bases antigas são preservadas durante a homologação. Para importar novamente
dados legados:

```bash
./scripts/migrate_legacy_data.sh
```

## Licença

Sister-Studio é software livre distribuído sob a
[GNU General Public License v3.0](LICENSE), identificador SPDX
`GPL-3.0-only`.

Copyright © 2026 Sister-Studio contributors.

## Premissas de desenvolvimento

**Simples, leve. Sempre pronto. Sempre incompleto!**

[Significado e símbolos das premissas](docs/sister-principles/README.md).
