# Multimídia: diagnóstico, configuração e instalação

## Componente e fronteira

`packages/media` contém `MediaCapabilityManager` C++20 e CLI JSON `sister_media`.
O motor C++ vincula a biblioteca; Voz e Vídeo usam binding Python fino que chama
a CLI. A seleção antes existente em `services/video/gerar_video.py` (lista de
encoders e teste de quadro real) foi movida e ampliada; o adaptador de podcast
não mantém outra política de seleção. Conversões de Voz, composição OGG e
subprocessos de análise resolvem FFmpeg/FFprobe pelo mesmo componente.

Inspeção do checkout irmão SSA-K (`include/ssak/core.hpp`, `src/system.cpp`,
`src/core.cpp`, `docs/extraction-map.md`, `README.md`) encontrou execução de
processos com orçamento/cancelamento, normalização/ingestão, ASR, fila/acervo e
`doctor` que verifica FFmpeg. Não encontrou inventário/seleção por codec, testes
VA-API ou validação de arquivo de distribuição. Nada nesse checkout foi alterado.
Não se importa o kernel C++26 em Studio C++20, nem se cria segunda fila/ASR/acervo.
O pacote é infraestrutura de capacidade para produção/distribuição, com CLI JSON
versionada que o SSA-K poderá consumir sem dependência do shell web. Uma futura
adoção deve aproveitar o executor/orçamento do kernel via adaptador, substituindo
o executor local deste pacote; não deve duplicar governança de jobs do SSA-K.

## Configurar explicitamente

No ambiente comum que inicia os três módulos:

```bash
export SISTER_MEDIA_FFMPEG=/usr/bin/ffmpeg
export SISTER_MEDIA_FFPROBE=/usr/bin/ffprobe
# Opcional: caminho absoluto da CLI já compilada.
export SISTER_MEDIA_MANAGER=/caminho/Sister-Studio/apps/audio/build/sister_media
# Opcional: diretório privado de temporários, sempre sob var/.
export SISTER_MEDIA_DATA_DIR=/caminho/Sister-Studio/var/media
```

Se um caminho configurado não existir ou não for executável, ocorre erro; não se
busca silenciosamente outro FFmpeg. Sem configuração usa PATH e registra caminho
canônico absoluto. `SISTER_AUDIO_FFMPEG` é alias legado somente quando variável
central não foi definida. Para FFmpeg explícito, ffprobe deve estar junto dele ou
ser configurado explicitamente. Reinicie módulos após mudar ambiente/executável;
a camada Python guarda resolução apenas durante vida do processo. Configurações
não são executáveis editáveis remotamente pelo navegador.

## Diagnosticar e demonstrar

```bash
cmake -S apps/audio -B apps/audio/build -G Ninja
cmake --build apps/audio/build --target sister_media_cli
apps/audio/build/sister_media inventory
apps/audio/build/sister_media diagnose
apps/audio/build/sister_media select '{"container":"mp4","codec":"h264","acceleration":"cpu","encoder":"libx264"}'
apps/audio/build/sister_media demo var/media/cpu-av1.mp4 '{"container":"mp4","codec":"av1","acceleration":"cpu"}'
apps/audio/build/sister_media demo var/media/gpu-av1.mp4 '{"container":"mp4","codec":"av1","acceleration":"gpu","device":"/dev/dri/renderD128"}'
```

`inventory` informa caminho, versão, configuração de compilação, encoders,
decoders, filtros, formatos, mecanismos de aceleração e render nodes AMD/Intel.
`diagnose` testa candidatos com arquivo sintético real, ffprobe e decodificação
integral. Anúncio em `-encoders`/`-hwaccels` não basta. Testes de hardware são por
dispositivo; presença de GPU ou permissão não prova suporte ao codec.
`demo` deixa arquivo sintético e `.media.json`; não usa gravações pessoais.
Os temporários ficam privados em `var/media` e são apagados após cada operação.

Na interface, **Configurações → Capacidades multimídia** apresenta inventário e
botão explícito para testes reais e exportação JSON. Rotas técnicas são GET
`/api/media/capabilities` e POST `/api/media/diagnose`, na porta existente 18013.
Diagnóstico não instala pacotes nem transmite mídia a outro serviço.

## Política e evidências

Pedido especifica `container` (MP4/WebM), `codec` (H.264, HEVC, AV1, VP9 ou auto),
`acceleration` (CPU/GPU/auto), `quality` (quality/balanced/speed) e `purpose`
(distribution/preview/archive). WebM recusa H.264/HEVC; não troca contêiner.
Codec explícito nunca é substituído por outro. `auto` é consentimento explícito
para escolher H.264 ou AV1 em MP4 e VP9 ou AV1 em WebM; UI e relatório o informam.
GPU exige upload NV12 e VA-API validado no render node selecionado; modo GPU não
cai para CPU. Auto pode usar CPU quando GPU não satisfaz o mesmo codec. Inventário
inclui mecanismos não implementados na política (NVENC/QSV/Vulkan); isso não os
anuncia como codificação validada pelo Studio. Intel VA-API usa a mesma rotina,
mas só pode ser demonstrado em hardware Intel presente.

