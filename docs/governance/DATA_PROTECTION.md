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


## Lista de transcrições salvas

Por solicitação do operador nesta sessão, resultados concluídos da transcrição
local passam a ser mantidos até exclusão explícita pelo proprietário, substituindo
o prazo anterior de 24 horas somente para esses resultados. A finalidade é listar
e reabrir texto, tempos e evidências vocais sem repetir a inferência após sair da
página. O responsável pela decisão local é o operador solicitante; a definição da
base legal aplicável a vozes de terceiros continua a cargo do controlador.

O contrato `contracts/transcription_jobs_v1.json` acrescenta listagem de resumos
por data, UUID e estado, sem conteúdo textual, e exclusão de trabalhos terminados.
C++20 controla listagem, retenção e exclusão no mesmo diretório privado sob `var/`.
Estados falhos/cancelados continuam expirando após 24 horas. A leitura do resultado
mantém escopo por proprietário, sem caminhos internos, áudio ou embeddings. Não há
novo consumidor externo. Revisões humanas na página continuam exigindo exportação
explícita; não sobrescrevem o relatório salvo. A lista permite abrir/exportar e
excluir resultados; trabalhos em execução devem ser cancelados antes de excluir.
A fronteira LAN e a classificação restrita existentes permanecem aplicáveis.


## Autoria manual por trecho e recuperação de tempos

A correção do fluxo solicitada pelo operador nesta sessão acrescenta nome livre
do autor em cada trecho, sem exigir perfil vocal cadastrado. Trata-se de revisão
humana na página, não inferência de identidade: a sugestão original é preservada.
Os nomes seguem a classificação pessoal/restrita, permanecem na memória da página
e são guardados somente por exportação explícita JSON/SRT/TXT; reabrir o resultado
original salvo não recupera revisões não exportadas. O contrato
`contracts/voice_speakers_v1.json` registra o comportamento. Não há novo consumidor,
log de nomes ou compartilhamento. O responsável local é o operador solicitante;
a base aplicável a terceiros continua sob responsabilidade do controlador.

A importação SRT preserva texto de intervalos invertidos ou sem duração com tempos
nulos, sem inventar posições de escuta, e ignora legendas vazias. Resultados salvos
sem análise vocal podem ser apresentados para revisão manual usando seu SRT, sem
criar agrupamentos ou identidades automáticas. A separação anônima vem marcada na
interface de nova transcrição, com limites experimentais explícitos; não afirma
que a contagem estimada corresponde a todas as pessoas presentes.


O mesmo operador informou seis pessoas no áudio e solicitou refazer a análise.
A quantidade esperada pode ser declarada explicitamente por solicitação (1 a 12)
para orientar agrupamento global de embeddings em C++20. O relatório registra
`expected_speakers`, `count_source=operator` e o método; essa contagem não é
apresentada como detecção automática nem confirmação de identidades. Evidência
insuficiente ou idêntica pode produzir menos grupos. A quantidade é metadado
restrito vinculado ao relatório, com a mesma retenção/exclusão. Vetores continuam
temporários, sem exportação, persistência ou compartilhamento. O modo automático
sem quantidade declarada permanece disponível. Nomes continuam sendo revisão
humana explícita, independente dos agrupamentos e da contagem informada.


## Escuta vinculada à transcrição salva

Por solicitação explícita do operador nesta sessão, ouvir vários trechos e então
atribuir autor passa a funcionar diretamente ao reabrir a transcrição. Trabalhos
acompanhados retêm uma cópia WAV normalizada para escuta no diretório privado do
trabalho sob `var/run/transcription_jobs/<owner>/<uuid>/audio.wav`, com permissão
0600. Isso substitui a eliminação de todo áudio para esses trabalhos concluídos;
o upload original e os temporários de inferência continuam sendo eliminados.
A finalidade é revisar por escuta os grupos/trechos da transcrição já solicitada.
O responsável local é o operador solicitante; a base aplicável a vozes de terceiros
permanece sob responsabilidade do controlador.

