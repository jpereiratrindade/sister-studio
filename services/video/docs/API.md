# API HTTP local

A interface usa uma API JSON servida pelo Flask em
`http://127.0.0.1:8014`. Não há autenticação porque o servidor é destinado a
uso local e escuta apenas no loopback.

Índices de cena nas URLs começam em zero.

## Projeto

### `GET /api/project`

Retorna o conteúdo atual de `project.json`.

### `PUT /api/project`

Valida e substitui a configuração persistida.

```bash
curl -X PUT http://127.0.0.1:8014/api/project \
  -H 'Content-Type: application/json' \
  --data-binary @project.json
```

Resposta de sucesso:

```json
{"ok": true}
```

## Status e render

### `GET /api/status`

Retorna estado do render, últimas linhas do log, disponibilidade do vídeo e as
mídias selecionadas.

Estados possíveis: `idle`, `running`, `done` e `error`.

`GET /api/health` anuncia `subtitle_exports` para consumidores como o SINAL,
incluindo `mp4-mov_text` e `srt`.

### `POST /api/render`

Não salva o projeto por conta própria; a interface chama antes
`PUT /api/project`. Inicia o render em uma thread de segundo plano.

```json
{
  "preview": false,
  "subtitles": true,
  "enhanced": false
}
```

`enhanced` ativa redução de ruído, nitidez e interpolação de movimento. É
opcional, experimental e aumenta significativamente o tempo de render.

Retorna HTTP 202 ao aceitar. Se já houver render em andamento, retorna HTTP 409.

## Cenas e imagens

### `POST /api/scenes`

Cria uma cena a partir de um upload multipart no campo `file`.

```bash
curl -X POST http://127.0.0.1:8014/api/scenes \
  -F 'file=@imagem.png'
```

### `DELETE /api/scenes/{index}`

Remove a cena indicada. A última cena do projeto não pode ser removida.

### `GET /api/image/{index}`

Retorna a imagem atual da cena.

### `POST /api/image/{index}`

Substitui a imagem usando multipart no campo `file`. Extensões aceitas: `.png`,
`.jpg`, `.jpeg` e `.webp`. O conteúdo é validado pelo FFprobe.

## Áudio

O parâmetro `{kind}` aceita `narration` ou `music`.

### `POST /api/audio/{kind}`

Seleciona um áudio, valida seu conteúdo e o normaliza para WAV PCM estéreo
16-bit/44,1 kHz. Aceita WAV, OGG/OGA, FLAC, MP3, M4A e AAC.

```bash
curl -X POST http://127.0.0.1:8014/api/audio/music \
  -F 'file=@trilha.ogg'
```

### `GET /api/audio/{kind}`

Retorna o arquivo selecionado, usado pelos players da interface.

### `DELETE /api/audio/{kind}`

Apaga o arquivo selecionado e limpa sua referência no projeto.

## SRT

### `POST /api/subtitles`

Seleciona um SRT enviado no campo `file`. Requisitos:

- extensão `.srt`;
- codificação UTF-8;
- tamanho máximo de 5 MB;
- presença de ao menos um separador de tempo `-->`.

### `GET /api/subtitles`

Retorna o SRT selecionado para visualização.

### `DELETE /api/subtitles`

Remove o SRT externo. O próximo render volta a gerar legendas pelos cards.

## Vídeo

### `GET /video`

Retorna o MP4 final com suporte a requisições condicionais e intervalos de
bytes, permitindo reprodução no navegador. Retorna HTTP 404 antes do primeiro
render.

O MP4 inclui a mesma legenda visual como uma faixa `mov_text` selecionável.
`GET /video?download=true` solicita o arquivo como anexo.

### `GET /subtitles`

Baixa o SRT efetivamente usado no último render. Retorna HTTP 404 quando o
render foi produzido sem legendas ou ainda não existe.

### `DELETE /video`

Remove somente o MP4 gerado e redefine a prévia. Cenas, imagens e configurações
do projeto são preservadas. A operação é recusada enquanto houver uma
renderização em andamento.

## Erros

Erros de validação usam normalmente HTTP 400:

```json
{"error": "Descrição do problema."}
```

Recursos inexistentes usam HTTP 404. Conflito de render usa HTTP 409. Uploads
maiores que o limite global de 200 MB são rejeitados pelo Flask.
