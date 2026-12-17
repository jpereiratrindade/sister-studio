# ANIMATION-EXP00-A — Animation

Data de implementação: 17/12/2026. Base local: commit
`70b8a4563c7ccc1e857d77bdd000e5f418d92d8b`, branch
`experiment/animation-exp00-a`. Alterações anteriores à retomada foram preservadas.
Estado: experimento funcional; homologação estética pelo operador pendente.

## Uso

Abrir `http://<host>:18014/animation`, importar um pacote `.sisvideo`, abrir o
projeto, selecionar takes e ajustar keyframes, salvar revisão e solicitar
**Gerar prévia** ou **Renderizar MP4**. Prévia usa 480×270 e preserva o FPS.
O player permite pausar, avançar/recuar quadros e navegar pelo início dos takes.
Importação repetida oferece abrir o registro existente ou criar cópia explícita.
Renomear, duplicar, baixar e excluir operam sobre o projeto selecionado.

O manifesto `manifest.json` fica na raiz de um ZIP com extensão `.sisvideo`.
O contrato `contracts/animation_package_v1.json` descreve limites e semântica.
Schema inicial: `sister.animation/1.0`; formatos 960×540 ou 1920×1080, 24/30 FPS,
somente cortes, imagens PNG/JPEG e áudio WAV PCM/OGG Vorbis ou Opus.
Não há geração neural, scripts recebidos ou conexão a serviços externos.

Exemplo reproduzível, com arte procedural original e áudio sintético:

```bash
cmake -S apps/audio -B apps/audio/build -G Ninja
cmake --build apps/audio/build --target sister_animation sister_video_records -j 2
python3 packages/animation/tools/generate_pampa_sample.py
```

O gerador grava em `var/tests/pampa/` o pacote `amanhecer-no-pampa.sisvideo`,
a composição `amanhecer-layered.mp4`, a referência
`amanhecer-flat-zoompan.mp4`, o manifesto e o relatório técnico. São três takes
de 96, 120 e 72 quadros: 288 quadros, 12 segundos, 24 FPS, 960×540.
A ilustração procedural é uma amostra de engenharia para comparar movimentos;
a qualidade artística final requer avaliação humana.

## Fronteiras e decisões

- `packages/animation`: validação declarativa, importação segura por libarchive,
  proveniência SHA-256, persistência, revisões, timeline e trabalhos em C++20.
- `services/video/src/animation.cpp`: composição CPU com amostragem bilinear de
  RGBA pré-multiplicado, mixagem determinística 48 kHz estéreo e execução FFmpeg.
  O compositor CPU permite verificar pixels e hashes antes da compressão; FFmpeg
  permanece responsável por decodificação e codificação. Esse backend substitui
  a proposta inicial de expressões de transformação por filtros FFmpeg.
- `sister_media`: seleção, diagnóstico, validação e proveniência de codec.
  Falhas de um codificador são registradas e a seleção seguinte usa a mesma
  política central, sem política paralela em Python.
- CLI `sister_animation`: estados, progresso, cancelamento, snapshots imutáveis
  da revisão e recuperação de trabalhos cujo processo morreu. O adaptador web
  encaminha operações e mantém sincronização com o renderizador legado.
- Catálogo C++20 mantém `kind: animation` separado de `kind: video`; projetos
  legados continuam legíveis. Não há nova porta, banco ou processo residente.

Os trabalhos preservam a revisão selecionada mesmo se uma edição posterior for
salva por outro cliente CLI antes do início do render. Alterações pela interface
são bloqueadas durante renderização, incluindo operações do Vídeo legado.
Resultados finais anteriores são substituídos apenas após validar a nova saída;
prévia tem arquivo separado. Relatórios registram revisão, manifesto canônico,
pacote, quadros brutos, saída, áudio e configuração multimídia. Relatórios públicos
omitem proveniência técnica que contenha caminhos internos.

## Limites e retenção

