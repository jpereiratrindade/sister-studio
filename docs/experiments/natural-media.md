# Experimento de mídia natural

Esta linha valida melhorias de áudio e vídeo sem alterar o comportamento
estável da `v0.2.1`. Os perfis novos são opcionais e a síntese e o render
anteriores continuam disponíveis.

## Áudio instrumental

O perfil `classic` usa o sintetizador C++20 interno. O perfil `soundfont`
entrega o MIDI gerado ao FluidSynth, usando o banco indicado por
`SISTER_AUDIO_SOUNDFONT`. A API só anuncia o perfil como disponível quando o
executável e um arquivo `.sf2` ou `.sf3` válido existem.

No Fedora Silverblue, `scripts/bootstrap_natural_audio.sh` cria o Toolbx
`sister-studio-media`, instala somente os pacotes de runtime e copia o
FluidR3 GM para `var/models/soundfonts/`. A imagem rpm-ostree e sua pilha Mesa
não são alteradas.

Os conjuntos disponíveis são Studio, Acústico, Jazz, Orquestral, Pop, Rock,
Blues, Câmara, Folk, Brasileiro e Eletrônico. Cada conjunto associa seis
camadas controláveis — bateria, percussão auxiliar, baixo, harmonia, melodia e
textura/contramelodia — a programas General MIDI coerentes. Ativação e volume
pertencem ao mesmo canal do mixer. O motor C++ publica a associação canônica em
`GET /api/ensembles`; a interface não decide os instrumentos de forma
independente. A qualidade final depende do banco SoundFont selecionado.

A exploração harmônica combina tonalidade e escala com progressão, registro,
voicing e tensão. Esses parâmetros pertencem ao pedido de geração, são
preservados no histórico e também são preenchidos pelos presets. O mesmo
conjunto e a mesma seed permanecem determinísticos quando todos os parâmetros
harmônicos coincidem.

Modelos e bancos ficam em `var/models/`, não são enviados ao SisTer e não são
incluídos no Git. Os metadados da geração registram o perfil e apenas o nome do
banco, nunca seu caminho local.

## Vídeo

O perfil `standard` preserva o pipeline atual. O perfil `enhanced` acrescenta,
na finalização pelo FFmpeg:

- redução moderada de ruído com `hqdn3d`;
- recuperação de nitidez com `unsharp`;
- interpolação de movimento com `minterpolate`, dobrando o FPS e respeitando o
  limite de 120 FPS.

O processamento é local, determinístico e não envia imagens, voz, legendas ou
vídeos a terceiros. Ele consome mais CPU e deve ser comparado ao perfil padrão
antes de uso em produção.

## Critérios de homologação

- comparar os dois perfis com os mesmos parâmetros e a mesma seed;
- verificar duração, sincronismo, artefatos, tamanho e tempo de processamento;
- registrar nome e licença do SoundFont testado;
- manter a `v0.2.1` como referência até a aprovação explícita;
- não promover a versão alfa automaticamente para produção.
