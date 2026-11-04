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

## Chatterbox V3 PT-BR experimental

O candidato PT-BR usa ambiente e pesos isolados do Pocket TTS:

```bash
../../scripts/bootstrap_chatterbox.sh
../../scripts/benchmark_voice_engines.sh /caminho/referencia.wav "Texto de teste."
```

Código, ambientes, pesos, referências e resultados ficam sob `var/`. O adapter
fixa a revisão oficial do Space e sempre grava áudio com watermark PerTh. Ele
ainda não substitui o Pocket TTS nem aparece como motor padrão do produto.

## GPU AMD ROCm e Qwen3-TTS

A Radeon RX 7900 XTX pode usar o runtime isolado ROCm 7.2.1:

```bash
../../scripts/bootstrap_voice_rocm.sh
../../scripts/run_voice_rocm.sh python engines/qwen3_tts.py --describe
```

A imagem local inclui Chatterbox e `Qwen/Qwen3-TTS-12Hz-1.7B-Base`. Pesos e
cache permanecem sob `var/models/`. Qwen exige áudio e transcrição exata da
referência. O runtime GPU é experimental e não é iniciado automaticamente.

Nos testes locais iniciais, Chatterbox ROCm não superou o caminho CPU por causa
do decoder S3Gen/MIOpen. Qwen funcionou em BF16/SDPA, mas apresentou alta
latência sem FlashAttention compatível. Nenhum deles deve virar padrão antes de
um worker persistente e novo benchmark.
- modelos de inferência: `../../var/models/huggingface/`;
- proprietário técnico e metadados: PostgreSQL.

`GET /api/files` lista os perfis carregados e as locuções do workspace local.
`DELETE /api/files/uploaded/{id}` e
`DELETE /api/files/generated/{id}` removem apenas registros pertencentes ao
usuário autenticado e seus respectivos arquivos.

Ao selecionar um perfil personalizado no estúdio, a ação **Suprimir padrão**
remove o perfil carregado do workspace. Vozes nativas não exibem essa ação e
locuções geradas anteriormente são preservadas.

Os arquivos anteriores são vinculados ao identificador técnico local quando possível.

## Configuração opcional

```bash
PORT=9443 DB_PORT=55434 ./run.sh
```

Também podem ser definidos `HOST`, `DB_NAME`, `DB_USER`, `DB_PASSWORD`, `DB_CONTAINER`, `DB_VOLUME` e `SESSION_HOURS`.

## Licença

Este adaptador integra o Sister-Studio e é distribuído sob `GPL-3.0-only`.
Consulte [a licença do monorepo](../../LICENSE).
