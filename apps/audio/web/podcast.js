'use strict';
const $ = id => document.getElementById(id);
const apiRoot = '/api/podcast';
for (const link of document.querySelectorAll('[data-mobile-module]')) link.href = `${link.dataset.mobileModule==='voice'?'https':'http'}://${location.hostname}:${link.dataset.mobileModule==='voice'?'18043':'18014'}/`;
let assets = [], episodeAssetIds = [], clips = [], jobId = sessionStorage.getItem('podcast.job'), timer, requestId, busy = false;
// HTTP LAN does not always expose crypto.randomUUID. getRandomValues is available in that context.
const uuid = () => ([1e7]+-1e3+-4e3+-8e3+-1e11).replace(/[018]/g, c => (c ^ crypto.getRandomValues(new Uint8Array(1))[0] & 15 >> c / 4).toString(16));
let tabId = sessionStorage.getItem('podcast.tab');
if (!tabId) { tabId = uuid(); sessionStorage.setItem('podcast.tab', tabId); }
if ($('voice-link')) $('voice-link').href = `https://${location.hostname}:18043/`;
if ($('voice-module-link')) $('voice-module-link').href = `https://${location.hostname}:18043/`;
if ($('video-module-link')) $('video-module-link').href = `http://${location.hostname}:18014/`;
if ($('animation-module-link')) $('animation-module-link').href = `http://${location.hostname}:18014/animation`;
fetch(`https://${location.hostname}:18043/api/system/update`).then(r=>r.ok?r.json():null).then(data=>{
  if(!data)return;
  const vb=$('versionBadge');
  if(vb){
    vb.textContent=data.current_version||'v0.3.0';
    if(data.update_available){
      vb.classList.add('has-update');
      vb.title=`Atualização disponível: ${data.latest_release_tag||'Nova versão'}\nExecute ./sister update para atualizar.`;
      vb.textContent=`${data.current_version} · Atualização!`;
    }
  }
}).catch(()=>{});
function notice(message = '') { $('notice').textContent = message; $('clip-notice').textContent = message; }
async function api(path, options = {}) {
  const response = await fetch(apiRoot + path, {credentials:'same-origin', ...options});
  const data = await response.json();
  if (!response.ok) { const error = new Error(data.error || `Falha na operação (${response.status}).`); error.status = response.status; throw error; }
  return data;
}
const post = (path, data) => api(path, {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify(data)});
function element(tag, text, className) { const node = document.createElement(tag); if (text !== undefined) node.textContent = text; if (className) node.className = className; return node; }
function button(text, action, className) { const node = element('button', text, className); node.type = 'button'; node.onclick = () => Promise.resolve().then(action).catch(error => notice(error.message)); return node; }
function recipe() {
  return {asset_ids:episodeAssetIds, video_codec:$('video_codec').value, video_acceleration:$('video_acceleration').value, output:$('output').value, title:$('title').value, tab_id:tabId, target_lufs:Number($('target_lufs').value), true_peak:Number($('true_peak').value), channels:Number($('channels').value), fade_ms:Number($('fade_ms').value), clips};
}
const clock = seconds => { const value = Math.max(0, Math.round(seconds)); return `${String(Math.floor(value / 60)).padStart(2, '0')}:${String(value % 60).padStart(2, '0')}`; };
let preview, editor, episodes;
function stopPreview() { if (preview) { preview.pause(); preview.removeAttribute('src'); preview.load(); preview = undefined; } }
function changed() { stopPreview(); requestId = undefined; editor?.record(); saveDraft(); episodes?.mark(); }
function drawTimeline() {
  $('timeline').replaceChildren();
  if (!clips.length) $('timeline').append(element('p', 'Sua sequência aparece aqui. Importe um áudio e adicione à edição.', 'hint'));
  clips.forEach((clip, index) => {
    const asset = assets.find(a => a.id === clip.asset_id);
    const segment = button(`${index + 1} · ${clip.participant || asset?.name || 'Trecho'} · ${clock(clip.out - clip.in)}`, () => {
      editor.open(index);
    }, 'timeline-segment');
    segment.style.flexGrow = Math.max(.1, clip.out - clip.in);
    segment.title = segment.textContent; segment.setAttribute('aria-pressed', String(index === editor?.index)); $('timeline').append(segment);
  });
}
function validateRecipe() {
  if (clips.length < 2) throw new Error('Adicione pelo menos duas contribuições.');
  for (const [index, clip] of clips.entries()) {
    const asset = assets.find(a => a.id === clip.asset_id);
    if (!asset || !Number.isFinite(clip.in) || !Number.isFinite(clip.out) || clip.in < 0 || clip.out <= clip.in || clip.out > asset.duration)
      throw new Error(`Trecho ${index + 1}: informe início e fim válidos dentro do arquivo original.`);
  }
  const seconds = clips.reduce((sum, clip, index) => sum + clip.out - clip.in + (index < clips.length - 1 ? (clip.transition === 'crossfade' ? -clip.crossfade_ms : clip.pause_ms) / 1000 : 0), 0);
  if (seconds > 1800) throw new Error('O episódio ultrapassa o limite de 30 minutos. Reduza os trechos.');
  for (let index = 0; index < clips.length - 1; index++) {
    const clip = clips[index], next = clips[index + 1];
    if (clip.transition === 'crossfade' && clip.crossfade_ms / 1000 >= Math.min(clip.out - clip.in, next.out - next.in))
      throw new Error(`Trecho ${index + 1}: sobreposição deve ser menor que os dois trechos da junção.`);
  }
  if (!document.querySelectorAll('.sequence-panel input:invalid, .sequence-panel select:invalid, #clips input:invalid, #clips select:invalid').length) return;
  throw new Error('Revise os valores destacados: há campos fora dos limites permitidos.');
}
function saveDraft() {
  try { sessionStorage.setItem('podcast.draft', JSON.stringify({recipe:recipe(), requestId})); } catch { notice('Não foi possível guardar o rascunho nesta aba. Baixe a receita para preservá-lo.'); }
  let seconds = clips.reduce((sum, clip, i) => sum + clip.out - clip.in + (i < clips.length - 1 ? (clip.transition === 'crossfade' ? -clip.crossfade_ms : clip.pause_ms) / 1000 : 0), 0);
  $('export-format').textContent = $('output').value === 'video' ? 'MP4 + áudio' : 'WAV · MP3 · OGG';
  $('clip-count').textContent = `${clips.length} trechos`;
  $('episode-time').textContent = clock(seconds);
  drawTimeline(); editor?.update(); episodes?.mode();
  $('render-readiness').textContent = clips.length < 2 ? 'Para finalizar, adicione pelo menos dois trechos à sequência.' : 'Edição pronta para montagem. Confira os cortes antes de finalizar.';
  $('duration').textContent = `${clock(seconds)} · ${clips.length} trechos`;
}
function add(asset) {
  if (clips.length >= 20) throw new Error('O limite é de 20 trechos.');
  clips.push({asset_id:asset.id, participant:'', block:'', in:0, out:asset.duration, gain_db:0, pause_ms:200, transition:'pause', crossfade_ms:100});
  changed(); drawClips();
}
const compatiblePreviews = new Map();
function compatibleVideo(id, status, resource = "assets") {
  const key = `${resource}/${id}`;
  if (compatiblePreviews.has(key)) return compatiblePreviews.get(key);
  const promise = (async () => {
    let state = await post(`/${resource}/${id}/preview`, {});
    const deadline = Date.now() + 20 * 60 * 1000;
    while (['queued','running'].includes(state.status)) {
      status(`${state.phase}…`);
      if (Date.now() > deadline) throw new Error('A preparação da prévia continua no servidor. Tente novamente em alguns instantes.');
      await new Promise(resolve => setTimeout(resolve,1200)); state = await api(`/${resource}/${id}/preview-status`);
    }
    if (state.status !== 'completed') throw new Error(state.phase || 'Não foi possível preparar a prévia.');
    return `${apiRoot}/${resource}/${id}/preview`;
  })();
  compatiblePreviews.set(key,promise); promise.catch(() => compatiblePreviews.delete(key)); return promise;
}
function attachVideoSource(video, id, status = notice, resource = "assets") {
  video.dataset.asset = id; let fallback = false;
  video.onerror = async () => {
    if (fallback) { status('A prévia não pôde ser reproduzida. Consulte o diagnóstico multimídia.'); return; }
    fallback = true; status('Preparando uma prévia compatível para este navegador…');
    try {
      const source = await compatibleVideo(id,status,resource);
      if (video.dataset.asset !== id || !video.isConnected) return;
      video.src = source; video.load(); status('Prévia compatível pronta. Clique em reproduzir. Original preservado.');
    } catch (error) { status(error.message); }
  };
  video.preload = 'metadata'; video.src = `${apiRoot}/${resource}/${id}/${resource === "jobs" ? "mp4" : "audio"}`;
}
function drawAssets() {
  const episodeAssets = assets.filter(asset => episodeAssetIds.includes(asset.id));
  $('asset-count').textContent = `${episodeAssets.length} arquivos`;
  $('assets').replaceChildren();
  if (!episodeAssets.length) $('assets').append(element('p','Envie gravações ou copie locuções concluídas do módulo Voz.','hint'));
  for (const asset of episodeAssets) {
    const row = element('div', undefined, 'asset');
    row.append(element('strong', asset.name), element('span', `${asset.has_video ? 'Vídeo' : 'Áudio'} · ${clock(asset.duration)} · ${Math.round(asset.sample_rate / 1000)} kHz`, 'hint'));
    row.append(button('Adicionar à sequência', () => add(asset)));
    row.append(button('Remover do episódio', () => {
      if (clips.some(c => c.asset_id === asset.id)) throw new Error('Remova primeiro os trechos deste arquivo da sequência.');
      episodeAssetIds = episodeAssetIds.filter(id => id !== asset.id); changed(); drawAssets();
    }, 'danger'));
    const audio = element(asset.has_video ? 'video' : 'audio'); audio.controls = true; audio.preload = 'metadata';
    const mediaStatus = element('p', '', 'hint'); mediaStatus.setAttribute('role','status'); row.append(audio,mediaStatus); $('assets').append(row);
    if (asset.has_video) attachVideoSource(audio,asset.id,message=>mediaStatus.textContent=message); else audio.src = `${apiRoot}/assets/${asset.id}/audio`;
  }
}
function field(parent, label, key, clip, {min, max, step = 'any', type = 'number'} = {}) {
  const wrapper = element('label', label), input = element('input'); input.type = type; input.value = clip[key];
  input.setAttribute('aria-label', label);
  if (min !== undefined) input.min = min;
  if (max !== undefined) input.max = max;
  if (type === 'number') input.step = step; else input.maxLength = key === 'participant' ? 100 : 160;
  input.addEventListener('input', () => { clip[key] = type === 'number' ? Number(input.value) : input.value; changed(); });
  wrapper.append(input); parent.append(wrapper);
}
function drawClips() {
  const expanded = [...document.querySelectorAll('.clip-advanced')].map(node => node.open);
  stopPreview();
  $('clips').replaceChildren();
  if (!clips.length) $('clips').append(element('p', 'Adicione pelo menos duas contribuições da biblioteca.', 'empty'));
  clips.forEach((clip, index) => {
    const asset = assets.find(a => a.id === clip.asset_id); if (!asset) return;
    const row = element('article', undefined, 'clip'), head = element('div', undefined, 'clip-head');
    row.tabIndex = -1;
    row.dataset.clipIndex = index; row.hidden = index !== editor?.index;
    head.append(element('strong', `${index + 1}. ${asset.name}`));
    for (const [text, offset] of [['↑',-1], ['↓',1]]) {
      const move = button(text, () => { const next = index + offset; [clips[index], clips[next]] = [clips[next], clips[index]]; changed(); drawClips(); });
      move.disabled = index + offset < 0 || index + offset >= clips.length; move.setAttribute('aria-label', offset < 0 ? 'Mover contribuição para cima' : 'Mover contribuição para baixo'); head.append(move);
    }
    head.append(button('Remover', () => { clips.splice(index, 1); changed(); drawClips(); })); row.append(head);
    const fields = element('div', undefined, 'fields');
    field(fields, 'Participante', 'participant', clip, {type:'text'}); field(fields, 'Bloco / assunto', 'block', clip, {type:'text'});
    field(fields, 'Início (s)', 'in', clip, {min:0, max:asset.duration}); field(fields, 'Fim (s)', 'out', clip, {min:0, max:asset.duration});
    const advanced = element('details', undefined, 'clip-advanced'), advancedFields = element('div', undefined, 'fields');
    advanced.open = expanded[index] || false;
    advanced.append(element('summary', 'Volume e transição para o próximo trecho'), advancedFields);
    field(advancedFields, 'Ajuste após normalização (dB)', 'gain_db', clip, {min:-18, max:18, step:0.5});
    if (index < clips.length - 1) {
      const wrapper = element('label', 'Junção com o próximo trecho'), select = element('select');
      for (const [value, text] of [['pause','Pausa entre falas'],['crossfade','Sobrepor bordas (crossfade)']]) { const option = element('option',text); option.value = value; select.append(option); }
      select.value = clip.transition; select.onchange = () => { clip.transition = select.value; changed(); drawClips(); }; wrapper.append(select); advancedFields.append(wrapper);
      if (clip.transition === 'pause') field(advancedFields, 'Pausa (ms)', 'pause_ms', clip, {min:0,max:5000,step:10});
      else field(advancedFields, 'Sobreposição (ms)', 'crossfade_ms', clip, {min:5,max:1500,step:5});
    }
    row.append(fields, advanced);
    const audition = element('audio'); audition.controls = true; audition.preload = 'none'; audition.hidden = true;
    row.append(button('Ouvir trecho', async () => {
      if (!Number.isFinite(clip.in) || !Number.isFinite(clip.out) || clip.in < 0 || clip.out <= clip.in || clip.out > asset.duration) throw new Error('Revise início e fim antes de ouvir.');
      editor.stop(); stopPreview(); preview = audition; audition.hidden = false;
      audition.src = `${apiRoot}/assets/${asset.id}/audio`;
      audition.onloadedmetadata = () => { audition.currentTime = clip.in; };
      audition.ontimeupdate = () => { if (audition.currentTime >= clip.out || audition.currentTime < clip.in) audition.pause(); };
      await audition.play();
    }, 'audition-button'), audition);
    $('clips').append(row);
  }); saveDraft();
}
$('upload').onchange = async event => {
  const input = event.target; input.disabled = true;
  try {
    for (const file of input.files) {
      if (file.size > 50 * 1024 * 1024) throw new Error(`${file.name}: limite de 50 MB.`);
      notice(`Importando ${file.name}…`);
      const asset = await api('/assets/upload', {method:'POST', headers:{'Content-Type':'application/octet-stream', 'X-Audio-Name':encodeURIComponent(file.name)}, body:file});
      assets.push(asset); episodeAssetIds.push(asset.id); changed(); drawAssets();
    }
    notice('Contribuições importadas. Adicione-as à sequência.');
  } catch (error) { notice(error.message); } finally { input.disabled = false; input.value = ''; }
};
$('load-voice').onclick = async () => {
  const control = $('load-voice'); control.disabled = true;
  try {
    const library = await api('/voice-library'); $('voice-library').replaceChildren();
    if (!library.length) notice('Nenhuma locução concluída disponível no módulo Voz.');
    for (const item of library) {
      const row = element('div', undefined, 'voice'); row.append(element('strong', item.name));
      row.append(button('Copiar para montagem', async () => {
        notice('Copiando locução concluída…'); const asset = await post('/assets/from-voice', {id:item.id}); assets.push(asset); episodeAssetIds.push(asset.id); changed(); drawAssets(); notice('Locução copiada. O original foi preservado.');
      })); $('voice-library').append(row);
    }
  } catch (error) { notice(error.message); } finally { control.disabled = false; }
};
for (const id of ['video_codec','video_acceleration','output','title','target_lufs','true_peak','channels','fade_ms']) $(id).addEventListener('input', changed);
function downloadJSON(value, filename) {
  const url = URL.createObjectURL(new Blob([JSON.stringify(value,null,2)], {type:'application/json'})); const link = element('a'); link.href = url; link.download = filename; link.click(); setTimeout(() => URL.revokeObjectURL(url), 1000);
}
$('save-recipe').onclick = () => downloadJSON(recipe(), 'receita-podcast.json');
function active(state) { return ['queued','running','cancelling'].includes(state); }
async function poll() {
  clearTimeout(timer); if (!jobId) return;
  const followedId = jobId;
  try {
    const state = await api(`/jobs/${followedId}`);
    if (jobId !== followedId) return; $('progress-area').hidden = false; $('phase').textContent = state.phase;
    $('progress').value = state.percent; $('percent').textContent = `${state.percent}% · etapas concluídas`;
    busy = active(state.status); $('render').disabled = busy; $('cancel').hidden = !busy; $('cancel').disabled = state.status === 'cancelling';
    if (state.status === 'completed') {
      const report = await api(`/jobs/${followedId}/report`); if (jobId !== followedId) return; $('result').hidden = false;
      const hasVideo = report.exports.includes('mp4');
      $('player').hidden = hasVideo; $('video-player').hidden = !hasVideo;
      $('player').src = `${apiRoot}/jobs/${jobId}/wav`;
      if (hasVideo) attachVideoSource($('video-player'),jobId,notice,'jobs');
      const measured = report.after;
      $('metrics').textContent = `${report.duration_seconds.toFixed(1)} s · ${measured.integrated_lufs === null ? 'Volume não mensurável (silêncio ou trecho muito curto)' : measured.integrated_lufs.toFixed(1) + ' LUFS'} · pico ${measured.true_peak_dbfs === null ? 'não mensurável' : measured.true_peak_dbfs.toFixed(1) + ' dBTP'}${report.loudness_target_met === false ? '. O volume final não atingiu a tolerância de ±1 LU; confira o áudio e o relatório.' : ''}`;
      $('downloads').replaceChildren();
      for (const format of report.exports) { const link = element('a', `Baixar ${format.toUpperCase()}`); link.href = `${apiRoot}/jobs/${jobId}/${format}`; link.download = `podcast.${format}`; $('downloads').append(link); }
      $('downloads').append(button('Relatório JSON', () => downloadJSON(report, 'relatorio-podcast.json')), button('Receita desta montagem', async () => downloadJSON(await api(`/jobs/${jobId}/recipe`), 'receita-podcast.json')));
    }
    if (busy) timer = setTimeout(poll, 1200);
    else {
      if (state.status === 'cancelled' || state.status === 'failed') { requestId = undefined; saveDraft(); }
      await history();
    }
  } catch (error) {
    if (jobId !== followedId) return;
    if (error.status === 401 || error.status === 404) {
      jobId = null; sessionStorage.removeItem('podcast.job'); busy = false; $('render').disabled = false; $('progress-area').hidden = true; notice(error.message); return;
    }
    notice(`${error.message} O acompanhamento será tentado novamente; a montagem pode continuar no servidor.`);
    timer = setTimeout(poll, 3000);
  }
}
$('render').onclick = async () => {
  if (busy) return;
  try {
    validateRecipe();
    stopPreview(); editor.stop();
    busy = true; $('render').disabled = true; notice(); $('result').hidden = true;
    requestId ||= uuid(); saveDraft();
    await episodes.save();
    const job = await post('/jobs', {...recipe(), episode_id:episodes.current.id, request_id:requestId}); jobId = job.id; sessionStorage.setItem('podcast.job',jobId); await poll();
  } catch (error) { busy = false; $('render').disabled = false; notice(error.message); }
};
$('cancel').onclick = async () => { try { $('cancel').disabled = true; await post(`/jobs/${jobId}/cancel`, {}); await poll(); } catch (error) { $('cancel').disabled = false; notice(error.message); } };
const labels = {queued:'na fila', running:'em execução', cancelling:'interrompendo', completed:'concluído', cancelled:'interrompido', failed:'falhou'};
async function history() {
  const jobs = await api('/jobs'); $('jobs').replaceChildren();
  const visibleJobs = jobs.filter(job => $('all-session-jobs').checked || !episodes?.current || job.episode_id === episodes.current.id);
  if (!visibleJobs.length) $('jobs').append(element('p','Nenhuma exportação neste filtro. Você pode consultar todas as montagens da sessão.','hint'));
  for (const job of visibleJobs.sort((a,b) => b.updated_at - a.updated_at)) {
    const row = element('div', undefined, 'job'); row.append(element('span', `${job.title} · ${labels[job.status]} · ${job.percent}%`));
    row.append(button('Acompanhar / ouvir', async () => { jobId = job.id; sessionStorage.setItem('podcast.job',jobId); $('result').hidden = true; await poll(); }));
    if (!active(job.status)) row.append(button('Excluir montagem', async () => {
      await api(`/jobs/${job.id}`,{method:'DELETE'});
      if (jobId === job.id) { jobId = null; clearTimeout(timer); sessionStorage.removeItem('podcast.job'); $('result').hidden = true; $('progress-area').hidden = true; busy = false; $('render').disabled = false; requestId = undefined; saveDraft(); }
      await history();
    },'danger'));
    $('jobs').append(row);
  }
}
$('all-session-jobs').onchange = () => history().catch(error => notice(error.message));
$('refresh-jobs').onclick = () => history().catch(error => notice(error.message));
editor = new PodcastEditor({
  assets:() => assets, clips:() => clips, snapshot:() => JSON.stringify(recipe()), notice, changed, draw:drawClips, stopPreview,
  validate:() => { if (clips.length === 1) { const clip = clips[0], asset = assets.find(a=>a.id===clip.asset_id); if (!asset || !Number.isFinite(clip.in) || !Number.isFinite(clip.out) || clip.in < 0 || clip.out <= clip.in || clip.out > asset.duration) throw new Error('Revise os cortes do trecho.'); } else validateRecipe(); },
  restore:value => { const draft = JSON.parse(value); clips = draft.clips; episodeAssetIds = draft.asset_ids || [...new Set(clips.map(clip=>clip.asset_id))]; drawAssets(); for (const key of ['video_codec','video_acceleration','output','title','target_lufs','true_peak','channels','fade_ms']) $(key).value = draft[key] ?? (['video_codec','video_acceleration'].includes(key) ? 'auto' : key === 'output' ? 'audio' : ''); requestId = undefined; drawClips(); episodes?.mark(); }
});
episodes = new PodcastEpisodes({api, element, notice, changed, stop:() => { editor.stop(); stopPreview(); }, snapshot:() => JSON.stringify(recipe()), busy:() => busy,
  apply:draft => {
    stopPreview(); editor.stop(); if (editor.dialog.open) editor.dialog.close();
    clips = structuredClone(draft.clips || []);
    episodeAssetIds = draft.asset_ids || [...new Set(clips.map(clip=>clip.asset_id))]; drawAssets();
    for (const key of ['video_codec','video_acceleration','output','title','target_lufs','true_peak','channels','fade_ms']) $(key).value = draft[key] ?? (['video_codec','video_acceleration'].includes(key) ? 'auto' : '');
    requestId = undefined; drawClips(); editor.reset();
  },
  clearJob:() => {
    clearTimeout(timer); jobId = null; sessionStorage.removeItem('podcast.job');
    $('player').pause(); $('video-player').pause(); $('result').hidden = true; $('progress-area').hidden = true;
    history().catch(error=>notice(error.message));
  }
});
(async () => {
  $('render').disabled = true;
  try {
    const session = await api('/session'); assets = session.assets;
    try {
      const draft = JSON.parse(sessionStorage.getItem('podcast.draft'));
      if (draft?.recipe) {
        for (const key of ['video_codec','video_acceleration','output','title','target_lufs','true_peak','channels','fade_ms']) if (draft.recipe[key] !== undefined) $(key).value = draft.recipe[key];
        clips = draft.recipe.clips.filter(c => assets.some(a => a.id === c.asset_id)); episodeAssetIds = (draft.recipe.asset_ids || [...new Set(clips.map(clip=>clip.asset_id))]).filter(id=>assets.some(asset=>asset.id===id)); requestId = draft.requestId;
      }
    } catch { /* A damaged browser draft does not prevent opening the studio. */ }
    drawAssets(); drawClips(); editor.reset(); await episodes.init(); await history();
    if (jobId) {
      const jobs = await api('/jobs'); if (jobs.some(job => job.id === jobId)) await poll(); else { jobId = null; sessionStorage.removeItem('podcast.job'); }
    }
    if (!busy) $('render').disabled = false;
    else episodes.enterEdit();
    window.podcastReady = true;
  } catch (error) { notice(error.message); }
})();