C++20 confina a origem ao diretório vocal do proprietário, aceita WAV normalizado,
limita tamanho, copia em diretório privado e controla retenção/exclusão. A cópia
fica até exclusão manual do trabalho, junto ao relatório; falha ou cancelamento
remove o áudio retido. A rota privada de escuta exige o mesmo proprietário,
retorna 404 para ausência/outro proprietário e usa Cache-Control private/no-store.
Não há caminhos internos nas respostas, nova porta, embeddings persistidos ou
compartilhamento externo. Aplicam-se a classificação restrita da voz e a fronteira
LAN existente. O contrato `contracts/transcription_jobs_v1.json` registra a rota.
JSON exportado pode incluir somente UUID local do trabalho para reabrir esse
áudio autorizado; não incorpora mídia e não concede acesso a outro proprietário.
A importação de arquivos continua sem upload de conteúdo. Trabalhos antigos sem
áudio permitem selecionar o original uma vez no navegador. A reunião indicada
explicitamente pelo operador pode ter sua cópia de escuta vinculada ao resultado
já existente, sem repetir inferência nem alterar a evidência vocal.


## Correção de autoria dentro de um trecho misto

O operador informou explicitamente que, no trecho contendo a pergunta sobre a
Embrapa, Marcos Borba fala até a interrogação e Carla continua em seguida. Essa
revisão humana autoriza registrar as duas partes textuais, separadas da sugestão
vocal original. O navegador permite declarar o ponto textual da troca e os nomes,
sem atribuir um tempo acústico que não foi conferido. Texto e intervalo ASR são
preservados; as partes precisam concatenar exatamente o texto original.

`human_review.parts` segue a classificação pessoal/restrita dos nomes e a mesma
retenção em memória/exportação explícita da revisão. JSON preserva partes, SRT/TXT
indicam os dois autores dentro do intervalo original; nomear um grupo preserva
essa correção individual. Não há nova inferência, compartilhamento, consumidor,
embedding ou modificação da identidade automática. O responsável local é o
operador que declarou a correção; base aplicável a terceiros permanece sob
responsabilidade do controlador. A revisão solicitada pode ser preparada como
artefato privado sob `var/recovery/` para importação explícita pelo operador,
incluindo sua marcação já declarada de Carla no primeiro grupo. Esse artefato
permanece até exclusão manual e pode ser consultado, exportado ou eliminado.


## Diarização acústica nativa e revisão por grupos

O operador solicitou nesta sessão separar falantes de forma consistente antes de
nomear Voz 1, Voz 2 etc., revisando grupos e somente as exceções. A implementação
C++20 passa a detectar turnos acústicos com sherpa-onnx 2.0.3, segmentação
pyannote/segmentation-3.0 e embeddings WeSpeaker VoxCeleb ResNet34. Runtime e pesos
públicos são instalados sob `var/tools/diarization/` e `var/models/diarization/`
por `scripts/setup_diarization.sh`, com versões e SHA-256 fixados. Download recebe
somente pesos/código públicos; áudio, texto, nomes e vetores não são enviados.
O responsável local é o operador solicitante, permanecendo com o controlador a
base aplicável a vozes de terceiros. Não há autenticação, porta ou consumidor novo.

Processo C++ local usa WAV temporário privado 16 kHz e mantém embeddings somente
em memória do runtime. O alinhamento C++ usa tempos ASR existentes, separa janelas
em mudanças de falante e se abstém em sobreposição, cobertura insuficiente,
tempo ausente, turno curto ou consistência não positiva. Silhueta positiva é
indicador geométrico de agrupamento, não probabilidade de identidade nem limiar
calibrado para PT-BR. Amostras representativas são selecionadas entre segmentos
consistentes, em pontos distintos da gravação. Nomeação em lote exclui exceções
e preserva revisões individuais. Ausência do runtime falha explicitamente, sem
retornar ao agrupamento legado como se tivesse a mesma qualidade.

Tempos de turnos, índices locais, escores de silhueta, motivos de exceção e índices
de amostras são derivados vocais restritos, incorporados ao relatório existente
com mesma retenção até exclusão manual. Um cache local opcional de turnos por
versão/quantidade esperada pode ficar no diretório privado do trabalho de origem;
contém somente esses derivados, nunca vetores, e é eliminado com o trabalho.
Cópias de diagnóstico desta investigação podem ficar em `var/recovery/` até
exclusão manual pelo operador. Temporários são removidos ao concluir/falhar;
interrupção abrupta pode exigir limpeza local sob `var/`, como já documentado.

