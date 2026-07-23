# Estúdio Pocket TTS

Adaptador de síntese e clonagem local de voz do Sister-Studio. O cadastro,
a sessão e a administração de usuários são compartilhados pela plataforma.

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

Na plataforma completa, use `../../scripts/run_all.sh`; o adaptador fica em
`127.0.0.1:18043` e é acessado externamente somente pelo gateway em `/voz/`.

No primeiro acesso ao Sister-Studio, a tela central de login cria a conta
administradora. Depois, o administrador usa **Usuários** no cabeçalho comum
para cadastrar contas válidas em Composição, Voz e Vídeo.

## Microfone em outro computador

O navegador só permite `getUserMedia()` em uma origem segura. Para usar gravação pela rede:

1. acesse a URL `https://IP:8443` mostrada pelo `run.sh`;
2. antes do HTTPS, abra o endereço **Preparar navegador remoto** exibido pelo `run.sh` e baixe o certificado (normalmente `http://IP:8088`);
3. no Firefox, abra **Configurações → Privacidade e Segurança → Certificados → Ver certificados → Autoridades → Importar**;
4. importe `pocket-tts-local-ca.crt` e autorize a identificação de sites;
5. reabra o endereço e permita o microfone quando solicitado.

O certificado também fica disponível em `certs/ca.crt` na máquina servidora.

## Persistência e isolamento

- perfis de voz: `../../var/pocket-tts/voices/<user_id>/`;
- áudio e legenda: `../../var/pocket-tts/outputs/<user_id>/`;
- ambiente Python: `../../var/venvs/voice/`;
- modelos de inferência: `../../var/models/huggingface/`;
- usuários, sessões, autoria e metadados: PostgreSQL;
- senhas: Argon2id;
- sessão: token opaco em cookie `Secure`, `HttpOnly` e `SameSite=Strict`.

`GET /api/files` lista os perfis carregados e as locuções geradas da conta.
`DELETE /api/files/uploaded/{id}` e
`DELETE /api/files/generated/{id}` removem apenas registros pertencentes ao
usuário autenticado e seus respectivos arquivos.

Ao selecionar um perfil personalizado no estúdio, a ação **Suprimir padrão**
remove o perfil carregado da conta. Vozes nativas não exibem essa ação e
locuções geradas anteriormente são preservadas.

Os arquivos anteriores à implantação multiusuário são vinculados à primeira conta administradora quando possível.

## Configuração opcional

```bash
PORT=9443 DB_PORT=55434 ./run.sh
```

Também podem ser definidos `HOST`, `DB_NAME`, `DB_USER`, `DB_PASSWORD`, `DB_CONTAINER`, `DB_VOLUME` e `SESSION_HOURS`.

## Licença

Este adaptador integra o Sister-Studio e é distribuído sob `GPL-3.0-only`.
Consulte [a licença do monorepo](../../LICENSE).
