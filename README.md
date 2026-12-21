# Sister-Studio

Estúdio audiovisual para rede local, sem usuário e senha, com composição
procedural, síntese e clonagem de voz e produção de vídeo. Os três módulos usam
um workspace local compartilhado e são acessados diretamente em suas portas.

## Capacidades

- composição procedural determinística com exportação MIDI, WAV e OGG;
- **Sound Lab** para bateria, baixo e arranjos em camadas, com partituras editáveis e síntese local;
- renderização instrumental opcional com FluidSynth e SoundFont;
- síntese e clonagem local de voz em português com o motor neural Qwen3-TTS (aceleração GPU AMD ROCm e fallback adaptativo para CPU);
- estúdio de montagem sequencial de podcast com cortes, organização de blocos e harmonização de volume LUFS em duas passagens;
- geração de legendas SRT sincronizadas;
- editor de cenas com imagens, narração, trilha e legendas;
- estúdio **Animation** (`ANIMATION-EXP00-A`) para importação de pacotes `.sisvideo`, edição de takes/camadas/keyframes e renderização MP4 por camadas em C++20;
- renderização MP4 com FFmpeg e perfil experimental de acabamento e movimento;
- biblioteca local de arquivos gerados e carregados;
- download, reutilização e exclusão no workspace compartilhado da instalação.

## Arquitetura

O runtime principal é C++20:

- `apps/audio`: shell web, composição e API;
- `services/voice`: adaptador isolado Python/PyTorch para síntese e clonagem neural (Qwen3-TTS);
- `services/video`: adaptador isolado Python/FFmpeg para renderização;
- PostgreSQL: metadados de voz e auditoria técnica local.

Não existe gateway no modo operacional. Composição, Voz e Vídeo escutam na LAN
e usam o mesmo identificador técnico local. O Studio não consulta, inicia nem
reutiliza sessão do SisTer.

```text
Navegador
   |-- Composição C++20 HTTP :18013
   |-- Estúdio de Voz HTTPS :18043 (Qwen3-TTS)
   `-- Vídeo/FFmpeg HTTP :18014

Metadados de voz -> PostgreSQL local :55433
```

Detalhes: [arquitetura](docs/architecture.md) e
[governança de engenharia](docs/governance/ENGINEERING.md). Integrações que
tratem dados também seguem a
[governança LGPD](docs/governance/DATA_PROTECTION.md).

## Requisitos

- Linux com Bash;
- compilador C++20, CMake, Ninja, cabeçalhos OpenSSL e nlohmann-json;
- Python 3 e suporte a ambientes virtuais;
- FFmpeg e FFprobe;
- Podman ou Docker.

No Fedora:
```bash
sudo dnf install -y --allowerasing gcc-c++ cmake ninja-build python3-devel ffmpeg podman openssl-devel json-devel libarchive-devel
```

No Ubuntu / Debian:
```bash
sudo apt update && sudo apt install -y build-essential cmake ninja-build python3-venv python3-dev ffmpeg podman libssl-dev nlohmann-json3-dev libarchive-dev
```

### Adaptação ao Hardware e Performance

O Sister-Studio classifica automaticamente o hardware e seleciona a melhor estratégia de execução:
- **Estações de Alto Desempenho (ex: AMD Radeon RX 7900 XTX 24GB + 64GB RAM):** Aceleração ROCm nativa, bfloat16, *Warm Memory Cache* e Qwen3-TTS 1.7B.
- **Hardware Mais Limitado / Laptops:** Fallback automático para CPU, controle de threads para evitar travamentos e Qwen3-TTS 0.6B Base adaptativo.
Consulte o guia completo em [Adaptação ao Hardware](docs/HARDWARE_ADAPTATION.md).

Os recursos experimentais de mídia são opt-in. Consulte
[o experimento de mídia natural](docs/experiments/natural-media.md) antes de
ativá-los; o comportamento estável permanece como padrão.

## Executar e Gerenciar o Studio

O Sister-Studio conta com o CLI unificado `./sister` na raiz do projeto:

```bash
# Iniciar o sistema (modo rápido no dia a dia):
./sister start

# Consultar status dos módulos e links de acesso:
./sister status

# Verificar se há novas versões disponíveis no GitHub:
./sister check-updates

# Atualizar o Sister-Studio para a versão mais recente do GitHub:
./sister update

# Configurar para subir automaticamente com o boot do sistema / login:
./sister autostart enable

# Consultar ou desativar a inicialização automática:
./sister autostart status
./sister autostart disable

# Parar ou reiniciar:
./sister stop
./sister restart
```

O comando `./scripts/run_all.sh` continua disponível para inicializações completas com validação rigorosa de testes unitários prévia.

A inicialização automática usa `--fast`, mantendo os testes de disponibilidade dos módulos, e tenta novamente após falhas. Execute `./sister autostart enable` para atualizar uma unidade já instalada. O PostgreSQL e seus auxiliares de rede permanecem independentes do serviço do Studio.

O ciclo completo inclui Composição/Podcast, Sound Lab e camadas, Voz, Vídeo,
Animação, Learning (somente loopback) e o worker de inferência. Falha do worker
impede o anúncio de prontidão. Os modelos neurais continuam carregados sob
demanda, conforme a política de memória do worker.

O autostart instala também um timer de saúde a cada minuto. O verificador C++20
consulta as APIs e páginas locais; após duas verificações consecutivas malsucedidas
(com intervalo de dez segundos), o systemd reinicia o conjunto. `./sister stop`
desativa o timer junto do serviço, sem recuperação contra uma parada voluntária.
Com `Linger=yes`, a unidade inicia no boot mesmo sem login gráfico. O monitor
detecta indisponibilidade; não substitui a suíte de testes nem garante ausência
de falhas em toda produção.

Acesse diretamente na sua rede local:

- composição: `http://<ip-da-maquina>:18013`;
- montagem de podcast: `http://<ip-da-maquina>:18013/podcast.html`;
- voz: `https://<ip-da-maquina>:18043`;
- vídeo: `http://<ip-da-maquina>:18014`;
- animação (Animation Studio): `http://<ip-da-maquina>:18014/animation`;
- preparação do certificado local: `http://<ip-da-maquina>:8088`.

Para gravação pelo microfone em outro computador, instale o certificado local
oferecido na porta `8088` antes de abrir o módulo de Voz.

## Aprendizagem local (experimental)

Mandarim (catálogo inicial HSK1 + importação XLSX), flashcards bidirecionais,
revisão espaçada por modalidade, edição, backups e biblioteca reutilizável de
pronúncias nativas geradas com Qwen3-TTS CustomVoice (com aprovação e pacote
portátil `.zip` para estudo offline). O módulo independente não inicia os
motores audiovisuais durante o estudo e escuta exclusivamente em loopback.

```bash
./sister learning start
./sister learning seed
./sister learning open
./sister learning desktop install
```

Veja dependências, limites e critérios em
[LEARNING-EXP00-A](docs/experiments/LEARNING-EXP00-A.md) e
[LEARNING-EXP00-B](docs/experiments/LEARNING-EXP00-B.md).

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

A seção Animation e a amostra local “Amanhecer no Pampa” estão descritas em
[ANIMATION-EXP00-A](docs/experiments/ANIMATION-EXP00-A.md).

Sound Lab: `http://<host>:18013/sound-lab.html`; Composição:
`http://<host>:18013/composition.html`. A página inicial reúne os sete módulos,
incluindo Animation e Aprendizagem. Detalhes em
[Sound Lab](docs/governance/SOUND_LAB.md).