Reanálise exige proprietário, trabalho concluído, áudio retido e tempos por
palavra. C++ verifica escopo antes de ler os artefatos; uma nova entrada registra
`source_job_id` e `transcription_reused`, com relatório e cópia de áudio próprios.
Texto ASR não é refeito nem recebe nomes como sugestão. O relatório de origem e
suas revisões permanecem independentes; nomes não são transferidos automaticamente
entre numerações novas. A interface mantém a revisão aberta enquanto reanalisa.
Cancelamento do processo de inferência nativa verifica sinal local entre blocos,
sem encerrar o worker de voz; cancelamento prevalece sobre publicação do resultado.
Consulta, escuta, exportação JSON/SRT/TXT, correção humana e exclusão seguem o
mesmo proprietário. As rotas e campos são registrados nos contratos versionados
de falantes e trabalhos, sem exposição de caminhos internos.

## Referências confirmadas e revisão persistente da reunião

O operador solicitou solução autônoma no produto e escolheu modelos livres locais,
sem serviço pago ou cadastro obrigatório. O fluxo acrescenta intervalos de áudio
confirmados explicitamente por pessoa, exclusivamente na gravação já autorizada.
Não usa o PDF ou nomes de participantes como confirmação acústica, não cria perfil
clonado, não consulta catálogo global e não envia conteúdo externamente. O operador
solicitante é o responsável pela decisão local; cabe ao controlador definir a base
aplicável às vozes de terceiros. Nomes, intervalos, sugestões e revisões são dados
pessoais/derivados vocais restritos, potencialmente biométricos pela finalidade.

C++20 salva `review.json` separado do `result.json` original, em diretório privado
existente do trabalho. Contém somente revisões humanas, nomes de grupos, versão
para concorrência e até 60 referências confirmadas de 2 a 30 segundos para até
12 pessoas. A validação impede alteração do texto ASR por partes humanas e exige
que intervalos caibam na gravação. Escrita privada e bloqueio por proprietário
impedem sobrescrita concorrente silenciosa; versão antiga retorna conflito.
O resultado reaberto combina revisão e evidência sem alterar o original.

Inferência de referências usa CAM++ VoxCeleb via sherpa-onnx C++ local; pesos
públicos têm SHA-256 fixado no instalador. Vetores trafegam somente em memória e
pipe privado, sem arquivo, exportação ou log. WAV 16 kHz temporário e pedido com
intervalos ficam em diretório 0700 sob `var/`, removido ao concluir/falhar. Morte
abrupta pode deixar esses temporários privados, sujeitos à limpeza pelo operador.
A diarização de novos trabalhos também usa CAM++, com cache separado daquele do
modelo anterior. Limiares experimentais são registrados; similaridade não é
probabilidade nem identificação confirmada.

Comparação requer duas amostras independentes por pessoa e concorrentes distintos;
referências incompatíveis/confundíveis e áudio insuficiente causam abstenção.
Sobreposição não é separada em faixas. Nova análise conserva evidência original e
revisões individuais. Conflitos com nomes aplicados anteriormente a grupos são
expostos para conferência. Alterar referências invalida sugestões anteriores até
recalcular. Confirmar sugestões em lote é ação humana explícita que pode substituir
nomeações de grupo e preserva correções individuais.

Os contratos `transcription_jobs_v1.json` e `voice_speakers_v1.json` registram rotas,
campos e limites. Salvamento e leitura exigem o mesmo proprietário técnico; nenhum
caminho interno ou vetor é retornado. Revisão/referências persistem até exclusão
do trabalho, junto ao áudio retido; a exclusão elimina o conjunto. O operador pode
consultar, escutar, corrigir/remover amostras, salvar, exportar e excluir. Exportações
ficam sob responsabilidade do destino. Não há porta, autenticação ou consumidor
externo novo; aplica-se a fronteira LAN já documentada.

## Separação neural automática sem referências obrigatórias

O operador reiterou que Studio deve separar todas as vozes antes da atribuição de
nomes, sem transferir o trabalho para seleção manual de referências. Novas análises
passam a usar Nemotron 3 Diarization Q8_0, revisão pública
`52a432672732425e4c19765b9fec9b5810e6f4ba`, via ABI C do runtime C++ NeMo-Speech.cpp
0.3.0. A licença declarada dos pesos é OpenMDW-1.1, e a do runtime é Apache-2.0.
Downloads públicos não exigem cadastro nem envio de áudio. O instalador
`scripts/setup_neural_diarization.sh` fixa SHA-256, usa somente subprocesso local
CPU e mantém pesos/runtime sob `var/`. Não há nova porta, serviço ou consumidor.

