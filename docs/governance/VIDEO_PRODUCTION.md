# Produção guiada de vídeo — experimental

Decisão: solicitação do operador de incorporar o processo completo do pacote ChatGPT à apresentação final. Domínio, ZIP, catálogo, temporalidade, cortes e proveniência pertencem ao C++20 `sister_video_records`. Flask transporta mídia/HTTP; navegador apresenta etapas e desenha cartões por Canvas. Voice e FFmpeg existentes permanecem responsáveis por inferência e render. Nenhuma nova porta, serviço, modelo ou banco.

Dependência ZIP: libarchive local 3.8.7, licença BSD, descoberta por CMake. Justificativa: leitura incremental e inspeção de cada entrada, sem unzip via shell. OpenSSL Crypto e MediaCapabilityManager já existentes são reutilizados. Não há instalação de pacotes.

Perfil inicial: ZIP com `imagens/` PNG/JPEG/WebP, `fontes_e_ordem.csv` (CSV RFC4180 com cena, arquivo, inicio_ms, fim_legenda_ms; legenda e url_noticia são dados opcionais), `legendas_retrospectiva.srt` e `roteiro_narracao_opcional.txt` opcionais, README/relatório documentais. Documentos são preservados, não executados; links não são visitados. Publicação de notícias e direitos não são inferidos pelo importador. Não há promessa de aceitar qualquer ZIP produzido por um agente.

Limites: 180 MiB compactados, 256 MiB expandidos, 256 arquivos/512 entradas, 200 imagens, 20 MiB/imagem, 4096x4096/16.777.216 pixels, 1 MiB por texto e 32 níveis JSON. Duas inspeções pendentes por proprietário e quatro globais. Imagens normalizadas: 256 MiB adicionais; cada inspeção usa até 512 MiB em fontes e imagens, com até 1 GiB transitório na publicação (cópia privada). Quatro inspeções podem somar 2 GiB, além da publicação em andamento. TTL 30 min; recibos de constituição 24 h. Limites efetivos durante leitura e descompressão. Normalização para PNG 1920x1080 com encaixe e barras, sem recorte. Até 200 cenas contando cartões. Conteúdo de runtime exclusivamente sob var/.

Importação inspeciona antes de criar projeto. Confirmação publica uma pasta independente por rename, com ID reservado e recibo idempotente para recuperação. Publicação não seleciona o projeto; abrir é operação separada. Imagens, fontes, hashes, inventário e relatórios são privados. Originais até exclusão explícita do projeto. Retry de confirmação não duplica e não ressuscita projeto excluído.

Referência vocal exige a confirmação humana e o hash já definidos em voice_reference_v1.json. Geração e controle de jobs usam Voice existente. Resultado ASR sinaliza diferenças e oferece escuta; não equivale a aprovação humana. Cortes são explícitos, não automáticos: intervalos são aplicados somente após revisão/ação do operador. A fonte e cada derivação são preservadas com hashes. Nova duração ajusta proporcionalmente cenas/SRT; não é sincronização semântica automática. Tempos são conferíveis e editáveis antes do render.

Cartões são imagens materializadas de um modelo gráfico local, com texto editável antes da constituição. São gerados em uma nova cópia, reservando tempo inicial/final e ajustando proporcionalmente todas as cenas; áudio não é sintetizado novamente. Datas, instituições e créditos são declarados pelo operador, não verificados. Uma nova geração a partir de projeto já gerado usa sua receita-base preservada para evitar empilhar cartões; a interface informa essa escolha. Sem narração, um crédito no intervalo final preserva a duração determinada pelo SRT no renderizador existente. Render é explícito.

Validação local em 2026-12-09: compilação sem avisos; 25 testes do Vídeo
(incluindo domínio C++ real, pacotes inválidos, idempotência, recuperação,
isolamento, cortes e apresentação) e teste de catálogo CTest aprovados.
Navegador: pacote CPPSUL original, 20 imagens, WAV Felipe já existente,
dois cortes explícitos, prévias, cópia com 22 cenas, MP4 Full HD de 99,56 s
com áudio e mov_text, download SRT, recarga e layouts desktop/mobile aprovados.
A nova rota de síntese foi exercitada com resposta reaproveitada no teste de UI;
não houve nova inferência neural nesse ensaio. Leitura real do catálogo/referência
Voz e transferência do WAV usaram HTTPS com certificado verificado. Aprovação
humana da referência/resultado não é inferida dos testes. Publicação local
confirmada na LAN; 168 arquivos preexistentes mantiveram seus SHA-256.

