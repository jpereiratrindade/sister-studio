# Governança de dados pessoais e LGPD

## Sugestão local de falantes na transcrição

O operador solicitou nesta sessão a comparação de falantes com vozes cadastradas,
associada ao texto e ao tempo, incluindo entrada MP4. Essa finalidade acrescenta
identificação vocal tentativa à avaliação anterior de qualidade. Os perfis devem
ser selecionados explicitamente em cada solicitação; não há busca em catálogo
global nem autorização para compartilhamento externo. O responsável pela decisão
local é o operador solicitante. O controlador deve estabelecer a base legal
aplicável, especialmente para dados biométricos e vozes de terceiros, antes do uso.

Texto, tempos, nomes, UUIDs dos perfis, similaridades e correções humanas são
conteúdo e derivados vocais restritos, potencialmente dados biométricos sensíveis
pela finalidade de identificação. O contrato `contracts/voice_speakers_v1.json`
delimita campos, limites e inferência experimental. A sugestão não confirma
identidade; os limiares não são calibrados para PT-BR. Intervalos com várias vozes
podem ser atribuídos incorretamente; não se promete separação de fala simultânea.
Referência indisponível causa abstenção. A identidade pode ser conferida ou
corrigida no navegador sem sobrescrever a sugestão original.

A autorização por proprietário e a seleção explícita precedem a leitura das
referências. O C++20 coordena ASR e comparação; somente a inferência neural fica
no worker local via socket Unix. O ASR não recebe nomes nem texto de referência.
MP4 usa apenas a primeira faixa de áudio; imagem não é analisada. Uploads e WAVs
normalizados são temporários e eliminados ao concluir ou falhar. Embeddings ficam
em memória e em pipes privados, sem persistência ou exportação. O diretório
temporário C++ é 0700 e contém somente pedido técnico com caminhos e intervalos;
é removido ao encerrar. Interrupção abrupta pode deixar uploads e pedidos técnicos
privados sob `var/`, sujeitos à eliminação pelo operador; não há relatórios ou
embeddings gravados por esse fluxo. Não há novo registro no banco.

Resultados e revisões ficam na memória da página até nova transcrição,
recarregamento ou saída. O titular pode consultar, ouvir, corrigir e exportar
JSON/SRT/TXT explicitamente; cópias exportadas seguem a responsabilidade do
destino. A exclusão dos perfis segue o mecanismo existente. Limites de arquivo,
duração e quantidade de referências restringem o trabalho; caminhos são
confinados ao proprietário, e logs não recebem texto, vetores ou nomes.
Nenhum conteúdo é enviado ao SisTer ou a provedores; somente pesos públicos
podem ser baixados. A fronteira de segurança da LAN permanece aplicável.

A revisão solicitada pelo operador acrescenta motivos de abstenção, similaridade
por referência selecionada e comparação entre essas referências. São os mesmos
derivados vocais restritos, com finalidade de explicar ambiguidades e conferir
as amostras, sem transformar similaridade em confirmação de identidade. Não se
reduzem os limiares para forçar atribuições. Esses campos seguem a retenção em
memória e a exportação explícita do resultado, sem caminhos ou embeddings.

O navegador pode reabrir JSON/SRT selecionado explicitamente e anexar o áudio
original apenas para escuta. Esses arquivos não são enviados ao servidor nem
usados em nova inferência. Rótulos de SRT têm origem não verificada e não se
tornam reconhecimento automático ou aprovação humana. Busca, filtros, contagens
e blocos são apresentação local; não inferem turnos de fala nem alteram a
evidência original. A exportação de revisão TXT inclui tempos e rótulos. O
contrato versionado acima registra esses novos campos e formatos. O responsável
pela decisão continua sendo o operador que pediu essa revisão nesta sessão.

