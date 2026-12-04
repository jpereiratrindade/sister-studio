# Sound Lab EXP03-A/B — Bancos instrumentais locais

## Escopo

Primeira implementação de interpretação amostrada, com seleção independente do tema visual. Os motores `procedural-0.1.0` e `procedural-0.2.0` preservam o caminho de síntese anterior. Não altera Composição, Podcast, Voz, Vídeo ou SSA-K.

O novo motor `sample-0.1.0` lê oito amostras PCM WAV de um banco local. Compartilha agendamento, duração, corte de caudas, silêncio absoluto, ganho e panorama com a interpretação existente. A intensidade modifica o ganho linearmente; não há humanização, multicamadas, round robin, choke automático, modelagem física ou efeitos adicionais nesta versão. O master de saída continua WAV PCM16 estéreo 44,1 kHz. A soma do motor amostrado recebe atenuação global apenas quando ultrapassa a unidade; o fator é exposto em `X-Sound-Lab-Sample-Attenuation` na resposta de renderização. A política consta também na proveniência.

## Instalação de um banco

A geração é uma operação local e explícita do operador. Não há download, acesso a URL, comando executado a partir de uma partitura nem redistribuição de samples de terceiros pelo patch. Instale o banco com o mesmo usuário que executa o Studio. O Python utiliza a biblioteca dinâmica FluidSynth para renderizar notas isoladas de um banco SF2/SF3 GM, sem reverb ou chorus. Alternativamente, importa WAVs locais autorizados. Não requer bindings Python externos.

Na raiz do repositório:

```bash
find /usr/share/sounds /usr/share/soundfonts -type f \( -iname '*.sf2' -o -iname '*.sf3' \) 2>/dev/null
```

Escolha o arquivo realmente disponível e confirme sua licença. Exemplo de comando (substituir a variável e a licença pelos valores reais):

```bash
SF=/caminho/para/banco.sf2
python3 apps/audio/scripts/build_sound_lab_kit.py \
  --soundfont "$SF" --name 'SoundFont GM' --license 'Licença do banco utilizado'
```

Para amostras próprias, utilize `--wav-dir /diretorio/autorizado` no lugar de `--soundfont`. O diretório deve conter `kick.wav`, `snare.wav`, `hat_closed.wav`, `hat_open.wav`, `tom.wav`, `floor_tom.wav`, `crash.wav`, `rim.wav`. PCM16, 44.1 kHz, mono ou estéreo; mono é duplicado para estéreo. Os limites de duração, respectivamente, são 0.7, 0.3, 0.09, 0.5, 0.5, 0.8, 1.5 e 0.12 segundos. Samples mais longos são rejeitados pelo importador WAV; a geração SF2/SF3 usa essas janelas explicitamente. O estágio posterior de release é aplicado pelo renderizador.

Os bancos ficam em `var/sound-lab-kits` por padrão ou no diretório absoluto configurado em `SISTER_SOUND_LAB_KITS`, que deve ser o mesmo para o instalador e o servidor. Mantenha backups dos bancos usados em projetos; não substitua arquivos existentes, nem envie arquivos derivados de bancos terceiros ao GitHub sem verificar direitos de distribuição. O ID inclui o SHA-256 do pacote inteiro. O pacote `SISKIT01` inclui manifesto versionado e oito WAVs canônicos, com seus hashes. Metadados de licença são declarações do operador, não verificação jurídica automática. O banco é limitado a 1 MiB; o catálogo exibe no máximo 32 bancos válidos dentre os primeiros 256 itens examinados. Diretórios e arquivos de banco não podem ser links simbólicos finais. A instalação não cria caminhos acessíveis por URL arbitrária.

## Uso

1. Atualize a página do Sound Lab após a instalação do banco.
2. Importe a partitura original e confirme a importação.
3. Selecione **Banco instrumental** no editor. O tema visual permanece independente.
4. Clique no instrumento para uma amostra isolada ou em **Preparar e ouvir** para a composição.
5. Exporte WAV e salve o projeto. O JSON editável identifica o motor e o banco, e o documento fonte permanece intacto. A remoção de um banco torna sua interpretação indisponível; não há fallback silencioso.

## Contrato aditivo

A partitura continua `SIS-SOUND-SCORE`, versão `0.1.0`. Para selecionar um banco amostrado explicitamente, use `engine: "sample-0.1.0"` e `render.instrument_bank: "sample-kit-v1-<sha256>"`. O identificador é obtido da instalação ou de GET `/api/sound-lab/capabilities` (`instrument_banks`). O banco procedural usa `procedural-drums-v1`. Uma troca explícita para o banco procedural usa a versão 0.2.0; a partitura legada não modificada continua na versão original. O backend rejeita um banco incompatível com o motor, um banco ausente ou com hash divergente.

## Homologação

```bash
cmake -S apps/audio -B apps/audio/build -G Ninja
cmake --build apps/audio/build --parallel 2
ctest --test-dir apps/audio/build -R 'sister_sound_lab' --output-on-failure
ctest --test-dir apps/audio/build --output-on-failure
```

O teste HTTP cria um banco sintético próprio em um diretório isolado, sem precisar do FluidSynth. Exercita catálogo, duração, determinismo, diferenças em relação ao procedural, silêncio, cortes, panorama, persistência, preservação da fonte, rejeição de banco ausente/adulterado e caminho arbitrário. O teste de 182 compassos é executado quando o patch de partituras longas está presente; caso contrário, é explicitamente pulado. Não altera os limites operacionais existentes. O orçamento da síntese por amostras usa as mesmas janelas máximas do motor procedural.

## Experimento A/B

Use `apps/audio/web/assets/sound-lab/killer_bunny_groove_original.json`. Renderize a fonte original com o banco procedural e exporte o WAV. Selecione o banco amostrado, sem alterar nenhuma nota, e exporte uma segunda versão. Ouça com volume percebido equivalente. Compare ataque, timbre, decaimento, dinâmica e naturalidade. Os WAVs devem ter duração idêntica e preservar o intervalo de silêncio intencional. A escuta comparativa é indispensável: um banco GM não garante por si só qualidade acústica profissional.

Registre no `EXP03_AB_REPORT.md` local os hashes dos WAVs, identificação do banco, versão do FluidSynth, versão do Studio, tempo de renderização, eventuais limitações e resultado da escuta. O patch não contém esse relatório de homologação, que depende do ambiente real.
