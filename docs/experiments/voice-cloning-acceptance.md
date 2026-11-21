# Critérios de aceitação da clonagem vocal

## Regra central

Uma saída clonada deve soar como o titular falando. Timbre semelhante com
sotaque, pronúncia, ritmo ou prosódia pertencentes a outro falante é reprovação.

## Critérios obrigatórios

Cada motor deve ser avaliado com a mesma referência e o mesmo texto:

1. identidade e timbre;
2. preservação do sotaque individual, sem regionalização inventada;
3. pronúncia e inteligibilidade;
4. ritmo, pausas, entonação e expressividade;
5. naturalidade e ausência de artefatos;
6. tempo de carga, geração e fator de tempo real.

Fidelidade linguística é eliminatória. Desempenho ou naturalidade genérica não
compensam alteração perceptível da identidade regional do titular.

Correção da execução não equivale à correção do resultado. O relatório
`sister.voice-execution/1.0` registra as condições de síntese; o relatório
separado `sister.voice-fidelity/1.0` confronta o WAV produzido com o roteiro,
usando ASR independente e intervalos estimados para escuta. Divergência ASR é
evidência tentativa, e ausência de divergência não comprova pronúncia. Revisões
humanas podem registrar erro de fala, erro de reconhecimento ou incerteza sem
alterar a evidência automática nem produzir aprovação global.

## Estado dos candidatos

| Motor | Estado | Evidência atual |
|---|---|---|
| Pocket TTS | baseline | motor operacional atual |
| Chatterbox V3 PT-BR | experimental reprovado na configuração testada | preservou características vocais, mas introduziu sotaque mineiro ausente na referência |
| Qwen3-TTS 1.7B Base | próximo candidato | inferência ROCm validada; falta A/B com referência e transcrição do titular |

## Avaliação paramétrica e reprodutível

A validação combina escuta A/B em volume equivalente e medições locais via
`scripts/compare_voice_profiles.sh`. Nenhuma métrica isolada aprova a locução.

1. **Similaridade de locutor:** cosseno exploratório entre embeddings do avaliador
   identificado no relatório. Não representa porcentagem de identidade. Não há
   limiares de aceitação calibrados para PT-BR; as antigas faixas de 75% e 85%
   não devem orientar aprovação.
2. **Pitch, silêncios e equilíbrio espectral:** medidas descritivas dependentes
   do conteúdo e da interpretação. Não há corte universal de 20 Hz para aprovar
   identidade ou naturalidade.
3. **Correspondência textual:** WER/CER comparam o roteiro à transcrição ASR,
   que também pode errar. Não certificam abertura de vogais, sotaque ou prosódia.
4. **Escuta humana:** registra omissões, substituições, pronúncia, sotaque e
   naturalidade separadamente. Fidelidade linguística continua eliminatória.

Antes de comparar motores, conferir o relatório `sister.voice-execution/1.0`
da locução Qwen: revisão efetivamente carregada, referência selecionada,
transcrição usada, parâmetros resolvidos e segmentos independentes. Perfis
antigos não permitem determinar a origem da transcrição completa; o relatório
explicita essa ausência de proveniência. O relatório registra condições, sem
atestar que a saída passou por avaliação linguística.

## Roteiro estruturado de referência (25–30 s)

Para que a referência forneça pistas prosódicas e acústicas completas, o áudio
gravado deve conter 3 blocos com pausas de 1 segundo para respiração:

```text
O manejo do campo nativo exige decisões diárias baseadas na observação atenta do ambiente. Não trabalhamos com uma pastagem uniforme; existem muitas espécies convivendo no mesmo espaço.

Algumas plantas crescem rápido na primavera, enquanto outras resistem melhor à estiagem. Como o produtor pode reconhecer esses sinais antes que o solo se degrade? Caminhando com calma, observando a vegetação e ajustando a lotação dos animais.

Às oito horas e vinte e cinco minutos, registramos chuva recente e três áreas em recuperação. Manejar bem o campo não é controlar a natureza, mas trabalhar em harmonia com ela.
```

## Próximo experimento

### Contexto integral no Qwen — 2026-11-21

Uma comparação local do primeiro parágrafo do roteiro acadêmico manteve Qwen3-TTS
1.7B, checkpoint, versões do runtime, CPU/float32, referência e transcrição
efetivas, temperatura, parâmetros de amostragem e semente 42. A única mudança
nos parâmetros efetivos foi `non_streaming_mode: false -> true`. A implementação
do Qwen distingue texto integral de entrada incremental simulada; isso não
representa troca de motor nem uso de outro sintetizador.

O baseline teve quatro omissões e uma substituição na comparação com Whisper
(WER 16,7%). O candidato teve zero omissões e uma substituição (WER 3,3%);
ambos reconheceram “Passone” como “Passoni”. O candidato recuperou no ASR o
trecho “escolares, como professores, gestores”. Duração do parágrafo:
11,60 s no baseline e 14,32 s no candidato.

São evidências de uma execução, não uma estimativa geral de qualidade. O ASR
continua falível; não há conclusão sobre abertura de vogais em “Projetos”,
semelhança vocal ou pronúncia correta. O candidato está disponível para revisão
humana. Os artefatos locais ficam em `var/benchmarks/qwen-fulltext-first-paragraph/`.
Naquele experimento, o padrão foi mantido no modo anterior para revisão.
Após solicitação do operador, o produto passou a usar texto completo e a
referência original conferida. A troca da referência constitui uma variável
adicional à comparação acima; exige nova escuta e não demonstra por si só
melhora de pronúncia.

O preparo da referência também exige investigação separada: o recorte automático
existente não impõe o limite de 3–10 s indicado em seu comentário, e pode usar
ASR no lugar da transcrição manual do áudio completo. Essas variáveis foram
mantidas nesta comparação para não confundir seus efeitos com os do contexto.

Referência: [API oficial de clonagem do Qwen](https://github.com/QwenLM/Qwen3-TTS/blob/main/qwen_tts/inference/qwen3_tts_model.py).

### Comparação entre motores

Executar A/B cego Pocket, Chatterbox e Qwen com referência, transcrição e texto
idênticos. No Chatterbox, testar combinações controladas de `cfg_weight` e
`exaggeration`. Nenhum motor substitui o baseline sem aprovação auditiva da
identidade, incluindo sotaque.
