# Arquitetura

```text
Interface HTML/CSS/JS
        │ HTTP/JSON
Servidor local C++20
        ├── validação
        ├── armazenamento temporário
        └── motor procedural
              ├── bateria
              ├── baixo
              ├── harmonia
              ├── melodia
              └── exportador MIDI
```

O domínio não depende de HTTP nem de Web Audio. `Song`, `Track` e `NoteEvent`
são transformados em MIDI pelo exportador e em JSON pela API. A seed inicializa
o gerador pseudoaleatório, garantindo saída idêntica para parâmetros idênticos.

O frontend preserva configurações recentes no `localStorage`; MIDI e metadados
da execução ficam no processo local e em `../../var/audio/generated/`.
