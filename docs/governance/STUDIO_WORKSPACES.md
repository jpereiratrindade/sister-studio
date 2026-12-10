# Seções e bibliotecas do Studio

A identidade visual comum é azul-marinho e azul, com capas gráficas, hierarquia
consistente, navegação por seção, foco visível e layouts para desktop/celular.
`packages/ui/studio-system.css` e `record-tools.js` são as fontes comuns. Execute
`scripts/sync_studio_assets.sh` após editar e `--check` para validar as cópias
versionadas servidas localmente pelos três shells. Não há fontes/CDN externos.

Voz abre no início da seção, com acesso a locuções, perfis e transcrições. Cada
biblioteca tem busca, ordenação e ações junto ao registro. Formulários mantêm
seus elementos montados durante navegação para preservar rascunhos e trabalhos.
Locuções/perfis têm pré-escuta com preload desativado. Novas locuções e perfis
continuam usando os mesmos motores e rotas. Nenhuma inferência é iniciada pelo home.

Composição abre no seu home; biblioteca permite ouvir, renomear, reutilizar,
exportar e excluir. O título opcional é metadado da geração existente. Podcast
preserva o home e acrescenta renomear/duplicar nas capas, usando os episódios,
versões e retenção já existentes. A busca atua nos dados em memória da página.

Locuções e transcrições ganham títulos independentes do texto de origem e da
revisão. `sister_record_labels` C++20 escreve sidecars privados com versão,
sem alterar WAV, roteiro, relatório de execução ou evidência ASR. Para locuções,
a autorização continua no catálogo PostgreSQL do adaptador; o sidecar usa o UUID
do registro e não presume o nome físico do áudio legado. Títulos vazios,
controles e mais de 160 caracteres Unicode são recusados. Versão antiga causa
409. Exclusão da locução inclui sidecar sob a trava de fidelidade; a transcrição
remove o sidecar ao excluir seu diretório. Perfil usa a edição já existente.

Vídeo ganha catálogo C++20 `sister_video_records`, com criar, abrir, renomear,
duplicar e excluir. O projeto anterior permanece no workspace original como
`legacy` e não pode ser apagado pelo catálogo. Projetos novos usam IDs opacos,
até 200 por proprietário, sob `var/video/users/<owner>/projects/`. Novo pode ser
salvo sem cenas; render continua exigindo cenas válidas. Cada projeto tem mídias
e saída próprias. Duplicar copia até 2 GiB/2.000 arquivos de assets, recusa links
simbólicos e não duplica o resultado renderizado. Uma falha remove o estágio de
cópia; morte abrupta pode deixar `.pending-*` privado para limpeza pelo operador.

O adaptador web encaminha CRUD ao C++ e preserva validação/render FFmpeg existente.
Trava C++ por proprietário serializa catálogo; o adaptador sincroniza mutações
com uploads/salvamentos e recusa alterações enquanto houver render em andamento.
Uma aba mantém o ID técnico em sessionStorage para reabrir após recarregar,
envia `X-Studio-Project`; players usam `project=<id>` nos URLs. Assim,
trocar projeto em outra aba não redireciona escritas ou mídias da aba anterior.
O render recebe o ID do projeto no início. O ponteiro `.active-project` determina
somente o projeto inicial quando não há seleção explícita. Não é autenticação.

Renomear/excluir usa versão do registro e retorna conflito em lista obsoleta.
Salvar conteúdo do mesmo projeto em duas abas mantém a semântica anterior de
última gravação; não há edição colaborativa ou mesclagem automática de cenas.
Dados ficam até exclusão explícita. Excluir projeto novo remove assets, ajustes
e resultados; o legado permanece. Os controles LAN/proprietário continuam iguais,
sem novas portas, bancos ou compartilhamento. Contrato: `studio_records_v1.json`.

Validação: testes reais dos catálogos C++ com dados privados sintéticos, API de
títulos de Composição em processo isolado, projetos independentes por aba e
bloqueio durante render no adaptador Vídeo, regressões de navegação/reabertura
Voz e inspeção do layout em Chromium desktop/celular. Nenhuma inferência neural
ou mídia de produção precisa ser criada para validar essas alterações.


## Cenas sem transição

Em Produção, “Sem transição entre cenas” salva `transition.type: "none"` e `duration: 0`. O renderizador concatena os clipes integralmente com cortes diretos, sem sobreposição. Projetos antigos com duração zero recebem o mesmo tratamento. Desmarcar reativa a duração de transição indicada no editor; projetos com fade positivo mantêm o comportamento existente. Sem áudio ou SRT externo, a duração final sem transições é a soma das cenas; com narração/SRT, continua valendo a política adaptativa do renderizador.
