'use strict';
const $ = id => document.getElementById(id), txt = (id, s) => { $(id).textContent = s; };
let state = { entries: [], progress: [], provenance: {}, pronunciation_summary: {}, seed_available: false, now: 0 };
let pData = { items: [], missing_texts: [] };
let round = [], pos = 0, revealed = false, ratings = [], activeMode = '';
let edit = null, page = 0, pPage = 0, replacePid = null;
let recorder = null, stream = null, recordingUrl = null;
let busy = false, dialogBusy = false, jobTimer = null;

const fields = {
  kind: 'Tipo', hanzi: 'Hanzi / frase', pinyin: 'Pinyin', pt: 'Português',
  example: 'Exemplo em mandarim', example_pt: 'Tradução do exemplo',
  list: 'Lista', class_related: 'Relacionado às aulas',
  source_progress: 'Progresso de origem', topic: 'Tema',
  structure: 'Estrutura', note: 'Observação'
};
const statusLabels = {
  approved: ['Aprovada', 'ok'],
  pending_review: ['Pendente', 'warn'],
  rejected: ['Rejeitada', 'bad'],
  missing: ['Sem áudio', '']
};

const notice = s => txt('notice', s);

async function api(path, body) {
  const opts = body === undefined ? {} : {
    method: 'POST',
    headers: {
      'X-Sister-Learning': '1',
      'Content-Type': body instanceof Blob ? 'application/octet-stream' : 'application/json'
    },
    body: body instanceof Blob ? body : JSON.stringify(body)
  };
  const r = await fetch(path, opts);
  const j = await r.json();
  if (!r.ok) throw Error(j.error || 'Falha na operação');
  return j;
}

async function run(fn) {
  try { await fn(); } catch (e) { notice(e.message || String(e)); }
}

async function refresh() {
  state = await api('/api/state');
  metrics();
  library();
  txt('provenance', Object.entries(state.provenance || {}).map(([k, v]) => `${k}\n${v.map(r => r.join(' · ')).join('\n')}`).join('\n\n'));
  const s = state.pronunciation_summary || {};
  txt('pApproved', String(s.approved ?? 0));
  txt('pPending', String(s.pending_review ?? 0));
  txt('pRejected', String(s.rejected ?? 0));
  txt('pMissing', String(s.missing ?? 0));
  $('loadSeedEmpty').hidden = !(state.seed_available && state.entries.length === 0);
  $('seedBtn').disabled = !state.seed_available;
}

async function refreshPronunciations() {
  pData = await api('/api/pronunciations');
  renderPronunciations();
}

function filtered() {
  const f = $('filter').value, m = $('mode').value;
  return state.entries.filter(e => {
    const l = (e.list || '').toLowerCase();
    return (
      f === 'all' || f === e.kind ||
      (f === 'hsk3' && l.includes('3.0')) ||
      (f === 'hsk2' && l.includes('2.0')) ||
      (f === 'extra' && !l.includes('hsk') && e.kind === 'word') ||
      (f === 'class' && (e.class_related || '').toLowerCase() === 'sim')
    ) && (m !== 'audio_pt' || e.has_audio) && (m !== 'example_pt' || e.example || e.kind === 'grammar');
  });
}

function history(mode) {
  return new Map(state.progress.filter(p => p.mode === mode).map(p => [p.id, p]));
}

function metrics() {
  const h = history($('mode').value), all = filtered(), t = Math.floor(Date.now() / 1000);
  txt('total', String(state.entries.length));
  txt('due', String(all.filter(e => h.has(e.id) && h.get(e.id).due <= t).length));
  txt('newCount', String(all.filter(e => !h.has(e.id)).length));
  txt('emptyText', state.entries.length
    ? 'Escolha a modalidade e inicie uma sessão.'
    : 'Carregue o banco inicial HSK1 ou importe uma planilha XLSX em Dados e configurações.');
}

function showView(view) {
  for (const s of document.querySelectorAll('.view')) s.hidden = s.id !== view;
  for (const b of document.querySelectorAll('[data-view]')) {
    if (b.dataset.view === view) b.setAttribute('aria-current', 'page');
    else b.removeAttribute('aria-current');
  }
  if (view === 'pronunciations') {
    run(async () => { await refreshPronunciations(); await pollJob(true); });
  }
}