Responsável local é o operador solicitante; base aplicável a vozes de terceiros
permanece sob responsabilidade do controlador. Mesma finalidade e classificação
restrita/biométrica já documentadas. C++20 normaliza WAV temporário privado,
processa gravação em fluxo contínuo com memória dos canais vocais e alinha turnos
ao ASR existente. Modelo tem capacidade de oito falantes; quantidade esperada não
força a criação de grupos nem recebe nomes, PDF ou referências como pistas.
Comparação com a quantidade informada fica registrada como consistência de contagem,
sem certificar identidades ou qualidade. Referências CAM++ continuam opcionais.

Probabilidades por quadro e memória neural permanecem no processo e são liberadas
ao terminar. Relatório/cache por versão retém somente turnos, índices dos canais,
escore médio de ativação, diferença entre canais e flags de revisão. Ativação não
é silhueta nem probabilidade de identidade. Sobreposição continua marcada para
conferência e não é separada em faixas de áudio. Cancelamento é verificado entre
blocos de 30 segundos de áudio; carga inicial ou bloco em execução pode atrasá-lo.
Falha é explícita, sem retorno silencioso ao agrupamento antigo.

Resultado novo e áudio de escuta seguem retenção até exclusão do trabalho pelo
proprietário; origem e revisão anterior são preservadas. Cache neural fica no mesmo
escopo privado, sem vetores ou probabilidades por quadro. Temporários C++ são
removidos ao concluir/falhar, ressalvada morte abrupta como já documentado.
Artefatos de comparação local desta investigação ficam sob `var/recovery/`, até
exclusão pelo operador. Consulta, exportação, correção e eliminação usam os mesmos
controles por proprietário. Logs não recebem texto ou nomes. Contratos existentes
registram método, capacidade e semântica dos escores. A fronteira LAN permanece.

Ao abrir resultado salvo, C++ pode derivar sugestão nominal por continuidade para
pequenas lacunas do ASR: até seis palavras em três segundos entre duas falas
consistentes já revisadas com mesmo nome e grupo, sem outro canal vocal no intervalo.
Finalidade é explicitar contexto para revisão; não equivale a reconhecimento
acústico. Campo `context_suggestion` identifica origem e exige conferência; tempos,
evidências e revisão humana permanecem intactos. Sugestões são recalculadas após
carregar revisão, sem reescrever resultado/revisão persistidos; edição humana no
navegador as invalida até reabertura. JSON/TXT/SRT podem exportar esses derivados
com rótulo de possibilidade. Mesma classificação restrita, escopo local, controles
de acesso e eliminação do relatório; nenhum novo consumidor ou envio externo.


## Entrada de vídeo na transcrição

Por solicitação do operador nesta sessão, a seção passa a apresentar explicitamente
áudio e vídeo e aceita MP4, MKV, MOV, AVI e WEBM. A finalidade é transcrever
a fala da primeira faixa sonora, preservando seu início na linha de tempo.
Não há análise de imagens ou OCR; vídeos sem áudio são recusados. Aplicam-se
a mesma classificação restrita, autorização por proprietário, retenção e
exclusão da transcrição e de seu WAV de escuta já descritas acima. O vídeo
original permanece temporário e é eliminado ao concluir ou falhar; não é
retido para reprodução. Não há novo consumidor ou compartilhamento externo.
Os contratos de trabalhos e falantes registram formatos e limites existentes.
Responsável pela decisão local é o operador solicitante; a base aplicável a
conteúdo de terceiros continua sob responsabilidade do controlador.

## Edição e pré-escuta local de podcast

Por solicitação do operador, o editor apresenta forma de onda real, zoom, cursor,
divisão não destrutiva, desfazer/refazer e pré-escuta da sequência. A finalidade
continua sendo a montagem local já autorizada. O navegador consulta somente os
originais da sessão pelas rotas privadas existentes e decodifica áudio em memória;
não há nova inferência, consumidor externo, porta ou arquivo persistido. Amostras
decodificadas e até 60 estados de receita são derivados restritos, descartados ao
recarregar/sair; excluir uma contribuição limpa o histórico de edição. O rascunho
corrente mantém a retenção em sessionStorage já existente. A pré-escuta possui
limite de memória e não substitui normalização e medição no motor C++20. A consulta,
correção, exportação e exclusão seguem o mesmo escopo da sessão e o contrato
`podcast_v1.json`. Responsável pela decisão local é o operador solicitante;
conteúdo de terceiros permanece sujeito à base aplicável definida pelo controlador.

