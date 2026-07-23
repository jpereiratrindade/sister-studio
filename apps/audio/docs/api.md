# API local

- `GET /api/health`: saúde, versão e formatos disponíveis.
- `GET /api/presets`: presets Minimal, Ambient e Upbeat.
- `POST /api/generations`: valida e gera uma composição.
- `GET /api/generations`: lista somente as composições do usuário autenticado.
- `GET /api/generations/{id}`: metadados e eventos.
- `GET /api/generations/{id}/midi`: download MIDI.
- `GET /api/generations/{id}/wav`: PCM estéreo 16-bit/44,1 kHz determinístico.
- `GET /api/generations/{id}/ogg`: OGG Vorbis quando o FFmpeg está disponível.
- `DELETE /api/generations/{id}`: remove metadados e arquivo temporário.

O servidor aceita no máximo 1 MiB por requisição e nunca recebe caminhos de
arquivo do usuário.

O gateway remove identidades fornecidas pelo cliente e encaminha
`X-Sister-User-Id` apenas após validar a sessão. Cada composição é persistida
em `var/audio/generated/<user_id>/`; consulta, download e exclusão usam esse
mesmo proprietário.
