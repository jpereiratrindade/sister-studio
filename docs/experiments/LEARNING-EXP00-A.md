# LEARNING-EXP00-A — Aprendizagem local

Estado: implementação experimental; homologação no Fedora e Ubuntu pendente.
Base de referência: Sister-Studio 0.3.0-alpha.14. Não altera VERSION.

## Motivação

Partir da experiência de flashcards de mandarim da Eduarda para constituir uma
capacidade reutilizável de aprendizagem, preservando a simplicidade. Sem
inicializar PostgreSQL, PyTorch, Qwen, FFmpeg ou os estúdios existentes.

## Instalação

Fedora convencional (no host, não apenas dentro de Toolbx):

```sh
sudo dnf install gcc-c++ cmake boost-devel sqlite-devel libarchive-devel libxml2-devel curl python3
# opcional, prévia de voz sintética local (não homologada):
sudo dnf install espeak-ng
```

Ubuntu/Debian com Boost >= 1.75 (Ubuntu 24.04 ou mais recente recomendado):

```sh
sudo apt install build-essential cmake libboost-dev libsqlite3-dev libarchive-dev libxml2-dev curl python3
# opcional
sudo apt install espeak-ng
```

Se o Fedora for imutável, avalie a instalação dos runtimes no host antes de
registrar a unidade de usuário; uma compilação dentro do Toolbx não garante que
as bibliotecas compartilhadas estejam disponíveis no host. Não faça layering
sem avaliar a política da instalação. CMake usa Boost header-only (JSON/Beast).

```sh
./sister learning test
./sister learning test '/caminho/Banco_Mandarim_HSK1 (1).xlsx'
./sister learning start
./sister learning open
./sister learning desktop install
```

O teste usa temporários isolados e exige a porta 18015 livre: pare o serviço
antes. `start` compila incrementalmente se o serviço estiver parado; `restart`
recompila mudanças. O atalho usa Chrome/Chromium em modo aplicativo se disponível,
caso contrário abre o navegador padrão. O modo app continua sendo uma interface web.
Fixe o ícone no GNOME pela busca. `./sister learning autostart enable` é opcional.
O ciclo de vida é independente de `./sister start/stop`; a navegação do shell de
composição oferece o link local `http://127.0.0.1:18015/`. Abra Learning na mesma
máquina onde ele foi iniciado. O link não expõe progresso na LAN.

## Uso e dados

Importe a planilha em Dados e configurações. O banco original não é incluído no
patch e nunca é modificado. As abas antigas HSK são representadas pelo campo Lista;
as notas de proveniência são copiadas das abas Leia primeiro e Fontes e conferência.
Identidade de importação: Hanzi para palavra, Tema + frase para gramática. Alterar
Hanzi na planilha cria nova identidade; ajuste a entrada manualmente se for uma
correção, e guarde backup antes de reimportar. Reimportar é não destrutivo para
IDs e revisões, mas substitui os campos de conteúdo coincidentes. A planilha é
uma fonte de conteúdo, não um estado de revisão. `Sei` importado permanece rótulo
de origem. Ausência de rótulo não implica erro.

O agendamento usa uma regra simples, determinística, por modalidade. Não é uma
implementação de FSRS ou um modelo validado de memória. A biblioteca permite
buscar, criar e editar; não há exclusão de registros nesta etapa. O backup JSON
inclui WAV em hexadecimal, histórico, vocabulário e proveniência; restauração
substitui o banco atomicamente, com confirmação no frontend. O backup do HTML
legado tem formato desconhecido e não é aceito automaticamente. Armazene o
backup fora do repositório. SQLite mantém WAL e permissões restritas.

## Áudio e privacidade

A interface permite anexar WAV autorizado por registro, escutar a referência e
gravação temporária pelo microfone (loopback é contexto seguro nos navegadores
modernos). A validação WAV inicial verifica envelope RIFF/WAVE e tamanho, não
qualidade fonética ou integridade completa de codecs. A prévia eSpeak é opcional,
local e marcada como experimental; não é usada na modalidade de escuta. O
módulo Voz Qwen atual aceita somente português, portanto não se alterou seu
contrato nem se prometeu pronúncia chinesa validada. Referências podem ser
produzidas ou normalizadas por ferramentas locais e importadas manualmente.
Não há reconhecimento de tons, avaliação automática de pronúncia ou integração
com SIS-LEARNING neste experimento.

Escuta exclusivamente em loopback; Host estrito; alterações exigem Origin local
e cabeçalho específico. Não há CORS, CDN, telemetria ou chamada externa. A
fronteira é o computador local, não autenticação de pessoas/processos. Não
publique via proxy, túnel ou rede. Gravação do microfone fica em memória na
página e não é transmitida. Acesso ao usuário local dá acesso aos dados; não
usar instalação compartilhada para perfis privados diferentes. Conteúdo e
backup podem conter dados pessoais; o operador decide sua retenção e descarte.

O servidor HTTP atende até 32 conexões simultâneas com I/O assíncrono no mesmo
loop C++20. Conexões ociosas e pedidos incompletos expiram após 10 segundos;
escritas expiram após 30 segundos. Pré-conexões do navegador não bloqueiam novos
pedidos. Rotas e acesso ao banco continuam serializados; não há novo processo,
porta, formato persistente ou compartilhamento de dados.

## Critérios e evidências

- compilação C++20 independente, teste sintético e XLSX real quando disponível;
- 457 palavras, 28 estruturas e três marcações de origem preservadas na planilha
  de referência; importação repetida sem duplicar e sem apagar revisões;
- edição, persistência após reinício, backup com WAV, restauração e rollback;
- rejeição de importação inválida e mutação sem origem;
- validação de interface e GNOME no Fedora 45 e Ubuntu ainda necessária;
- avaliação pedagógica e qualidade da fala permanecem experimentais.

Próximo experimento: validação linguística de referências; avaliação dos tons;
contrato de consumo SIS-LEARNING sem acoplamento obrigatório.

Simples, leve. Sempre pronto. Sempre incompleto!