Por solicitação explícita do mesmo operador, os perfis passam a ter nome editável,
nome do falante declarado e observações opcionais já na clonagem. O contrato
`contracts/voice_profile_v1.json` delimita leitura e edição por proprietário.
Nomes e observações vinculados à voz são pessoais/restritos, ficam na linha
existente do perfil no PostgreSQL e são eliminados com o perfil. A finalidade é
organizar referências e corrigir seus rótulos, não confirmar identidade.
Vários perfis com o mesmo nome de falante informado pelo operador são referências
da mesma pessoa para a comparação; não se infere isso só por similaridade.
Migrações passam a ser registradas para que renomeações legadas não sobrescrevam
edições futuras. Não há novo acesso externo ou logs de nomes/observações.

O operador também pediu separação por Voz 1, Voz 2 etc. Essa etapa agrupa
características vocais temporárias em C++20, sem exigir uma pessoa cadastrada.
É uma estimativa não calibrada, sujeita a misturar ou dividir falantes e incapaz
de separar sobreposição. Números só têm significado dentro da gravação. Grupos,
nomes humanos e vínculos por trecho seguem a mesma classificação e retenção
em memória/exportação explícita do relatório; vetores e centróides não são
persistidos ou exportados. Nomear um grupo não altera evidência automática e
preserva correções individuais. Direitos de acesso, correção e eliminação e a
base aplicável a vozes de terceiros continuam sob as responsabilidades já
definidas; a decisão local é do operador solicitante nesta sessão.

Este documento estabelece requisitos de engenharia para o tratamento de dados
pessoais no Sister-Studio e em integrações com o SisTer. Ele não substitui
avaliação jurídica da implantação concreta.

Referências normativas:

