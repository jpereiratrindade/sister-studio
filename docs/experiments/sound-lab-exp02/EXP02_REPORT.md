# Sound Lab EXP02 — entrega experimental

Data: 2026-12-04. Branch: `experiment/sound-lab-exp01`.
Base: `6cb3b81` (`feat(sound-lab): add procedural sequencer and platform home`).
Entrega mantida na branch experimental, sem merge em main. As seções finais
registram a evolução visual e a ativação posterior do motor no serviço de áudio.

## Resultado

A fixture original The Killer Bunny Groove é importável com confirmação após
relatório de compatibilidade. A importação preserva 78 eventos, oito instrumentos,
seis compassos, 76 BPM, 4/4, dezesseis passos e semente 20261204. `tom_high` é
normalizado para `tom`; colisões são rejeitadas. Pulso azul permanece separado.

Contrato de partitura: `0.1.0`; motor novo: `procedural-0.2.0`; banco:
`procedural-drums-v1`. O motor `procedural-0.1.0` permanece para partituras legadas
sem parâmetros novos. Comparação direta do renderizador da base Git, compilado
separadamente, com o motor atual: WAV da partitura legada de teste idêntico byte
a byte. Novos controles selecionam 0.2, registrado na partitura e no relatório.

Ganhos individuais/master de 0 a 1; pan de -1 a +1 com lei equal-power. Defaults:
ganho 1 e pan legado `(índice_canônico % 3 - 1) * .22`. Em 0.2 o sinal misturado
é saturado em [-1,1] e convertido com escala fixa de 30000: não há normalização
que compense o master. O motor legado conserva atenuação pelo pico. Ataques não
são acrescentados e o PRNG por evento permanece determinístico no mesmo ambiente.

Cortes atenuam as vozes anteriores durante `fade_ms` antes do ponto e encerram
essas vozes no ponto; ataques posteriores sobrevivem. Ataques simultâneos e
cortes duplicados são rejeitados. `silence:true` corta caudas no início do
compasso e proíbe notas nele. Um compasso vazio sozinho mantém caudas.

## API, fonte e persistência

Rotas anteriores permanecem; `GET /api/sound-lab/capabilities` acrescenta catálogo,
versões, aliases, limites e recursos. Validação acrescenta relatório estruturado
com códigos, caminhos JSON e capacidades. Campos acústicos desconhecidos são
rejeitados no modo fiel; não existe importação degradada implícita.

POST projects aceita score simples ou `{score,source,source_text?}`. Registro
privado mantém fonte, texto original opcional, normalização inicial e edição
corrente separados. PUT preserva fonte e usa versão otimista. Duplicação na UI
preserva a proveniência. Exportações da fonte e da edição são ações separadas.
Não há histórico ilimitado de cada salvamento: versão indica concorrência, não
um arquivo de todas as revisões.

SHA-256 separado para texto original quando fornecido, objeto-fonte canônico,
partitura normalizada, conteúdo musical sem títulos/descrição/rótulos e WAV.
Canonicalização `sister-json-sorted-v1`: dump compacto UTF-8 do nlohmann JSON,
chaves de objeto ordenadas, arrays na ordem recebida. Não é RFC8785, nem promessa
de identidade entre implementações de números. O hash do objeto-fonte não é o
hash dos bytes do arquivo; `source_bytes_sha256` identifica os bytes do texto
preservado. Render devolve `X-Sound-Lab-Wav-SHA256`, sem gravar áudio no servidor.
Parâmetros efetivos, motor, banco, semente, eventos e duração ficam na proveniência.

## Medições executadas

| Medida | Resultado |
|---|---|
| Eventos por compasso | 14, 15, 25, 23, 0, 1 |
| Frames / formato | 835579 / estéreo PCM16, 44100 Hz |
| Duração musical | 18.94736842105263 s |
| Duração quantizada do WAV | 18.94736961451247 s |
| Corte / fade | 12.236842 s / 8 ms |
| Início do compasso 5 | 12.631579 s |
| Ataque do epílogo | 17.368421 s |
| PCM entre corte e epílogo | Todos os samples iguais a zero |
| Pico PCM absoluto | 18129 |
| Fixture idêntica ao ZIP | Sim, comparação dos bytes |
| Determinismo | WAV idêntico em duas renderizações |

