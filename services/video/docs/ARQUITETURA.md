# Arquitetura e pipeline

## Componentes

```text
Navegador
   │ HTTP/JSON e multipart
   ▼
app.py (Flask)
   ├── lê e grava project.json
   ├── gerencia cenas e uploads em assets/
   ├── mantém estado e log do render em memória
   └── inicia gerar_video.py como subprocesso
                │
                ▼
          FFmpeg / FFprobe
                │
                ▼
   output/prototipo_reconhecimento.mp4
```

### `iniciar.sh`

É o ponto de entrada operacional. Verifica `python3`, `ffmpeg` e `ffprobe`, cria
o ambiente virtual, instala o Flask e substitui o processo do shell pelo
servidor Python.

### `app.py`

Responsável por:

- servir a interface e os arquivos de visualização;
- validar e persistir o projeto;
- receber imagens, áudio multiformato e SRT;
- impedir dois renders simultâneos;
- executar o renderizador fora da thread HTTP;
- manter até 300 linhas recentes de log em memória e expor 100 pela API.

O estado do render não é persistido. Reiniciar o servidor volta o status para
`idle`, embora o MP4 existente continue disponível.

### `gerar_video.py`

Não depende do Flask e pode ser usado diretamente. Faz validação, calcula a
linha do tempo, gera os clipes intermediários e executa a composição final.

### `templates/index.html`

Contém HTML, CSS e JavaScript da interface em um único arquivo. O navegador
consome somente as rotas de `app.py`; ele não acessa diretamente o sistema de
arquivos.

## Pipeline de render

1. Carregar e validar a configuração.
2. Detectar narração e trilha existentes.
3. Medir a narração com FFprobe, quando presente.
4. Escalar proporcionalmente as durações das cenas.
5. Para cada imagem, gerar um MP4 temporário com `scale`, `crop` e `zoompan`.
6. Encadear os clipes com o filtro `xfade`.
7. Escolher SRT externo ou gerar um SRT temporário pelos cards.
8. No perfil aprimorado, aplicar `hqdn3d`, `unsharp` e `minterpolate`.
9. Queimar as legendas com libass e preservar a mesma linha do tempo como faixa
   `mov_text`, quando habilitadas.
10. Reamostrar e mixar áudio; repetir a trilha quando necessário.
11. Codificar MP4 com AAC e H.264 ou AV1, aplicar `yuv420p` e mover o índice
    MP4 para o início.
12. Copiar o SRT efetivamente usado para junto do MP4 final.
13. Apagar automaticamente os intermediários do diretório temporário.

O renderizador testa os codificadores com um quadro real. Prefere
`libx264`; quando ele não existe, usa AV1/SVT. OpenH264 só é aceito se passar
no teste funcional — algumas distribuições anunciam o encoder, mas entregam
uma biblioteca incapaz de codificar. As imagens são processadas diretamente na
resolução final para evitar trabalho intermediário em 4K.

## Linha do tempo

As transições ocupam uma região compartilhada entre duas cenas. Para cinco
cenas de durações `d1…d5` e transição `t`:

```text
duração final = d1 + d2 + d3 + d4 + d5 - 4t
```

O primeiro crossfade começa em `d1 - t`; os seguintes acumulam as durações já
produzidas, descontando cada sobreposição.

Quando existe narração, a soma ajustada das cenas inclui novamente as
sobreposições para que o resultado, depois dos descontos, coincida com o áudio.
Sem narração, um SRT externo passa a definir essa mesma duração. Quando ambos
existem, o render é rejeitado se o SRT ultrapassar significativamente a
narração, impedindo a exportação de artefatos de versões diferentes.

## Arquivos e ciclo de vida

| Caminho | Responsabilidade |
|---|---|
| `project.json` | fonte de verdade da interface |
| `project.example.json` | modelo versionado usado quando o projeto local não existe |
| `assets/cena_*.png` | imagens originais do protótipo |
| `assets/uploads/` | imagens enviadas pela interface |
| `assets/narracao.wav` | narração selecionada e normalizada |
| `assets/trilha.wav` | trilha selecionada e normalizada |
| `assets/legendas.srt` | SRT externo selecionado |
| `/tmp/video_reconhecimento_*` | intermediários descartáveis |
| `output/*.mp4` | resultados finais |
| `output/*.srt` | legenda final sincronizada e interoperável |

`project.json`, mídias carregadas e resultados são estado local e ficam fora do
Git. Isso evita versionar arquivos potencialmente grandes ou específicos de uma
sessão. O inicializador copia `project.example.json` na primeira execução.

## Concorrência

Um `Lock` protege o estado do render e um `RLock` protege leituras e gravações do
projeto dentro do processo Flask. O render roda em uma thread que gerencia um
subprocesso Python/FFmpeg. A API retorna 409 para um segundo pedido enquanto o
estado estiver `running`.

Não há fila de trabalhos nem persistência de jobs.

## Segurança e implantação

O servidor padrão:

- escuta apenas em `127.0.0.1`;
- não possui autenticação;
- usa o servidor de desenvolvimento do Flask;
- limita requisições a 200 MB;
- restringe caminhos servidos à raiz do projeto;
- valida imagens por conteúdo e SRT por extensão, UTF-8 e estrutura mínima.

Não exponha essa instância diretamente à internet. Uma implantação remota
exigiria autenticação, servidor WSGI, proxy reverso, limites por usuário,
armazenamento isolado, fila de render e endurecimento adicional dos uploads.
