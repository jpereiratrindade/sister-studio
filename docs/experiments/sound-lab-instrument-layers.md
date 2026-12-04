# Sound-Lab — laboratórios instrumentais e composição por camadas

Proposta experimental incremental 0.1.0. Base: `experiment/sound-lab-exp01`.
Não altera o contrato `SIS-SOUND-SCORE` nem o renderer de percussão existente.
O nome dos experimentos é provisório (a branch já tem outras etapas EXP03).

## Entrega

- Seções independentes: Percussão (existente), Contrabaixo e Composição por camadas.
- Contrabaixo: piano roll cromático, tabela de notas, síntese procedural original
  de quatro cordas (E1–G4), monofônica, exportação WAV/JSON e importação JSON.
- Composição: seleção de percussão do acervo existente, importação de partituras,
  cópia do contrabaixo atual, sobreposição por compasso, ganho, pan, mute,
  reprodução e exportação WAV/JSON. Cada camada incorpora uma cópia da partitura.
- Primeira versão: arquivos JSON exportados/importados são o acervo de bass e
  arranjos; não há CRUD persistente no servidor para esses dois novos domínios.
  A percussão mantém o acervo original. Não há MIDI, SoundFont melódico,
  tablatura, arrastar clipes, solo, gravação ou edição de articulações nesta fase.

## Contratos

`SIS-SOUND-BASS` versão `0.1.0`: `title`, `instrument=bass`,
`timbre=procedural-finger-v1`, `timing`, `bar_count`, `notes` (objetos com
`step` absoluto base zero, `pitch` MIDI 28–67, `velocity` 1–127,
`duration_steps`). Notas não sobrepostas, podem cruzar compassos.

`SIS-SOUND-ARRANGEMENT` versão `0.1.0`: `title`, `timing`, `bar_count`,
`layers` (objetos com `kind=bass|percussion`, `start_bar` base um,
`gain` 0–1, `pan` -1–1, `mute`, `score` completo). O BPM, compasso e grade
precisam coincidir em todas as fontes. Nenhuma adaptação implícita de tempo.
O primeiro clipe adicionado configura a grade do arranjo. Para repetir, adicione
outra camada e altere o compasso inicial. Cada partitura é renderizada localmente;
PCM estéreo 16 bits 44,1 kHz, mixagem com atenuação global somente se necessário.
A atenuação e hash WAV são retornados nos cabeçalhos HTTP. O legado conserva
suas próprias políticas de renderização e de bancos.

Limites novos: 64 compassos, 120 s, oito camadas, 480 segundos agregados de
camadas, 2048 notas de bass, 256 KiB por requisição, profundidade JSON existente.
A fase inicial prioriza duração e memória limitadas. O resultado não promete
reprodução bit a bit entre diferentes arquiteturas, versões de bibliotecas ou
bancos de amostras. Bancos externos continuam necessários para partituras que os
referenciam; o JSON não embute seus arquivos.

## API

POST `/api/sound-lab/bass/validate`, `/api/sound-lab/bass/render`,
`/api/sound-lab/arrangement/validate`, `/api/sound-lab/arrangement/render`.
Validação devolve `score`; render devolve WAV. Reutiliza o controle de origem,
workspace, lock e limites do Sound-Lab. Nenhuma dependência adicional.

## Aplicação e verificação

```bash
git status --short
git switch experiment/sound-lab-exp01
git apply --check /caminho/sound-lab-instrument-layers-v0.1.0.patch
git apply /caminho/sound-lab-instrument-layers-v0.1.0.patch
git diff --check
cmake -S apps/audio -B apps/audio/build -G Ninja
cmake --build apps/audio/build --parallel 2
ctest --test-dir apps/audio/build -R sister_sound_lab --output-on-failure
```

Após testes, reinicie a instalação com `./sister restart` e acesse Sound Lab.
Abra Contrabaixo, clique em Exemplo original, prepare e ouça, exporte JSON.
Adicione ao arranjo, selecione uma percussão salva de BPM/grade compatíveis,
ajuste início, ganho, pan e mute, ouça, exporte o arranjo e reimporte. Verifique
que um projeto de percussão anterior ainda funciona sem alteração sonora.

## Próximos incrementos

Acervo persistente com revisões e identidade, adaptador FluidSynth melódico
reaproveitando o núcleo musical, exportação MIDI, tablatura e braço, seleção de
timbres, e catálogo tipado para outras famílias instrumentais. Só promover o
experimento após validação sonora, testes HTTP e inspeção visual no navegador.
