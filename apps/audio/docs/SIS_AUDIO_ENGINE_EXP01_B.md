# SIS AUDIO Intelligence — EXP01-B

Incremento sobre 7a6c89b5ae29dbdb9745a2c09e41f3b30ed0c34d. Requer a migração local EXP01-A já validada; não instala pacotes nem substitui engine.py.
A página audio-intelligence.html é ligada ao Sound Lab existente. A mesma porta de áudio atende os quatro endpoints privados, sem novo listener ou serviço de orquestração Python.

## Operação Fedora

Na raiz do Studio:

    test -f services/audio/engine.py
    test -x var/audio/intelligence/.venv-rocm/bin/python
    PYTHON="$PWD/var/audio/intelligence/.venv-rocm/bin/python" bash services/audio/tests/run_exp01b.sh
    cmake -S apps/audio -B apps/audio/build -G Ninja
    cmake --build apps/audio/build --target sister_audio sister_studio_gateway sister_gpu_control -j 2
    ctest --test-dir apps/audio/build --output-on-failure

Apenas após drenar trabalhos existentes, reinicie o processo de áudio com
`SISTER_AUDIO_PORT=18013 bash apps/audio/scripts/serve.sh` (se o Studio usar outra porta, preserve-a).
Se necessário use o gerenciador local já adotado para o processo. Não reinicie Fedora.
Abra http://127.0.0.1:18013/sound-lab.html e selecione SIS AUDIO Intelligence.
O gateway bloqueia expressamente a API EXP01-B; LAN continua servindo as funcionalidades anteriores.
O modo local exige Host/Origin local e cabeçalho X-SIS-Audio. Não é autenticação multiusuário.
O flag SISTER_SOUND_LAB_ENABLED=0 também desativa a API nova.

## Modelo e recursos

O worker importa exclusivamente o AudioEngine local validado por Pedro, cujo contrato é
AudioEngine().analyze(path, prompt), .gpu com índice gfx1100. Python 3.12,
torch 2.10.0+rocm7.1, torchvision 0.25.0+rocm7.1, torchaudio 2.10.0+rocm7.1,
accelerate 1.16.0, transformers 5.27.1, librosa 1.0.1. O engine existente deve
selecionar gfx1100, exigir 18 GiB livres, carregar Qwen2-Audio-7B-Instruct FP16 com
device_map explícito, eager, use_kernels=False e local_files_only=True.
O worker força HF_HUB_OFFLINE e TRANSFORMERS_OFFLINE, retira HSA_OVERRIDE_GFX_VERSION
e mantém HF_HOME explícito quando fornecido, ou usa a pasta transformers_cache
ao lado de dev (layout Fedora informado). Nenhum download. Triton em quarentena não é usado.
pip check continuará apontando triton-rocm ausente: ambiente funcional parcial, não íntegro.

Uma tarefa por vez, uma sessão por processo C++. Modelo carrega sob demanda, permanece
residente enquanto utilizado e é descartado após 180 s ociosos (empty_cache; contexto
HIP pode permanecer). Liberar VRAM encerra e recolhe o processo, não interrompe tarefas
ativas. Uma tarefa tem watchdog de 600 s; reenvie se o worker falhar. O status
resident_process informa o processo e não garante pesos na VRAM.
GPU control é opt-in: SISTER_GPU_CONTROL_ENABLED=1, SISTER_GPU_DRM_CARD=cardN
da Navi31 (confirme vendor 0x1002/device 0x744c em /sys/class/drm).
Usa a biblioteca existente e var/run/gpu, retém lease durante residência, aplica
pacing entre inferências, não bloqueia Ollama/outros processos não cooperativos.
Não há preempção nem pacing dentro de generate. Sem controle, reserve GPU manualmente.
Um encerramento forçado libera o lock/VRAM via OS/driver; o relatório de telemetria
do controlador pode permanecer desatualizado até a próxima aquisição.

## Entrada, saída e privacidade

Só WAV PCM16 RIFF, mono/estéreo, 8–96 kHz, 30 segundos, 8 MiB, prompt não vazio
até 1000 caracteres. Arquivo original não é alterado. Waveform no navegador é
prévia; após processamento, os picos são calculados no áudio original.
DSP determinístico: duração, RMS/pico lineares, média da potência dos canais,
remoção DC, janela Hann, FFT dominante, centroide de potência e resolução FFT.
A frequência dominante não implica fundamental musical nem identificação da fonte.
Silêncio sem energia espectral tem frequência e centroide indefinidos.
O JSON SIS AUDIO IR v1 (contracts/sis_audio_ir_v1.json) distingue evidências
das hipóteses do modelo; erro semântico preserva DSP. Exportação explícita
pelo navegador. VOICE e MUSIC são apenas campos reservados no contrato.

C++ cria diretório privado 0700 session-* sob var/audio/intelligence; o worker
apaga áudio e pergunta após análise, guarda somente último resultado até nova
tarefa ou unload. Reinício normal/stop remove sessão gerenciada. Crash abrupto
pode deixar sessão residual, que contém dados privados: após confirmar ausência
do processo intelligence_worker.py, remova manualmente somente sessões
identificadas, nunca wheelhouse, recovery ou quarantine.
O identificador aleatório por trabalho protege resultado de outras abas
acidentais, não constitui credencial contra processos locais hostis.
Não disponibilizar a API por proxy reverso ou gateway sem revisão de autenticação.

O histórico da bancada é salvo no IndexedDB do navegador em projetos locais.
Cada projeto inclui WAV, edição, último resultado e análises anteriores; reabrir
restaura o arquivo e permite continuar. Renomear e excluir projetos, corrigir
perguntas e excluir análises operam nesse armazenamento. Não existe histórico
compartilhado entre navegadores. Limpar dados do site elimina o histórico.

## Validação

Script run_exp01b.sh: teste NumPy real em CPU, teste C++20 real IPC com executor
Python, duas tarefas DSP consecutivas, limites de admissão, origem, token e
unload, análise semântica simulada (não GPU) e sintaxe JavaScript.
No Fedora testar o WAV migrado na interface: ouvir, medir ~440 Hz se o tom
do arquivo for 440 Hz; perguntar, repetir sem recarregar, exportar IR, liberar
VRAM e conferir telemetria antes/depois. Repetir recursos legados do Sound Lab.
O resultado semântico anterior "aparelho saindo do modo de espera" é hipótese
e não confirma identificação correta do tom.

Sem alteração de cache, ambiente, constraints, wheelhouse ou código engine.py.
Sem reinício de sistema, operação Git remota ou sis-commit.
