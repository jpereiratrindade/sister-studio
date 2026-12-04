# Estúdio Pocket TTS

Adaptador de síntese e clonagem local de voz do Sister-Studio. No modo padrão de
LAN não há cadastro, sessão, usuário ou senha; a instalação usa um único
workspace técnico local.

Gravações WebM/Opus e arquivos enviados são validados por conteúdo e
normalizados com FFmpeg para WAV mono PCM, 24 kHz, antes da criação do perfil.
O modelo utiliza até 30 segundos da amostra.

## Executar isoladamente

```bash
./run.sh
```

O script cria ou inicia o PostgreSQL, aplica as migrações, gera os certificados HTTPS e inicia a aplicação. Por padrão:

- acesso local: `https://localhost:8443`;
- acesso pela rede: `https://IP-DESTA-MAQUINA:8443`;
- PostgreSQL local: porta `55433`;
- contêiner: `pocket_tts_postgres`;
- volume persistente: `pocket_tts_postgres_data`.

Também são necessários `ffmpeg` e `ffprobe` no `PATH`.

Na plataforma completa, use `../../scripts/run_all.sh`; o módulo fica disponível
diretamente em `https://<ip-da-maquina>:18043`.

## Microfone em outro computador

O navegador só permite `getUserMedia()` em uma origem segura. Para usar gravação pela rede:

1. acesse a URL `https://IP:8443` mostrada pelo `run.sh`;
2. antes do HTTPS, abra o endereço **Preparar navegador remoto** exibido pelo `run.sh` e baixe o certificado (normalmente `http://IP:8088`);
3. no Firefox, abra **Configurações → Privacidade e Segurança → Certificados → Ver certificados → Autoridades → Importar**;
4. importe `pocket-tts-local-ca.crt` e autorize a identificação de sites;
5. reabra o endereço e permita o microfone quando solicitado.

O certificado também fica disponível em `certs/ca.crt` na máquina servidora.

## Persistência e isolamento

- referências WAV privadas e perfis derivados: `../../var/pocket-tts/voices/<user_id>/`;
- áudio e legenda: `../../var/pocket-tts/outputs/<user_id>/`;
- ambiente Python: `../../var/venvs/voice/`;

## Motor Neural Qwen3-TTS e Aceleração por GPU

O Sister-Studio utiliza exclusivamente o motor neural **Qwen3-TTS** para síntese e clonagem de voz em português:

- **GPU AMD ROCm (Radeon RX 7900 XTX):** Aceleração de alta performance via container Podman com ROCm 7.2.1 (`Containerfile.rocm`). A inferência é gerenciada pelo daemon persistente `sister_voice_worker` via socket UNIX (`var/run/voice_worker.sock`), eliminando o tempo de recarregamento de modelos.
- **Modo Adaptativo CPU:** Em máquinas sem GPU dedicada ou ambientes limitados, o worker chaveia automaticamente para CPU utilizando a variante `Qwen3-TTS 0.6B Base` com limitação de threads para evitar congelamento do sistema.
- **Modelos Suportados:**
  - `qwen3-tts-1.7b-base`: Máxima fidelidade e clonagem rica.
  - `qwen3-tts-0.6b-base`: Rápido e de baixo consumo de memória.
  - Modelos novos declarados em `config/voice_models.json`.

Detalhes completos de configuração e hardware estão disponíveis em [`docs/HARDWARE_ADAPTATION.md`](../../docs/HARDWARE_ADAPTATION.md).

## Persistência e isolamento

- referências WAV privadas e saídas geradas: `../../var/pocket-tts/voices/` e `../../var/pocket-tts/outputs/` (nomes de volume legados preservados conforme contrato de governança);
- ambiente Python: `../../var/venvs/voice/`;
- modelos baixados: `../../var/models/huggingface/hub/`;
- proprietário técnico e metadados: PostgreSQL local.

`GET /api/files` lista os perfis carregados e as locuções do workspace local.
`DELETE /api/files/uploaded/{id}` e
`DELETE /api/files/generated/{id}` removem apenas registros pertencentes ao
usuário autenticado e seus respectivos arquivos.

