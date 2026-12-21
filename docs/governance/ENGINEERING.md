# Governança de engenharia

## Limite do produto

Sister-Studio é o proprietário do shell web, contratos, portas e ciclo de vida.
Audio e Voice são módulos internos, não produtos concorrentes.

## Política de runtimes

C++20 é o runtime principal. Regras de domínio, integração, monitoramento e
orquestração novas devem ser implementadas nele. Python é permitido somente na
fronteira de inferência Pocket-TTS enquanto não existir um runtime C++ validado
com paridade de qualidade e desempenho.

## Dados e segurança

- Toda integração que trate ou compartilhe dados deve seguir
  `DATA_PROTECTION.md`.
- Código e configuração declarativa ficam versionados.
- Perfis vocais, saídas, certificados, ambientes virtuais e PIDs ficam em `var`.
- PostgreSQL usa volume persistente e porta host registrada.
- Credenciais locais podem vir de ambiente; segredos reais nunca são commitados.
- Amostras são validadas por conteúdo e normalizadas antes da inferência.
- APIs externas seguem negação por padrão, minimização e contratos versionados.
- Dados pessoais, voz, conteúdo e mídia não são compartilhados com o SisTer sem
  finalidade, base autorizativa, escopo e retenção aprovados.

## Operação

`scripts/run_all.sh` é a entrada canônica do produto Sister-Studio para LAN. Ele
falha cedo, testa antes de publicar o estado "pronto" e pode ser executado
novamente. `stop_all.sh` encerra somente processos pertencentes ao workspace; o
banco persistente permanece.

O ciclo canônico inclui Learning em loopback, Sound Lab/camadas e Animação nas
portas existentes. Worker de inferência e verificador `sister_studio_health`
(C++20) precisam responder antes de anunciar prontidão. O autostart usa timer
systemd para executar verificações somente leitura a cada minuto e recuperar
o conjunto após duas falhas consecutivas. Parada explícita da unidade interrompe
o timer. Verificações não carregam modelos, leem mídia nem alteram produções;
os modelos mantêm carregamento sob demanda. A recuperação reinicia processos e
pode interromper trabalhos ativos; não apaga originais nem dados persistentes.

O runtime padrão não inicia gateway, não consulta o SisTer e não autentica
usuários. Os três módulos usam um identificador técnico local fixo e são
publicados diretamente na rede local. Essa implantação não pode ser exposta à
internet sem uma nova fronteira de autenticação e autorização.

## Migração

As origens em `dev/cpp/sister_audio` e `dev/python/pocket-tts-web` permanecem
intactas até a homologação. Não desenvolver simultaneamente nas duas bases.
Mudanças novas passam a ser feitas neste monorepo.

## Montagem de podcast

`apps/audio` implementa receita, biblioteca por sessão, fila, acompanhamento e
harmonização de contribuições em C++20. FFmpeg/ffprobe são subprocessos com
argumentos controlados; não se acrescenta runtime Python de orquestração. O
contrato é `contracts/podcast_v1.json`. A porta registrada do áudio é mantida,
com interface em `/podcast.html`. Dados e temporários ficam em `var/audio/podcasts/`.
A biblioteca Voz é consultada somente por HTTPS loopback e a cópia de locução
exige ação explícita na montagem. A geração vocal tem prioridade sobre o render
do podcast. Alterações nesta funcionalidade não exigem reiniciar a inferência.
A cookie de sessão é uma segregação de trabalhos na LAN atual; não é login.

Podcast com vídeo usa o mesmo coordenador C++20 de receita, sessão, fila e
cancelamento. O adaptador FFmpeg C++20 em `services/video/src/podcast.cpp` é
compilado no motor de composição; não inicia serviço nem usa o coordenador
Python legado de cenas. Imagem acompanha cortes e transições da receita; master
de áudio normalizado é muxado em MP4 720p. Não há nova porta ou chamada entre
serviços. Arquivos originais, intermediários e resultados seguem a pasta privada
de podcast sob `var/`; vídeo não altera a fronteira de inferência Voz.

Episódios editáveis são registros independentes dos trabalhos de render, mantidos
pelo coordenador C++20 na mesma sessão privada. CRUD usa versão otimista, gravação
atômica e trava de registros. Não se acrescenta banco ou runtime; episódios vazios
são salváveis e mídia permanece compartilhada por referência na sessão. Limites,
retenção e exclusão estão em `contracts/podcast_v1.json` e `DATA_PROTECTION.md`.

`packages/media` é proprietário da detecção e seleção multimídia compartilhada
MediaCapabilityManager em C++20, via biblioteca e CLI JSON. Voz e Vídeo usam
binding fino, sem política Python duplicada. Executáveis podem ser configurados
explicitamente; ausências e falhas são distintas. Nenhum instalador de pacotes é
executado. Fronteira SSA-K, instalação manual e evidências são descritas em
`MEDIA_CAPABILITIES.md`; contrato em `contracts/media_capabilities_v1.json`.


