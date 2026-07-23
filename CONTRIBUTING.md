# Contribuindo

Obrigado por contribuir com o Sister-Studio.

## Antes de alterar

1. Leia `AGENTS.md`, `docs/governance/ENGINEERING.md` e
   `config/local_resources.json`.
2. Preserve a fronteira: domínio e orquestração em C++20; Python somente nos
   adaptadores de inferência e renderização.
3. Mantenha dados, modelos, certificados, credenciais, logs e PIDs em `var/`.
4. Não altere portas, formatos ou persistência sem atualizar contratos e
   documentação.

## Validação

Execute:

```bash
./scripts/run_quality.sh
```

Mudanças de integração também devem passar pelos smoke tests executados por
`./scripts/run_all.sh`.

## Commits e pull requests

- use commits pequenos e descritivos;
- explique comportamento, riscos e validações;
- inclua testes para correções e novas regras;
- não inclua dados pessoais, arquivos de mídia, modelos ou segredos;
- ao contribuir, você concorda que sua contribuição seja distribuída sob
  `GPL-3.0-only`.
