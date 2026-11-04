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

## Estado dos candidatos

| Motor | Estado | Evidência atual |
|---|---|---|
| Pocket TTS | baseline | motor operacional atual |
| Chatterbox V3 PT-BR | experimental reprovado na configuração testada | preservou características vocais, mas introduziu sotaque mineiro ausente na referência |
| Qwen3-TTS 1.7B Base | próximo candidato | inferência ROCm validada; falta A/B com referência e transcrição do titular |

## Próximo experimento

Executar A/B cego Pocket, Chatterbox e Qwen com referência, transcrição e texto
idênticos. No Chatterbox, testar combinações controladas de `cfg_weight` e
`exaggeration`. Nenhum motor substitui o baseline sem aprovação auditiva da
identidade, incluindo sotaque.