## Podcast com vídeo na mesma sequência

O operador solicitou podcast com vídeo nesta sessão. A finalidade acrescenta
montagem audiovisual às contribuições já autorizadas: imagem e voz são cortadas
na mesma sequência, com exportação MP4 explícita. Imagens de pessoas são mídia e
dados pessoais restritos; não há reconhecimento facial, identificação vocal ou
análise semântica das imagens. O controlador deve definir a base aplicável às
imagens e vozes de terceiros. Responsável pela decisão local é o operador
solicitante. O navegador só envia arquivos selecionados explicitamente e pode
reproduzir a primeira faixa de vídeo do original no editor da sessão.

Originais de vídeo com áudio, receitas, metadados mínimos `has_video` e MP4
seguem limites existentes de 50 MB por arquivo, 40 arquivos/500 MB por sessão e
30 minutos/20 trechos por episódio. Mesmo proprietário e cookie de sessão
protegem todas as consultas, downloads, correções e exclusões. Retenção permanece
30 dias sem atividade, com limpeza na próxima inicialização. Exclusão de trabalho
remove também MP4; falha/cancelamento elimina intermediários e saídas parciais.
Não há compartilhamento com SisTer, provedores ou outro serviço HTTP. O adaptador
C++20 de vídeo executa FFmpeg local com argumentos controlados, sem shell, e
mantém arquivos sob a pasta privada do trabalho em `var/`. Exportações explícitas
ficam sob responsabilidade do destino escolhido. `contracts/podcast_v1.json`
registra formato e controles; tratamento permanece restrito à LAN autorizada.

## Episódios persistentes do podcast

O operador solicitou Novo, Abrir, Salvar, Renomear, Duplicar e Excluir episódios,
para manter edições independentes e retomá-las depois. O coordenador C++20 salva
identificador opaco, versão, horários e receita (título, rótulos, referências de
mídia, cortes, volume, transições e formato) em `episodes/<id>.json` na pasta
privada existente da sessão em `var/audio/podcasts/`. São conteúdo e derivados
restritos, com finalidade exclusiva de gerir as produções locais solicitadas.
Não há nova coleta de identidade, inferência, compartilhamento ou consumidor
externo. Responsável pela decisão local é o operador solicitante; a base aplicável
a conteúdo de terceiros permanece sob responsabilidade do controlador.

Cada sessão comporta até 200 episódios; receitas vazias ou com um trecho são
salváveis, enquanto exportação mantém limites de dois a vinte trechos. Biblioteca
de mídia é compartilhada entre episódios da mesma sessão por referência.
Duplicação cria outra edição, sem duplicar mídia. Renomear corrige o título.
PUT e DELETE exigem versão corrente, sob trava do processo e escrita atômica
privada; conflito retorna 409, sem sobrescrever mudanças de outra aba. O navegador
mostra salvamento, falhas e conflitos e conserva rascunho local em sessionStorage.
O operador pode reabrir, corrigir, salvar cópia e excluir a edição explicitamente.

Retenção mantém os 30 dias sem atividade da sessão, com limpeza na próxima
inicialização, incluindo episódios e mídias. Não é arquivo permanente ou login;
perder cookie impede retomar essa biblioteca. Excluir edição não remove mídia
nem exportações independentes; cada uma mantém ação própria de exclusão. Arquivos
referenciados por edição salva não podem ser apagados antes de remover referência
ou edição. Trabalhos novos podem registrar episode_id da mesma sessão para listar
exportações por episódio; trabalhos antigos permanecem disponíveis no histórico
sem vínculo. Exclusão do episódio não altera evidência ou resultados anteriores.
Contrato `podcast_v1.json` delimita campos, rotas, limites e controles.

## Diagnóstico multimídia centralizado

