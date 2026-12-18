'use strict';

let animRecords = [];
let currentProject = null; // { record, manifest, timeline, provenance, reports }
let selectedTakeIndex = 0;
let activePlayerMode = 'preview';
let currentJobId = null;
let jobPollTimer = null;
let animDirty = false;

const $ = (id) => document.getElementById(id);

function toast(message) {
  const el = $('toast');
  el.textContent = message;
  el.classList.add('show');
  setTimeout(() => el.classList.remove('show'), 2800);
}

async function apiJson(url, options = {}) {
  const pinned = currentProject?.record?.id || sessionStorage.getItem('studio.animation.project');
  if (pinned) {
    options = { ...options, headers: { ...options.headers, 'X-Studio-Project': pinned } };
  }
  const response = await fetch(url, options);
  const body = await response.json().catch(() => ({}));
  if (!response.ok) {
    const err = new Error(body.error || `Falha na operação (${response.status}).`);
    err.status = response.status;
    err.body = body;
    throw err;
  }
  return body;
}

function setBannerError(message) {
  const banner = $('anim-error-banner');
  if (!message) {
    banner.hidden = true;
    banner.textContent = '';
  } else {
    banner.hidden = false;
    banner.textContent = message;
  }
}

window.addEventListener('beforeunload', (event) => {
  if (animDirty) {
    event.preventDefault();
    event.returnValue = '';
  }
});

function routeView() {
  const hash = (location.hash || '#home').slice(1);
  const isEditor = hash === 'editor' && Boolean(currentProject || sessionStorage.getItem('studio.animation.project'));
  $('anim-home').hidden = isEditor;
  $('anim-editor').hidden = !isEditor;
  document.querySelectorAll('.context-nav .subitem').forEach((link) => {
    const active = link.getAttribute('href') === `#${isEditor ? 'editor' : 'home'}`;
    link.classList.toggle('selected', active);
    if (active) link.setAttribute('aria-current', 'page');
    else link.removeAttribute('aria-current');
  });
  if (!isEditor) {
    $('anim-player').pause();
  }
}

async function loadAnimationRecords() {
  const status = $('anim-catalog-status');
  try {
    const data = await apiJson('/api/animation/projects');
    animRecords = data.records || [];
    const list = $('anim-projects');
    list.replaceChildren();

    $('anim-total').textContent = animRecords.length;
    $('anim-takes').textContent = animRecords.reduce((acc, r) => acc + (r.takes || 0), 0);
    $('anim-ready').textContent = animRecords.filter((r) => r.video_ready).length;

    if (!animRecords.length) {
      const empty = document.createElement('div');
      empty.className = 'studio-empty';
      empty.textContent = 'Nenhuma animação importada ainda. Selecione um pacote .sisvideo para começar.';
      list.append(empty);
    }

    for (const rec of animRecords) {
      const card = document.createElement('article');
      card.className = 'history-item record-card';
      card.dataset.recordTitle = rec.title;
      card.dataset.recordTime = rec.updated_at || 0;

      const body = document.createElement('div');
      const title = document.createElement('strong');
      title.textContent = rec.title;
      const meta = document.createElement('p');
      const dur = rec.fps ? ((rec.total_frames || 0) / rec.fps).toFixed(1) : '0.0';
      meta.textContent =
        `${rec.takes || 0} takes · ${dur} s (${rec.width || 960}×${rec.height || 540} · ${rec.fps || 24} FPS)` +
        ` · Rev. ${rec.revision || 1}` +
        (rec.video_ready ? ' · MP4 pronto' : rec.preview_ready ? ' · Prévia pronta' : '');
      body.append(title, meta);

      const actions = document.createElement('div');
      actions.className = 'history-actions';
      const addAction = (label, fn, danger = false) => {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.textContent = label;
        if (danger) btn.className = 'danger';
        btn.onclick = async () => {
          btn.disabled = true;
          try {
            await fn();
          } catch (err) {
            toast(err.message);
          } finally {
            btn.disabled = false;
          }
        };
        actions.append(btn);
      };

      addAction('Abrir', async () => openAnimationProject(rec.id));
      addAction('Renomear', async () => {
        const next = await window.StudioDialog.name('Renomear animação', rec.title);
        if (next === null) return;
        await apiJson(`/api/animation/projects/${rec.id}`, {
          method: 'PATCH',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ title: next, version: rec.version }),
        });
        await loadAnimationRecords();
      });
      addAction('Duplicar', async () => {
        const next = await window.StudioDialog.name('Duplicar animação', `${rec.title.slice(0, 150)} (cópia)`);
        if (next === null) return;
        const dup = await apiJson(`/api/animation/projects/${rec.id}/duplicate`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ title: next }),
        });
        await loadAnimationRecords();
        await openAnimationProject(dup.id);
      });
      if (rec.video_ready) {
        const dl = document.createElement('a');
        dl.href = `/api/animation/projects/${rec.id}/output?kind=final&download=true`;
        dl.download = 'sister-studio-animation-final.mp4';
        dl.textContent = 'Baixar MP4';
        actions.append(dl);
      }
      addAction(
        'Excluir',
        async () => {
          if (!window.confirm(`Excluir a animação “${rec.title}”, seus ativos e vídeos? Esta ação é permanente.`)) {
            return;
          }
          await apiJson(`/api/animation/projects/${rec.id}`, {
            method: 'DELETE',
            headers: { 'Content-Type': 'application/json' },
            body: JSON.stringify({ version: rec.version }),
          });
          if (currentProject?.record?.id === rec.id) {
            currentProject = null;
            sessionStorage.removeItem('studio.animation.project');
            animDirty = false;
          }
          await loadAnimationRecords();
        },
        true,
      );

      card.append(body, actions);
      list.append(card);
    }

    if (data.active_job && data.active_job.status === 'running') {
      currentJobId = data.active_job.job_id;
      pollJobStatus();
    }
    status.textContent = '';
  } catch (err) {
    status.textContent = `Não foi possível carregar as animações: ${err.message}`;
  }
}

