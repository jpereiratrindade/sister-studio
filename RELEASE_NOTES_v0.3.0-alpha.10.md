# Sister-Studio v0.3.0-alpha.10

Esta versão integra a identidade do SisTer ao Sister-Studio e preserva a sessão
institucional ao abrir o Studio pelo catálogo. O release elimina o segundo
login no mesmo ambiente sem compartilhar senhas, tokens ou dados pessoais
desnecessários com os módulos internos.

## Destaques

- Reutilização do cookie `sister_session` para acesso iniciado pelo SisTer.
- Validação da identidade diretamente em `/api/me` nas instâncias locais
  autorizadas.
- Recuperação da sessão federada pelo gateway C++20 e pela página de login.
- Encaminhamento aos módulos internos limitado a UUID, papel e autoridade.
- Sincronização do papel administrativo a cada acesso federado.
- Autenticação local legada preservada como fallback durante a migração.

## Governança e segurança

- O gateway descarta cabeçalhos `X-Sister-*` fornecidos pelo cliente e injeta
  somente atributos obtidos de uma sessão validada.
- Senha, e-mail e token do SisTer não são encaminhados aos módulos internos.
- O cookie de sessão não é persistido nem registrado pelo Sister-Studio.
- O cadastro técnico local usa endereço sintético e senha aleatória
  irrecuperável para manter a propriedade e o isolamento dos artefatos.
- As portas aceitas para validação são definidas por `SISTER_IDENTITY_PORTS`;
  o laboratório utiliza `8000,8001`.
- A porta HTTPS `8443` continua sendo a fronteira pública do Studio e não
  representa um segundo sistema de autenticação.

## Qualidade

- Testes automatizados cobrem a materialização de identidades federadas
  confiáveis e a rejeição de identidades encaminhadas por origens não
  autorizadas.
- A suíte local validou os módulos de voz, vídeo e composição C++20.
- Os testes de MIDI canônico, contratos de ferramentas, estrutura de governança
  e normalização de mídia foram aprovados.

## Atenção ao atualizar

Quando o Studio for aberto pelo SisTer no mesmo host, mantenha o gateway HTTPS
na porta `8443` e configure `SISTER_IDENTITY_PORTS` somente com as portas locais
confiáveis. O parâmetro `sister_url` define apenas o destino de retorno; ele não
autoriza nem seleciona o servidor usado para validar a identidade.

Implantações que ainda não utilizam a identidade federada podem continuar com a
autenticação local existente.

## Comparação

Histórico completo de alterações:
`https://github.com/jpereiratrindade/sister-studio/compare/v0.3.0-alpha.9...v0.3.0-alpha.10`
