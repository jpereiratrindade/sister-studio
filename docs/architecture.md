# Arquitetura

```text
Navegador
   |
   v
Sister-Studio Gateway HTTPS :8443  [C++20 · bind 0.0.0.0]
   |-- identidade, sessão e autorização -> PostgreSQL :55433
   |-- composição, MIDI, WAV e OGG
   |-- contrato e estado dos módulos
   |-- Estúdio de Voz -> Voice Adapter :18043 [FastAPI · loopback]
   |      |-- validação e FFmpeg -> WAV canônico
   |      `-- inferência -> Pocket-TTS/PyTorch
   `-- Estúdio de Vídeo -> Video Adapter :18014 [Flask/FFmpeg · loopback]
          |-- cenas, movimentos e legendas
          |-- importação de voz e trilha
          `-- renderização MP4
```

O gateway C++20 é a entrada do produto. Os adaptadores Python de inferência e
renderização são detalhes de infraestrutura isolados por APIs e contratos de
mídia. Essa fronteira permite substituir os runtimes sem alterar o domínio.

## Decisões

1. Monorepo para mudanças atômicas de interface, contrato e adaptador.
2. Um processo por responsabilidade, iniciado por um ciclo operacional único.
3. Dados persistentes separados do código em `var/`.
4. Portas e proprietários declarados em um registro central.
5. Migração não destrutiva; as origens só serão arquivadas após homologação.
6. Uma autoridade de identidade e uma sessão para todas as funcionalidades.
7. O gateway bloqueia páginas e APIs antes de encaminhá-las aos motores internos.
8. O gateway descarta identidades declaradas pelo cliente e injeta a identidade
   validada para os módulos internos.
9. Arquivos e workspaces são particionados por `user_id`; metadados de Voz
   permanecem no PostgreSQL.

## Propriedade dos dados

```text
var/
|-- audio/generated/<user_id>/
|-- pocket-tts/voices/<user_id>/
|-- pocket-tts/outputs/<user_id>/
`-- video/users/<user_id>/
```

Listagem, download e exclusão verificam o mesmo proprietário. Consulte
[acesso e gestão de arquivos](access-and-files.md).