Ao selecionar um perfil personalizado no estúdio, a ação **Suprimir padrão**
remove o perfil carregado do workspace. Vozes nativas não exibem essa ação e
locuções geradas anteriormente são preservadas.

Os arquivos anteriores são vinculados ao identificador técnico local quando possível.

## Configuração opcional

Qwen3-TTS 0.6B Base é uma opção experimental de comparação com o 1.7B Base.
Ambos reutilizam a mesma referência WAV e transcrição. Perfis/embeddings internos
não são transferíveis entre arquiteturas; cada motor reconstrói sua representação.
O worker mantém apenas uma variante Qwen residente por vez para limitar a RAM.
O runtime fixa `qwen-tts==0.1.1` com `transformers==4.57.3`, conforme a dependência
do próprio pacote; o bootstrap verifica essa compatibilidade. A avaliação neural
libera o modelo de síntese antes de carregar seus avaliadores, evitando acumular
os modelos grandes na RAM. A próxima geração recarrega os pesos locais.

Checkpoints locais completos são carregados sem consultar o Hugging Face. A
verificação inclui o tokenizador de fala e os shards de pesos, quando presentes.
Somente arquivos ausentes exigem rede, com timeout de 10 segundos na consulta
de metadados. Durante uma geração com vários trechos, a interface também mostra
os tokens já processados para indicar atividade dentro do trecho atual.

O botão de comparação executa `sister_voice_quality` (C++20) sem dependências de
Chatterbox: duração, pico/RMS dBFS, saturação e silêncio por RMS em janelas de 10ms.
A avaliação neural opcional usa WavLM independente a 16kHz (máximo de 20s por
amostra) e Whisper local. O cosseno não representa porcentagem de fidelidade;
WER/CER comparam o roteiro da locução à sua transcrição automática e podem superar
100%. Não validam sotaque nem naturalidade. Não há limiares PT-BR calibrados,
MCD entre frases diferentes, MOS automático nem nota geral. A escuta A/B continua
necessária. Modelo/revisão do avaliador e disponibilidade de cada componente são
retornados separadamente. Veja `../../contracts/voice_quality_v1.json`.

Para comparar motores, use a mesma referência original, transcrição, roteiro,
expressividade e seed; faça várias frases PT-BR e repetições, incluindo nomes,
nasais e pontuação. Registre revisões dos checkpoints e do avaliador. Separe
primeiro uso/download de geração com o modelo aquecido. Um único exemplo não
determina um vencedor. Confira a transcrição usada para WER/CER e faça escuta
A/B em volume equivalente para julgar sotaque e naturalidade.

Qwen3-TTS usa o worker persistente (`../../scripts/run_voice_worker.sh`).
Em CPU, uma frase pode levar vários minutos. O worker aceita uma síntese por
vez e rejeita novas solicitações enquanto estiver ocupado. A conexão aguarda a
resposta sem limite de leitura e falhas não iniciam outra inferência no servidor.

O acompanhamento mostra a etapa atual, o tempo decorrido e as chamadas de
inferência observadas no talker. Esse contador não mede tokens textuais nem
códigos acústicos distintos e não avalia fidelidade linguística. Qwen encerra a geração por um token de término: o total é desconhecido,
portanto uma frase usa barra indeterminada. Roteiros com vários trechos mostram
o percentual real de trechos concluídos, sem estimativa de tempo restante.
**Interromper** solicita cancelamento cooperativo antes do próximo token;
carregamento de pesos ou decodificação podem terminar antes do reconhecimento.
Recarregar a página recupera o acompanhamento da mesma execução.

O controle do ciclo de vida pertence ao executável C++20 `sister_voice_jobs`,
compilado pelo início do módulo. As rotas locais `GET /api/voice-jobs/active`,
`GET /api/voice-jobs/{id}` e `POST /api/voice-jobs/{id}/cancel` usam a identidade
e o isolamento existentes. Os estados ficam em `var/run/voice_jobs/` e expiram
após 24 horas do término.

