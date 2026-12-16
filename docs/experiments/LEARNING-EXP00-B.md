# LEARNING-EXP00-B — Biblioteca de pronúncias nativas com Qwen3-TTS CustomVoice

Estado: implementação experimental sobre a base `LEARNING-EXP00-A` (0.3.0-alpha.14). Não altera `VERSION`.

## Motivação

No `LEARNING-EXP00-A`, a prévia sintética usava `eSpeak NG`, que gera voz artificial e compromete a percepção tonal do mandarim. Ao mesmo tempo, não queremos obrigar o estudante a gravar a própria voz para criar referências, nem carregar modelos pesados nos laptops durante o estudo.

O `LEARNING-EXP00-B` resolve isso separando **geração** e **estudo**:
1. **Remoção completa do eSpeak:** sem rota `/api/speech`, sem botão na interface e sem fallback automático.
2. **Vozes nativas chinesas via Qwen3-TTS CustomVoice:** integra `Qwen/Qwen3-TTS-12Hz-0.6B-CustomVoice` e `Qwen/Qwen3-TTS-12Hz-1.7B-CustomVoice` com os locutores nativos `Serena`, `Vivian` e `Uncle_Fu` na fronteira de inferência (`services/voice/engines/qwen3_custom_voice.py` e `POST /synthesize_custom_voice` no worker).
3. **Biblioteca reutilizável com aprovação humana:** cada pronúncia é indexada por `(text, variant)` (`normal` ou `slow`), compactada em **Ogg/Opus 48 kbps** (com fallback WAV) e nasce como `pending_review`. Apenas áudios com status `approved` aparecem na aba Estudar e na modalidade `Escuta → Português`.
4. **Fluxo estação → laptop:** um computador com GPU gera o lote de áudios, você confere/aprova, exporta o pacote `.zip` e importa nos laptops para reprodução imediata e offline.
5. **Catálogo-semente HSK1 + importação XLSX:** `packages/learning/data/hsk1_seed.json` traz as 457 palavras HSK 2.0/3.0 e 28 estruturas de gramática (sem progresso pessoal), mantendo a importação/atualização via XLSX com geração incremental apenas dos itens novos.
6. **Gravar para comparar:** o microfone no navegador continua exclusivo da aba Estudar para o aluno ouvir sua própria pronúncia lado a lado com a referência nativa (em memória, nunca enviada ao servidor).

## Uso rápido

```sh
./sister learning start
./sister learning seed
./sister learning generate --engine qwen3-tts-0.6b-customvoice --speaker Serena --limit 20
./sister learning export-pack hsk1-pronuncias.zip
./sister learning import-pack hsk1-pronuncias.zip
```

Na primeira geração com Qwen3-TTS CustomVoice, o runtime baixa o checkpoint selecionado do Hugging Face para `var/models/huggingface` (ou reutiliza cache existente). Depois de exportado o pacote `.zip`, os laptops estudam 100% offline sem baixar nem carregar nenhum modelo neural.

## Critérios de verificação

- `/api/speech` removido (retorna `404`); nenhum uso de `espeak` no código de produção;
- `POST /api/seed` carrega 485 registros sem rótulos pessoais de progresso e preserva revisões ao reimportar XLSX;
- pronúncias geradas ficam `pending_review` e bloqueadas em `/api/audio/{id}` até aprovação humana;
- variantes `normal` e `slow` aprovadas funcionam na aba Estudar, além de desaceleração local `0.72x` preservando pitch quando não houver versão lenta dedicada;
- exportação/importação de pacote `.zip` valida manifesto SHA-256 e transfere a biblioteca de pronúncias para um banco limpo sem apagar entradas nem progresso;
- migração automática de bancos SQLite v1 (`audio`) para v2 (`pronunciations`) preservando áudios já salvos.

