# Integração com o SisTer

O Sister-Studio é um sistema integrado ao SisTer e o proprietário dos módulos
Audio e Voice. Antes de alterar portas, containers, volumes ou formatos,
consulte `config/local_resources.json` e a governança local em
`docs/governance/ENGINEERING.md`.

Identificador no registro central: `sister_studio`.

Licença do monorepo: `GPL-3.0-only`.

Na operação integrada, a direção de inicialização é SisTer → Sister-Studio. O
Studio pode ser executado isoladamente para desenvolvimento audiovisual, mas
não inicia a plataforma federativa. O fluxo completo parte de
`SisTer/scripts/run_all.sh dev 8000`, que preserva um Studio saudável ou inicia
seu comando governado quando necessário.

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

## Identidade federada para acesso humano

O acesso iniciado pelo catálogo do SisTer reutiliza `sister_session`. O gateway
HTTPS valida o cookie em `/api/me` nas portas SisTer autorizadas, sem receber ou
armazenar a senha. Se a sessão for válida, encaminha aos módulos internos
somente:

- UUID estável do usuário;
- papel `user` ou `admin`;
- autoridade `sister`.

Nome é usado transitoriamente apenas na resposta `/api/me` da interface. E-mail
e token não são encaminhados aos módulos. O registro técnico local usa endereço
sintético e senha aleatória não recuperável para preservar chaves estrangeiras
e isolamento dos arquivos. A autenticação local legada permanece como fallback
durante a migração.

As instâncias aceitas são configuradas por `SISTER_IDENTITY_PORTS`, com
`8000,8001` no laboratório. O parâmetro `sister_url` no link serve apenas para o
retorno à instância correta e não define o servidor de validação.

Antes de qualquer fase que trate conteúdo ou artefatos, devem ser decididos os
papéis de controlador e operador e criado o registro das operações de
tratamento. Consulte `docs/governance/DATA_PROTECTION.md` e
`docs/governance/SISTER_API.md`.
