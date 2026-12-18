# ANIMATION-EXP00-B-CINEMA — primeiro motor cinematográfico (experimental)

Base: 2182f82603c64260a41ebec4542e31cbe71f2944. Não altera porta, banco,
privacidade, isolamento de jobs, inventário ou mídia original. O contrato 1.0
permanece válido; 2.0 é opt-in por importação ou botão no editor. Sem novas
dependências de produto. O editor oferece parâmetros declarativos avançados
com validação autoritativa na gravação C++20; não é um editor gráfico de ossos.

## Como produzir ativos para o Studio

- Fundo opaco com margem para travelling (scale > 1), planos RGBA separados,
  frente da vegetação transparente e céu separado quando necessário.
- Cada animal deve ter poses consistentes de registro e de dimensão. Uma camada
  por ator, cycle.assets em ordem, hold_frames e phase_frames por ator.
- Para articular, recorte partes em PNG RGBA, use fit=native, pivot_x/y em
  frações da imagem e keyframes.rotation em graus. Pai tem z menor. Coordenadas
  do filho são offsets relativos ao pivô do pai, na unidade da cena antes da
  escala do pai. O filho herda profundidade do pai. O pivô deve permanecer na
  articulação; não há detecção automática de juntas nem correção IK. Um PNG
  inteiramente transparente pode ser raiz do ator (opacity=1) para ordenar os
  membros por z sem tornar o esqueleto visível.
- depth=0 fixa ao visor; .2 distante, 1 médio, 1.3 próximo. Perspectiva 2.5D
  aproximada: zoom efetivo = 1+(zoom-1)*depth; posição = (posição - camera*depth)*zoom efetivo.
- Para vegetação, PNG RGBA recortado da touceira, pivot_y=1, wind com amplitude
  em pixels de tela original, frequência em Hz, fase em ciclos (reinicia no
  take). A flexão é horizontal local e quadrática com altura da imagem.
- Shadow é elipse suave escura embaixo do ator, em unidades locais multiplicadas
  pela escala resolvida, sem rotação da elipse. Coloque o pivot nos pés e
  ajuste offset/radii para o terreno. Vegetação de primeiro plano oculta a elipse
  e o ator por alpha compositing existente.
- look modifica exposição, contraste, saturação, temperatura aproximada e vinheta;
  blur por camada simula foco suave com cinco amostras (não é bokeh físico).
- Áudio: offsets e duração em quadros de vídeo, loop explícito, fades, pan
  estéreo linear. Para cascos, use clipes curtos nos quadros de contato definidos
  pelo autor; o motor não detecta passadas. Recorte/loop só consome áudio declarado.

## Exemplo de parâmetros de uma camada com imagens já declaradas

```json
{
  "motion": {
    "fit": "native", "pivot_x": 0.5, "pivot_y": 1,
    "depth": 1, "easing": "smooth",
    "cycle": {"assets": ["vaca01","vaca02","vaca03","vaca04"], "hold_frames": 3, "phase_frames": 1, "loop": true},
    "shadow": {"opacity": 0.36, "x": 0, "y": 2, "radius_x": 42, "radius_y": 8}
  }
}
```

O arquivo raiz continua contendo schema, title, format, assets, takes, audio.
`motion` é um campo adicional em layer; não substitui asset/id/z/keyframes.
`camera` e `look` são campos adicionais em take. Consulte
`contracts/animation_package_v2.json` para limites e unidades.

## Gates de validação
1. Build C++20 e testes existentes, incluindo pacote 1.0 e imagens RGB/RGBA.
2. Roundtrip 2.0, sequência com fase e loop, hierarquia sem ciclos, limites
   numéricos e preservação de inventário imutável.
3. Render de fixture e Pampa em prévia e final; verificar pés e contato,
   transparência de primeiro plano, vento, movimento e consistência de cor.
4. Verificar mixagem com recorte, loop, pan e fades; frame count e áudio
   com duração consistente; repetir render no mesmo ambiente e comparar hash raw.
5. Homologar manualmente importação/edição/revisão/exportação no Studio Fedora.

Limite de 16 camadas mantido; até 64 IDs de pose por ator dentro do inventário
existente. Compositor 2.0 é CPU experimental; blur incrementa custo. Sem promessa
de tempo real. Próximos passos: editor gráfico de rig, IK para pés, colisões,
iluminação por mapas de normais/profundidade, sombras projetadas, motion blur por
subquadros, continuidade entre takes, áudio de eventos, perfis de master/4K e
otimização GPU. Não confundir o primeiro conjunto utilizável com homologação
desses mecanismos futuros.
