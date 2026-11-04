# Arquitetura

```text
Navegador
   |
   v
   |-- Composição HTTP :18013 [C++20]
   |-- Estúdio de Voz HTTPS :18043 [FastAPI]
   |      |-- validação e FFmpeg -> referência WAV canônica privada
   |      `-- inferência -> artefato derivado Pocket-TTS/PyTorch
   `-- Estúdio de Vídeo HTTP :18014 [Flask/FFmpeg]
          |-- cenas, movimentos e legendas
          `-- renderização MP4
```

O shell C++20 de composição é a entrada recomendada. Os módulos de inferência e
renderização são acessados diretamente na LAN e mantêm APIs e dados separados.

## Decisões

1. Monorepo para mudanças atômicas de interface, contrato e adaptador.
2. Um processo por responsabilidade, iniciado por um ciclo operacional único.
3. Dados persistentes separados do código em `var/`.
4. Portas e proprietários declarados em um registro central.
5. Migração não destrutiva; as origens só serão arquivadas após homologação.
6. Um identificador técnico local e estável para as três funcionalidades.
7. Sem autenticação: a fronteira de confiança é a própria rede local.
8. Identidades declaradas por clientes são ignoradas no modo operacional.
9. Arquivos permanecem sob um workspace local; metadados de Voz ficam no PostgreSQL.

## Propriedade dos dados

```text
var/
|-- audio/generated/<local_id>/
|-- pocket-tts/voices/<local_id>/
|-- pocket-tts/outputs/<local_id>/
`-- video/users/<local_id>/
```

Todo dispositivo aceito na LAN opera sobre esse mesmo workspace. Consulte
[acesso e gestão de arquivos](access-and-files.md).