Seleção registra tentativas, indisponibilidade, encoder, dispositivo, opções,
versão/build e validação. Podcast registra `media_provenance` no relatório final;
Vídeo de cenas grava sidecar `.media.json` por saída. Fallback de execução do
podcast exclui implementação que falhou e tenta outra permitida pelo pedido,
sem absorver cancelamento. Arquivo inválido após codificação é falha funcional.
Medições de áudio e duração existentes continuam independentes.

Testes em `packages/media/tests/capabilities.test.cjs` mantêm caso exclusivo de
libx264: ausente na compilação = skip explícito de ambiente; presente e inválido =
falha. Casos de GPU sem suporte também são skip de ambiente. Código de saída CLI
77 significa nenhuma capacidade validada para pedido; 1 significa erro de
configuração, pedido inválido ou validação funcional. Nunca substituir libx264
para fazer seu teste passar. CLI resolve executável afresh; reexecutar diagnóstico
após instalação/reboot, em vez de confiar em resultado histórico.

## Fedora Workstation — ações manuais do administrador

Consultar antes os guias oficiais de [RPM Fusion Multimídia](https://rpmfusion.org/Howto/Multimedia),
[configuração RPM Fusion](https://rpmfusion.org/Configuration) e
[aceleração no Fedora](https://fedoraproject.org/wiki/Hardware_Video_Acceleration).
Guia de RPM Fusion estava protegido por desafio web durante esta revisão; comandos
abaixo são procedimento administrativo a conferir contra a versão/repositórios
ativos. Não fazem parte do bootstrap do Studio.

```bash
# Habilitar repositório, se ainda não estiver habilitado.
sudo dnf install https://mirrors.rpmfusion.org/free/fedora/rpmfusion-free-release-$(rpm -E %fedora).noarch.rpm
# Conferir transação antes de aceitar; substitui variante limitada do Fedora.
sudo dnf swap ffmpeg-free ffmpeg --allowerasing
sudo dnf install ffmpeg-devel libva-utils
# AMD: habilitar codecs adicionais no Mesa se necessários e disponíveis.
sudo dnf swap mesa-va-drivers mesa-va-drivers-freeworld
# Intel recente: instalar driver adequado à geração da GPU.
sudo dnf install intel-media-driver
```

Não instalar driver Intel em máquina somente AMD por automatismo. GPUs Intel
antigas podem requerer `libva-intel-driver`; conferir geração. Repositório instalado
não significa FFmpeg completo instalado. Verificar `ffmpeg -buildconf`,
`ffmpeg -encoders`, `rpm -q ffmpeg ffmpeg-free` e depois executar testes reais.
Drivers VA-API e codificador CPU são dependências distintas; liberar libx264 não
habilita automaticamente H.264 por GPU. `libva-utils` fornece `vainfo` para conferir
perfis, mas a decisão do Studio usa codificação/decodificação real.

## Fedora Silverblue — não tratar host como Workstation

Consultar [guia OSTree do RPM Fusion](https://rpmfusion.org/Howto/OSTree) e
[documentação Silverblue](https://docs.fedoraproject.org/en-US/fedora-silverblue/).
Primeiro `rpm-ostree status`: instalação em deployment pendente só vale depois de
bootar nele. Habilitar RPM Fusion já existente não instala encoders ausentes.

Caminho recomendado para desenvolvimento: ambiente Toolbx da mesma versão Fedora,
com dependências completas, iniciando **todos os módulos dentro desse ambiente**.
Não misturar FFmpeg do host com FFprobe do contêiner.

```bash
toolbox create --container sister-studio-media --release $(rpm -E %fedora)
toolbox enter sister-studio-media
# Dentro do Toolbx, o administrador executa os comandos DNF da seção anterior.
# Acrescentar ferramentas de compilação para construir e executar Studio ali:
sudo dnf install gcc-c++ cmake ninja-build openssl-devel json-devel
# Montar/acessar workspace e compilar novamente; configurar os executáveis
# /usr/bin/ffmpeg e /usr/bin/ffprobe vistos de dentro desse ambiente.
```

Para implantação diretamente no host, alternativa é layering/overrides explícitos,
com revisão da transação e reboot planejado. A lista exata de bibliotecas `*-free`
varia por versão e pacotes presentes: não copiar uma lista fixa de outro Fedora.
Identificar somente os pacotes realmente instalados, conferir substituição por
`ffmpeg`/`ffmpeg-libs` do RPM Fusion e dependências antes de aceitar. Exemplo de
preparação manual (não executado pelo Studio):

```bash
rpm-ostree status
rpm -qa --qf '%{NAME}\n' | sort | rg '^(ffmpeg-free|libav(codec|device|filter|format|util)-free|libsw(resample|scale)-free|libpostproc-free)$'
# Usar os NOMES conferidos acima na transação de substituição:
# sudo rpm-ostree override remove NOMES_CONFERIDOS --install ffmpeg --install ffmpeg-libs
# Mesa adicional AMD pode exigir override remove de mesa-va-drivers e instalação
# de mesa-va-drivers-freeworld; Intel usa driver correspondente à geração.
# Conferir deployment pendente e reiniciar quando o operador decidir.
```

Não remover bibliotecas em lote sem conferir solucionador. Alternativa sem trocar
pacotes host é FFmpeg completo instalado pelo administrador em diretório próprio,
com FFprobe e bibliotecas coerentes, apontando variáveis centrais para esse par.
Em todos os casos, terminar com diagnóstico real do Studio; existência do binário,
repositório ou nome de pacote sozinhos não são aceite.