for (const b of document.querySelectorAll('[data-view]')) b.onclick = () => showView(b.dataset.view);
for (const id of ['mode', 'filter', 'queue']) $(id).onchange = metrics;

function stopMedia() {
  if (recorder && recorder.state !== 'inactive') recorder.stop();
  if (stream) stream.getTracks().forEach(t => t.stop());
  stream = null;
  $('reference').pause();
  $('reference').playbackRate = 1.0;
  $('reference').removeAttribute('src');
  $('refWrap').hidden = true;
  if (recordingUrl) { URL.revokeObjectURL(recordingUrl); recordingUrl = null; }
  $('recording').pause();
  $('recording').removeAttribute('src');
  $('recWrap').hidden = true;
  $('record').disabled = false;
  $('stopRecord').disabled = true;
}

function begin() {
  if (!$('session').hidden && !confirm('Encerrar a rodada atual e iniciar outra?')) return;
  stopMedia();
  activeMode = $('mode').value;
  const h = history(activeMode), t = Math.floor(Date.now() / 1000), q = $('queue').value;
  const a = filtered().filter(e =>
    q === 'all' ||
    (q === 'new' && !h.has(e.id)) ||
    (q === 'review' && h.has(e.id) && h.get(e.id).due <= t) ||
    (q === 'due' && (!h.has(e.id) || h.get(e.id).due <= t)));
  a.sort((x, y) => (h.get(x.id)?.due ?? Number.MAX_SAFE_INTEGER) - (h.get(y.id)?.due ?? Number.MAX_SAFE_INTEGER) || x.id - y.id);
  round = a.slice(0, Number($('limit').value));
  pos = 0; ratings = []; revealed = false;
  $('summary').hidden = true;
  $('session').hidden = !round.length;
  $('empty').hidden = !!round.length;
  if (!round.length) { notice('Nenhuma carta disponível neste filtro.'); return; }
  notice('');
  renderCard();
}

$('setup').onsubmit = e => { e.preventDefault(); if (!busy) begin(); };

function front(e) {
  return activeMode === 'pinyin_pt' ? e.pinyin
    : activeMode === 'hanzi_pt' ? e.hanzi
    : activeMode === 'example_pt' ? (e.example || e.hanzi)
    : activeMode === 'audio_pt' ? 'Escute a referência em mandarim'
    : e.pt;
}

function answer(e) {
  return activeMode === 'pt_pinyin' ? e.pinyin
    : activeMode === 'pt_hanzi' ? e.hanzi
    : activeMode === 'example_pt' ? (e.example_pt || e.pt)
    : e.pt;
}

function renderCard() {
  const e = round[pos];
  if (!e) return;
  txt('counter', `${pos + 1} de ${round.length}`);
  $('progress').max = round.length;
  $('progress').value = pos;
  txt('front', revealed ? answer(e) : front(e));
  txt('detail', revealed
    ? [`${e.hanzi} · ${e.pinyin}`, e.example && `${e.example} — ${e.example_pt}`, e.structure, e.note].filter(Boolean).join('\n')
    : '');
  txt('hint', revealed ? 'Clique para ocultar' : 'Clique para revelar');
  $('card').setAttribute('aria-label', revealed ? 'Ocultar resposta' : 'Revelar resposta');
  for (const b of document.querySelectorAll('[data-rate]')) b.disabled = !revealed || busy;
  $('listen').disabled = !e.has_audio;
  $('listenSlow').disabled = !e.has_audio && !e.has_slow_audio;
  $('listenExample').hidden = !(revealed && e.has_example_audio);
  $('record').disabled = !(navigator.mediaDevices && window.MediaRecorder);
}

$('card').onclick = () => { revealed = !revealed; renderCard(); };

function finish() {
  stopMedia();
  $('session').hidden = true;
  $('summary').hidden = false;
  txt('summaryText', `${ratings.length} respostas · ${ratings.filter(x => x === 2).length} Sei · ${ratings.filter(x => x === 1).length} Revisar · ${ratings.filter(x => x === 0).length} Ainda não.`);
  round = [];
}