O operador solicitou inventário e validação reais de CPU/GPU e executáveis locais.
MediaCapabilityManager trata caminho técnico do executável/dispositivo, versão,
compilação, capacidades, parâmetros e resultado de amostras sintéticas. Não lê
biblioteca de mídia do usuário para diagnosticar, não identifica pessoas e não
compartilha dados externos. O teste explícito na interface usa as rotas técnicas
registradas no contrato `media_capabilities_v1.json`, na LAN existente; não altera
pacotes, drivers, configuração do kernel ou serviços do SSA-K.

Temporários sintéticos privados ficam em `var/media` e são removidos ao terminar.
Diagnósticos/demonstrações gerados explicitamente pelo operador permanecem ali
até sua exclusão; podem ser baixados por ação explícita. Não há gravação de áudio
pessoal nesses diagnósticos. Relatório de produção adiciona encoder, opções,
dispositivo, versão/build, tentativas e validação à mídia existente; são metadados
restritos quando vinculados à produção e seguem retenção/exclusão do respectivo
artefato. Sidecars `.media.json` do Vídeo acompanham exclusão/retensão da saída.
Decisão local é do operador solicitante; controles de propriedade e minimização
existentes continuam aplicáveis. Não se expõem caminhos de mídia em diagnóstico.


A revisão solicitada pelo operador separa visualização e associação de mídia por
episódio: receita passa a guardar `asset_ids` da mesma sessão, inclusive arquivos
ainda sem trechos. Novo inicia lista vazia; abrir mostra somente associados;
duplicar mantém referências sem duplicar bytes. Registros legados derivam
associações dos trechos até próximo salvamento. Remover do episódio desfaz apenas
a associação, sem apagar original usado por outra edição. Exclusão física permanece
protegida por referências e pela mesma retenção da sessão. Campo não amplia
consumidores ou finalidade; mantém classificação e controles já definidos.


## Prévia compatível do resultado de podcast

Por solicitação do operador, falha de reprodução do MP4 no navegador pode gerar
prévia WebM VP9/Opus local a partir do resultado concluído. São os mesmos dados
audiovisuais restritos, sem nova finalidade, consumidor ou compartilhamento.
C++20 usa fila e sessão existentes; prévia e temporários ficam sob `var/`,
com limite de 100 MiB e 30 minutos. A retenção segue os 30 dias da sessão;
excluir trabalho remove também prévia, aguardando preparação ativa. Original e
download MP4 permanecem preservados. Responsável local: operador solicitante.


O limite de upload da transcrição com comparação/separação de falantes passa a
100 MiB por arquivo para aceitar a gravação de aproximadamente 65 MB solicitada
pelo operador. O limite de uma hora, armazenamento privado, finalidade local,
retenção e eliminação existentes permanecem aplicáveis. Amostras de clonagem
continuam limitadas a 50 MiB. Não há novo compartilhamento ou consumidor.


Por solicitação do operador para a gravação do Leandro com pouco mais de 2h30,
a transcrição com comparação/separação de falantes aceita até 3 horas e 12.000
trechos, inclusive revisão e reabertura local. O limite de upload permanece
100 MiB; armazenamento privado, finalidade local, retenção, exclusão e ausência
de compartilhamento externo seguem os controles existentes.


## Análise de uso e controle cooperativo da GPU

Por solicitação do operador, o Studio passa a ler atividade, VRAM, temperatura e
potência técnicas do dispositivo para análise de carga e admissão conservadora
de inferências. C++20 decide admissão e pausas; o binding Python somente sincroniza
operações neurais e cumpre pausas/cancelamento. Não lê áudio, texto, nomes,
referências, embeddings ou ambientes de processos para esse diagnóstico. Não
há nova porta, identidade, consumidor externo, envio ao SisTer ou ajuste de driver.
Métricas são da placa inteira, sem atribuição pessoal ou a uma produção específica.

`var/run/gpu/control.json` retém somente estado operacional, horários, PID local,
placa, orçamento e contadores de tempo/etapas, com escrita atômica 0600. O registro
é sobrescrito durante execuções e pode ser eliminado pelo operador quando não
houver concessão ativa; a trava não deve ser removida durante uso. PID não é
exposto no endpoint LAN `/api/gpu/usage`. O navegador mantém até cinco minutos
de leituras em memória até recarregamento/saída; não há armazenamento local nem
exportação automática. Relatórios explicitamente gerados pelo diagnóstico CLI
permanecem sob `var/diagnostics/gpu/` até exclusão pelo operador. Este é o
responsável local pela finalidade técnica solicitada. A fronteira LAN existente
continua aplicável. O contrato `gpu_control_v1.json` registra limites, configuração,
recusa explícita e ausência de agendamento automático ou garantia de teto físico.

