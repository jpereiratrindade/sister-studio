# Acesso, propriedade e gestão de arquivos

## Workspace local

O Studio opera sem contas, senhas ou sessões. Os processos recebem um UUID
técnico fixo por `SISTER_STUDIO_LOCAL_USER_ID`; cabeçalhos de identidade enviados
por clientes não escolhem o workspace operacional.

Os três módulos são interfaces de LAN. Qualquer dispositivo que alcance as
portas pode operar sobre os mesmos dados; o isolamento é feito pela rede, não
por usuário da aplicação.

## Composição

Cada composição é persistida em:

```text
var/audio/generated/<local_id>/<generation_id>.{json,mid,wav,ogg}
```

A API lista, baixa e exclui as gerações do workspace local. O manifesto JSON
permite recuperar a biblioteca após reiniciar o processo.

## Voz

Metadados de perfis e locuções são vinculados ao identificador técnico local no
PostgreSQL.

```text
var/pocket-tts/voices/<local_id>/
var/pocket-tts/outputs/<local_id>/
```

Cada novo perfil mantém uma referência canônica privada
`<profile_id>.reference.wav` e artefatos derivados por motor. A referência
permite comparar motores sem reenviar nem degradar a amostra. Ela permanece
somente no workspace local e é removida junto com o perfil.

A biblioteca separa arquivos gerados de perfis carregados. A ação **Suprimir
padrão** remove apenas perfis personalizados do workspace; vozes nativas são
protegidas e locuções já produzidas permanecem disponíveis.

## Vídeo

O Studio mantém um workspace de vídeo:

```text
var/video/users/<local_id>/
├── project.json
├── assets/
└── output/
```

Projeto, imagens, narração, trilha, SRT, estado do render e MP4 são resolvidos
dentro desse diretório. O workspace legado é copiado para o identificador local
na primeira execução.

## Exclusão

A exclusão é permitida a qualquer cliente da LAN. Caminhos continuam sendo
resolvidos dentro da raiz prevista do workspace antes da remoção.
