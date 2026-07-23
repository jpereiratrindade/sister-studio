# Guia da interface

## 1. Iniciar e encerrar

Na raiz do projeto, execute:

```bash
./iniciar.sh
```

Acesse <http://127.0.0.1:8014> caso o navegador não abra sozinho. O terminal
deve permanecer aberto durante o uso. Para encerrar o servidor, pressione
`Ctrl+C`.

O script pode ser executado novamente sem recriar o ambiente virtual. Ele
sempre verifica as dependências declaradas em `requirements.txt`.

## 2. Configuração da produção

O painel **Produção** controla:

| Campo | Função |
|---|---|
| Largura | Largura do vídeo em pixels. Deve ser positiva e par. |
| Altura | Altura do vídeo em pixels. Deve ser positiva e par. |
| FPS | Quadros por segundo. |
| Transição | Duração da sobreposição entre cenas, em segundos. |
| Tamanho da legenda | Tamanho da fonte incorporada ao vídeo. |
| Posição da legenda | Uma das nove posições horizontais e verticais disponíveis. |
| Prévia silenciosa | Ignora narração e trilha, usando as durações dos cards. |
| Incluir legendas | Queima as legendas no vídeo final. |

O padrão é Full HD, `1920 × 1080`, a 30 FPS.

## 3. Gerenciar cenas

### Criar

Clique em **+ Nova cena** e selecione uma imagem. A imagem é validada antes de
o card ser criado. Formatos aceitos:

- PNG;
- JPEG/JPG;
- WebP.

O novo card recebe duração de 7 segundos, movimento `zoom_in` e legenda vazia.
Se a transição configurada for maior, a duração inicial será ajustada para
continuar válida.

### Editar

Cada card contém:

- miniatura e botão **Trocar imagem**;
- duração em segundos;
- movimento de câmera;
- texto da legenda da cena.

Use **Salvar ajustes** para persistir as alterações sem renderizar. O botão
**Gerar vídeo** também salva antes de iniciar o render.

O campo interno `narration` do JSON corresponde ao texto exibido como legenda.
O sistema não sintetiza voz a partir desse texto.

### Reordenar e remover

As setas no topo do card alteram a ordem das cenas. O botão `×` remove o card.
O projeto sempre precisa manter pelo menos uma cena.

Ao remover uma cena, uma imagem carregada especificamente para ela também é
apagada quando não estiver sendo usada por outra cena. As imagens originais em
`assets/` não são removidas.

## 4. Mídia opcional

### Narração

Selecione WAV, OGG/OGA, FLAC, MP3, M4A ou AAC. A interface mostra o nome do arquivo e um player para
ouvi-lo. Ao renderizar com narração, a duração total do áudio vira o relógio
principal: as durações das cenas são escaladas proporcionalmente, considerando
a sobreposição das transições.

Uma narração curta demais para acomodar todas as transições é rejeitada.

### Trilha

A trilha aceita os mesmos formatos e pode vir diretamente do Sister-Audio. Ela
é convertida internamente para WAV e pode ser ouvida e removida. No
render, é repetida quando necessário e mixada no volume definido por
`audio.music_volume`.

Quando narração e trilha coexistem, a narração permanece no volume original e a
trilha usa o volume configurado.

### SRT externo

O seletor **Legendas SRT** aceita um arquivo `.srt` UTF-8 de até 5 MB. A
interface mostra seu nome e oferece a ação **Ver**.

Prioridade das legendas:

1. se um SRT externo estiver selecionado, ele é usado como fornecido;
2. sem SRT externo, o sistema gera as legendas a partir dos cards;
3. com **Incluir legendas** desmarcado, nenhuma legenda é incorporada.

Se **Incluir legendas** estiver marcado, mas não houver SRT nem texto nos cards,
o render continua normalmente sem incorporar legendas.

O sistema não recalcula os tempos de um SRT externo. Eles devem corresponder à
duração e ao ritmo do vídeo final.

Ao remover o SRT, o sistema volta a usar os textos dos cards automaticamente.

## 5. Renderizar

Clique em **Gerar vídeo**. Durante o processo:

- o botão fica desabilitado;
- o status informa a cena em processamento;
- o painel **Log técnico** exibe a saída do FFmpeg;
- uma segunda renderização não pode ser iniciada simultaneamente.

O pipeline pode levar algum tempo porque as cenas, as transições e a versão
final são codificadas separadamente.

Ao terminar, o player é atualizado e o botão **Baixar MP4** fica disponível.

## 6. Modo prévia

O modo prévia:

- ignora narração e trilha;
- conserva as durações informadas nos cards;
- continua aplicando imagens, movimentos, transições e legendas;
- produz o mesmo formato e resolução configurados.

Ele é silencioso, mas não é uma prévia de baixa resolução. Para acelerar testes,
reduza temporariamente largura, altura ou FPS.

## 7. Persistência

As configurações são salvas em `project.json`. Imagens enviadas pela interface
ficam em `assets/uploads/`. Narração, trilha e SRT selecionados são referenciados
pelo JSON.

O vídeo final fica em `output/prototipo_reconhecimento.mp4`.