async function handleImportFile(input) {
  const file = input.files?.[0];
  if (!file) return;
  const form = new FormData();
  form.append('file', file);
  try {
    const imported = await apiJson('/api/animation/import', { method: 'POST', body: form });
    toast(`Pacote importado: ${imported.record.title}`);
    await loadAnimationRecords();
    await openAnimationProject(imported.record.id);
  } catch (err) {
    if (err.status === 409 && err.body?.code === 'duplicate_package') {
      const openExisting = window.confirm(
        `${err.message}\n\nClique em OK para abrir o projeto existente, ou Cancelar para escolher importar como nova cópia.`,
      );
      if (openExisting && err.body.existing_id) {
        await openAnimationProject(err.body.existing_id);
      } else if (window.confirm('Deseja importar este pacote explicitamente como uma nova cópia?')) {
        const dupForm = new FormData();
        dupForm.append('file', file);
        dupForm.append('allow_duplicate', 'true');
        const copy = await apiJson('/api/animation/import', { method: 'POST', body: dupForm });
        toast(`Cópia importada: ${copy.record.title}`);
        await loadAnimationRecords();
        await openAnimationProject(copy.record.id);
      }
    } else {
      toast(err.message);
    }
  } finally {
    input.value = '';
  }
}

async function openAnimationProject(projectId) {
  if (animDirty) {
    if (!window.confirm('Há alterações não salvas na revisão atual. Descartar e abrir outro projeto?')) {
      return;
    }
  }
  const data = await apiJson(`/api/animation/projects/${projectId}`);
  currentProject = data;
  sessionStorage.setItem('studio.animation.project', projectId);
  selectedTakeIndex = 0;
  animDirty = false;
  setBannerError('');
  activePlayerMode = data.record.preview_ready ? 'preview' : data.record.video_ready ? 'final' : 'preview';
  renderEditor();
  location.hash = 'editor';
  routeView();
}

