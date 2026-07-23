# Desenvolvimento, testes e diagnóstico

## Ambiente

O caminho recomendado continua sendo:

```bash
./iniciar.sh
```

Para ativar manualmente o ambiente:

```bash
source ../../var/venvs/video/bin/activate
python app.py
```

Dependências Python ficam em `requirements.txt`. FFmpeg e FFprobe são
dependências do sistema e não são instalados pelo `pip`.

O repositório versiona `project.example.json`, não o projeto de trabalho. Para
reiniciar a configuração local, preserve o que for necessário e recrie
`project.json` a partir desse modelo.

## Verificações rápidas

Sintaxe Python:

```bash
python3 -m py_compile app.py gerar_video.py
```

Sintaxe do inicializador:

```bash
bash -n iniciar.sh
```

Validar a mídia final:

```bash
ffprobe -v error \
  -show_entries format=duration,size:stream=codec_name,width,height,r_frame_rate \
  -of json output/prototipo_reconhecimento.mp4
```

Testar a API com o servidor aberto:

```bash
curl -fsS http://127.0.0.1:8014/api/status
curl -fsS http://127.0.0.1:8014/api/project
```

## Checklist funcional

Antes de uma entrega relevante, confira:

1. abertura da página inicial;
2. criação de cena com imagem válida;
3. rejeição de arquivo que não seja imagem;
4. troca, reordenação e remoção de cena;
5. persistência dos textos dos cards;
6. upload, reprodução e remoção de narração e trilha;
7. upload, visualização e remoção de SRT;
8. render silencioso com legendas;
9. render com narração e ajuste de duração;
10. reprodução e download do MP4 final;
11. rejeição de um segundo render simultâneo.

## Diagnóstico

### `ffmpeg` ou `ffprobe` não encontrado

Instale o pacote FFmpeg pelo mecanismo da distribuição e confirme:

```bash
ffmpeg -version
ffprobe -version
```

### Falha ao criar `../../var/venvs/video`

Confirme que a instalação do Python inclui o módulo `venv`. Algumas
distribuições o fornecem em um pacote separado.

### Legendas não aparecem

Verifique:

- se **Incluir legendas** está marcado;
- se os cards têm texto ou se um SRT válido foi selecionado;
- se o FFmpeg possui suporte aos filtros `subtitles`, libass e Fontconfig;
- se a fonte configurada está instalada.

### Narração muda o ritmo das cenas

Esse é o comportamento esperado. A narração define a duração final e todas as
cenas são escaladas proporcionalmente. Use o modo prévia para preservar as
durações-base sem áudio.

### SRT fica fora de sincronia

Tempos de SRT externo não são recalculados. Ajuste o SRT para a duração final ou
remova-o para gerar legendas automaticamente pelos cards.

### Render lento

Reduza temporariamente resolução ou FPS. O pipeline faz múltiplas codificações
para compor cenas, transições e legendas.

### Player mostra versão anterior

A interface acrescenta um identificador de versão à URL após o render. Se ainda
assim houver cache, recarregue a página. Confirme também a data do arquivo em
`output/`.

## Limitações atuais

- um único projeto e um único render por vez;
- sem autenticação ou usuários;
- sem fila, cancelamento ou retomada de render;
- upload multiformato com normalização interna para WAV;
- SRT externo sem ajuste automático de tempos;
- estado e log de render somente em memória;
- legendas incorporadas à imagem, sem faixa selecionável;
- interface e API servidas pelo servidor de desenvolvimento do Flask.