for (const b of document.querySelectorAll('[data-rate]')) {
  b.onclick = () => run(async () => {
    if (!revealed || busy || !round[pos]) return;
    busy = true;
    renderCard();
    try {
      const r = await api('/api/rate', { id: round[pos].id, mode: activeMode, rating: Number(b.dataset.rate) });
      state.progress = state.progress.filter(p => p.id !== r.id || p.mode !== r.mode);
      state.progress.push(r);
      ratings.push(Number(b.dataset.rate));
      stopMedia();
      pos++; revealed = false;
      metrics();
      if (pos === round.length) finish();
    } finally {
      busy = false;
      if (round[pos]) renderCard();
    }
  });
}

$('end').onclick = () => { if (!busy) finish(); };
$('again').onclick = () => { $('summary').hidden = true; $('empty').hidden = false; };

async function playReference(url, playbackRate) {
  const player = $('reference');
  player.src = url;
  player.preservesPitch = true;
  player.defaultPlaybackRate = playbackRate;
  player.playbackRate = playbackRate;
  $('refWrap').hidden = false;
  await player.play();
}

$('listen').onclick = () => run(async () => {
  const e = round[pos];
  if (!e?.has_audio) return;
  notice('');
  await playReference(`/api/audio/${e.id}`, 1.0);
});

$('listenSlow').onclick = () => run(async () => {
  const e = round[pos];
  if (!e) return;
  if (e.has_slow_audio) {
    notice('');
    await playReference(`/api/audio/${e.id}?variant=slow`, 1.0);
  } else if (e.has_audio) {
    notice('Reproduzindo referência aprovada em ritmo mais lento (0.72x).');
    await playReference(`/api/audio/${e.id}`, 0.72);
  }
});

$('listenExample').onclick = () => run(async () => {
  const e = round[pos];
  if (!e?.has_example_audio) return;
  notice('');
  await playReference(`/api/audio/${e.id}?slot=example`, 1.0);
});

$('record').onclick = () => run(async () => {
  if (!round[pos] || !navigator.mediaDevices || !window.MediaRecorder) return;
  const current = round[pos].id;
  stream = await navigator.mediaDevices.getUserMedia({ audio: true });
  if (round[pos]?.id !== current) { stream.getTracks().forEach(t => t.stop()); return; }
  const chunks = [];
  recorder = new MediaRecorder(stream);
  const own = recorder;
  own.ondataavailable = e => { if (e.data.size) chunks.push(e.data); };
  own.onstop = () => {
    if (round[pos]?.id !== current || recorder !== own) return;
    if (recordingUrl) URL.revokeObjectURL(recordingUrl);
    recordingUrl = URL.createObjectURL(new Blob(chunks, { type: own.mimeType }));
    $('recording').src = recordingUrl;
    $('recWrap').hidden = false;
  };
  own.start();
  $('record').disabled = true;
  $('stopRecord').disabled = false;
});

$('stopRecord').onclick = () => {
  if (recorder?.state === 'recording') recorder.stop();
  if (stream) stream.getTracks().forEach(t => t.stop());
  stream = null;
  $('record').disabled = false;
  $('stopRecord').disabled = true;
};

function library() {
  const q = $('search').value.toLocaleLowerCase().trim();
  const all = state.entries.filter(e => Object.values(e).some(v => typeof v === 'string' && v.toLocaleLowerCase().includes(q)));
  const pages = Math.max(1, Math.ceil(all.length / 30));
  page = Math.min(page, pages - 1);
  $('list').replaceChildren();
  for (const e of all.slice(page * 30, page * 30 + 30)) {
    const b = document.createElement('button');
    b.className = 'item';
    for (const [tag, val] of [
      ['strong', e.hanzi],
      ['span', `${e.pinyin} · ${e.pt}`],
      ['span', [e.kind === 'grammar' ? e.topic : e.list, e.has_audio ? '♫ aprovada' : (e.audio_status === 'pending_review' ? '● pendente' : '')].filter(Boolean).join(' · ')]
    ]) {
      const n = document.createElement(tag);
      n.textContent = val;
      b.append(n);
    }
    b.onclick = () => openEditor(e);
    $('list').append(b);
  }
  txt('listInfo', `${all.length} registros · página ${page + 1}/${pages}`);
  $('prev').disabled = page === 0;
  $('next').disabled = page + 1 >= pages;
}