function renderEditor() {
  if (!currentProject) return;
  const { record, manifest, timeline, provenance, reports } = currentProject;
  $('anim-current-title').textContent = manifest.title;
  $('anim-revision-badge').textContent = `Rev. ${record.revision || 1}`;
  $('anim-format-badge').textContent = `${manifest.format.width}×${manifest.format.height} · ${manifest.format.fps} FPS`;
  $('anim-download-btn').hidden = !record.video_ready;
  $('anim-download-btn').href = `/api/animation/projects/${record.id}/output?kind=final&download=true`;

  updatePlayerSource();
  renderTimeline();
  renderTakeInspector();
  renderAudioList();
  renderProvenance(record, provenance, reports);
}

function updatePlayerSource() {
  if (!currentProject) return;
  const { record } = currentProject;
  $('anim-mode-preview').classList.toggle('is-active', activePlayerMode === 'preview');
  $('anim-mode-final').classList.toggle('is-active', activePlayerMode === 'final');

  const ready = activePlayerMode === 'preview' ? record.preview_ready : record.video_ready;
  const player = $('anim-player');
  const empty = $('anim-stage-empty');
  if (ready) {
    const src = `/api/animation/projects/${record.id}/output?kind=${activePlayerMode}&v=${currentProject.reports?.[activePlayerMode]?.output_sha256 || record.updated_at || Date.now()}`;
    if (player.getAttribute('src') !== src) {
      player.src = src;
    }
    player.hidden = false;
    empty.hidden = true;
  } else {
    player.pause();
    player.removeAttribute('src');
    player.load();
    player.hidden = true;
    empty.hidden = false;
  }
  updateFrameReadout();
}

function updateFrameReadout() {
  if (!currentProject) return;
  const fps = currentProject.manifest.format.fps || 24;
  const total = currentProject.timeline.total_frames || 0;
  const t = $('anim-player').currentTime || 0;
  const frame = Math.min(Math.max(0, Math.round(t * fps)), Math.max(0, total - 1));
  $('anim-frame-readout').textContent = `Quadro ${frame} / ${total} · ${t.toFixed(2)} s`;
}

function renderTimeline() {
  const bar = $('anim-takes-bar');
  bar.replaceChildren();
  const spans = currentProject.timeline.spans || [];
  const total = Math.max(1, currentProject.timeline.total_frames || 1);
  if (selectedTakeIndex >= spans.length) selectedTakeIndex = 0;

  spans.forEach((sp, idx) => {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'anim-take-seg' + (idx === selectedTakeIndex ? ' is-selected' : '');
    btn.style.flexGrow = String(Math.max(1, sp.frames));
    btn.style.flexBasis = `${((sp.frames / total) * 100).toFixed(2)}%`;
    const title = document.createElement('strong');
    title.textContent = sp.title;
    const info = document.createElement('span');
    info.textContent = `${sp.frames}q · ${sp.duration_seconds.toFixed(2)}s`;
    btn.append(title, info);
    btn.onclick = () => {
      selectedTakeIndex = idx;
      const player = $('anim-player');
      if (!player.hidden) {
        player.currentTime = sp.start_frame / (currentProject.manifest.format.fps || 24);
        updateFrameReadout();
      }
      renderTimeline();
      renderTakeInspector();
    };
    bar.append(btn);
  });

  const take = currentProject.manifest.takes[selectedTakeIndex];
  if (take) {
    $('anim-take-title').value = take.title;
    $('anim-take-title').oninput = () => {
      take.title = $('anim-take-title').value;
      if (currentProject.timeline.spans[selectedTakeIndex]) {
        currentProject.timeline.spans[selectedTakeIndex].title = take.title;
      }
      animDirty = true;
      renderTimeline();
    };
    const span = spans[selectedTakeIndex];
    $('anim-take-info').textContent =
      `Take ${selectedTakeIndex + 1}/${spans.length} · ${take.frames} quadros (início q${span ? span.start_frame : 0})`;
  }
}

// Advanced declarative controls use the existing revision API. JSON stays data,
 // never HTML or executable code; server-side validation remains authoritative.
