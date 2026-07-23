# Checklist de publicação

Antes de tornar o repositório público:

- [ ] confirmar nome, descrição, proprietário e canais de contato;
- [ ] revisar `LICENSE` e `THIRD_PARTY_NOTICES.md`;
- [ ] confirmar as licenças dos modelos e vozes utilizados;
- [ ] definir controlador, operador, encarregado/canal e registro de tratamento;
- [ ] aprovar finalidade, base autorizativa e retenção da integração SisTer;
- [ ] revisar `docs/governance/DATA_PROTECTION.md`;
- [ ] executar `./scripts/run_quality.sh`;
- [ ] revisar o resultado de `git status --ignored`;
- [ ] confirmar que `var/`, builds, logs, certificados e mídias estão ignorados;
- [ ] executar uma ferramenta de detecção de segredos no commit;
- [ ] substituir credenciais de desenvolvimento em instalações compartilhadas;
- [ ] habilitar proteção da branch `main`;
- [ ] habilitar Dependabot e reporte privado de vulnerabilidades;
- [ ] criar a primeira tag somente após um teste limpo em uma máquina nova.

Visibilidade privada é apropriada durante essa preparação. A publicação pode
ocorrer depois que os itens de segurança, licenciamento de terceiros e
reprodutibilidade forem confirmados.
