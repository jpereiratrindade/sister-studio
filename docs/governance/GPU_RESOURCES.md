# Equilíbrio de GPU sem interromper trabalhos

## Estado desta entrega

Diagnóstico somente leitura implementado em `sister_gpu_observe`. Análise de uso
pela API `GET /api/gpu/usage` e painel em Configurações implementados no shell
C++20. Política de admissão e orçamento cooperativo implementada em
`packages/media/src/gpu_control.cpp`, com binding de inferência no worker.

O controle é opt-in (`SISTER_GPU_CONTROL_ENABLED=1`); permanece desabilitado por
padrão e não foi ativado no worker de produção nesta entrega. O painel/API entram
na próxima inicialização do shell com o novo binário. Nenhum serviço ativo foi
reiniciado. Agendamento automático por excesso de demanda ainda não existe.

O diagnóstico lê somente métricas técnicas de `/sys/class/drm/card*/device`.
Não inicializa PyTorch/ROCm, não chama endpoints do worker, não executa kernels,
não envia sinais e não lê mídia, texto, sessões ou ambientes de processos.
Ausência de métrica é `null`, nunca zero. A atividade é do dispositivo inteiro:
não permite atribuir o consumo exclusivamente ao Studio nem medir responsividade.
O JSON tem versão local 1; ainda não é contrato HTTP ou integração entre módulos.
Relatórios e binários locais devem permanecer em `var/`, sem commit.
Cada relatório registra início em Unix milissegundos e tempo monotônico decorrido
por amostra, para distinguir leituras atuais de relatórios anteriores à queda.

```bash
# Compilação isolada, sem sobrescrever executáveis dos serviços:
mkdir -p var/diagnostics/gpu
c++ -std=c++20 -O0 -pthread apps/audio/src/gpu_observe.cpp -o var/diagnostics/gpu/sister_gpu_observe
var/diagnostics/gpu/sister_gpu_observe --samples 10 --interval-ms 1000 > var/diagnostics/gpu/baseline.json
node --test apps/audio/tests/gpu_observe.test.cjs
```

O teste também é registrado no CTest quando Node está disponível. Para validar
somente este alvo sem reconstruir ou substituir serviços em execução:

```bash
cmake -S apps/audio -B var/diagnostics/gpu/build -DBUILD_TESTING=ON -Dsister_audio_WARNINGS_AS_ERRORS=ON
cmake --build var/diagnostics/gpu/build --target sister_gpu_observe -j 2
ctest --test-dir var/diagnostics/gpu/build -R '^sister_gpu_observe_tests$' --output-on-failure
```

## Retomada após a queda de 04/12/2026

Compilação isolada com avisos tratados como erros e os três testes de regressão
passaram. Áudio, Voz e Vídeo responderam HTTP 200 na página inicial; isso verifica
disponibilidade HTTP, não a integridade de cada trabalho interrompido. Uma nova
amostragem de cinco leituras, em `var/diagnostics/gpu/after-recovery.json`, mostrou
1–2% de atividade e aproximadamente 1 GiB de VRAM na GPU dedicada. Não compara
desempenho sob a mesma carga anterior e não demonstra a causa da queda.

Por orientação do operador, testes de carga e experimentos que disputem GPU devem
ficar para depois das 19h (America/Sao_Paulo), conforme a demanda. O horário é uma
restrição adicional: trabalhos ativos ainda precisam concluir e a fila precisa
estar drenada antes de qualquer troca de política/reinicialização. Não foi criado
experimento pesado automático nesta entrega. A validação realizada nesta retomada
usa somente CPU/arquivos sintéticos e leitura de sysfs.

## Evidência e restrições

Na inspeção de 04/12/2026, a GPU dedicada apresentou 100% de atividade e cerca de
8,2 GiB de VRAM ocupados, de 24 GiB. São medições pontuais do dispositivo, não
prova de origem da carga nem medição do pico de memória de cada modelo.

O worker usa `_SYNTHESIS_LOCK` para síntese, ASR e extração de características.
Esse isolamento protege registro de modelos compartilhado, descarregamento de
modelos e hooks temporários de progresso/cancelamento. Liberar a trava não é
uma implementação segura de concorrência. O ASR já usa `batch_size=1`.
O podcast cede à geração de voz; isso não constitui orçamento global de GPU.

`services/voice/scripts/serve_worker.sh` encerra a instância anterior antes de
iniciar outra. `scripts/run_all.sh` também não é uma ferramenta de diagnóstico
segura durante um trabalho. Não executar esses caminhos para aplicar limites
enquanto houver trabalhos ativos.

## Política proposta

O coordenador deve pertencer ao C++20. Python fica restrito aos mecanismos
necessários de inferência e pontos seguros de cooperação.

1. Observar atividade, memória, duração dos blocos e latência da interface.
   Não rodar testes sintéticos na GPU ocupada. Comparar a mesma tarefa antes e
   depois, com mídia autorizada, sem modificar parâmetros de qualidade.