function cinemaEditor(label, value, onApply) {
  const details = document.createElement('details');
  const summary = document.createElement('summary');
  summary.textContent = label;
  const textarea = document.createElement('textarea');
  textarea.value = JSON.stringify(value, null, 2);
  textarea.rows = 7;
  textarea.style.width = '100%';
  textarea.setAttribute('aria-label', label);
  const button = document.createElement('button');
  button.type = 'button';
  button.className = 'anim-btn-sm';
  button.textContent = 'Aplicar parâmetros';
  button.onclick = () => {
    try {
      const parsed = JSON.parse(textarea.value);
      onApply(parsed);
      animDirty = true;
      toast('Parâmetros aplicados ao rascunho. Salve a revisão antes de renderizar.');
    } catch (err) {
      toast('Parâmetros inválidos: ' + err.message);
    }
  };
  details.append(summary, textarea, button);
  return details;
}

function renderTakeInspector() {
  const container = $('anim-layers-list');
  container.replaceChildren();
  const take = currentProject.manifest.takes[selectedTakeIndex];
  if (!take) return;

  const cinema = currentProject.manifest.schema === 'sister.animation/2.0';
  if (!cinema) {
    const upgrade = document.createElement('button');
    upgrade.type = 'button';
    upgrade.className = 'anim-btn-sm';
    upgrade.textContent = 'Habilitar cinema 2.0 nesta produção';
    upgrade.onclick = () => {
      if (!window.confirm('Converter o rascunho ao contrato 2.0? O pacote original será preservado; salvar substituirá o manifesto editável.')) return;
      currentProject.manifest.schema = 'sister.animation/2.0';
      animDirty = true;
      renderTakeInspector();
      renderAudioList();
    };
    container.append(upgrade);
  } else {
    container.append(cinemaEditor('Câmera e cor do take', {
      camera: take.camera || [{frame: 0, x: 0, y: 0, zoom: 1}],
      look: take.look || {exposure: 0, contrast: 1, saturation: 1, warmth: 0, vignette: 0}
    }, (obj) => {
      if (!obj || !Array.isArray(obj.camera) || !obj.look || typeof obj.look !== 'object')
        throw new Error('Informe camera e look.');
      take.camera = obj.camera;
      take.look = obj.look;
    }));
  }
  const sorted = [...take.layers].sort((a, b) => a.z - b.z);
  for (const layer of sorted) {
    const card = document.createElement('div');
    card.className = 'anim-layer-card';

    const head = document.createElement('div');
    head.className = 'anim-layer-head';
    const thumb = document.createElement('img');
    thumb.className = 'anim-layer-thumb';
    thumb.alt = layer.asset;
    thumb.src = `/api/animation/projects/${currentProject.record.id}/assets/${encodeURIComponent(layer.asset)}`;

    const titleWrap = document.createElement('div');
    titleWrap.className = 'anim-layer-title';
    const nameEl = document.createElement('strong');
    nameEl.textContent = layer.id;
    const subEl = document.createElement('small');
    subEl.textContent = `Ativo: ${layer.asset} · z=${layer.z}` +
      (cinema && layer.motion?.cycle?.assets?.length ? ` · ${layer.motion.cycle.assets.length} poses` : '');
    titleWrap.append(nameEl, subEl);

    const addKfBtn = document.createElement('button');
    addKfBtn.type = 'button';
    addKfBtn.className = 'anim-btn-sm';
    addKfBtn.textContent = '+ Keyframe';
    addKfBtn.onclick = () => {
      const last = layer.keyframes[layer.keyframes.length - 1];
      const nextFrame = Math.min(take.frames - 1, (last?.frame ?? 0) + 1);
      if (layer.keyframes.some((k) => k.frame === nextFrame)) {
        toast('Já existe keyframe no último quadro deste take.');
        return;
      }
      layer.keyframes.push({
        frame: nextFrame,
        x: last ? last.x : 0,
        y: last ? last.y : 0,
        scale: last ? last.scale : 1,
        opacity: last ? last.opacity : 1,
        ...(cinema ? {rotation: last?.rotation ?? 0} : {}),
      });
      animDirty = true;
      renderTakeInspector();
    };
    head.append(thumb, titleWrap, addKfBtn);

    const table = document.createElement('div');
    table.className = 'anim-kf-table';
    const hdr = document.createElement('div');
    hdr.className = 'anim-kf-row anim-kf-hdr';
    hdr.innerHTML = '<span>Quadro</span><span>X</span><span>Y</span><span>Escala</span><span>Opac.</span><span></span>';
    table.append(hdr);

    layer.keyframes.forEach((kf, kIdx) => {
      const row = document.createElement('div');
      row.className = 'anim-kf-row';

      const makeInput = (field, step, min, max) => {
        const inp = document.createElement('input');
        inp.type = 'number';
        inp.step = step;
        if (min !== null) inp.min = String(min);
        if (max !== null) inp.max = String(max);
        inp.value = String(kf[field]);
        if (field === 'frame' && kIdx === 0) {
          inp.disabled = true;
          inp.title = 'O primeiro keyframe permanece no quadro 0.';
        }
        inp.onchange = () => {
          const val = Number(inp.value);
          if (!Number.isFinite(val)) return;
          kf[field] = field === 'frame' ? Math.round(val) : val;
          animDirty = true;
        };
        return inp;
      };

      const delBtn = document.createElement('button');
      delBtn.type = 'button';
      delBtn.className = 'anim-btn-sm is-danger';
      delBtn.textContent = '×';
      delBtn.disabled = kIdx === 0;
      delBtn.title = kIdx === 0 ? 'Quadro 0 obrigatório' : 'Remover keyframe';
      delBtn.onclick = () => {
        layer.keyframes.splice(kIdx, 1);
        animDirty = true;
        renderTakeInspector();
      };

      row.append(
        makeInput('frame', '1', 0, take.frames - 1),
        makeInput('x', '1', -100000, 100000),
        makeInput('y', '1', -100000, 100000),
        makeInput('scale', '0.01', 0.01, 64),
        makeInput('opacity', '0.05', 0, 1),
        delBtn,
      );
      table.append(row);
    });

    card.append(head, table);
    if (cinema) {
      card.append(cinemaEditor('Movimento, articulação, vento e sombra', layer.motion || {
        fit: 'cover', easing: 'linear', pivot_x: 0.5, pivot_y: 0.5, depth: 1, light: 1, blur: 0
      }, (obj) => {
        if (!obj || typeof obj !== 'object' || Array.isArray(obj)) throw new Error('Informe um objeto.');
        layer.motion = obj;
      }));
      const rotation = document.createElement('details');
      const title = document.createElement('summary');
      title.textContent = 'Rotação dos keyframes (graus)';
      rotation.append(title);
      layer.keyframes.forEach(kf => {
        const label = document.createElement('label');
        label.textContent = ` Q${kf.frame} `;
        const input = document.createElement('input');
        input.type = 'number';
        input.min = '-3600';
        input.max = '3600';
        input.step = '0.5';
        input.value = String(kf.rotation ?? 0);
        input.onchange = () => {
          if (input.value !== '' && Number.isFinite(Number(input.value))) {
            kf.rotation = Number(input.value);
            animDirty = true;
          }
        };
        label.append(input);
        rotation.append(label);
      });
      card.append(rotation);
    }
    container.append(card);
  }
}

