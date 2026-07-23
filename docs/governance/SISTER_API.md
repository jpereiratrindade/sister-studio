# API SisTer: fronteira, dados e evolução

## Decisão da fase 1

O Sister-Studio publica dois recursos somente leitura:

- `GET /api/sister/v1/capabilities`: módulos e formatos interoperáveis;
- `GET /api/sister/v1/health`: disponibilidade sanitizada dos módulos.

Ambos exigem token de serviço mantido fora do repositório. O consumidor deve
validar o certificado TLS. Respostas são `no-store` e seguem os schemas em
`contracts/sister/`. A integração não reutiliza cookie de usuário e não recebe
identidade interna.

## O que ajuda o SisTer a crescer

O primeiro valor está em tornar o Sister-Studio uma capacidade federada
descoberta por contrato:

1. catálogo de operações e formatos para planejar interoperabilidade;
2. versões de sistema e contrato para detectar compatibilidade;
3. saúde sanitizada para compor diagnóstico sem revelar infraestrutura;
4. no futuro, proveniência técnica de fluxos por identificadores opacos;
5. métricas agregadas de demanda, qualidade e confiabilidade;
6. temas declarados voluntariamente para relacionar produção criativa a
   contextos do SisTer, sem inferir temas a partir do conteúdo bruto.

Métricas futuras devem usar faixas, limiar mínimo de contribuição e revisão de
risco de reidentificação. “Agregado” não significa automaticamente “anônimo”.

## Dados que permanecem no Studio

Não são ofertados por padrão:

- usuários, sessões, endereços de rede e auditoria;
- textos, roteiros, prompts e legendas;
- amostras e perfis vocais;
- imagens, áudio, vídeo, projetos e arquivos gerados;
- caminhos locais, logs, processos e configuração de infraestrutura.

Uma referência de artefato futura não autoriza acesso. A concessão deve ser
explícita, limitada por finalidade, escopo e expiração e vinculada ao registro
de tratamento aplicável.

## Evolução governada

Antes de ativar trabalhos delegados, métricas ou artefatos:

1. identificar controlador, eventual controlador conjunto, operador e
   suboperadores na implantação;
2. documentar finalidade, base autorizativa e necessidade de cada campo;
3. definir classificação, retenção, eliminação e atendimento ao titular;
4. modelar ameaça, autorização, revogação e resposta a incidentes;
5. versionar schema e contrato sem alterar silenciosamente a fase 1;
6. validar risco de propriedade intelectual e de dado biométrico para voz;
7. registrar a decisão e o responsável aprovador.

O contrato técnico é `contracts/sister_api_v1.json`; a política geral de dados
pessoais está em `DATA_PROTECTION.md`.