Limitações: somente o perfil ZIP descrito; um modelo gráfico; ajuste temporal
proporcional, sem associação semântica automática; títulos e créditos exigem
revisão editorial. Nova apresentação de uma versão já gerada usa a base
preservada e não incorpora edições posteriores feitas somente nos cartões.
Interrupções durante edição de áudio podem deixar derivações não referenciadas
no projeto, removidas com sua exclusão; fontes anteriores permanecem intactas.


## Revisão de uso — 2026-12-11

A biblioteca e o editor apresentam a mesma ação **Produção guiada**. Em
**Revisar → Usar uma narração WAV pronta**, o operador pode selecionar um áudio
já revisado e associá-lo explicitamente pelo adaptador existente. A validação,
normalização, retenção e preservação da mídia anterior continuam no C++20,
com limite de 96 MiB antes e depois da normalização. Um WAV local substitui o
vínculo da locução corrente à geração Voz anterior, sem remover a mídia anterior.

Consultas de geração vocal param ao fechar o diálogo e respostas pendentes não
atualizam outra abertura ou projeto. Reabrir o projeto recupera a geração pelo
ID já guardado na aba. Falhas de consulta ficam visíveis e são consultadas
novamente; estado de recuperação inválido não bloqueia o editor. Cortes e ajuste
de tempo exigem áudio e devem ser feitos no projeto-base antes dos cartões.
As durações sugeridas dos cartões respeitam o passo de 0,1 s do formulário.

Verificação de navegador reproduzível, sem inferência e com servidor/dados
isolados em `var/tests/`:

```sh
node services/video/tests/test_production_browser.cjs
```

Requer Playwright/Chromium já disponíveis. `PLAYWRIGHT_MODULE` pode apontar ao
módulo instalado e `PLAYWRIGHT_CHROMIUM_EXECUTABLE` ao navegador; o padrão do
módulo é `var/tests/browser-review/node_modules/playwright`. O teste cobre ZIP,
WAV, reprodução, corte, cópia com cartões, MP4/SRT, recarga, layout móvel e respostas vocais
atrasadas simuladas. A qualidade Python/C++ continua em
`services/video/scripts/run_quality.sh` após compilar `sister_video_records`.


## Pacotes com fontes auxiliares

O pacote v05 da Retrospectiva CPPSUL revelou uma restrição indevida do perfil:
a inspeção recusava `SHA256SUMS`, fotos alternativas e documentos em subpastas.
O importador C++20 também aceita PNG/JPEG/WebP em `alternativas/` e
`originais_novos/`, CSV/SRT/TXT/MD/JSON em `extras/` e o manifesto `SHA256SUMS`
na raiz. Os mesmos limites de arquivos, caminhos e bytes são aplicados; fotos
auxiliares contam no limite de 20 MiB por arquivo e documentos no de 1 MiB.

Esses anexos são fontes inertes, inventariadas com SHA-256 calculado pelo Studio
e copiadas com seus bytes originais para `provenance/production/sources/`.
Não são decodificados para compor cenas, executados ou interpretados como
instruções. O manifesto é uma declaração preservada, sem alegação de validação
de seus checksums. Só imagens de `imagens/` relacionadas no CSV são normalizadas
e ativadas como cenas; legendas e roteiro ativos mantêm os nomes de raiz do
perfil. Arquivos incompatíveis continuam recusados, agora com seu caminho na
mensagem de erro. Inspecionar não altera catálogo nem projeto ativo; constituir
continua a criar projeto independente por confirmação explícita.

Validação em 2026-12-11: o ZIP v05 original passou na inspeção e na
constituição isolada de 35 cenas/217,8 s, com roteiro e SRT. Todos os 74
arquivos-fonte foram preservados byte a byte; os registros dos projetos
preexistentes permaneceram iguais. A inspeção também passou no Studio em uso,
foi descartada e não alterou seu catálogo. Os 28 testes do Vídeo e o teste de
catálogo CTest passaram. Não houve nova inferência nem renderização nesse ensaio.