function renderAudioList() {
  const container = $('anim-audio-list');
  container.replaceChildren();
  const tracks = currentProject.manifest.audio || [];
  if (!tracks.length) {
    const p = document.createElement('p');
    p.className = 'record-status';
    p.textContent = 'Nenhuma faixa de áudio declarada neste pacote.';
    container.append(p);
    return;
  }
  tracks.forEach((tr) => {
    const row = document.createElement('div');
    row.className = 'anim-audio-row';
    const name = document.createElement('strong');
    name.textContent = tr.asset;
    const frameInp = document.createElement('input');
    frameInp.type = 'number';
    frameInp.min = '0';
    frameInp.max = String(Math.max(0, (currentProject.timeline.total_frames || 1) - 1));
    frameInp.value = String(tr.start_frame);
    frameInp.title = 'Quadro inicial';
    frameInp.onchange = () => {
      tr.start_frame = Math.max(0, Math.round(Number(frameInp.value) || 0));
      animDirty = true;
    };
    const gainInp = document.createElement('input');
    gainInp.type = 'number';
    gainInp.step = '0.05';
    gainInp.min = '0';
    gainInp.max = '1';
    gainInp.value = String(tr.gain);
    gainInp.title = 'Ganho linear (0 a 1)';
    gainInp.onchange = () => {
      tr.gain = Math.min(1, Math.max(0, Number(gainInp.value) || 0));
      animDirty = true;
    };
    row.append(name, frameInp, gainInp);
    container.append(row);
    if (currentProject.manifest.schema === 'sister.animation/2.0') {
      container.append(cinemaEditor(`Mixagem · ${tr.asset}`, {
        source_frame: tr.source_frame ?? 0, duration_frames: tr.duration_frames ?? 0,
        fade_in_frames: tr.fade_in_frames ?? 0, fade_out_frames: tr.fade_out_frames ?? 0,
        pan: tr.pan ?? 0, loop: tr.loop ?? false
      }, (obj) => {
        if (!obj || typeof obj !== 'object' || Array.isArray(obj)) throw new Error('Informe um objeto.');
        for (const key of ['source_frame', 'duration_frames', 'fade_in_frames', 'fade_out_frames', 'pan', 'loop'])
          if (Object.hasOwn(obj, key)) tr[key] = obj[key];
      }));
    }
  });
}

