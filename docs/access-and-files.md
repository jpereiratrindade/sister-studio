# Acesso, propriedade e gestão de arquivos

## Identidade confiável

O gateway C++20 valida o cookie de sessão no registro de identidade. Cabeçalhos
`X-Sister-User-Id` recebidos do cliente são descartados. Após a autenticação, o
gateway encaminha aos módulos internos somente o identificador obtido da sessão.

O registro pode ser o cadastro legado do Sister-Studio ou a autoridade SisTer.
Na federação, o gateway consulta `/api/me` somente em portas locais previamente
configuradas, remove todos os cabeçalhos `X-Sister-*` fornecidos pelo cliente e
injeta UUID, papel e autoridade validados. A senha nunca atravessa essa
fronteira.

Os adaptadores não são interfaces públicas e permanecem ligados a loopback.

## Composição

Cada composição é persistida em:

```text
var/audio/generated/<user_id>/<generation_id>.{json,mid,wav,ogg}
```

A API lista, baixa e exclui somente gerações do proprietário. O manifesto JSON
permite recuperar a biblioteca após reiniciar o processo.

## Voz

Metadados de perfis e locuções são vinculados ao usuário no PostgreSQL.

```text
var/pocket-tts/voices/<user_id>/
var/pocket-tts/outputs/<user_id>/
```

A biblioteca separa arquivos gerados de perfis carregados. A ação **Suprimir
padrão** remove apenas perfis personalizados da conta; vozes nativas são
protegidas e locuções já produzidas permanecem disponíveis.

## Vídeo

Cada conta recebe um workspace completo:

```text
var/video/users/<user_id>/
├── project.json
├── assets/
└── output/
```

Projeto, imagens, narração, trilha, SRT, estado do render e MP4 são resolvidos
dentro desse diretório. O workspace legado é copiado para a primeira conta
autenticada após a atualização e não é compartilhado com as demais.

## Exclusão

A exclusão exige sessão válida e correspondência de proprietário. Caminhos são
resolvidos dentro da raiz prevista do usuário antes da remoção. Uma consulta a
um identificador pertencente a outra conta responde como arquivo inexistente,
sem revelar sua existência.
