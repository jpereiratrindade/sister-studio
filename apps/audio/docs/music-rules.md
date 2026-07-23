# Regras musicais do MVP

- 4/4 e 480 ticks por semínima;
- bumbo nos tempos fortes, caixa em 2 e 4 e chimbal em colcheias;
- baixo nas fundamentais da progressão;
- tríades diatônicas sustentadas;
- melodia opcional limitada à escala;
- percussão auxiliar em canal MIDI independente;
- textura ou contramelodia diatônica em canal MIDI independente;
- variações de bateria controladas por intensidade, complexidade e seed;
- progressões escolhidas por preset e modo maior/menor.

O cenário canônico de regressão usa Ambient, 80 BPM, 30 segundos, C menor,
seed 12345 e as camadas padrão do preset. Seu SHA-256 é:

```text
87bd8cc742a7c972c5e08d149e9891969b3434b513ed1a095a1ef00b04db7e94
```

O teste automatizado exige esse hash e também compara duas exportações byte a
byte. Mudanças intencionais no algoritmo devem atualizar esta documentação e
registrar a decisão.