function renderProvenance(record, provenance, reports) {
  const dl = $('anim-provenance-dl');
  dl.replaceChildren();
  const activeReport = reports?.final?.raw_frames_sha256 ? reports.final : reports?.preview;
  const rows = [
    ['Pacote SHA-256', record.package_sha256 || provenance?.package_sha256 || '—'],
    ['Revisão', String(record.revision || 1)],
    ['Revisão do vídeo', activeReport?.revision ? `${activeReport.revision}${activeReport.revision !== record.revision ? ' · gere novamente para incluir as edições atuais' : ''}` : '—'],
    ['Fonte', provenance?.declared?.source || '—'],
    ['Artista', provenance?.declared?.artist || '—'],
    ['Licença', provenance?.declared?.license || '—'],
    ['Quadros brutos SHA-256', activeReport?.raw_frames_sha256 || '—'],
    ['Codificador', activeReport?.encoder ? `${activeReport.encoder} (${activeReport.codec})` : '—'],
  ];
  for (const [k, v] of rows) {
    const dt = document.createElement('dt');
    dt.textContent = k;
    const dd = document.createElement('dd');
    dd.textContent = v;
    dl.append(dt, dd);
  }
}

async function saveRevision() {
  if (!currentProject) return;
  const res = await apiJson(`/api/animation/projects/${currentProject.record.id}`, {
    method: 'PATCH',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({
      version: currentProject.record.version,
      manifest: currentProject.manifest,
    }),
  });
  currentProject.record.version = res.record.version;
  currentProject.record.revision = res.record.revision;
  currentProject.record.updated_at = res.record.updated_at;
  currentProject.manifest = res.manifest;
  animDirty = false;
  setBannerError('');
  toast(`Revisão ${res.record.revision} salva.`);
  await openAnimationProject(currentProject.record.id);
}

async function startJob(mode) {
  if (!currentProject) return;
  if (animDirty) {
    await saveRevision();
  }
  setBannerError('');
  const job = await apiJson(`/api/animation/projects/${currentProject.record.id}/${mode}`, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({}),
  });
  currentJobId = job.job_id;
  activePlayerMode = mode === 'render' ? 'final' : 'preview';
  updateJobUi(job);
  pollJobStatus();
}

function updateJobUi(job) {
  const running = job.status === 'running';
  $('anim-preview-btn').disabled = running;
  $('anim-render-btn').disabled = running;
  $('anim-save').disabled = running;
  $('anim-cancel-btn').hidden = !running;
  $('anim-job-phase').textContent = job.phase || job.status;
  $('anim-job-fill').style.width = `${Math.round((job.progress || 0) * 100)}%`;
  if (job.report?.encoder) {
    $('anim-job-encoder').textContent = `${job.report.encoder} · ${job.report.codec}`;
  } else {
    $('anim-job-encoder').textContent = running ? `Quadro ${job.current_frame || 0}/${job.total_frames || 0}` : 'Pronto';
  }
}