## Bibliotecas por seção e projetos independentes de vídeo

Por solicitação do operador, cada seção passa a apresentar início próprio e
bibliotecas com busca/ordenação locais e ações por registro. A paleta e as capas
são apresentação: não inferem características de pessoas, não consultam serviços
externos e não enviam mídia. Contadores usam somente os registros já autorizados.
A pré-escuta lê as rotas privadas existentes por ação explícita no player.

Títulos opcionais de locuções, transcrições e composições são conteúdo pessoal/
restrito quando assim preenchidos. C++ salva somente título e versão em sidecar
privado da locução/transcrição ou no JSON da composição. Não altera texto ASR,
roteiro ou evidência acústica. Retenção acompanha o registro; exclusão da mídia/
trabalho remove o título. Edição e consulta usam o mesmo proprietário técnico.

Projetos de vídeo novos guardam título, horários, versão, receita/cenas, assets
e resultados em `var/video/users/<owner>/projects/<id>/`. São conteúdo e mídia
restritos, com finalidade de organizar e retomar produções locais. O operador
solicitante é responsável pela decisão local; a base aplicável a vozes/imagens de
terceiros permanece sob responsabilidade do controlador. Duplicação é explícita
e copia assets privados, sem envio externo. O projeto legado é preservado.

Projetos são consultáveis, editáveis, exportáveis pelos formatos existentes e
excluíveis pelo operador; excluir novo projeto remove também suas mídias e saída.
Retenção é até exclusão explícita, sem política automática nova. ID de projeto em
URL/header e em sessionStorage da aba é seleção técnica, não autenticação nem
identificação de pessoa. O ID é substituído ao trocar projeto e removido ao excluir
o selecionado; não contém título ou mídia. As
verificações por proprietário/LAN permanecem. Contrato `studio_records_v1.json`
registra limites e concorrência. Não há nova porta, banco, modelo, catálogo global
ou consumidor. Não são gravados nomes, títulos ou conteúdos em logs novos.

## Animação local por takes e camadas (ANIMATION-EXP00-A)

Por solicitação do operador nesta sessão, o Studio acrescenta a subseção
**Animation** na porta existente `18014` para importar pacotes declarativos
`.sisvideo`, editar takes/camadas/keyframes em C++20 e renderizar MP4 local.

1. **Inventário e classificação:** pacotes `.sisvideo`, imagens PNG/JPEG, áudios
   WAV/OGG, manifestos, metadados de proveniência declarados (`source`,
   `artist`, `license`, `notes`), prévias e MP4s finais são **conteúdo e mídia**
   restritos (podem conter dados pessoais, vozes ou direitos de terceiros).
   Hashes SHA-256, relatórios técnicos e estados de trabalho em
   `var/video/users/<owner>/.animation-jobs/` são derivados operacionais sem
   exposição de caminhos internos na API.
2. **Finalidade e base autorizativa:** finalidade local e específica de compor e
   codificar animações por camadas a partir de materiais explicitamente
   importados pelo operador. O operador solicitante é o responsável pela
   decisão local; a base legal aplicável a vozes, imagens ou obras de terceiros
   permanece sob responsabilidade do controlador. Não há chamada a ChatGPT,
   APIs externas, busca automática de vozes, download de modelos ou envio ao
   SisTer.
3. **Contrato da API:** delimitado por `contracts/animation_package_v1.json` e
   `contracts/studio_records_v1.json`.
4. **Retenção e eliminação:** pacotes importados, ativos, revisões, prévias e
   MP4s finais permanecem sob `var/video/users/<owner>/projects/<id>/animation/`
   até exclusão explícita do projeto pelo operador, que remove o conjunto
   completo sem alterar originais externos ao Studio. Temporários de staging,
   extração, trabalho e cancelamento são eliminados na conclusão, falha,
   cancelamento ou recuperação de reinício.