2. Introduzir admissão central de trabalho com orçamento de memória por motor,
   reserva para sistema e margem calculada a partir de picos medidos. Memória
   livre agora não garante que dois modelos caibam durante inferência.
3. Manter uma inferência neural por vez inicialmente. Permitir sobreposição com
   trabalho CPU/encoder somente após testar contenção, memória e prioridade da
   voz. Limitar também threads CPU para evitar transferir o gargalo.
4. Testar cooperação entre blocos/tokens, com sincronização das operações GPU
   antes da pausa; nunca suspender ou matar o processo para repartir carga.
   Medir overhead e capacidade real de cancelamento de cada motor. Uma pausa
   entre blocos de 30 segundos pode ser longa demais para responsividade.
5. Se necessário, testar restrição das unidades de computação ROCm na próxima
   inicialização ociosa. Só depois considerar workers isolados para inferências
   paralelas, contabilizando modelos duplicados e orçamento de VRAM.

Alvo inicial para experimento: orçamento de computação equivalente a cerca de
80% da capacidade para o conjunto de tarefas; divisão por pesos e envelhecimento
na fila para evitar espera indefinida. Isso não é limite de `gpu_busy_percent`.
Não fixar uma divisão 40/40 antes de medir o custo de cada classe de trabalho.
Usar média móvel e histerese no controle futuro para evitar oscilações.
Telemetria ausente implica manter admissão conservadora, não presumir ociosidade.

## Limites dos mecanismos

`HSA_CU_MASK` / `ROC_GLOBAL_CU_MASK` limitam unidades disponíveis às filas ROCm.
Não são controles dinâmicos de percentual, não reservam VRAM, não governam
VA-API nem todos os consumidores da GPU e não garantem leitura inferior a 100%.
A indexação dos dispositivos precisa ser verificada no ambiente do container;
não assumir correspondência entre card DRM e índice HIP. A máscara deve respeitar
pares de CUs/WGP e distribuição física do dispositivo. Validar com o ROCm instalado
antes de habilitar, sem mudar máscara de processo ativo.

Limite de potência também não equivale a partilha de processamento. Não alterar
potência, clocks ou driver globalmente como solução inicial.

