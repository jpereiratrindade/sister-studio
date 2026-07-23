# Segurança

## Escopo

O Sister-Studio processa contas, sessões, amostras vocais e arquivos de mídia.
Considere sensíveis todos os dados sob `var/`, mesmo em instalações locais.

## Reportando uma vulnerabilidade

Não publique detalhes exploráveis, credenciais, amostras de voz ou dados de
usuários em uma issue pública. Use o recurso privado de reporte de
vulnerabilidades do repositório quando disponível ou contate diretamente o
mantenedor.

Inclua:

- versão ou commit afetado;
- pré-condições e impacto;
- passos mínimos para reprodução;
- sugestão de mitigação, se conhecida.

## Premissas de implantação

- exponha somente o gateway HTTPS;
- mantenha os módulos internos e o PostgreSQL em loopback;
- substitua credenciais locais padrão em ambientes compartilhados;
- proteja e faça backup do volume PostgreSQL e de `var/`;
- não reutilize certificados de desenvolvimento em produção;
- revise logs antes de compartilhá-los.

O servidor Flask usado pelo adaptador de vídeo é destinado ao módulo interno e
não deve ser exposto diretamente.
