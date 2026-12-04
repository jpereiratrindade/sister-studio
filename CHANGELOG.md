# Changelog

Todas as mudanças relevantes do Sister-Studio serão registradas neste arquivo.

## [Não lançado]

### Interface

- navegação consistente entre Podcast, Voz, Composição e Vídeo, com ferramentas
  locais separadas e acesso aos estúdios também em telas pequenas;
- biblioteca de episódios em capas clicáveis, com arte vetorial por episódio,
  busca, filtros e exclusão em menu secundário acessível pelo teclado.

### Corrigido

- player do podcast final prepara prévia WebM local quando o navegador não
  reproduz MP4; download original preservado e prévia excluída com o trabalho.

### Adicionado

- análise automática do WAV de novas locuções Qwen com relatório de execução,
  incluindo ASR independente por trecho, WER/CER, alinhamento textual e
  divergências com intervalos estimados para escuta;
- relatório de fidelidade separado e vinculado ao áudio por UUID/SHA-256,
  análise de WAVs existentes, revisão humana persistida e exportação local;
- retomada de trechos com ASR indisponível/vazio, preservação da mídia original,
  controle de concorrência e descarte das cópias temporárias.

### Documentado

- distinção entre execução correta e resultado correto; reconhecimento ASR
  sem divergências não certifica pronúncia ou aprova a locução.

## [Não lançado — condicionamento Qwen]

- texto completo passa a ser o padrão da interface, API e worker Qwen;
- referência original com áudio/transcrição editável e confirmação explícita,
  validada em C++20 com SHA-256 antes de gerar;
- desativada a substituição silenciosa por recortes ASR e a criação automática
  desses recortes em novos perfis; referências e relatórios históricos preservados;
- aprovação manual distinta da conclusão técnica, com revisão por trecho e
  invalidação ao editar uma revisão; nenhuma aprovação automática por WER.

## [0.3.0-alpha.13] - 2026-11-21

### Adicionado

- inicialização opcional via systemd de usuário (`./sister autostart`) e
  verificação de atualizações ao iniciar, integrando os commits posteriores à alpha.12;
- relatório local por locução Qwen com modelo/revisão, versões do runtime,
  parâmetros resolvidos, referência solicitada e efetiva, transcrições e segmentos;
- composição e persistência do relatório em C++20 (`sister_voice_execution`),
  download pela interface e biblioteca, acesso por proprietário e exclusão junto ao áudio;
- contrato `sister.voice-execution/1.0` e testes de proveniência, isolamento,
  retenção e limpeza após falha de persistência.

### Corrigido

- uso de referência Qwen recortada somente quando áudio e transcrição não vazia
  estão disponíveis, evitando combinação com a transcrição completa;
- contador de progresso identifica chamadas de inferência, preservando o campo
  legado por compatibilidade, sem apresentá-las como tokens acústicos;
- preservação da referência solicitada até a seleção efetiva no worker.
- instalação de `nlohmann-json3-dev` no CI para satisfazer a dependência C++.

### Documentado

- SRT derivada do roteiro e avaliação linguística pendente de conferência;
- finalidade e retenção dos relatórios locais, sem compartilhamento externo;
- remoção de limiares não calibrados para aprovação vocal em PT-BR.

Esta versão melhora o diagnóstico; não afirma corrigir a pronúncia do Qwen.

## [0.3.0-alpha.12] - 2026-11-20

### Adicionado

- redesign e harmonização completa da interface de Montagem de Podcasts com o design system do Sister-Studio (sidebar de navegação, topbar responsiva, badges numéricos, cards de clipes e controles de harmonização);
- CLI unificado `./sister` na raiz do repositório (`start`, `stop`, `restart`, `status`, `urls`, `check-updates`, `update`, `release`, `test`, `logs`);
- catálogo restrito de síntese vocal focado em língua portuguesa (Pocket-TTS, Chatterbox PT-BR e Qwen3-TTS 0.6B/1.7B), mantendo motores sem prosódia nativa (como F5-TTS) removidos do catálogo de inferência e validados por suíte de segurança;
- endpoint de verificação de releases e atualizações `/api/system/update` com cache inteligente de 10 minutos;
- indicadores visuais e badges de versão pulsantes na UI avisando da disponibilidade de novas versões do Sister-Studio via GitHub Releases;
- governança e prática de releases formalizada em `docs/governance/RELEASE_PRACTICE.md` e automação com `scripts/check_updates.sh`, `scripts/update.sh` e `scripts/create_release.sh`;
- montagem sequencial de podcast com contribuições locais ou locuções concluídas
  do módulo Voz, identificação de participantes/blocos, ordenação e cortes;
