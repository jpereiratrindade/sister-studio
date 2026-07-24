# Sister-Studio

Estúdio audiovisual local e multiusuário para composição procedural, síntese e
clonagem de voz e produção de vídeo. O produto reúne os módulos em uma única
interface HTTPS, com autenticação compartilhada e arquivos isolados por conta.

## Capacidades

- composição procedural determinística com exportação MIDI, WAV e OGG;
- renderização instrumental opcional com FluidSynth e SoundFont;
- síntese e clonagem local de voz com Pocket TTS;
- geração de legendas SRT sincronizadas;
- editor de cenas com imagens, narração, trilha e legendas;
- renderização MP4 com FFmpeg e perfil experimental de acabamento e movimento;
- contas administrativas e comuns, sessões protegidas e auditoria;
- biblioteca privada de arquivos gerados e carregados;
- download, reutilização e exclusão controlados pelo proprietário.

## Arquitetura

O runtime principal é C++20:

- `apps/audio`: shell web, composição, API e gateway HTTPS;
- `services/voice`: adaptador isolado Python/PyTorch para Pocket TTS;
- `services/video`: adaptador isolado Python/FFmpeg para renderização;
- PostgreSQL: usuários, sessões, autoria, metadados e auditoria.

Somente o gateway escuta na rede. Os adaptadores internos ficam ligados a
`127.0.0.1` e recebem uma identidade inserida pelo gateway depois da validação
da sessão.

Quando aberto pelo SisTer no mesmo host, o gateway reutiliza o cookie
`sister_session` e valida a identidade diretamente em `/api/me` nas instâncias
locais autorizadas. A porta `8443` permanece porque é a fronteira HTTPS do
Studio; sua presença não representa um segundo login.

```text
Navegador
   |
   v
Gateway HTTPS C++20 :8443
   |-- Composição C++20 :18013
   |-- Voz/Pocket TTS :18043
   |-- Vídeo/FFmpeg :18014
   `-- PostgreSQL :55433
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

## Início rápido

```bash
./scripts/run_all.sh
```

O comando prepara os ambientes, valida o workspace, executa os testes, inicia
os módulos e publica o estado pronto somente após os smoke tests.

Acesse:

- plataforma: `https://<ip-da-maquina>:8443`;
- composição: `/`;
- voz: `/voz/`;
- vídeo: `/video/`;
- usuários, somente administradores: `/admin/users`;
- preparação do certificado local: `http://<ip-da-maquina>:8088`.

No primeiro acesso é criada a conta administradora. As contas seguintes são
criadas por um administrador.

Para consultar ou encerrar:

```bash
./scripts/status.sh
./scripts/stop_all.sh
```

## Dados e privacidade

Dados de execução nunca devem ser versionados. Eles permanecem sob `var/`:

- `var/audio/generated/<user_id>/`: composições e metadados;
- `var/pocket-tts/voices/<user_id>/`: perfis vocais;
- `var/pocket-tts/outputs/<user_id>/`: locuções e legendas;
- `var/video/users/<user_id>/`: projeto, uploads, áudio, SRT e renders;
- `var/models/`: modelos de inferência;
- `var/venvs/`: ambientes Python;
- `var/run/` e `**/.run/`: processos e logs.

O gateway remove cabeçalhos de identidade fornecidos pelo cliente e encaminha
somente o usuário obtido de uma sessão válida. Consulta, download e exclusão
repetem a verificação de propriedade. Veja
[acesso e arquivos](docs/access-and-files.md).

A API inicial com o SisTer oferece somente capacidades e saúde sanitizada, com
token de serviço e TLS verificado, sem dados pessoais, voz, texto ou mídia.
Veja a [integração](SISTER_INTEGRATION.md).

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