5. **Ameaças e controles:** validação estrita do ZIP via `libarchive` sem
   scripts/executáveis, recusa de ZIP criptografado, path traversal, symlinks,
   hardlinks, arquivos não declarados e bombas de descompactação (150 MiB
   compactado, 500 MiB extraído, 1000 entradas, 32 MP por imagem, 60 takes, 16
   camadas, 180 s, 64 MP somados entre as imagens); validação real de mídia por `ffprobe` e decodificação;
   execução de FFmpeg sem shell; verificação de `Origin` em mutações; fronteira
   LAN confiável existente; isolamento por proprietário técnico e `sessionStorage`
   na aba.
6. **Exercício de direitos:** o operador pode listar, consultar, editar
   revisões, exportar/baixar MP4 e relatórios e excluir permanentemente projetos
   e derivados pela interface ou rotas da API. Cópias exportadas ficam sob
   responsabilidade do destino.
7. **Registro de decisão e responsável aprovador:** implementação experimental
   solicitada pelo operador em 17/12/2026 (`ANIMATION-EXP00-A`), pendente de
   homologação visual e de aceitação final antes de qualquer publicação externa.

## Projetos do Sound Lab

O operador solicitou criação da seção experimental para edição e síntese local
por partitura JSON. Título, rótulos e partitura podem conter conteúdo pessoal/
restrito. A finalidade é organizar, reproduzir, corrigir, duplicar e exportar
composições solicitadas, sem análise de pessoas ou nova coleta de identidade.
Decisão local: operador solicitante; conteúdo de terceiros permanece sujeito
à base aplicável definida pelo controlador. Não há compartilhamento externo.

Projetos ficam em `var/audio/sound-lab/<owner>/<id>.json`, diretório 0700 e arquivo
0600, até exclusão explícita. A identidade técnica LAN existente delimita acesso;
ID não é autenticação. Importação lê somente JSON selecionado e envia ao motor
local para validação; não interpreta código, URLs ou caminhos nem carrega samples externos.
WAV e prévia são produzidos em memória, sem persistência no servidor. Prévia no
navegador é descartada na troca de projeto, edição ou saída; downloads JSON/WAV
ficam sob responsabilidade do destino escolhido. Rascunhos ficam na memória da
aba, com aviso de saída; salvar persiste a partitura, excluir elimina o registro.
Não há logs de conteúdo, novo banco, consumidor ou porta. Versão otimista impede
sobrescrita silenciosa entre abas. Limites e retenção: `sound_score_v1.json`.

No EXP02, o mesmo registro privado do Sound Lab preserva o objeto original,
texto original quando fornecido, normalização inicial, edição atual e hashes
SHA-256 de conteúdo. Títulos e descrições seguem a classificação da partitura;
hashes são derivados restritos quando vinculados ao projeto. A finalidade é
verificar fidelidade e permitir exportação separada da fonte e da edição.
Retenção, exclusão, proprietário e ausência de compartilhamento permanecem os
mesmos. A interface guarda texto de importação em memória; salvar persiste-o
explicitamente no registro, excluir projeto remove todos esses campos. Não há
histórico ilimitado de revisões nem persistência automática de WAV.
A edição pode manter em memória o áudio da última renderização para escuta,
com aviso explícito de desatualização. Nova renderização ou troca de projeto
revoga a URL anterior; saída da página descarta esse áudio e a fonte em memória.

### SIS AUDIO Intelligence EXP01-B

Análise de áudio somente em localhost, sem download do modelo, sem publicar
nova API no gateway. Upload temporário privado, remoção após análise e
exportação do último IR somente por ação explícita. Sessões residuais podem
existir após falha abrupta; seguir limpeza seletiva descrita em
apps/audio/docs/SIS_AUDIO_ENGINE_EXP01_B.md. Hipóteses semânticas não são
evidência acústica nem identificadores de pessoas.

O histórico do Intelligence, solicitado pelo operador, guarda localmente no
IndexedDB do navegador o WAV selecionado, nome do projeto, edição, perguntas,
respostas e resultados acústicos/semânticos. A finalidade é reabrir e continuar
um projeto após recarregar a página. Cada projeto e análise pode ser consultado,
alterado ou excluído; a retenção dura até exclusão explícita ou limpeza dos dados
do navegador. Não há sincronização entre navegadores ou envio adicional ao
servidor, SisTer ou provedores. O armazenamento do navegador pode ser removido
por política ou falta de espaço; cópias exportadas dependem do destino escolhido.
