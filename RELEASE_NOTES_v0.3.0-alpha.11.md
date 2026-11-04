# Sister-Studio v0.3.0-alpha.11

Esta versão consolida a evolução da clonagem vocal e da experiência em rede local,
trazendo múltiplos motores de síntese de voz (Pocket-TTS, Chatterbox e Qwen3-TTS),
aceleração por GPU AMD Radeon via ROCm 7.2.1, roteiro foneticamente estruturado com
pausas de respiração e um sistema de aferição biométrica e acústica objetiva embarcado
na interface web.

## Destaques

- **Qwen3-TTS 1.7B Base via AMD ROCm:** Suporte a clonagem zero-shot com condicionamento
  acústico e textual completo rodando na Radeon RX 7900 XTX.
- **Comparador Biométrico e Acústico Automatizado:** Ferramenta (`scripts/compare_voice_profiles.sh`)
  e painel interativo web com extração de similaridade de locutor (Resemble VoiceEncoder),
  frequência fundamental ($F_0$ / Pitch) e proporção de pausas.
- **Player A/B Lado a Lado na UI:** Permite reproduzir a amostra original de referência e
  a locução clonada diretamente no painel de geração e na biblioteca de arquivos.
- **Roteiro Estruturado de Gravação:** Texto de referência balanceado em 3 blocos fonéticos
  com pausas explícitas de 1 segundo para respiração e quebras de linha preservadas.
- **Chatterbox V3 PT-BR Integrado:** Motor experimental pré-configurado e avaliado sob
  o protocolo de fidelidade linguística.
- **Operação Direta em Rede Local:** Acesso transparente no ambiente LAN sem barreiras
  desnecessárias de autenticação.
- **Exportação de Legendas SRT e Vídeo Sincronizado:** Conexão direta entre o módulo de
  áudio e o renderizador FFmpeg.

## Governança e Qualidade

- **Critério Eliminatório de Sotaque:** A política de aceitação (`docs/experiments/voice-cloning-acceptance.md`)
  estabelece que alterações de sotaque regional ou prosódia individual reprovam o candidato,
  mesmo quando a métrica espectral parece favorável.
- **Extração Resiliente de JSON:** Isolamento de avisos de bibliotecas (`stderr` / filtro de payload),
  eliminando falsos erros HTTP 503.
- **Suíte de Testes Aprovada:** 100% dos testes unitários de voz, vídeo, contratos de governança
  e composição C++20 validados com sucesso.