Referência primária: [AMD: Setting the number of compute units](https://rocm.docs.amd.com/en/docs-6.1.5/how-to/setting-cus.html).

## Ativação e critérios de aceitação

Antes da ativação, implementar estado explícito de drenagem: impedir novas
admissões, deixar ativos concluírem e preservar pedidos pendentes. A ausência de
um PID ou uma leitura baixa de GPU isoladamente não demonstra drenagem completa.
O agendador deve usar aquisição atômica e concessões identificadas por instância;
falha/reinício não pode liberar recursos de um worker que continua executando.

Validar em ambiente isolado primeiro: fila, prioridades, ausência de inanição,
cancelamento, falha de worker, recuperação, VRAM e telemetria indisponível. Depois,
comparar carga única e duas cargas representativas, medindo tempo total, latência
da interface, pico de memória e integridade/qualidade dos resultados. Só habilitar
concorrência neural se superar a execução serial no objetivo acordado sem OOM,
perda de resultados ou corrupção de estado. Definir limiares numéricos de latência
e regressão a partir da linha de base, antes de aprovar o experimento.

Ativação somente após fila drenada. Reversão deve bloquear novas admissões e
concluir ativos antes de restaurar a política anterior, preservando resultados.
O modo de observação entregue aqui pode ser usado durante tarefas atuais.


## Agendamento por excesso de demanda — requisito pendente

O operador esclareceu que o agendamento desejado é de tarefas de produção quando
houver demanda excessiva, para execução depois das 19h (America/Sao_Paulo), com
aviso no Studio de quais tarefas foram adiadas e seu estado. Não é agendamento
periódico de diagnóstico. O timer fixo de diagnóstico criado por interpretação
incorreta foi desabilitado, e seu aviso removido.

Esse agendamento condicional ainda não está implementado. Exige coordenador
C++20, critério explícito de capacidade/pressão, fila persistente sob var,
recuperação após queda, cancelamento e estados distintos de aguardando recurso,
agendada, em execução, concluída e falha. O horário elegível não garante início
às 19h se os recursos continuarem ocupados. Adiar novos pedidos não deve
interromper trabalhos ativos. O aviso deve refletir a fila real, sem confundir
medições de diagnóstico com produções agendadas.


## Controle cooperativo implementado

O contrato é `contracts/gpu_control_v1.json`. A admissão é conservadora: uma
concessão por vez, em trava `flock` mantida pelo próprio processo de inferência,
sem prazo de expiração que possa liberar trabalho ainda ativo. A trava existente
`_SYNTHESIS_LOCK` continua protegendo modelos e hooks do worker. O diretório
compartilhado é `var/run/gpu/`, privado. Todos os workers controlados do mesmo
workspace devem usar esse mesmo diretório; não controla outros projetos.

Defaults: orçamento de 80%, margem livre de 2 GiB de VRAM antes de admitir e
atividade da placa abaixo de 90% na leitura de admissão. Isso não reserva VRAM
fisicamente nem prevê picos de modelos. Configuração inválida, telemetria ausente,
pressão de memória/atividade ou concessão ocupada recusam a nova inferência com
HTTP 503. Nenhum pedido recusado é retido/agendado. Nem essa margem nem a medição
pontual garantem ausência de OOM durante o trabalho.

Em pontos guardados, o worker sincroniza comandos da GPU, mede a operação e
consulta a política C++20. A pausa solicitada é `tempo_ativo * (100-alvo) / alvo`.
Com alvo de 80%, por exemplo, 40 ms guardados produzem 10 ms de pausa. Sono é
feito em fragmentos de até 50 ms para conferir cancelamento. Abrange chamadas
talker de Qwen e `_forward` da pipeline Whisper, inclusive ASR de avaliação.
Carregamento, preparação fora desses pontos, CPU, VA-API e processos externos
não são limitados. Uma operação longa não é interrompida no meio. O alvo mede
ciclo de trabalho dos pontos guardados, não teto instantâneo de GPU, consumo
elétrico, quantidade de CUs ou VRAM. Sincronizações e pausas acrescentam latência;
qualidade, texto, pesos e parâmetros de geração não são alterados.

Antes de liberar a concessão, o worker sincroniza novamente. Falha dessa
sincronização retém a concessão nativa até saída do worker, impedindo novo pedido
controlado. Falhas de inferência/cancelamento removem hooks pelo mecanismo já
existente. Estado técnico é escrito atomicamente em `control.json`, com modo 0600.
A API verifica a trava real separadamente do registro histórico, oculta PID e
não apresenta registro antigo como prova de controle ativo. Ausência/falha de
métrica é explícita. O painel lê a cada cinco segundos, com média/pico das leituras
disponíveis nos últimos cinco minutos desta aba; falha de consulta limpa a série.
Não é histórico de produção persistente nem atribuição de uso por processo.

### Compilação e validação sem inferência

```bash
bash scripts/setup_gpu_control.sh
cmake -S apps/audio -B var/diagnostics/gpu/build -DBUILD_TESTING=ON -Dsister_audio_WARNINGS_AS_ERRORS=ON
cmake --build var/diagnostics/gpu/build --target sister_gpu_control sister_gpu_observe sister_audio -j 2
ctest --test-dir var/diagnostics/gpu/build -R '^sister_gpu_(api|control|observe)_tests$' --output-on-failure
var/venvs/voice/bin/python -m unittest discover -s services/voice/tests -p test_gpu_control_binding.py
```

O instalador compila dentro da imagem ROCm existente, sem acesso à rede ou GPU,
para compatibilidade de glibc/libstdc++ com a inferência. Caso a imagem não exista,
compila no host. Binário fica em `var/tools/gpu/lib/`; não baixa nem instala pacotes.
A compilação não inicia/encerra serviços nem ativa a política. É necessário
recompilar quando a imagem/toolchain do worker mudar. O build CMake isolado usa
ABI do host e é para o shell/testes, não substitui a biblioteca do container.

Validação desta entrega: política C++ com sysfs sintético; disputa entre processos,
saída de proprietário da concessão, pressão de VRAM/atividade, telemetria/configuração
inválidas, cálculo de pausa, estado privado, sincronização/cancelamento no binding;
API em processo isolado com porta efêmera loopback de teste. A biblioteca do
container carregou e leu métricas reais. Não houve benchmark neural ou validação
de qualidade/desempenho com o controle habilitado. Regressões existentes de
inferência, transcrição e fidelidade foram executadas sem carregar modelos reais.

### Ativação operacional pendente

Depois de medir o custo real e drenar as filas, a próxima inicialização pode usar:

```bash
export SISTER_GPU_CONTROL_ENABLED=1
export SISTER_GPU_DRM_CARD=card1
export SISTER_GPU_DUTY_PERCENT=80
export SISTER_GPU_RESERVE_MIB=2048
export SISTER_GPU_ADMIT_BELOW_PERCENT=90
# Executar a entrada canônica somente na janela de manutenção com filas drenadas:
# scripts/run_all.sh
```

`card1` é a placa dedicada observada neste ambiente, não um mapeamento HIP
universal. A implantação precisa manter uma GPU visível e confirmar que a placa
DRM selecionada corresponde à inferência; em outro equipamento, não copiar esse
valor sem verificar. Alterar ambiente não muda o worker já iniciado. O health
novo informa `busy` e `gpu_control.enabled` como configuração do processo;
registro de execução/concessão na API permite conferir seu uso real. Desativar
usa `SISTER_GPU_CONTROL_ENABLED=0` na próxima inicialização ociosa. Não suspender
nem matar uma inferência ativa para aplicar ou reverter a política.
