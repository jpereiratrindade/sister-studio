# Governança de engenharia

## Limite do produto

Sister-Studio é o proprietário do shell web, contratos, portas e ciclo de vida.
Audio e Voice são módulos internos, não produtos concorrentes.

## Política de runtimes

C++20 é o runtime principal. Regras de domínio, integração, monitoramento e
orquestração novas devem ser implementadas nele. Python é permitido somente na
fronteira de inferência Pocket-TTS enquanto não existir um runtime C++ validado
com paridade de qualidade e desempenho.

## Dados e segurança

- Toda integração que trate ou compartilhe dados deve seguir
  `DATA_PROTECTION.md`.
- Código e configuração declarativa ficam versionados.
- Perfis vocais, saídas, certificados, ambientes virtuais e PIDs ficam em `var`.
- PostgreSQL usa volume persistente e porta host registrada.
- Credenciais locais podem vir de ambiente; segredos reais nunca são commitados.
- Amostras são validadas por conteúdo e normalizadas antes da inferência.
- APIs externas seguem negação por padrão, minimização e contratos versionados.
- Dados pessoais, voz, conteúdo e mídia não são compartilhados com o SisTer sem
  finalidade, base autorizativa, escopo e retenção aprovados.

## Operação

`scripts/run_all.sh` é a entrada canônica do produto Sister-Studio para LAN. Ele
falha cedo, testa antes de publicar o estado "pronto" e pode ser executado
novamente. `stop_all.sh` encerra somente processos pertencentes ao workspace; o
banco persistente permanece.

O runtime padrão não inicia gateway, não consulta o SisTer e não autentica
usuários. Os três módulos usam um identificador técnico local fixo e são
publicados diretamente na rede local. Essa implantação não pode ser exposta à
internet sem uma nova fronteira de autenticação e autorização.

## Migração

As origens em `dev/cpp/sister_audio` e `dev/python/pocket-tts-web` permanecem
intactas até a homologação. Não desenvolver simultaneamente nas duas bases.
Mudanças novas passam a ser feitas neste monorepo.

## Montagem de podcast

`apps/audio` implementa receita, biblioteca por sessão, fila, acompanhamento e
harmonização de contribuições em C++20. FFmpeg/ffprobe são subprocessos com
argumentos controlados; não se acrescenta runtime Python de orquestração. O
contrato é `contracts/podcast_v1.json`. A porta registrada do áudio é mantida,
com interface em `/podcast.html`. Dados e temporários ficam em `var/audio/podcasts/`.
A biblioteca Voz é consultada somente por HTTPS loopback e a cópia de locução
exige ação explícita na montagem. A geração vocal tem prioridade sobre o render
do podcast. Alterações nesta funcionalidade não exigem reiniciar a inferência.
A cookie de sessão é uma segregação de trabalhos na LAN atual; não é login.