async function pollJobStatus() {
  if (!currentJobId) return;
  if (jobPollTimer) {
    clearTimeout(jobPollTimer);
    jobPollTimer = null;
  }
  try {
    const job = await apiJson(`/api/animation/jobs/${currentJobId}`);
    updateJobUi(job);
    if (job.status === 'running') {
      jobPollTimer = setTimeout(pollJobStatus, 650);
      return;
    }
    currentJobId = null;
    if (job.status === 'done') {
      toast(job.phase || 'Concluído!');
      if (currentProject?.record?.id === job.project_id && !animDirty) {
        await openAnimationProject(job.project_id);
        activePlayerMode = job.mode;
        updatePlayerSource();
      }
      await loadAnimationRecords();
    } else if (job.status === 'cancelled') {
      toast('Renderização cancelada.');
    } else if (job.status === 'error' || job.status === 'interrupted') {
      setBannerError(job.error || job.phase || 'Falha na renderização.');
      toast('A renderização falhou.');
    }
  } catch (err) {
    currentJobId = null;
    setBannerError(err.message);
  }
}

$('anim-import-file').onchange = (e) => handleImportFile(e.target);
$('anim-refresh').onclick = loadAnimationRecords;
$('anim-save').onclick = () => saveRevision().catch((e) => { setBannerError(e.message); toast(e.message); });
$('anim-preview-btn').onclick = () => startJob('preview').catch((e) => { setBannerError(e.message); toast(e.message); });
$('anim-render-btn').onclick = () => startJob('render').catch((e) => { setBannerError(e.message); toast(e.message); });
$('anim-cancel-btn').onclick = async () => {
  if (!currentJobId) return;
  try {
    await apiJson(`/api/animation/jobs/${currentJobId}/cancel`, { method: 'POST' });
    toast('Cancelamento solicitado…');
  } catch (err) {
    toast(err.message);
  }
};
$('anim-mode-preview').onclick = () => { activePlayerMode = 'preview'; updatePlayerSource(); };
$('anim-mode-final').onclick = () => { activePlayerMode = 'final'; updatePlayerSource(); };
$('anim-play-toggle').onclick = () => {
  const player = $('anim-player');
  if (player.hidden) return;
  if (player.paused) player.play().catch(() => {});
  else player.pause();
};
$('anim-step-back').onclick = () => {
  const player = $('anim-player');
  if (player.hidden || !currentProject) return;
  player.pause();
  const step = 1 / (currentProject.manifest.format.fps || 24);
  player.currentTime = Math.max(0, player.currentTime - step);
  updateFrameReadout();
};
$('anim-step-fwd').onclick = () => {
  const player = $('anim-player');
  if (player.hidden || !currentProject) return;
  player.pause();
  const step = 1 / (currentProject.manifest.format.fps || 24);
  player.currentTime = Math.min(player.duration || Infinity, player.currentTime + step);
  updateFrameReadout();
};
$('anim-player').addEventListener('timeupdate', updateFrameReadout);

const studioHost = location.hostname;
$('compositionHome').href = `http://${studioHost}:18013/`;
$('compositionLink').href = `http://${studioHost}:18013/composition.html`;
$('podcast-module-link').href = `http://${studioHost}:18013/podcast.html`;
$('media-settings-link').href = `http://${studioHost}:18013/settings.html`;
$('voiceLink').href = `https://${studioHost}:18043/`;

window.addEventListener('hashchange', routeView);
(async () => {
  await loadAnimationRecords();
  const pinned = sessionStorage.getItem('studio.animation.project');
  if (location.hash === '#editor' && pinned) {
    try {
      await openAnimationProject(pinned);
    } catch (_) {
      sessionStorage.removeItem('studio.animation.project');
      location.hash = 'home';
    }
  }
  routeView();
})();
