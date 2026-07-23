# ADR-001 — Stack do MVP musical

## Status

Aceita em 2026-07-23.

## Decisão

- C++20 para domínio, geração, MIDI e servidor HTTP;
- servidor HTTP POSIX mínimo, restrito a `127.0.0.1`;
- JSON de entrada interpretado por uma camada pequena e validada;
- exportador Standard MIDI File tipo 1 implementado localmente;
- HTML, CSS e JavaScript sem framework;
- Web Audio para a prévia, usando os mesmos eventos entregues pelo backend;
- processo único para API e arquivos estáticos;
- arquivos MIDI temporários em `generated/`.

## Motivos

O MVP precisa compilar offline, ser pequeno e manter as regras musicais
testáveis. Não introduzir dependências externas reduz o atrito no Fedora
Silverblue e permite validar primeiro o fluxo completo.

## Consequências

O servidor não pretende substituir uma biblioteca HTTP de produção. Antes de
exposição pública, concorrência, autenticação ou múltiplos usuários, a camada
HTTP deverá ser substituída. A prévia no navegador é deliberadamente simples e
não é um sintetizador General MIDI completo.
