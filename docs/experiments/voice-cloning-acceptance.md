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

## Avaliação paramétrica e reprodutível

A autoavaliação subjetiva do titular é naturalmente enviesada por fatores
psicoacústicos: a escuta própria em tempo real ocorre majoritariamente por
condução óssea (reforçando graves e atenuando transientes), enquanto a escuta
de gravações ocorre exclusivamente por condução aérea. Por isso, a validação
deve combinar audição cega de terceiros com medições acústicas objetivas via
`scripts/compare_voice_profiles.sh`:

1. **Similaridade biométrica de locutor (Speaker Verification):** Cosseno entre
   vetores latentes extraídos pelo `VoiceEncoder` pré-treinado (`ve.pt`).
   - $\ge 85\%$: alta fidelidade de identidade e formantes;
   - $75\% - 85\%$: fidelidade moderada (timbre aproximado);
   - $< 75\%$: desvio vocal acentuado.
2. **Distribuição de Pitch ($F_0$ Fundamental):** Média, mediana e dispersão
   dinâmica ($\sigma$) extraídas por `pyin`. O desvio da média $|\Delta \mu_{F_0}|$
   deve permanecer abaixo de 20 Hz para evitar vozes agudizadas ou infantis.
3. **Dinâmica de silêncios e pausas:** Proporção de silêncio e tempo vozeado,
   aferindo se o motor respeita a respiração indicada no roteiro.
4. **Brilho e centroide espectral:** Preservação do equilíbrio tonal entre
   frequências graves e agudas.

## Roteiro estruturado de referência (25–30 s)

Para que a referência forneça pistas prosódicas e acústicas completas, o áudio
gravado deve conter 3 blocos com pausas de 1 segundo para respiração:

```text
O manejo do campo nativo exige decisões diárias baseadas na observação atenta do ambiente. Não trabalhamos com uma pastagem uniforme; existem muitas espécies convivendo no mesmo espaço.

Algumas plantas crescem rápido na primavera, enquanto outras resistem melhor à estiagem. Como o produtor pode reconhecer esses sinais antes que o solo se degrade? Caminhando com calma, observando a vegetação e ajustando a lotação dos animais.

Às oito horas e vinte e cinco minutos, registramos chuva recente e três áreas em recuperação. Manejar bem o campo não é controlar a natureza, mas trabalhar em harmonia com ela.
```

## Próximo experimento

Executar A/B cego Pocket, Chatterbox e Qwen com referência, transcrição e texto
idênticos. No Chatterbox, testar combinações controladas de `cfg_weight` e
`exaggeration`. Nenhum motor substitui o baseline sem aprovação auditiva da
identidade, incluindo sotaque.