$('search').oninput = () => { page = 0; library(); };
$('prev').onclick = () => { page--; library(); };
$('next').onclick = () => { page++; library(); };

function openEditor(e) {
  edit = e || null;
  $('editFields').replaceChildren();
  for (const [k, label] of Object.entries(fields)) {
    const l = document.createElement('label');
    l.textContent = label;
    const input = document.createElement(k === 'kind' ? 'select' : 'input');
    input.name = k;
    if (k === 'kind') {
      for (const v of ['word', 'grammar']) {
        const o = document.createElement('option');
        o.value = v; o.textContent = v === 'word' ? 'Vocabulário' : 'Gramática';
        input.append(o);
      }
    } else {
      input.maxLength = 8192;
      input.required = ['hanzi', 'pinyin', 'pt'].includes(k);
    }
    input.value = e?.[k] ?? (k === 'kind' ? 'word' : '');
    l.append(input);
    $('editFields').append(l);
  }
  $('audioField').hidden = false;
  $('audioFile').value = '';
  $('editor').showModal();
}

$('add').onclick = () => openEditor(null);
$('cancelEdit').onclick = () => { if (!dialogBusy) $('editor').close(); };
$('editor').oncancel = e => { if (dialogBusy) e.preventDefault(); };

$('editForm').onsubmit = e => {
  e.preventDefault();
  run(async () => {
    if (dialogBusy) return;
    dialogBusy = true;
    try {
      const data = Object.fromEntries(new FormData($('editForm')));
      if (edit) data.id = edit.id;
      const r = await api('/api/entry', data);
      edit = { ...data, id: r.id };
      const file = $('audioFile').files[0];
      if (file) await api(`/api/audio/${r.id}`, file);
      $('editor').close();
      await refresh();
      notice('Registro salvo.');
    } finally { dialogBusy = false; }
  });
};

function makeBadge(st) {
  const [label, cls] = statusLabels[st] || [st, ''];
  const span = document.createElement('span');
  span.className = `badge ${cls}`.trim();
  span.textContent = label;
  return span;
}

function playReviewAudio(url, label) {
  const p = $('pPreview');
  p.src = url;
  txt('pPreviewLabel', label);
  $('pPreviewWrap').hidden = false;
  p.play().catch(() => {});
}

