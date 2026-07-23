# Sister-Studio engineering contract

Read `docs/governance/ENGINEERING.md`,
`docs/governance/DATA_PROTECTION.md` and `config/local_resources.json` before
changing ports, persistence, processes, formats, data sharing or module
boundaries.

`apps/audio` is the C++20 product shell and composition engine.
`services/voice` is an isolated Pocket-TTS inference adapter. New orchestration,
integration and domain logic belongs in C++20 unless the model runtime requires
Python. `services/video` is the isolated FFmpeg renderer. Runtime data must stay
under `var/` and must never be committed.
