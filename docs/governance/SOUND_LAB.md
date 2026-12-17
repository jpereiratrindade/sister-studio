# Sound Lab 0.1

A plataforma abre em `/`. Composição abre em `/composition.html`; Sound Lab em
`/sound-lab.html`, na porta existente 18013. Links dos três shells usam o host
atual. Seção experimental na branch `experiment/sound-lab-exp01`.

Crie um projeto, clique nos passos, escolha a intensidade da próxima nota e
salve. Clique no nome do instrumento para escutar seu timbre. Use o seletor para
navegar pelos compassos. A reprodução destaca os passos do compasso exibido.
Título é editável; salvar atualiza o registro com versão otimista. Duplicar cria
uma partitura independente; excluir pede confirmação e remove só esse registro.
Não há autosave: rascunhos ficam na aba e alterações pendentes geram aviso de saída.

Importe um JSON SIS-SOUND-SCORE 0.1.0 pelo seletor de arquivo. O motor valida antes
de abrir, salvar ou renderizar. Exportar JSON gera partitura portável; exportar
WAV gera estéreo PCM 16 bits 44,1 kHz. A reprodução usa o próprio WAV do motor,
sem síntese aproximada paralela no navegador. Downloads não são apagados ao
excluir o projeto. Não há importação de WAV/samples nesta versão.

`silence: true` exige faixas vazias e interrompe caudas anteriores. A duração
exportada é exatamente a musical em quadros arredondados; não acrescenta caudas.
A mesma partitura, semente e build/plataforma geram bytes idênticos. libm pode
variar entre plataformas; não há promessa de identidade binária entre sistemas.
Instrumentos/versão do motor ficam na partitura. Campos extras são metadados
inertes sujeitos ao limite total; não são executados ou usados para acesso externo.

Use `SISTER_SOUND_LAB_ENABLED=0` no ambiente do áudio e reinicie somente seu shell
para desativar a API. A interface permanece acessível com mensagem de erro.
Não reinicie o worker de inferência por alterações nesta seção. Ativar não muda
controle, limites ou agendamento de GPU.

Limites: 200 projetos por proprietário, JSON 256 KiB, 1–32 compassos, até 120 s e
2048 eventos e soma de envelopes de até 256 s (limite de CPU); BPM 40–240, denominador 4, passos 4–32 divisíveis pelos tempos.
Limites de texto são em bytes UTF-8. Biblioteca é local e vinculada ao proprietário
técnico já configurado, na implantação LAN sem login existente.

`Pulso azul` é demonstração nova: não representa o áudio original do EXP01. Os
arquivos de referência mencionados na proposta não foram recebidos. Comparação
acústica com esse experimento permanece dependente desses arquivos.

## Integração à base — 17/12/2026

Histórico do Sound Lab integrado até `2894b1e` da branch
`experiment/sound-lab-exp01`, incluindo bateria, bancos instrumentais dinâmicos,
baixo independente e arranjos em camadas. Animation e Aprendizagem permanecem
na mesma base; a home reúne sete módulos. `packages/ui/studio-navigation.js`
mantém os destinos no host corrente, com Learning no loopback registrado.
A navegação das nove páginas é verificada por teste de regressão. Não há mudança
de porta, VERSION, banco ou dados dos projetos existentes.

Verificação no navegador Firefox: sete cards na home, bateria com 128 passos
(8 instrumentos × 16 passos), demonstração sintetizada com 18,94737 segundos,
player carregado e editor de baixo/camadas disponível. Dados desse ensaio são
transitórios; capturas e logs ficam sob `var/tests/`, fora do Git.

Gates após a integração: **15/15 CTest** (incluindo Sound Lab, Animation,
Composição, podcast, catálogos, GPU e subprocessos com terminal); **17/17** testes
do adaptador Vídeo; **37/37** testes Node de Voz e **6/6** testes de temas/navegação.
Hash MIDI canônico preservado. Validações de workspace, governança, contratos e
sincronização dos assets concluídas.