`packages/media` também é proprietário da telemetria e política cooperativa de GPU
em C++20. O shell expõe análise técnica somente leitura na porta existente; o
worker usa binding C ABI fino para sincronização/pausas, mantendo sua trava de
modelos. Controle é opt-in e recusa novos pedidos sob pressão, sem fila implícita.
Não altera driver, clocks, potência ou parâmetros dos modelos. Contrato em
`contracts/gpu_control_v1.json`, implantação em `GPU_RESOURCES.md`; ativação requer
validação de desempenho e filas drenadas. Dados operacionais ficam em `var/`.

Bibliotecas por seção usam o sistema visual azul compartilhado em `packages/ui`,
com assets locais sincronizados. Títulos de registros e catálogo de projetos de
vídeo pertencem aos CLIs C++20 `sister_record_labels` e `sister_video_records`;
adaptadores web apenas encaminham dados e mantêm mecanismos existentes de mídia.
Contrato `studio_records_v1.json` e implantação em `STUDIO_WORKSPACES.md`. Projetos
legados são preservados; dados novos ficam exclusivamente sob `var/`.

## Animação em camadas e takes (ANIMATION-EXP00-A)

A seção **Animation** (`packages/animation`, `services/video/src/animation.cpp` e
CLI `sister_animation`) implementa em C++20 a importação segura de pacotes
declarativos `.sisvideo`, validação de manifesto (`contracts/animation_package_v1.json`),
compilação de timeline por takes/camadas/keyframes lineares, composição RGBA
pré-multiplicada, mixagem determinística de áudio e codificação via
`MediaCapabilityManager` (`sister_media`). O adaptador web `services/video`
apenas encaminha chamadas e inicia o CLI na porta `18014`. O CLI C++20 é
proprietário dos snapshots imutáveis, estados/progresso, cancelamento e recuperação
de trabalhos interrompidos. A seção opera sem
abrir nova porta, banco de dados ou serviço Python de orquestração, e sem
alterar o fluxo de Vídeo legado (`kind: "video"`).

## Sound Lab experimental

Sound Lab usa o shell/porta atuais do áudio, em `sound-lab.html`, e motor C++20
`src/sound_lab.cpp`. Não inicia serviço nem inferência. `SISTER_SOUND_LAB_ENABLED=0`
desativa sua API; a seção continua acessível e informa indisponibilidade.
A home da plataforma é `/`; Composição tem endereço próprio `composition.html`.
Partitura declarativa `SIS-SOUND-SCORE` tem contrato em `sound_score_v1.json`.
Síntese procedural usa CPU, oito instrumentos versionados e semente por evento.
WAV é calculado em memória e exportado explicitamente; a síntese procedural não
usa GPU, FFmpeg, Python, SSA-K ou provedores. Bancos PCM locais explicitamente
instalados pelo operador são suportados pelos motores sample do EXP03, conforme
`apps/audio/docs/SOUND_LAB_EXP03_AB.md` e `SOUND_LAB_EXP03_C.md`. Projetos têm IDs opacos, trava por dono,
versão otimista e gravação atômica privada. Renderização síncrona é limitada a
120 segundos musicais e 2048 eventos; não representa fila/agendamento de GPU.
A demonstração Pulso azul foi criada para esta implementação; não é o EXP01
original, cujos arquivos ainda não foram fornecidos.

EXP02 acrescenta motor `procedural-0.2.0` mantendo contrato de partitura `0.1.0`.
Projetos sem recursos novos conservam o motor e a atenuação de pico 0.1. Ganho,
pan e controles selecionam explicitamente o motor 0.2 na partitura normalizada;
a interface oferece relatório antes da confirmação da importação. Este motor
aplica saturação fixa, sem compensar o master. A fonte, sua normalização inicial
e a edição corrente são campos separados do registro privado. Imagens e fixture
são recursos locais de produto; referências visuais ficam em `docs/experiments`.
A evolução permanece experimental e não integra MIDI/SoundFont à Composição.

### SIS AUDIO Intelligence EXP01-B

Extensão local experimental do Sound Lab; o C++20 continua responsável por
admissão, IPC e ciclo de vida. Python é exclusivamente fronteira de DSP/inferência.
Sem serviço/listener independente. API local não publicada pelo gateway.
O motor só inicia por solicitação explícita e o modelo só carrega em análise
semântica. Contrato SIS AUDIO IR em contracts/sis_audio_ir_v1.json.
Detalhes e limites em apps/audio/docs/SIS_AUDIO_ENGINE_EXP01_B.md.
