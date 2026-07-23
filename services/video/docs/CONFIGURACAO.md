# Referência do `project.json`

Todos os caminhos relativos são resolvidos a partir da pasta que contém o JSON.
A interface lê e grava `project.json` automaticamente.

## Estrutura completa

```json
{
  "project": "prototipo_reconhecimento",
  "format": {
    "width": 1920,
    "height": 1080,
    "fps": 30
  },
  "transition": {
    "type": "fade",
    "duration": 0.8
  },
  "scenes": [
    {
      "id": 1,
      "duration": 7,
      "image": "assets/cena_01.png",
      "motion": "zoom_in",
      "zoom_start": 1.0,
      "zoom_end": 1.08,
      "narration": "Texto exibido como legenda."
    }
  ],
  "audio": {
    "narration": "assets/narracao.wav",
    "narration_name": "voz_final.wav",
    "music": "assets/trilha.wav",
    "music_name": "trilha_final.wav",
    "music_volume": 0.1
  },
  "subtitles": {
    "enabled": true,
    "file": "assets/legendas.srt",
    "original_name": "legendas_finais.srt",
    "font": "DejaVu Sans",
    "font_size": 32,
    "alignment": 2,
    "margin_v": 64
  }
}
```

Os campos `narration_name`, `music_name` e `original_name` são metadados usados
pela interface para mostrar o nome original. O renderizador não depende deles.

## Projeto e formato

| Campo | Tipo | Obrigatório | Descrição |
|---|---:|---:|---|
| `project` | string | não | Nome do projeto e nome-base da saída quando `--output` não é usado. |
| `format.width` | inteiro | sim | Largura positiva e par. |
| `format.height` | inteiro | sim | Altura positiva e par. |
| `format.fps` | inteiro | sim | FPS positivo. |

Dimensões pares são necessárias para a codificação `yuv420p` usada na saída.

## Transição

| Campo | Tipo | Padrão | Descrição |
|---|---:|---:|---|
| `transition.type` | string | `fade` | Nome aceito pelo filtro `xfade` do FFmpeg instalado. |
| `transition.duration` | número | `0.8` | Duração da sobreposição, em segundos. Deve ser não negativa. |

Em projetos com mais de uma cena, cada duração de cena deve ser maior que a
duração da transição.

O tipo `fade` é o valor suportado e usado pela interface. Outros nomes podem ser
informados manualmente, desde que existam na versão local do FFmpeg.

## Cenas

`scenes` é uma lista não vazia. A ordem da lista é a ordem do vídeo.

| Campo | Tipo | Descrição |
|---|---:|---|
| `id` | inteiro | Identificador estável usado pela interface e pelos uploads. |
| `duration` | número | Duração-base da cena, em segundos. |
| `image` | string | Caminho para uma imagem existente. |
| `motion` | string | Movimento de câmera. |
| `zoom_start` | número | Zoom no início; mínimo `1.0`. |
| `zoom_end` | número | Zoom no fim; mínimo `1.0`. |
| `narration` | string | Texto usado para gerar a legenda da cena. |

Movimentos aceitos:

| Movimento | Resultado |
|---|---|
| `zoom_in` | aproximação central |
| `zoom_out` | afastamento central |
| `pan_left` | deslocamento da direita para a esquerda |
| `pan_right` | deslocamento da esquerda para a direita |
| `pan_up` | deslocamento de baixo para cima |
| `pan_down` | deslocamento de cima para baixo |

Os movimentos de pan dependem de zoom maior que `1.0` para terem margem de
deslocamento visível.

## Áudio

| Campo | Tipo | Padrão | Descrição |
|---|---:|---:|---|
| `audio.narration` | string | vazio | Arquivo de narração. |
| `audio.music` | string | vazio | Arquivo de trilha. |
| `audio.music_volume` | número | `0.10` | Multiplicador de volume da trilha. |

Arquivos ausentes são ignorados. A interface aceita WAV, OGG/OGA, FLAC, MP3,
M4A e AAC, valida o conteúdo com FFprobe e normaliza a mídia para WAV PCM
estéreo 16-bit/44,1 kHz antes de atualizar o projeto.

Quando há narração, as durações são ajustadas por:

```text
overlap = duração_da_transição × (quantidade_de_cenas - 1)
escala = (duração_da_narração + overlap) / soma_das_durações_base
duração_ajustada_da_cena = duração_base × escala
```

A duração visual final é a soma das cenas ajustadas menos as sobreposições.

## Legendas

| Campo | Tipo | Padrão | Descrição |
|---|---:|---:|---|
| `subtitles.enabled` | booleano | `true` | Habilita legendas, salvo uso de `--no-subtitles`. |
| `subtitles.file` | string | vazio | SRT externo; tem prioridade sobre os cards. |
| `subtitles.font` | string | `DejaVu Sans` | Fonte solicitada ao Fontconfig/libass. |
| `subtitles.font_size` | inteiro | `32` | Tamanho usado pelo filtro de legendas, entre 12 e 96. |
| `subtitles.alignment` | inteiro | `2` | Posição libass de 1 a 9, seguindo o teclado numérico. |
| `subtitles.margin_v` | inteiro | `64` | Margem vertical em relação à borda escolhida. |

Sem `subtitles.file`, um SRT temporário é produzido a partir de `narration` em
cada cena. Os intervalos acompanham as cenas e também se sobrepõem durante o
crossfade.

As legendas são renderizadas na imagem pelo filtro `subtitles` do FFmpeg. O MP4
final não contém uma faixa de legenda separada.

## Validações antes do render

O renderizador falha antes de iniciar se encontrar:

- resolução inválida ou ímpar;
- FPS não positivo;
- lista de cenas vazia;
- transição negativa;
- cena curta demais para a transição;
- imagem ausente;
- movimento desconhecido;
- zoom menor que `1.0`;
- narração curta demais para as transições configuradas.