function renderPronunciations() {
  const f = $('pFilter').value;
  const q = $('pSearch').value.toLocaleLowerCase().trim();
  let rows = [];
  if (f === 'missing') {
    rows = (pData.missing_texts || []).map(m => ({ ...m, status: 'missing', missing: true }));
  } else {
    rows = (pData.items || []).filter(it => f === 'all' || it.status === f);
  }
  if (q) {
    rows = rows.filter(r =>
      (r.text || '').toLocaleLowerCase().includes(q) ||
      (r.speaker || '').toLocaleLowerCase().includes(q) ||
      (r.pinyin || '').toLocaleLowerCase().includes(q) ||
      (r.pt || '').toLocaleLowerCase().includes(q) ||
      (r.note || '').toLocaleLowerCase().includes(q));
  }
  const pages = Math.max(1, Math.ceil(rows.length / 25));
  pPage = Math.min(pPage, pages - 1);
  $('pList').replaceChildren();

  for (const r of rows.slice(pPage * 25, pPage * 25 + 25)) {
    const row = document.createElement('div');
    row.className = 'p-row';
    const meta = document.createElement('div');
    meta.className = 'p-meta';
    const title = document.createElement('strong');
    title.textContent = r.text;
    const sub = document.createElement('span');
    if (r.missing) {
      sub.textContent = [r.pinyin, r.pt, r.slot === 'example' ? 'Exemplo' : 'Principal'].filter(Boolean).join(' · ');
    } else {
      const kb = Math.max(1, Math.round((r.size_bytes || 0) / 1024));
      sub.textContent = [r.variant === 'slow' ? 'Lenta' : 'Normal', r.speaker || r.source_kind, r.engine, `${kb} KiB`, r.note].filter(Boolean).join(' · ');
    }
    meta.append(title, makeBadge(r.status), sub);

    const actions = document.createElement('div');
    actions.className = 'p-actions';
    if (r.missing) {
      const genBtn = document.createElement('button');
      genBtn.textContent = 'Gerar';
      genBtn.onclick = () => startSingleGenerate([r.text]);
      actions.append(genBtn);
    } else {
      const playBtn = document.createElement('button');
      playBtn.textContent = 'Ouvir';
      playBtn.onclick = () => playReviewAudio(`/api/pronunciations/${r.id}/audio`, `Audição: ${r.text} (${r.variant === 'slow' ? 'lenta' : 'normal'})`);
      actions.append(playBtn);

      if (r.status !== 'approved') {
        const appBtn = document.createElement('button');
        appBtn.className = 'primary';
        appBtn.textContent = 'Aprovar';
        appBtn.onclick = () => reviewItem(r.id, 'approved');
        actions.append(appBtn);
      }
      if (r.status !== 'rejected') {
        const rejBtn = document.createElement('button');
        rejBtn.textContent = 'Rejeitar';
        rejBtn.onclick = () => reviewItem(r.id, 'rejected');
        actions.append(rejBtn);
      }
      const regenBtn = document.createElement('button');
      regenBtn.textContent = 'Regenerar';
      regenBtn.onclick = () => startSingleGenerate([r.text]);
      const repBtn = document.createElement('button');
      repBtn.textContent = 'Substituir áudio';
      repBtn.onclick = () => { replacePid = r.id; $('pReplaceFile').value = ''; $('pReplaceFile').click(); };
      actions.append(regenBtn, repBtn);
    }
    row.append(meta, actions);
    $('pList').append(row);
  }
  txt('pInfo', `${rows.length} itens · página ${pPage + 1}/${pages}`);
  $('pPrev').disabled = pPage === 0;
  $('pNext').disabled = pPage + 1 >= pages;
}

$('pFilter').onchange = () => { pPage = 0; renderPronunciations(); };
$('pSearch').oninput = () => { pPage = 0; renderPronunciations(); };
$('pPrev').onclick = () => { pPage--; renderPronunciations(); };
$('pNext').onclick = () => { pPage++; renderPronunciations(); };

$('pReplaceFile').onchange = () => run(async () => {
  const f = $('pReplaceFile').files[0];
  if (!f || !replacePid) return;
  await api(`/api/pronunciations/${replacePid}/audio`, f);
  replacePid = null;
  await refresh();
  await refreshPronunciations();
  notice('Áudio substituído e aprovado.');
});

async function reviewItem(pid, status) {
  await run(async () => {
    await api(`/api/pronunciations/${pid}/review`, { status });
    await refresh();
    await refreshPronunciations();
  });
}

async function startSingleGenerate(texts) {
  await run(async () => {
    const r = await api('/api/pronunciations/generate', {
      engine: $('genEngine').value,
      speaker: $('genSpeaker').value,
      scope: 'all',
      include_slow: $('genSlow').checked,
      limit: Math.max(1, texts.length * 2),
      texts
    });
    notice(`Geração iniciada (${r.total} item(ns)) com ${r.speaker}.`);
    await pollJob(false);
  });
}

async function pollJob(quiet) {
  const job = await api('/api/pronunciations/job');
  const running = job.status === 'running';
  $('genStart').disabled = running;
  $('genCancel').disabled = !running;
  $('genJobBox').hidden = job.status === 'idle';
  if (job.status !== 'idle') {
    const total = Math.max(1, job.total || 1);
    $('genJobProgress').max = total;
    $('genJobProgress').value = (job.completed || 0) + (job.failed || 0);
    const tail = job.current_text ? ` · ${job.current_text}` : (job.error ? ` · ${job.error}` : '');
    txt('genJobText', `Status: ${job.status} · ${job.completed || 0}/${job.total || 0} gerados` +
      (job.failed ? ` (${job.failed} falhas)` : '') + tail);
  }
  if (running) {
    if (!jobTimer) jobTimer = setTimeout(() => { jobTimer = null; run(() => pollJob(false)); }, 1000);
  } else {
    if (jobTimer) { clearTimeout(jobTimer); jobTimer = null; }
    if (!quiet && (job.status === 'completed' || job.status === 'cancelled' || job.status === 'failed')) {
      await refresh();
      await refreshPronunciations();
    }
  }
}

