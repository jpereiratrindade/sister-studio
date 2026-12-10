# Sister-Video

Aplicação web local para transformar imagens estáticas em vídeos com movimentos
de câmera, transições, legendas, narração e trilha sonora. As cenas são
dinâmicas: podem ser criadas, reordenadas, editadas e removidas pela interface.

## Início rápido

Requisitos do sistema:

- Linux com Bash;
- Python 3.10 ou superior;
- FFmpeg e FFprobe disponíveis no `PATH`.

Execute:

```bash
./iniciar.sh
```

O inicializador verifica os programas externos, cria `../../var/venvs/video`, instala as
dependências Python e inicia a aplicação em <http://127.0.0.1:8014>. Em uma
sessão gráfica, ele também tenta abrir o navegador automaticamente.

Para encerrar, pressione `Ctrl+C` no terminal.

Para validar tudo, iniciar em segundo plano e executar o teste de integração:

```bash
./scripts/run_all.sh
```

Para encerrar essa execução:

```bash
./scripts/stop.sh
```

## Fluxo básico

1. Abra a interface web.
2. Crie ou ajuste os cards de cena.
3. Carregue uma imagem para cada cena e informe sua legenda.
4. Opcionalmente, selecione narração, trilha e um arquivo SRT.
5. Ajuste resolução, FPS e duração da transição.
6. Opcionalmente, ative o acabamento e movimento aprimorados.
7. Clique em **Gerar vídeo** e acompanhe o status e o log.
8. Assista ou baixe o MP4 e o SRT sincronizado pela própria interface.

No modo isolado, o resultado padrão é gravado em:

```text
output/prototipo_reconhecimento.mp4
```

Um novo render substitui o arquivo anterior nesse caminho.

Na plataforma completa, a instalação possui um workspace em
`../../var/video/users/<local_id>/`, contendo projeto, uploads, áudios, legendas
e render. Não há usuário ou senha; todos os clientes da LAN usam esse workspace.

Na primeira abertura após a atualização, o workspace legado em `var/video/`
é copiado para o identificador técnico local, preservando o projeto existente.

## Capacidades

- número dinâmico de cenas;
- imagens PNG, JPG e WebP validadas pelo FFprobe;
- movimentos `zoom_in`, `zoom_out`, `pan_left`, `pan_right`, `pan_up` e
  `pan_down`;
- crossfade configurável entre cenas;
- legendas geradas pelos cards ou fornecidas por SRT externo;
- SRT externo como referência de duração quando não há narração;
- faixa de legenda `mov_text` selecionável no MP4 e SRT final lado a lado;
- narração e trilha em WAV, OGG/OGA, FLAC, MP3, M4A ou AAC, normalizadas para
  WAV PCM estéreo 16-bit/44,1 kHz;
- adequação automática da duração das cenas à narração;
- render em segundo plano com log e bloqueio de renders simultâneos;
- saída MP4 com AAC e seleção automática de vídeo: H.264/libx264 quando
  funcional, ou AV1/SVT como fallback aberto e compatível com navegadores
  atuais;
- perfil experimental com redução de ruído, nitidez e interpolação de
  movimento para o dobro do FPS (mínimo de 48 FPS);

## Linha de comando

O renderizador pode ser usado sem a interface:

```bash
python3 gerar_video.py
```

Sem `--project`, ele usa a configuração padrão embutida no script. Para usar o
mesmo projeto editado pela interface:

```bash
python3 gerar_video.py --project project.json
```

Opções:

```text
--project ARQUIVO    usa outro arquivo JSON
--output ARQUIVO     altera o caminho do MP4 final
--preview            ignora narração e trilha
--no-subtitles       renderiza sem queimar legendas
--enhanced           ativa acabamento e movimento experimentais
```

Exemplo:

```bash
python3 gerar_video.py \
  --project project.json \
  --output output/minha_versao.mp4 \
  --preview
```

## Documentação

- [Guia da interface](docs/GUIA_USUARIO.md)
- [Referência do project.json](docs/CONFIGURACAO.md)
- [API HTTP local](docs/API.md)
- [Arquitetura e pipeline](docs/ARQUITETURA.md)
- [Desenvolvimento, testes e diagnóstico](docs/DESENVOLVIMENTO.md)

## Estrutura do projeto

```text
.
├── app.py                  API e servidor web Flask
├── gerar_video.py          pipeline de renderização FFmpeg
├── iniciar.sh              inicializador completo
├── project.example.json    modelo versionado do projeto inicial
├── requirements.txt        dependências Python
├── templates/index.html    interface web
├── contracts/              manifesto de integração SisTer
├── scripts/                qualidade, execução e smoke tests
├── tests/                  testes automatizados
└── docs/                   documentação detalhada
```

## Observações importantes

- No Studio completo, o servidor escuta na LAN em `0.0.0.0:18014`; não exponha
  essa porta à internet.
- `project.json`, uploads, áudios, SRT e renders são dados locais ignorados pelo
  Git. Na primeira execução, `project.example.json` origina o projeto local.
- As legendas permanecem incorporadas à imagem e também são exportadas como
  faixa selecionável e arquivo SRT para interoperabilidade.
- Um SRT externo selecionado substitui os textos de legenda dos cards.
- A interface usa o servidor de desenvolvimento do Flask, adequado para uso
  local. Consulte a documentação de arquitetura antes de expor o sistema.

## Licença

Este adaptador integra o Sister-Studio e é distribuído sob `GPL-3.0-only`.
Consulte [a licença do monorepo](../../LICENSE).

## Produção guiada (experimental)

Na biblioteca, escolha **Produção guiada** para importar o ZIP de mídias.
Em um projeto aberto, **Gerar conteúdo** retoma as etapas: roteiro/voz,
revisão do áudio, apresentação e renderização. A confirmação cria o projeto;
abertura/encerramento criam outra versão, preservando a origem.

O primeiro perfil aceita `imagens/` e `fontes_e_ordem.csv`, com as colunas
`cena,arquivo,inicio_ms,fim_legenda_ms` em ordem contínua, começando em zero.
SRT opcional: `legendas_retrospectiva.srt`; roteiro opcional:
`roteiro_narracao_opcional.txt`. ZIPs com outros formatos precisam ser adaptados.
Escolha uma voz cadastrada, ouça/confirme a referência e gere explicitamente.
Revise o resultado e associe ao projeto; cortes usam segundos do áudio corrente.
O ajuste de cenas/SRT é proporcional e requer conferência editorial.

Os cartões têm textos, fotografias, duração e créditos editáveis na prévia.
A nova versão mantém o áudio, reserva tempo para os cartões e ajusta as cenas.
Renderize e baixe MP4/SRT pelos controles existentes. Imagens originais,
documentos e derivações permanecem privados em `var/`.

Compilação requer os cabeçalhos da libarchive e OpenSSL, além do toolchain C++20
existente. Contrato e limites: `contracts/video_production_v1.json`;
arquitetura: `docs/governance/VIDEO_PRODUCTION.md`.