## Diagnóstico de locuções Qwen

Novas execuções com o worker atualizado produzem um relatório local
`sister.voice-execution/1.0`, disponível em **Baixar relatório da execução** e
na biblioteca como **Execução**. O executável C++20 `sister_voice_execution`
compõe o relatório ao lado do WAV em `var/pocket-tts/outputs/<owner>/`.

O relatório identifica repositório/revisão do checkpoint carregado (sem atualizar
pesos), dispositivo, dtype, atenção, versões das bibliotecas, hash do adapter,
referências solicitada/efetiva por SHA-256 e duração, suas transcrições,
parâmetros solicitados/resolvidos e os trechos com duração e pausa. Em relatórios históricos, `automatic_asr_crop` identifica o recorte ASR então
utilizado. Novas gerações usam a referência original completa.
A transcrição completa de perfis antigos tem origem desconhecida, explicitada
no relatório. Revisões locais não identificáveis são `null`, sem adivinhar.

O relatório contém roteiro e transcrição de referência: é restrito ao mesmo
proprietário local do áudio, sem compartilhamento externo e removido junto com
a locução. Não contém áudio, embeddings, credenciais nem caminhos locais.
Não é uma assinatura criptográfica nem uma garantia de reprodutibilidade entre
hardwares. Registra `not_evaluated` para fidelidade e pronúncia; avaliações
opcionais continuam separadas e não alteram esse registro da execução.
A SRT continua derivada do roteiro, com tempos proporcionais: não transcreve o WAV.

Relatórios não são retroativos. Um worker antigo pode retornar áudio sem essas
evidências; o botão só aparece quando existe relatório. Após atualizar, reinicie
o módulo Voz e o worker quando não houver geração em andamento. Não é necessário
migrar o banco nem regenerar perfis ou baixar novos modelos.

```bash
PORT=9443 DB_PORT=55434 ./run.sh
```

Também podem ser definidos `HOST`, `DB_NAME`, `DB_USER`, `DB_PASSWORD`, `DB_CONTAINER`, `DB_VOLUME` e `SESSION_HOURS`.

## Fidelidade do WAV produzido

Qwen recebe o texto completo por padrão (`non_streaming_mode=true`) na interface,
API e worker. A interface mantém o modo anterior como comparação explícita.
Antes de gerar, o painel mostra o áudio original completo, duração e transcrição
editável. O operador deve ouvir/conferir e confirmar a correspondência. Alterar
perfil ou transcrição remove a confirmação; respostas atrasadas de outro perfil
não substituem o painel atual. O C++20 `sister_voice_reference` valida confirmação,
tamanho e SHA-256 do áudio antes da síntese, recusando referências alteradas.

O worker não substitui mais a referência por arquivos `.qwen.wav/.qwen.txt`.
Uploads novos não criam recortes ASR automáticos, e uma transcrição manual não
dispara ASR para substituí-la. Se não houver texto no upload, o ASR pode sugerir
uma transcrição completa, que ainda precisa de conferência antes da geração.
A transcrição corrigida no painel vale para aquela geração e não altera o perfil.
Arquivos históricos e relatórios anteriores são preservados.

`GET /api/voices/{profile_id}/reference-details` retorna os detalhes ao mesmo
proprietário, sem caminhos locais. `POST /api/generate` aceita
`non_streaming_mode` (padrão true), `reference_transcript`, `reference_confirmed`
e `reference_audio_sha256`; o cliente deve conferir a referência antes de enviar.
O contrato é `contracts/voice_reference_v1.json`. São condições de geração;
nenhuma delas garante automaticamente a pronúncia correta.

Novas locuções Qwen com evidência de execução são analisadas automaticamente
após a gravação do áudio. O C++20 `sister_voice_fidelity` lê os segmentos
registrados, extrai cópias temporárias do WAV e solicita Whisper local com tempos
por palavra. O reconhecedor não recebe o roteiro nem um prompt de correção.
O processamento acrescenta tempo após a síntese e pode descarregar Qwen da
memória para carregar Whisper. **Interromper** durante essa etapa é cooperativo
entre segmentos; uma chamada ASR em andamento pode terminar antes disso.