$('genForm').onsubmit = e => {
  e.preventDefault();
  run(async () => {
    const r = await api('/api/pronunciations/generate', {
      engine: $('genEngine').value,
      speaker: $('genSpeaker').value,
      scope: $('genScope').value,
      include_examples: $('genExamples').checked,
      include_slow: $('genSlow').checked,
      limit: Number($('genLimit').value)
    });
    notice(r.total ? `Gerando ${r.total} pronúncia(s) com ${r.speaker} (${r.engine})...` : 'Nenhum texto pendente para este escopo.');
    await pollJob(false);
  });
};

$('genCancel').onclick = () => run(async () => {
  await api('/api/pronunciations/job/cancel', {});
  await pollJob(false);
});

async function downloadPack(url) {
  const r = await fetch(url);
  if (!r.ok) throw Error('Não foi possível exportar o pacote.');
  const blobUrl = URL.createObjectURL(await r.blob());
  const a = document.createElement('a');
  a.href = blobUrl;
  a.download = `sister-learning-pronunciations-${new Date().toISOString().slice(0, 10)}.zip`;
  a.click();
  setTimeout(() => URL.revokeObjectURL(blobUrl), 1000);
  notice('Pacote de pronúncias exportado.');
}

$('packExportAll').onclick = () => run(() => downloadPack('/api/pronunciations/pack'));
$('packExportApproved').onclick = () => run(() => downloadPack('/api/pronunciations/pack?approved_only=1'));

$('packImport').onclick = () => run(async () => {
  const f = $('packFile').files[0];
  if (!f) throw Error('Selecione o arquivo .zip de pronúncias.');
  $('packImport').disabled = true;
  try {
    const r = await api('/api/pronunciations/pack', f);
    await refresh();
    await refreshPronunciations();
    notice(`Pacote importado: ${r.imported} novas, ${r.updated} atualizadas.`);
  } finally { $('packImport').disabled = false; }
});

async function runSeed() {
  const r = await api('/api/seed', {});
  await refresh();
  notice(`Banco inicial carregado: ${r.added} adicionados, ${r.updated} atualizados.`);
}

$('seedBtn').onclick = () => run(runSeed);
$('loadSeedEmpty').onclick = () => run(runSeed);

$('import').onclick = () => run(async () => {
  const f = $('xlsx').files[0];
  if (!f) throw Error('Selecione o XLSX.');
  if (!$('session').hidden) throw Error('Encerre a rodada antes de importar.');
  $('import').disabled = true;
  try {
    const r = await api('/api/import', f);
    await refresh();
    notice(`${r.added} adicionados, ${r.updated} atualizados.`);
  } finally { $('import').disabled = false; }
});

$('backup').onclick = () => run(async () => {
  const r = await fetch('/api/backup');
  if (!r.ok) throw Error('Não foi possível exportar o backup.');
  const url = URL.createObjectURL(await r.blob());
  const a = document.createElement('a');
  a.href = url;
  a.download = `sister-learning-${new Date().toISOString().slice(0, 10)}.json`;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
  notice('Backup exportado.');
});

$('restore').onclick = () => run(async () => {
  const f = $('restoreFile').files[0];
  if (!f) throw Error('Selecione o backup.');
  if (!$('session').hidden) throw Error('Encerre a rodada antes de restaurar.');
  if (!confirm('Substituir todos os registros, revisões e referências atuais pelo backup?')) return;
  $('restore').disabled = true;
  try {
    const r = await api('/api/restore', f);
    await refresh();
    notice(`${r.restored} registros restaurados.`);
  } finally { $('restore').disabled = false; }
});

function theme(panda) {
  document.body.classList.toggle('panda', panda);
  txt('theme', `Tema: ${panda ? 'Panda' : 'Studio'}`);
  try { localStorage.setItem('sister-learning-theme', panda ? 'panda' : 'studio'); } catch {}
}

$('theme').onclick = () => theme(!document.body.classList.contains('panda'));
try { theme(localStorage.getItem('sister-learning-theme') === 'panda'); } catch {}
run(refresh);