- [Lei nº 13.709/2018 — Lei Geral de Proteção de Dados
  Pessoais](https://www.planalto.gov.br/ccivil_03/_ato2015-2018/2018/lei/l13709compilado.htm);
- [orientações da Autoridade Nacional de Proteção de
  Dados](https://www.gov.br/anpd/pt-br/centrais-de-conteudo/materiais-educativos-e-publicacoes);
- políticas institucionais aplicáveis ao controlador da implantação.

## Princípios obrigatórios

Toda operação deve demonstrar:

1. **finalidade** legítima, específica, explícita e informada;
2. **adequação** entre dado, contexto e finalidade;
3. **necessidade**, limitando campos e retenção ao mínimo;
4. **livre acesso, qualidade e transparência** para o titular;
5. **segurança e prevenção** desde o desenho;
6. **não discriminação**;
7. **responsabilização e prestação de contas**, com evidências auditáveis.

Nenhuma integração pode usar consentimento como justificativa genérica. A base
legal e a finalidade devem ser definidas por operação e aprovadas pelo
controlador antes do tratamento.

## Papéis

Os papéis não são fixados pelo software. Para cada implantação e finalidade,
um registro deve identificar:

- controlador;
- eventual controlador conjunto;
- operador e suboperadores;
- encarregado ou canal aplicável;
- instruções documentadas;
- responsabilidades por direitos do titular, incidentes e retenção.

Se SisTer e Sister-Studio tomarem decisões próprias sobre finalidades ou
elementos essenciais, a relação não deve ser descrita automaticamente como
controlador–operador.

## Inventário e classificação

| Classe | Exemplos | Classificação conservadora | Compartilhamento padrão |
|---|---|---|---|
| Identidade | nome, e-mail, papel, `user_id` | pessoal | negado |
| Autenticação | cookie, token, hash, sessão | segredo/pessoal | sempre negado |
| Voz | amostra, gravação, perfil clonado | pessoal de alto risco; potencialmente biométrico/sensível | sempre negado |
| Avaliação vocal | embeddings, transcrição de avaliação e métricas associadas | derivados de voz, pessoais/restritos | sempre negado |
| Conteúdo | roteiro, legenda, texto narrado | pode conter dados pessoais ou sensíveis | negado |
| Mídia | WAV, OGG, MIDI, imagens, SRT, MP4 | pode conter dados pessoais e direitos de terceiros | negado |
| Operação | estado agregado de módulo, formatos | técnico não pessoal quando sanitizado | permitido |
| Auditoria | ator, IP, evento, alvo, horário | pessoal/restrito | negado, salvo obrigação documentada |

A classificação real depende do conteúdo e da finalidade. Voz vinculada a uma
pessoa deve receber proteção reforçada; se usada para identificação, considere
explicitamente o regime aplicável a dado biométrico.

## Privacy by default na API SisTer

A integração começa em **negação por padrão**.

Podem ser oferecidos sem conteúdo pessoal:

- identificador e versão do sistema;
- capacidades, módulos e formatos;
- disponibilidade sanitizada;
- estados de trabalhos por identificadores opacos;
- metadados técnicos mínimos de artefatos autorizados.

Não podem ser oferecidos por padrão:

- nome, e-mail, papel ou identificador interno de usuário;
- cookies, tokens, hashes ou detalhes de sessão;
- amostras ou perfis vocais;
- textos, prompts, legendas ou arquivos de mídia;
- caminhos locais, logs, IPs ou trilhas completas de auditoria;
- listagem global de usuários ou arquivos.

Qualquer exceção exige finalidade, base autorizativa, escopo, prazo de retenção,
registro de auditoria, análise de risco e autorização explícita do controlador.

## Registro da identidade federada

Para evitar nova coleta de senha ao abrir o Studio pelo SisTer, a implantação
de desenvolvimento trata os seguintes atributos:

| Atributo | Finalidade | Persistência no Studio |
|---|---|---|
| UUID SisTer | autenticação, autoria e segregação de arquivos | enquanto a conta técnica estiver ativa |
| Papel | autorização administrativa | sincronizado a cada acesso |
| Nome | identificação visual da sessão | não persistido pela federação |
| Cookie `sister_session` | prova de sessão consultada em `/api/me` | não persistido nem registrado |

O cadastro técnico usa nome genérico, e-mail sintético e senha aleatória
irrecuperável. A finalidade limita-se ao acesso solicitado e à manutenção de
propriedade dos artefatos. Uso externo ou mudança de finalidade exige
ratificação do controlador, definição da base legal e atualização deste
registro.

## Identificadores e arquivos

- use identificadores opacos específicos da integração;
- não exponha `user_id` interno nem caminhos do sistema;
- referências não concedem acesso por si mesmas;
- acesso a artefatos exige autorização explícita, escopo mínimo e expiração;
- URLs assinadas ou tokens de download devem ser curtos, de uso limitado e
  nunca registrados em texto claro;
- respostas a recursos de outro titular não revelam sua existência.

## Direitos do titular

A implantação deve manter um processo verificável para:

- confirmação e acesso;
- correção;
- anonimização, bloqueio ou eliminação quando aplicável;
- portabilidade nos termos regulatórios;
- informação sobre compartilhamentos;
- oposição e revogação quando aplicáveis.

Pedidos devem alcançar cópias mantidas pelo SisTer e pelo Sister-Studio conforme
os papéis e responsabilidades registrados.

## Retenção e eliminação

A avaliação solicitada pelo proprietário compara sua referência e sua locução
local para verificar semelhança, integridade do sinal e correspondência com o
roteiro. O contrato `contracts/voice_quality_v1.json` separa essas dimensões e não
produz uma probabilidade de identidade nem uma nota geral de qualidade. Embeddings
e transcrições auxiliares são temporários, acessíveis somente ao adapter e ao
controle C++20, e eliminados ao concluir a requisição. O relatório, incluindo roteiro e transcrição reconhecida para conferência, não é
persistido pelo endpoint; o titular pode exportá-lo localmente em JSON. Benchmarks locais explicitamente solicitados ficam em `var/benchmarks/`
até sua exclusão pelo proprietário; não contêm embeddings e podem ser removidos
sem afetar o perfil vocal. Downloads obtêm somente pesos públicos: voz, texto e
relatórios nunca são enviados aos provedores. Autorização e segregação seguem o
mesmo proprietário da locução; respostas não expõem caminhos ou vetores vocais.
A inclusão decorre da solicitação local do titular para testar e comparar seus
motores nesta sessão; qualquer uso externo permanece sujeito às aprovações de integração.

O acompanhamento local do Qwen3-TTS usa identificadores opacos por proprietário,
estado, horário, PID técnico e contagem de tokens e trechos em `var/run/voice_jobs/`.
A finalidade é recuperar a execução após recarregar a página e permitir sua
interrupção. Esse controle não guarda texto nem referência vocal e não compartilha
dados externamente. O resultado contém apenas os metadados e as URLs locais já
retornados pela geração. Estados terminados são eliminados após 24 horas na
próxima consulta do proprietário; o áudio segue a retenção já definida para mídia.
As rotas exigem a mesma identidade local e segregação dos demais arquivos.

Cada classe deve ter prazo e evento de término documentados. Expiração de sessão,
exclusão de perfil, encerramento da conta e término da finalidade devem disparar
revisão de retenção. Backups e auditoria podem exigir tratamento separado, com
acesso restrito e prazo próprio.

No workspace local do Studio, a referência WAV normalizada usada para clonagem
permanece enquanto existir o perfil vocal correspondente. Sua finalidade é gerar
artefatos locais equivalentes em motores diferentes e permitir comparação de
qualidade sem novo envio da voz. A exclusão do perfil remove a referência e os
artefatos derivados; nenhum deles é compartilhado externamente por padrão.

## Segurança e incidentes

- criptografia em trânsito;
- no modo sem autenticação, publicação restrita a uma LAN confiável e nunca à internet;
- firewall ou segmentação de rede como fronteira de acesso da implantação;
- confinamento de caminhos ao workspace local e menor privilégio do processo;
- rotação de credenciais e segredos fora do repositório;
- logs minimizados e sem conteúdo de voz ou tokens;
- registro de acesso e compartilhamento suficiente para prestação de contas;
- procedimento de resposta, avaliação e comunicação de incidentes conforme os
  papéis e requisitos aplicáveis.

## Aprovação de mudanças

Uma mudança que acrescente campo, evento, exportação ou consumidor deve atualizar:

1. inventário e classificação;
2. finalidade e base autorizativa;
3. contrato da API;
4. retenção;
5. ameaças e controles;
6. mecanismo de exercício de direitos;
7. registro de decisão e responsável aprovador.

Sem essas informações, a mudança de integração não pode ser publicada.

## Montagem local de podcasts

A montagem solicitada pelo operador nesta sessão trata cópias de contribuições
sonoras, rótulos opcionais de participante e bloco, cortes, receitas e relatórios
para organizar um episódio local. São mídia/conteúdo e derivados restritos do
inventário acima; nomes de participantes podem ser pessoais. Não há envio ao
SisTer nem a provedores externos. A finalidade e autorização locais limitam-se
à montagem pedida; o controlador deve definir a base aplicável a contribuições
de terceiros antes de importá-las. Não há inferência de identidade vocal.

O contrato `contracts/podcast_v1.json` delimita os campos e as operações. O módulo
C++20 de áudio grava em `var/audio/podcasts/`, sob proprietário técnico e hash de
sessão. Cookies aleatórios são HttpOnly/SameSite=Strict, sem valor bruto persistido
em disco ou URLs. A sessão segrega montagens entre navegadores, sem identificar
uma pessoa ou transformar o modo LAN em autenticação. Abas do mesmo navegador
compartilham biblioteca; cada aba recupera seu acompanhamento por sessionStorage.
Importar uma locução do módulo Voz cria cópia explícita de um resultado concluído
do workspace técnico compartilhado, por HTTPS loopback com CA validada. A origem
é preservada. Nenhum caminho local é retornado pela API.

Contribuições, receitas e resultados expiram após 30 dias de inatividade da
sessão; a eliminação ocorre na próxima inicialização do módulo de áudio. Antes
disso, o operador pode baixar áudio/receita/relatório, excluir montagens terminadas
e depois suas contribuições sem uso. Temporários e resultados parciais são
eliminados na conclusão, interrupção ou falha. Um reinício marca trabalhos em
execução como falhos e remove suas sobras. Cópias exportadas pelo operador passam
a depender do destino escolhido. Importações desta sessão têm limites de 40
arquivos/500 MB e 50 MB por contribuição.

O módulo áudio continua publicado em HTTP na LAN confiável existente; esse cookie
não usa Secure e não oferece proteção contra interceptação na rede. Cookies
não separam portas do mesmo host. Essa implantação usa a fronteira LAN definida
em ENGINEERING.md; exposição externa exige HTTPS, autenticação e nova revisão.
Os controles incluem validação de conteúdo, identificadores opacos, autorização
por sessão em todas as mídias, recusa de mutações de outra origem, limites de
trabalho e subprocessos canceláveis sem shell. O responsável pela decisão local
é o operador que solicitou a montagem; nenhuma autorização para tratamento ou
compartilhamento externo foi concedida.

## Evidências locais da execução vocal

A investigação solicitada pelo operador nesta sessão autoriza o registro local
das condições efetivas das novas locuções Qwen. O relatório vinculado ao WAV
contém segmentos do roteiro, transcrições de referência solicitada e efetiva,
hashes SHA-256 e durações das referências, revisão do modelo, parâmetros e
versões técnicas. Conteúdo, transcrições e hashes vinculados à voz são derivados
restritos; hashes não tornam esses dados anônimos. A finalidade é diagnosticar
substituições, omissões e pronúncia, sem reconhecimento de identidade.

O contrato `contracts/voice_execution_v1.json` limita essa operação. Não há envio
ao SisTer ou a provedores; o responsável pela decisão local é o operador que
solicitou a investigação. O controlador deve definir a base legal aplicável a
vozes de terceiros antes de utilizá-las. Não há nova autorização externa.

O C++20 compõe o relatório em `var/pocket-tts/outputs/<owner>/`, no mesmo ciclo
de retenção do áudio. A exclusão da locução elimina o relatório; o titular pode
acessá-lo e exportá-lo explicitamente pelo mesmo controle de proprietário.
Arquivos legados não recebem evidências inventadas. O relatório não inclui
caminhos locais, áudio, embeddings, tokens de sessão nem credenciais. O estado
operacional de 24 horas guarda somente a URL do relatório, sem copiar seu conteúdo.
Logs não recebem o roteiro ou transcrições. Os arquivos têm permissão 0600;
identificadores validados, recusa de sobrescrita e de temporários preexistentes
reduzem exposição por caminhos e colisões. A fronteira LAN atual continua
aplicável. Exportações locais ficam sob responsabilidade de seu destino.

## Fidelidade do áudio produzido

Por solicitação do operador nesta sessão, novas locuções Qwen com relatório de
execução passam por transcrição local independente do WAV produzido. O operador
também pode analisar uma locução existente que possua seus segmentos registrados.
A finalidade é confrontar roteiro e fala reconhecida, localizar divergências
tentativas e permitir escuta/revisão humana. O contrato é
`contracts/voice_fidelity_v1.json`; o responsável pela decisão local é o operador
solicitante. A base legal aplicável a vozes de terceiros cabe ao controlador.

O relatório de resultado, separado do registro de execução, persiste texto
esperado/reconhecido, intervalos estimados, alinhamento, WER/CER, modelo/revisão
ASR, hashes dos artefatos e observações humanas opcionais. São conteúdo e
derivados vocais restritos. Não há embeddings nem diagnóstico de identidade.
A declaração anterior de transcrições temporárias continua aplicável ao endpoint
opcional de comparação; esta operação explicitamente solicitada tem retenção
vinculada à mídia para permitir revisão posterior.

Dados ficam em `var/pocket-tts/outputs/<owner>/`, com relatório 0600, downloads
por proprietário e eliminação ao excluir a locução. Revisões humanas não
sobrescrevem a evidência ASR. As cópias temporárias dos segmentos ficam em
diretório privado 0700, são removidas ao terminar/falhar e, após interrupção
abrupta, na próxima análise ou exclusão da mesma locução. O WAV original e o
relatório de execução são preservados. O controle por arquivo impede análises
concorrentes e recusa revisão/exclusão durante uma análise ativa.

ASR recebe somente cópia do áudio, idioma e pedido de tempos; não recebe roteiro
ou nomes como sugestão. Comunicação com o worker usa socket Unix local, sem
proxy ou shell. Respostas/relatórios não incluem caminhos internos; logs de
subprocessos não registram conteúdo. Nenhuma voz, roteiro ou relatório é enviado
a provedores ou SisTer. Somente pesos públicos podem ser baixados. O titular
pode acessar/exportar o relatório, registrar sua observação e eliminar o conjunto.
As mesmas restrições da implantação LAN e das exportações locais se aplicam.

## Conferência explícita da referência e aprovação da fala

O operador solicitou nesta sessão a adoção de texto completo no Qwen, referência
conferida e aprovação separada da geração. O contrato
`contracts/voice_reference_v1.json` acrescenta consulta privada da transcrição,
duração e hash do áudio original ao proprietário do perfil. O C++20 confere o
snapshot e a declaração humana antes da síntese. A transcrição corrigida no
painel e a confirmação são registradas no relatório de execução existente,
com a mesma finalidade diagnóstica, retenção e exclusão da locução. A consulta
não cria nova cópia persistente nem sobrescreve a transcrição do perfil.
A declaração é autorrelatada; não certifica correspondência fonética objetiva.

A geração usa o áudio original completo. Novos uploads não criam recortes ASR;
transcrições manuais são preservadas. Cópias históricas continuam locais no
ciclo do perfil. Não há novo consumidor externo nem alteração de identidade LAN.

A aprovação manual registra somente estado e horário no relatório de fidelidade
já privado, após revisões auditivas favoráveis de todos os trechos e ação
explícita. Editar uma revisão invalida a aprovação anterior. A identidade continua
a do workspace técnico local, sem atribuir identidade pessoal ao revisor.
Métricas ASR e artefatos de execução não são alterados pela aprovação. O titular
pode consultar, exportar e excluir os mesmos relatórios pelos controles existentes.

## Acompanhamento e cancelamento de transcrição local

Por solicitação do operador nesta sessão, o controle C++20 registra trabalhos de
transcrição por proprietário e UUID em `var/run/transcription_jobs/`, em diretórios
privados. Guarda estado, horário, PID técnico, etapa e contadores sem conteúdo nos
logs. O relatório concluído (texto, tempos e evidência vocal já autorizada) fica
nesse diretório por até 24 horas, com eliminação na próxima consulta após esse
prazo, para recuperação após reconexão. Não guarda áudio nem embeddings. Uploads
continuam temporários. Cancelamento cooperativo verifica cada passo de decodificação
e cada janela vocal; downloads/carregamento podem atrasar a interrupção. Cancelar
não publica resultado parcial e prevalece sobre conclusão concorrente. As rotas
são segregadas por proprietário, sem compartilhamento externo ou novas portas.
O operador pode cancelar e exportar; exclusão antecipada pode ser feita removendo
o diretório local do trabalho. Aplicam-se a classificação restrita e as
responsabilidades sobre vozes de terceiros já definidas neste documento.