150 MiB compactados, 500 MiB extraídos efetivos, 1000 entradas, 60 takes, 16 camadas
por take e 180 segundos. Cada imagem admite 32 Mi pixels e o conjunto admite
64 Mi pixels (até 256 MiB de pixels RGBA em cache, além dos buffers de decodificação,
áudio, timeline e FFmpeg). Inventário de ativos é imutável após a importação;
a edição altera parâmetros declarativos. Valores inteiros fora de 32 bits são
recusados antes da conversão. Subprocessos têm limites de tempo; pipes de encode
e decode permitem verificar cancelamento e timeout sem bloquear indefinidamente.

Pacotes, ativos, resultados e estados ficam sob `var/`; temporários privados são
removidos em sucesso, falha e cancelamento. Consulta a trabalhos reconcilia
processos mortos e limpa seu diretório de trabalho. Excluir projeto remove seus
ativos, resultados e estados associados. Retenção de projetos: até exclusão
explícita, conforme `docs/governance/DATA_PROTECTION.md`.

## Verificação

```bash
(cd apps/audio && ./scripts/run_quality.sh)
(cd services/video && ./scripts/run_quality.sh)
(cd services/voice && ./scripts/run_quality.sh)
python3 scripts/validate_workspace.py
bash scripts/sync_studio_assets.sh --check
```

CTest inclui parser/timeline/compositor e pipeline completo gerado em execução:
ZIP traversal/symlink/entrada extra/mídia falsa, revisão otimista, inventário
imutável, overflow inteiro, snapshots, paralaxe verificada em pixels, alpha,
render com/sem áudio, dois renders com hash RGBA igual, prévia, cancelamento e
preservação de saída. O adaptador testa origem, catálogos separados, isolamento,
streaming, exclusão mútua, cancelamento e recuperação de PID morto.

Resultados finais e medições do ambiente local são registrados abaixo. Testes de
codec não certificam naturalidade de movimento, autoria ou direitos dos ativos.
Ubuntu/CI e aceite visual pelo operador precisam de observação própria;
não são inferidos dos testes headless locais.

## Evidência local — 17/12/2026

Fedora Linux 45, Intel Core i7-4500U (2 núcleos/4 threads), 15 GiB de RAM.
Amostra codificada por `libopenh264` / `h264` em CPU, com seleção
centralizada de capacidades. Render por camadas: 62.0 s neste
ambiente sob carga de testes concorrentes. Maior RSS de processo filho observado
pelo gerador: 105280 KiB (não é o pico agregado da árvore).
FFprobe contou 288 quadros, 960×540, 24/1 FPS. Decodificação integral concluída
sem erro. Hash dos quadros RGBA antes da compressão:

`a665920661d59343bc15f8f48c2b3b4fd5dfbe8c23a427c0f534ec2489927a3d`

Os artefatos e logs de validação ficam em `var/tests/`, fora do versionamento.

Verificação em Firefox headless via WebDriver BiDi: biblioteca real carregada,
editor com três takes e quatro camadas, prévia com duração de 12 segundos e salto
ao segundo take em 4 segundos. Capturas desktop (1440×1000) e mobile (390×844)
sob `var/tests/`; largura de rolagem mobile verificada em 390 px, sem excesso
horizontal. Amostra importada na biblioteca local com prévia e resultado final.
Essa checagem funcional não substitui o aceite artístico humano.

Gates finais locais: CTest **12/12**; Vídeo **17/17**; Voz **91/91** em Python
e **37/37** em Node; MIDI canônico preservado. Testes de capacidades multimídia:
**7 aprovados, 3 skips ambientais** (libx264 ausente no FFmpeg escolhido e AV1
por VA-API não validado nos dois dispositivos). `clang-format` e `clang-tidy`
não estão disponíveis neste host; seus checks condicionais não foram executados.
Validação de workspace, governança, contratos, assets sincronizados e diff sem
erros de whitespace concluída. Sem alteração de VERSION, release ou publicação.

O atalho **Aprendizagem** foi preservado/restaurado em todas as seis páginas
do shell, inclusive Animation, apontando para o Learning local em `127.0.0.1:18015`.
O serviço Learning foi reativado pelo iniciador canônico `./sister learning start`,
com health `ready` e página HTTP 200. Banco local existente conferido somente
leitura: 485 entradas e 1.794 pronúncias. Nenhuma reinicialização do banco ou seed.
