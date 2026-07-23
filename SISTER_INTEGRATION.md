# Integração com o SisTer

O Sister-Studio é um sistema integrado ao SisTer e o proprietário dos módulos
Audio e Voice. Antes de alterar portas, containers, volumes ou formatos,
consulte `config/local_resources.json` e a governança local em
`docs/governance/ENGINEERING.md`.

Identificador no registro central: `sister_studio`.

Licença do monorepo: `GPL-3.0-only`.

## API com o SisTer

O contrato versionado está em `contracts/sister_api_v1.json`. A fase 1
implementa descoberta de capacidades e saúde sanitizada. Trabalhos delegados e
troca de artefatos permanecem explicitamente planejados e desabilitados.

A integração começa com descoberta de capacidades e saúde sanitizada. Dados de
usuários, voz, textos, mídia, caminhos e auditoria não são ofertados por padrão.
Troca de artefatos depende de autorização explícita, finalidade, base
autorizativa, retenção e escopo expirável.

O gateway exige um token de serviço gerado em `var/run/` e o SisTer valida o
certificado TLS. A configuração do consumidor usa `SISTER_STUDIO_TOKEN_FILE`,
`SISTER_STUDIO_CA_FILE`, `SISTER_STUDIO_HOST` e `SISTER_STUDIO_PORT`; nenhum
segredo ou caminho de implantação integra o contrato.

Antes de qualquer fase que trate conteúdo ou artefatos, devem ser decididos os
papéis de controlador e operador e criado o registro das operações de
tratamento. Consulte `docs/governance/DATA_PROTECTION.md` e
`docs/governance/SISTER_API.md`.
