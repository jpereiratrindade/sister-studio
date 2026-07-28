# Sister-Studio · Composição e gateway

Plataforma local de áudio com composição procedural, gateway C++20 e interface
web. O módulo Voz incorpora o Pocket-TTS para criação de perfil e síntese local.
Com os mesmos parâmetros e a mesma seed, MIDI e WAV são idênticos. A exportação
OGG usa FFmpeg/Vorbis para arquivos compactos.

Na linha experimental `v0.3.0-alpha.10`, a interface também pode renderizar o
MIDI com FluidSynth e um banco SoundFont local. O sintetizador interno continua
sendo o padrão e funciona sem dependências adicionais.

Cada camada musical possui ganho independente de 0% a 100%. O ganho altera a
velocidade das notas no próprio MIDI, por isso é respeitado tanto pela síntese
interna quanto pelo FluidSynth e por outros instrumentos MIDI compatíveis.

Os conjuntos Acústico, Jazz, Orquestral e Pop selecionam instrumentos e kits
distintos do FluidR3 GM. O botão de reprodução usa o WAV final; não reconstrói
mais uma aproximação com osciladores do navegador.

Para habilitar o modo:

```bash
export SISTER_AUDIO_SOUNDFONT="$PWD/../../var/models/soundfonts/seu-banco.sf2"
```

O executável `fluidsynth` deve estar no `PATH`; alternativamente, configure
`SISTER_AUDIO_FLUIDSYNTH` com o caminho absoluto. O banco não é baixado nem
versionado automaticamente porque cada SoundFont possui licença própria.

Em sistemas Fedora imutáveis, o projeto também reconhece automaticamente
`scripts/fluidsynth-toolbox` e
`var/models/soundfonts/FluidR3_GM.sf2`. Isso permite manter FluidSynth em um
Toolbx dedicado, sem adicionar bibliotecas gráficas à imagem rpm-ostree.

Para preparar esse ambiente automaticamente:

```bash
../../scripts/bootstrap_natural_audio.sh
```

Não instale `fluidsynth-devel`: o Sister-Studio usa apenas o executável e esse
pacote de desenvolvimento adicionaria dependências gráficas desnecessárias.

## Executar o módulo isoladamente

```bash
./scripts/run_all.sh
```

Acesse `http://127.0.0.1:8013` somente no modo isolado. Na plataforma completa,
use `../../scripts/run_all.sh` e acesse o gateway HTTPS na porta `8443`.

Para parar:

```bash
./scripts/stop.sh
```

## CLI

```bash
cmake -S . -B build -G Ninja
cmake --build build
./build/sister_audio generate \
  --preset minimal --bpm 90 --duration 30 --seed 12345 \
  --output ../../var/audio/generated/first_beat.mid \
  --wav-output ../../var/audio/generated/first_beat.wav \
  --ogg-output ../../var/audio/generated/first_beat.ogg
```

## API

```text
GET    /api/health
GET    /api/presets
GET    /api/modules/voice
GET    /api/generations
POST   /api/generations
GET    /api/generations/{id}
GET    /api/generations/{id}/midi
GET    /api/generations/{id}/wav
GET    /api/generations/{id}/ogg
DELETE /api/generations/{id}
```

## Containers

```bash
podman compose -f compose.yml up --build
```

## Estrutura

- `include/` e `src/`: domínio, regras, sintetizador PCM, formatos, API e CLI;
- `web/`: interface responsiva e prévia Web Audio;
- `tests/`: determinismo, domínio e validade MIDI;
- `contracts/`: manifesto de integração;
- `docs/` e `adr/`: arquitetura e decisões;
- `scripts/`: qualidade, execução e smoke.

As gerações produzidas pelo servidor ficam em
`../../var/audio/generated/<user_id>/` e só são consultadas pelo proprietário.

## Arquitetura do módulo Voz

A interface, o contrato, o monitoramento e a orquestração pertencem ao
Sister-Studio C++20. O Pocket TTS permanece como motor de inferência isolado em
Python/PyTorch na porta interna `18043`, pois o modelo não possui hoje um
runtime C++ equivalente validado. Entradas WebM, OGG, WAV e outros formatos são
normalizadas para WAV mono PCM 16-bit/24 kHz antes da criação do perfil.

O frontend segue a identidade da Arquitetura Fundadora de Resiliência: shell
azul institucional, navegação lateral, cards claros, acentos teal e tipografia
compacta. Consulte [SISTER_INTEGRATION.md](SISTER_INTEGRATION.md) antes de mudar
portas, containers ou contratos.

## Licença

Este módulo integra o Sister-Studio e é distribuído sob `GPL-3.0-only`.
Consulte [a licença do monorepo](../../LICENSE).