- harmonização de volume em duas passagens, pausas, fades e crossfades, com master
  WAV 24 bits/48 kHz e exportações MP3/OGG quando disponíveis;
- fila C++20 com prioridade para geração vocal, progresso por etapas, interrupção,
  recuperação após refresh e biblioteca segregada por sessão de navegador;
- receitas e relatórios de LUFS, true peak, LRA e duração, com cópias privadas e
  retenção documentada, testes de integração e fluxo completo no navegador.

## [0.3.0-alpha.11] - 2026-11-04

### Adicionado

- adapter experimental isolado para Chatterbox Multilingual V3 PT-BR, com
  bootstrap CPU reproduzível e benchmark A/B contra Pocket TTS;
- seletor de motor na interface de Voz, habilitando Chatterbox para perfis PT-BR
  que possuam referência canônica preservada;
- runtime experimental AMD ROCm 7.2.1 isolado e adapter local do
  Qwen3-TTS 1.7B Base para avaliação na Radeon RX 7900 XTX;
- Qwen3-TTS 1.7B Base no seletor da interface e transcrição de referência
  persistida nos novos perfis para clonagem com contexto completo;
- comparador biométrico e acústico automatizado (`scripts/compare_voice_profiles.sh`)
  com extração de similaridade de locutor, pitch ($F_0$) e taxa de pausas;
- painel interativo de aferição biométrica embarcado na interface web, com
  reprodução A/B da amostra original e telemetria paramétrica objetiva;
- roteiro estruturado de leitura em 3 blocos fonéticos com pausas de respiração
  visíveis e preenchimento assistido na interface;
- preservação privada da referência WAV canônica para permitir perfis derivados
  por motor sem novo envio da voz;
- métricas de volume, saturação, silêncio e duração para amostras vocais.

### Alterado

- exclusão de perfil vocal agora remove conjuntamente referência canônica e
  artefato derivado;
- política de retenção documenta finalidade e ciclo de vida da referência vocal.

### Corrigido

- extração resiliente de payload JSON na saída de motores de voz (Qwen e Chatterbox),
  evitando erros falsos de indisponibilidade (HTTP 503) por mensagens de advertência
  de bibliotecas upstream no stdout;
- Chatterbox agora pode ser selecionado antes da criação do perfil e orienta o
  usuário a gravar uma referência PT-BR compatível, sem parecer indisponível.
- locuções segmentadas do Chatterbox reutilizam uma única carga do modelo por
  requisição, eliminando a recarga custosa em cada parágrafo.
- critério de aceitação agora reprova clonagem que altere sotaque, pronúncia ou
  prosódia individual, mesmo quando o timbre parece semelhante.

## [0.3.0-alpha.10] - 2026-07-28

### Adicionado

- identidade federada com o SisTer pela validação do cookie `sister_session` em
  instâncias locais autorizadas;
- materialização técnica da identidade federada com UUID, papel e autoridade,
  sem compartilhamento de senha, e-mail ou token;
- testes automatizados para identidades federadas confiáveis e rejeição de
  cabeçalhos encaminhados por origens não autorizadas.

### Corrigido

- recuperação da sessão federada pelo gateway C++20 ao abrir o Studio pelo
  catálogo do SisTer;
- retomada da identidade federada na página de login sem exigir um segundo
  login.

## [0.3.0-alpha.9] - 2026-07-23

### Adicionado

- progressões Automática, Quatro acordes, Cinemática, Jazz e Pedal;
- registros Grave, Médio e Agudo para as faixas tonais;
- voicings Fechado, Aberto e Invertido;
- tensão harmônica graduada com extensões diatônicas de sétima e nona;
- controles harmônicos editáveis preenchidos pelos presets e preservados no
  histórico.

### Alterado

- presets Minimal, Ambient e Upbeat agora possuem identidades harmônicas
  próprias;
- cenário MIDI canônico atualizado para refletir a nova harmonia Ambient.

## [0.3.0-alpha.8] - 2026-07-23

### Adicionado

- camadas de percussão auxiliar e textura/contramelodia, elevando cada conjunto
  a seis instrumentos controláveis;
- volumes individuais e canais MIDI independentes para as novas camadas;
- endpoint `GET /api/ensembles` como fonte canônica dos instrumentos e
  programas MIDI de cada conjunto.

### Alterado

- ativação e volume agora formam um único canal visual no mixer;
- controles inativos desabilitam o respectivo volume;
- histórico preserva conjuntamente conjunto, camadas e volumes.

## [0.3.0-alpha.7] - 2026-07-23