Fixture SHA-256:
`9e9ae918b72938e683e7e1eefa7c1d0e2dd10bef5b29ad4da0441024a31981d0`

WAV SHA-256 neste build/ambiente:
`db42d826af6062a67a4f8f5bf699a27ac7f9df5fe09539ead3d8db6fb843e616`

Artefatos locais de inspeção: `var/tests/killer-bunny-exp02.wav`,
`var/tests/exp02-measurements.json` e capturas `var/tests/exp02-*.png`.
São evidências locais ignoradas pelo Git.

## Interface e imagens

Início, Novo, Editor e Biblioteca usam o shell existente. Importação por arquivo
ou colagem permite validar e confirmar; erro preserva o projeto aberto. Mesa de
som, intensidade por Shift+clique/Shift+Enter, cortes, player com pausa e busca,
reinício, tempo e acompanhamento de compasso estão disponíveis. Edição avisa
quando o áudio corresponde à renderização anterior. Pré-escuta e WAV usam o
mesmo motor. Controles importados são preservados; a ação Aplicar corte edita o
primeiro controle do compasso, mantendo outros controles, listados no editor.
Remover compasso com cortes nele ou depois exige removê-los explicitamente.

Cena local em WebP, original e duas referências conceituais preservados neste
acervo. Nenhum screenshot conceitual funciona como controle. Tema institucional
continua padrão; Killer Bunny é opção restrita ao Sound Lab. Nenhum CSS global
foi alterado. Não há waveform ou espectro decorativo apresentado como medição.

## Validação

Comandos executados a partir da raiz:

```sh
cmake --build apps/audio/build -j 4
python3 apps/audio/tests/test_sound_lab.py
ctest --test-dir apps/audio/build --output-on-failure -j 4
node --check apps/audio/web/sound-lab.js
PLAYWRIGHT_CHROMIUM_EXECUTABLE=/var/home/jpereiratrindade/.cache/ms-playwright/chromium_headless_shell-1243/chrome-headless-shell-linux64/chrome-headless-shell python3 apps/audio/tests/test_sound_lab_browser.py
git diff --check
```

Build aprovado. Dez testes HTTP/PCM Sound Lab aprovados. Onze alvos CTest
aprovados (incluindo áudio, podcast, catálogos, GPU e bibliotecas vocais).
Verificados seed conflitante, alias/colisões, parâmetros desconhecidos/inválidos,
limites de profundidade/duração, isolamento, concorrência, fonte/hashes, ganho,
master, extremos de pan, fade, silêncio e ataques posteriores ao corte.

Playwright/Chromium: importação da demo, recusa de JSON inválido preservando
projeto, avanço real do currentTime do WAV e duração decodificada, save/reopen,
intensidade pelo teclado, master persistente, preservação de corte, tema e
capturas 1440x1000 e 390x844 sem overflow horizontal ou erros JS. Capturas de
início/editor foram inspecionadas visualmente. O primeiro lançamento automático
não encontrou a revisão 1255; repetição com Chromium 1243 já instalado passou,
sem instalar dependências. O teste aceita PLAYWRIGHT_MODULE para localizar o
Playwright e PLAYWRIGHT_CHROMIUM_EXECUTABLE para navegador existente.

## Limites e próximos passos

- Reprodução automatizada não substitui escuta/aceite humano ou teste no navegador
  real do operador. Serviços de produção não foram reiniciados.
- Não foi executado E2E de todos os fluxos Voz/Vídeo do Studio em produção; CTest
  cobre somente os alvos disponíveis nesta árvore.
- Diagnósticos interrompem no primeiro erro. Algumas validações legadas ainda
  apontam para a raiz JSON; novos campos têm caminhos específicos. Relatório não
  agrega todos os problemas em uma só chamada.
- O sintetizador Python de referência e seu áudio não constam do pacote: não foi
  medida equivalência acústica. Formas de onda, envelopes, PRNG e saturação são
  próprios deste motor; não se promete igualdade entre sintetizadores ou libm.
- Render síncrono mantém limites CPU existentes; não foi criada fila, serviço,
  porta, modelo, integração externa ou persistência automática de WAV.