**Conferir fala produzida** e **Conferir fala** na biblioteca abrem um relatório
separado: roteiro e ASR por trecho, WER/CER, possíveis substituições/omissões/
inserções, intervalos estimados para escuta e revisão humana com observações.
É possível ouvir também palavras reconhecidas sem divergência, como “controle”,
pois zero WER não comprova pronúncia. Omissões usam janelas entre palavras
vizinhas, ou o segmento inteiro; não recebem tempos exatos inventados.

O relatório `sister.voice-fidelity/1.0` fica em `<id>.fidelity.json` ao lado do
WAV, vinculado por UUID e SHA-256. O relatório de execução permanece inalterado.
`complete` indica comparação ASR concluída, não aprovação linguística. ASR vazio,
indisponibilidade e cancelamento são explicitados; falhas não apagam o WAV.
Pronúncia permanece `unresolved_requires_listening`, sem aprovação automática.

As rotas por proprietário são `GET/POST /api/generations/{id}/fidelity`, download
com `?download=true` e `POST /api/generations/{id}/fidelity/review`. A consulta
não dispara inferência. A ação na interface analisa WAVs existentes com relatório
de execução, incluindo os da alpha.13, sem gerar voz novamente. Tentativas
posteriores reutilizam evidências concluídas e retomam somente trechos antes
indisponíveis. Revisões humanas são separadas e persistidas sem mudar o ASR. Após revisar todos
os trechos favoravelmente por escuta, **Aprovar fala após escuta** registra a
aprovação do operador (`POST /api/generations/{id}/fidelity/approve`). Qualquer
edição posterior deixa essa aprovação pendente. WER zero nunca aprova a fala.
Relatório e observações são excluídos com a locução; nada é enviado externamente.
Detalhes e limitações estão em `contracts/voice_fidelity_v1.json`.

## Licença

Este adaptador integra o Sister-Studio e é distribuído sob `GPL-3.0-only`.
Consulte [a licença do monorepo](../../LICENSE).

## Transcrição com referências vocais (experimental)

Em **Transcrição de áudio e vídeo**, arquivos MP4, MKV, MOV, AVI e WEBM são aceitos: o FFmpeg extrai a
primeira faixa de áudio, preservando o início atrasado dessa faixa, e recusa
vídeos sem áudio. A imagem não é analisada. A transcrição simples continua em
`POST /api/transcribe`.

Para comparar falantes, marque a opção experimental e selecione de 1 a 12 perfis
com referência original. O fluxo `POST /api/transcribe-speakers` aceita até 100 MB
e uma hora. O executável C++20 `sister_voice_speakers` coordena transcrição
Whisper com tempos por palavra, agrupa janelas de até 4 segundos e compara
características WavLM com as referências selecionadas. O worker Python extrai
somente as características neurais; vetores não são persistidos nem exportados.

As sugestões são tentativas: não há diarização de turnos, separação de falas
simultâneas ou limiar de identidade calibrado para PT-BR. Janelas curtas, sem
tempos, sem referência utilizável ou sem correspondência suficiente permanecem
não identificadas. Mesmo uma sugestão forte exige escuta. O operador pode ouvir
o trecho e confirmar/corrigir seu falante; essa revisão fica separada da evidência
automática. JSON exporta os tempos, a sugestão e a revisão, e SRT distingue
nomes possíveis dos nomes conferidos. Edições do texto completo não alteram os
trechos reconhecidos nem as legendas. O resultado original de trabalhos acompanhados
fica em **Transcrições salvas** até exclusão manual; revisões humanas na página
precisam ser exportadas para não se perderem ao recarregar.
Contrato: `contracts/voice_speakers_v1.json`.