### Adicionado

- conjuntos Rock, Blues, Câmara, Folk, Brasileiro e Eletrônico;
- programas General MIDI específicos para instrumentos e kits de bateria de
  cada novo conjunto.

### Corrigido

- o conjunto Orquestral agora seleciona o kit de percussão orquestral GM;
- rótulo completo da percussão orquestral na interface.

## [0.3.0-alpha.6] - 2026-07-23

### Corrigido

- smoke test da interface evita falso negativo de `curl` com `pipefail` ao
  validar arquivos maiores.

## [0.3.0-alpha.5] - 2026-07-23

### Alterado

- nomes das camadas e dos controles de volume acompanham dinamicamente o
  conjunto instrumental selecionado;
- instrumentos exibidos no formulário coincidem com a timeline e os programas
  MIDI registrados na geração.

## [0.3.0-alpha.4] - 2026-07-23

### Adicionado

- conjuntos instrumentais Studio, Acústico, Jazz, Orquestral e Pop;
- seleção de instrumentos e kits de bateria por programas MIDI do FluidR3 GM.

### Corrigido

- o player da interface agora reproduz o WAV realmente renderizado, permitindo
  ouvir a diferença entre síntese clássica e SoundFont.

## [0.3.0-alpha.3] - 2026-07-23

### Adicionado

- controle independente de volume para bateria, baixo, harmonia e melodia;
- persistência dos ganhos nos metadados e aplicação consistente ao MIDI, à
  síntese interna e ao render SoundFont.

## [0.3.0-alpha.2] - 2026-07-23

### Corrigido

- preparação isolada do FluidSynth no Fedora Silverblue, evitando conflitos da
  pilha Mesa no rpm-ostree;
- remoção da longa cauda silenciosa produzida pelo render rápido do FluidSynth;
- descoberta automática do FluidSynth e FluidR3 GM preparados pelo projeto.

## [0.3.0-alpha.1] - 2026-07-23

### Adicionado

- renderização instrumental opcional por FluidSynth e SoundFont, mantendo a
  síntese interna como padrão;
- perfil experimental de vídeo com redução de ruído, nitidez e interpolação de
  movimento;
- descoberta de disponibilidade dos novos perfis pelas APIs de saúde;
- documentação de operação, proveniência e licenças dos bancos externos.

## [0.2.1] - 2026-07-23

### Alterado

- integração com o SisTer agora aparece nas interfaces de composição, voz e
  vídeo;
- painel visual apresenta contrato, capacidades e fronteira de privacidade.

## [0.2.0] - 2026-07-23

### Adicionado

- API autenticada para descoberta de capacidades e saúde sanitizada pelo SisTer;
- contratos JSON Schema compartilhados entre produtor e consumidor;
- token de serviço fora do repositório e TLS com validação obrigatória;
- governança da evolução da integração, incluindo LGPD e risco de
  reidentificação.

## [0.1.0] - 2026-07-23

### Adicionado

- gateway HTTPS e shell de produto em C++20;
- composição procedural com exportação MIDI, WAV e OGG;
- síntese e clonagem de voz com Pocket TTS;
- editor e renderizador de vídeo com FFmpeg;
- autenticação multiusuário e administração de contas;
- isolamento de arquivos e workspaces por usuário;
- biblioteca para download, reutilização e exclusão de arquivos;
- supressão de perfis vocais personalizados;
- governança de engenharia, LGPD e proposta da API SisTer;
- pipeline de qualidade e integração contínua;
- licença GPL-3.0-only.

[0.3.0-alpha.10]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.9...v0.3.0-alpha.10
[0.3.0-alpha.9]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.8...v0.3.0-alpha.9
[0.3.0-alpha.8]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.7...v0.3.0-alpha.8
[0.3.0-alpha.7]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.6...v0.3.0-alpha.7
[0.3.0-alpha.6]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.5...v0.3.0-alpha.6
[0.3.0-alpha.5]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.4...v0.3.0-alpha.5
[0.3.0-alpha.4]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.3...v0.3.0-alpha.4
[0.3.0-alpha.3]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.2...v0.3.0-alpha.3
[0.3.0-alpha.2]: https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.1...v0.3.0-alpha.2
[0.3.0-alpha.1]: https://github.com/jpereiratrindade/sister-studio/compare/v0.2.1...v0.3.0-alpha.1
[0.2.1]: https://github.com/jpereiratrindade/sister-studio/compare/v0.2.0...v0.2.1
[0.2.0]: https://github.com/jpereiratrindade/sister-studio/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/jpereiratrindade/sister-studio/releases/tag/v0.1.0
