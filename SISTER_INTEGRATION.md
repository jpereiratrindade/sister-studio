# Integração com o SisTer

O Sister-Studio é um sistema integrado ao SisTer e o proprietário dos módulos
Audio e Voice. Antes de alterar portas, containers, volumes ou formatos,
consulte `config/local_resources.json` e a governança local em
`docs/governance/ENGINEERING.md`.

Identificador no registro central: `sister_studio`.

Licença do monorepo: `GPL-3.0-only`.

## API com o SisTer

O contrato inicial está em
`contracts/sister_api_v1.proposal.json`. Ele é uma proposta de governança e
**ainda não representa endpoints implementados**.

A integração começa com descoberta de capacidades e saúde sanitizada. Dados de
usuários, voz, textos, mídia, caminhos e auditoria não são ofertados por padrão.
Troca de artefatos depende de autorização explícita, finalidade, base
autorizativa, retenção e escopo expirável.

Antes da implementação, devem ser decididos os papéis de controlador e operador,
o mecanismo de identidade de serviço e o registro das operações de tratamento.
Consulte `docs/governance/DATA_PROTECTION.md`.
