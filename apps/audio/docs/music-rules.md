# Regras musicais do MVP

- 4/4 e 480 ticks por semínima;
- bumbo nos tempos fortes, caixa em 2 e 4 e chimbal em colcheias;
- baixo nas fundamentais da progressão;
- tríades diatônicas sustentadas;
- melodia opcional limitada à escala;
- variações de bateria controladas por intensidade, complexidade e seed;
- progressões escolhidas por preset e modo maior/menor.

O cenário canônico de regressão usa Ambient, 80 BPM, 30 segundos, C menor,
seed 12345 e as camadas padrão do preset. Seu SHA-256 é:

```text
c41517043bc87e986f7ca6fb637490947095416f9304ebf126c88b05708e593a
```

O teste automatizado exige esse hash e também compara duas exportações byte a
byte. Mudanças intencionais no algoritmo devem atualizar esta documentação e
registrar a decisão.
