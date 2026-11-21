# Componentes de terceiros

O código do Sister-Studio é distribuído sob `GPL-3.0-only`. Dependências,
modelos e vozes mantêm suas próprias licenças e termos.

## Pocket TTS

- projeto: <https://github.com/kyutai-labs/pocket-tts>
- pacote: <https://pypi.org/project/pocket-tts/>
- licença declarada do código: MIT
- modelos: baixados em tempo de execução; consulte o model card correspondente
  no Hugging Face;
- vozes predefinidas: consulte as licenças individuais indicadas pelo projeto
  Pocket TTS.

O repositório não versiona pesos de modelos nem catálogos de voz. O operador é
responsável por revisar os termos aplicáveis antes de redistribuí-los ou
utilizá-los comercialmente.

## FFmpeg

O Sister-Studio chama executáveis FFmpeg/FFprobe instalados no sistema. A
licença efetiva do binário depende de como o FFmpeg foi compilado e distribuído.

## FluidSynth e SoundFonts

O renderizador instrumental opcional chama um executável FluidSynth instalado
pelo operador. Bancos `.sf2` e `.sf3` são dados de runtime em `var/models/` e
não fazem parte do repositório. Cada banco mantém sua própria licença; o
operador deve verificá-la antes do uso ou redistribuição.

## Outras dependências

As dependências C++ e Python estão declaradas em `apps/audio/CMakeLists.txt`,
`services/voice/requirements.txt` e `services/video/requirements.txt`.
Consulte os respectivos projetos para avisos e licenças completos.

## JSON for Modern C++ (nlohmann/json)

A montagem de podcast usa a biblioteca de headers instalada no sistema,
[JSON for Modern C++](https://github.com/nlohmann/json), de Niels Lohmann,
sob licença MIT. A dependência está declarada no CMake; os headers não são
vendorizados neste repositório.