Referência técnica do modelo e da dependência dos limiares ao conjunto de dados:
[Microsoft WavLM para verificação de locutor](https://huggingface.co/microsoft/wavlm-base-plus-sv).

A revisão mostra contagens de sugestões, trechos não identificados e revisões
humanas, com filtros por voz/situação e busca no texto. Blocos de leitura e
paginação reduzem a fragmentação sem inferir turnos de fala. Clique em uma frase
para ouvi-la; use **Indicar / corrigir autor** para escrever um nome livre por
trecho, sem exigir perfil cadastrado, ou selecionar um perfil e consultar a
comparação original. A reprodução destaca a frase, e **Ir ao trecho em
reprodução** encontra sua página. As exportações incluem todos os trechos,
independentemente dos filtros; **Baixar revisão em TXT** inclui tempos e rótulos.

**Abrir transcrição existente** reabre SRT/JSON local sem nova inferência. Para
ouvir, anexe o áudio original. O SRT não conserva escores ou perfis e seus rótulos
não comprovam identificação; o JSON preserva a evidência e as revisões. Esses
arquivos ficam apenas na memória da página. Relatórios novos explicam abstenções
por fala curta, falta de tempos, comparação indisponível, similaridade baixa ou
diferença insuficiente entre referências. Os escores por referência e entre
referências ajudam a conferir amostras muito semelhantes. Relatórios legados
continuam legíveis e mostram apenas diagnósticos sustentados por seus campos.

No Laboratório de Voz, **Nome do perfil**, **Nome do falante** e **Observações**
podem ser informados antes de gravar/enviar a referência. Na biblioteca, use
**Editar perfil** para corrigir esses metadados. O nome do falante agrupa várias
amostras da mesma pessoa; dois perfis de José Pedro não competem entre si. Um
nome opcional na seleção de referências pode substituir esse vínculo apenas na
transcrição atual. Perfis sem WAV original permanecem visíveis, desabilitados
para comparação, com orientação para cadastrar uma nova amostra. Nenhum nome
de pessoa é inferido a partir de um rótulo legado. Relatórios antigos conservam
seus nomes originais. Contrato: `contracts/voice_profile_v1.json`.

**Separar falantes em Voz 1, Voz 2…** vem marcada para estimar grupos sem referências
cadastradas. O agrupamento C++ usa similaridade entre janelas vocais, não nomes
ou texto; não são turnos exatos e grupos podem misturar/dividir pessoas. Ouça as
falas e informe um nome no cartão do grupo. **Aplicar nome às falas do grupo**
atualiza falas pendentes ou previamente nomeadas pelo mesmo grupo, preservando
correções individuais. JSON guarda separadamente grupos, comparação automática
e revisão humana; SRT/TXT usam os nomes conferidos. Grupos não identificam pessoas
por si só, e sua numeração só vale para aquela gravação.

Se souber a quantidade de pessoas, preencha **Pessoas esperadas** (1 a 12).
Isso seleciona agrupamento global esférico em C++20, em vez da estimativa online.
A tela e o JSON registram que a quantidade veio do operador: não é uma contagem
detectada nem confirmação de identidades. Evidência idêntica ou insuficiente pode
produzir menos grupos. Deixe o campo vazio para estimativa automática. O botão
**Refazer com separação de falantes** solicita novamente o áudio original.

A transcrição agora mostra etapa, tempo decorrido e botão **Cancelar transcrição**.
Durante o Whisper, a barra é indeterminada e informa os blocos já processados;
na análise vocal, mostra o percentual dos trechos dessa etapa. Atualizar a página
recupera trabalhos em andamento. **Transcrições salvas → Abrir resultado** reabre
resultados concluídos, mantidos até exclusão manual. Trabalhos falhos/cancelados
expiram após 24 horas. A lista também permite excluir trabalhos encerrados.
Trabalhos novos guardam uma cópia normalizada para escuta, eliminada com o resultado.
Os cartões permitem ouvir a primeira fala e outros trechos antes de atribuir autor.
Trabalhos antigos sem cópia permitem anexar o áudio original uma vez. Cancelar
interrompe cooperativamente o decoder e as janelas vocais; carregar pesos pode
atrasar a resposta. Execuções iniciadas pela interface antiga não recebem
acompanhamento retroativo. Contrato: `contracts/transcription_jobs_v1.json`.


### Separação automática de vozes

A inicialização canônica `scripts/run_all.sh` instala/verifica esse motor automaticamente. Para instalar separadamente, execute `scripts/setup_neural_diarization.sh` na raiz do workspace (Linux x86_64).
O instalador fixa Nemotron 3 Diarization Q8_0 e NeMo-Speech.cpp 0.3.0 por revisão e
SHA-256. Executa C++ local em CPU; não exige conta, serviço pago ou amostras nomeadas.
Runtime/pesos ficam em `var/`. Áudio, texto e nomes não são enviados a provedores.
Licenças e tratamento dos derivados estão registrados no contrato de falantes e
na governança de dados.

Na transcrição, mantenha **Separar falantes** ativado. Studio processa o áudio com
memória vocal contínua e gera grupos anônimos. Modelo suporta até oito falantes;
a quantidade informada serve como conferência e não força a criação de canais.
ASR não recebe nomes ou referências como pistas. Em resultado já salvo com áudio
e tempos por palavra, **Separar vozes automaticamente** executa nova análise sem
refazer texto. Nenhuma seleção manual de referências é necessária.

Ouça exemplos de cada cartão, informe o nome e use **Aplicar nome às falas
consistentes**. **Salvar nomes e revisão** mantém nomes/revisões no servidor para
retomar depois. **Revisar exceções** reúne sobreposição, evidência neural fraca,
turnos curtos e tempos ausentes. Correções individuais são preservadas. Escore
neural mede ativação do canal, não probabilidade de identidade; relatórios antigos
podem registrar silhueta acústica. Não há separação de vozes simultâneas em faixas.

Ao reabrir resultado salvo, lacunas curtas entre falas consistentes já nomeadas
podem mostrar **Possível: nome (continuidade; conferir)**. Limites: seis palavras,
três segundos, mesmo nome/grupo nos dois lados e nenhum outro falante detectado
no intervalo. Sugestão não confirma autor nem inventa horário; permanece pendente.
Alterar revisão invalida essas sugestões na página; salvar e reabrir recalcula.
Sobreposição e demais casos sem evidência suficiente continuam sem nome confirmado.

Nova análise mantém resultado/áudio próprios e preserva origem. A numeração pode
mudar; nomes não são transferidos automaticamente entre grupos novos. Ausência de
modelo/runtime falha explicitamente, sem usar silenciosamente agrupamento legado.
Cancelamento ocorre entre blocos de áudio; carga inicial/bloco ativo pode atrasar.

### Referências opcionais para dúvidas

`scripts/setup_diarization.sh` instala também CAM++ VoxCeleb/sherpa-onnx para a
comparação opcional com referências. Modelo CAM++ tem licença Apache 2.0 declarada
pelo [distribuidor](https://modelscope.cn/models/iic/speech_campplus_sv_en_voxceleb_16k).

Abra **Referências manuais (opcional, para corrigir dúvidas)**. É possível buscar
falas pelo texto, escolher uma parte da reunião e ouvir contextos mesmo quando
texto está dividido entre grupos. Esses contextos são para escuta, podem conter
troca de pessoa e não definem novas identidades. Ajuste de tempo fica opcional.
Para usar comparação por referências, confirme duas amostras separadas por pessoa,
com 2 a 30 segundos e somente uma voz, e clique **Identificar usando referências
salvas**. Nesse modo, todos os participantes informados precisam de referências.

Referências incompatíveis/confundíveis ou evidência insuficiente causam abstenção.
Alterar amostras exige recalcular sugestões. Revisão tem controle de versão entre
abas e fica separada da evidência original. Excluir transcrição elimina áudio e
referências juntos. JSON exporta revisão/intervalos sem áudio ou vetores.
