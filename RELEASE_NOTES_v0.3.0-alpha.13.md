# Sister-Studio v0.3.0-alpha.13

Esta pré-release torna as condições das novas locuções Qwen verificáveis para
investigar substituições, omissões e erros de pronúncia em português.

## Alterações

- Inclui os commits posteriores à alpha.12: inicialização opcional por systemd
  de usuário (`./sister autostart`), verificação de atualizações ao iniciar e
  documentação dos pacotes de desenvolvimento C++.
- Relatório por locução com repositório/revisão do modelo, runtime, parâmetros
  resolvidos, referências solicitada e efetiva, suas transcrições e segmentos.
- Composição e persistência em C++20, download na interface e biblioteca,
  isolamento por proprietário e exclusão do relatório junto à locução.
- Referência recortada utilizada apenas com áudio e transcrição não vazia;
  preservação da referência solicitada para comparação com a seleção efetiva.
- Contador de progresso identifica chamadas de inferência. A SRT é identificada
  como derivada do roteiro, sem representar uma transcrição do áudio.
- Contrato e governança de dados atualizados; critérios de aceitação deixam de
  apresentar limiares não calibrados de similaridade como garantias para PT-BR.
- CI instala `nlohmann-json3-dev`, requerido pela configuração C++20.

## Atualização e limites

Atualize pelo fluxo habitual (`./sister update`). A compilação inclui o novo
executável `sister_voice_execution`. Reinicie o módulo Voz e o worker quando
não houver geração em andamento para carregar a nova implementação.

Não há migração de banco, novos pesos obrigatórios ou reconstrução de relatórios
antigos. O relatório contém roteiro e transcrição de referência; fica local,
com a mesma retenção do áudio e sem compartilhamento externo.

A fidelidade textual e a pronúncia permanecem explicitamente não avaliadas no
registro da execução. Esta versão não garante correção da pronúncia; a escuta
humana continua necessária, e a transcrição automática pode falhar.

## Validação

- Suíte completa `./scripts/run_quality.sh`: compilação C++20, testes de áudio,
  voz e vídeo, contratos/governança e MIDI canônico.
- Testes de referência/transcrição efetiva, parâmetros, persistência do relatório,
  acesso por proprietário, exclusão e limpeza após falha de banco.