- Proposta futura, não implementada: adaptador C++20 explícito de score para
  Song/Track/NoteEvent, preservando fonte e controles com relatório de perdas.
  MIDI/SoundFont deve reaproveitar o motor de Composição mediante seleção de
  renderizador, evitando outro motor paralelo sem justificativa experimental.

## Evolução visual — referência Coelho Sombrio

Por solicitação posterior do operador, a entrada agora usa o tema Coelho Sombrio
como padrão. O tema institucional permanece selecionável. A tela abre a demo
Pulso azul, compasso 2, sem iniciar áudio ou salvar dados automaticamente. Biblioteca,
importação e novos projetos mantêm ações explícitas. A grade aparece primeiro;
cortes e mesa de som ficam em seções expansíveis, com os controles existentes.

A nova arte `dark-rabbit-stage.png` foi gerada com imagegen a partir da referência
visual fornecida, removendo textos, botões e grade da ilustração. Título, navegação,
campos e sequenciador são HTML/CSS/JS funcionais. O desenho aproxima a referência,
sem prometer igualdade de pixels ou reproduzir a mensagem fictícia de erro.
CSS permanece restrito a `.sound-lab-page`; outras páginas não recebem esse tema.

Validações desta evolução: dez testes HTTP/PCM aprovados; teste Playwright completo
aprovado com entrada direta no editor, troca de tema, edição, importação, persistência
e reprodução; capturas desktop e celular inspecionadas, sem overflow da página
(a grade mantém rolagem horizontal própria no celular). Teste adicional no serviço
já ativo em `127.0.0.1:18013`, viewport 1672x941, confirmou entrada, grade e avanço
real da reprodução WAV, sem reinício ou salvamento de registros de produção.
Captura local: `var/tests/sound-lab-stage-live.png`.

O serviço ativo ainda responde 404 à rota capabilities da evolução do motor. A
interface tolera especificamente essa ausência para continuar a entrada e demo
legadas; outros erros continuam visíveis. Isto não declara implantados os recursos
novos de síntese do EXP02 nem reinicia o motor. Teste isolado usa o binário novo.

## Correção operacional — pan e faixa do banner

O operador encontrou “Motor incompatível” ao editar pan: a interface emitia score
`procedural-0.2.0`, mas o processo ativo ainda executava o motor 0.1. Após build e
dez testes HTTP/PCM aprovados, somente o serviço de áudio foi reiniciado pelo
`apps/audio/scripts/serve.sh`, preservando o ambiente do processo e a porta 18013.
Não havia trabalhos de áudio pendentes/em execução nos estados locais consultados.
Voz e Vídeo não foram reiniciados. A API ativa agora anuncia `procedural-0.2.0`.
Esta ativação substitui a limitação operacional registrada na seção anterior.

No navegador conectado ao serviço ativo, um projeto temporário em memória com
uma nota de bumbo foi editado nos extremos de pan: +1 produziu canal esquerdo
zerado e direito não nulo; -1 produziu direito zerado e esquerdo não nulo.
Medição feita nos bytes do Blob WAV realmente usado pelo player, cujo currentTime
avançou. Nenhum registro de teste foi salvo no serviço de produção. O teste de
smoke do áudio passou. O teste Playwright também passou a conferir persistência
do pan, junto ao master.

A faixa de instruções foi retirada do banner; o texto continua disponível em
“Sobre o experimento”, sem cobrir o coelho. URLs de assets HTML foram atualizadas
para `stage-2`. Captura: `var/tests/sound-lab-no-help-bar.png`.

## Ajuste final e preparação para versionamento

O banner desktop reserva agora `clamp(240px, 19vw - 70px, 320px)` mais 18px
de margem antes do sequenciador, deixando rosto e patas visíveis. Verificação
no serviço ativo em larguras 1920, 1440 e 390: ausência de overflow da página
e painel abaixo do banner. Captura de 1920 inspecionada visualmente. A regra
é exclusiva para desktop; o banner móvel permanece com 200px.

A entrega inclui código, contratos, testes, imagens locais e referências. Dados
de runtime e evidências temporárias sob var continuam excluídos do Git.
