'use strict';
(() => {
  const dialog = $('productionDialog');
  const form = $('guidedPresentationForm');
  const api = '/api/production';
  let sourceId, source, inspected, reference, generation, preview, currentAudio, jobTimer;
  let voiceItems = [], engineItems = [], viewVersion = 0;
  window.videoProductionBusy = false;
  const uuid = () => {
    const bytes = crypto.getRandomValues(new Uint8Array(16)); bytes[6] = (bytes[6] & 15) | 64; bytes[8] = (bytes[8] & 63) | 128;
    const hex = [...bytes].map(value => value.toString(16).padStart(2, '0')).join('');
    return `${hex.slice(0,8)}-${hex.slice(8,12)}-${hex.slice(12,16)}-${hex.slice(16,20)}-${hex.slice(20)}`;
  };
  const token = () => uuid().replaceAll('-', '');
  const endpoint = suffix => `${api}/projects/${sourceId}${suffix}`;
  const post = (url, body) => json(url, {method: 'POST', headers: {'Content-Type': 'application/json'}, body: JSON.stringify(body)});
  function status(message, error = false) {
    $('guidedStatus').textContent = message;
    $('guidedStatus').dataset.error = String(error);
  }
  function updateAudioControls() {
    for (const id of ['guidedTrim', 'guidedListenCut', 'guidedAlign']) $(id).disabled = window.videoProductionBusy || !currentAudio || Boolean(source?.config.presentation);
    $('guidedUploadNarration').disabled = window.videoProductionBusy || !$('guidedNarrationFile').files.length || Boolean(source?.config.presentation);
  }
  function stopWatching() { clearInterval(jobTimer); jobTimer = null; $('guidedCancelVoice').hidden = true; }
  function updateGenerate() {
    $('guidedGenerate').disabled = window.videoProductionBusy || !reference || !$('guidedReferenceConfirmed').checked || !$('guidedScript').value.trim() || !$('guidedEngine').value;
  }
  async function operation(message, action) {
    if (window.videoProductionBusy) return;
    window.videoProductionBusy = true;
    const controls = [...dialog.querySelectorAll('button,input,textarea,select')];
    const before = controls.map(control => control.disabled);
    controls.forEach(control => { control.disabled = true; });
    status(message);
    try { await action(); }
    catch (error) { status(error.message, true); }
    finally {
      window.videoProductionBusy = false;
      controls.forEach((control, i) => { control.disabled = before[i]; });
      $('guidedCreate').disabled = !preview;
      updateGenerate();
      updateAudioControls();
    }
  }
  function step(name) {
    if (name !== 'import' && !sourceId) { status('Importe um pacote ou abra um projeto da biblioteca.', true); return; }
    dialog.querySelectorAll('[data-panel]').forEach(panel => { panel.hidden = panel.dataset.panel !== name; });
    dialog.querySelectorAll('.guided-steps [data-step]').forEach(button => {
      if (button.dataset.step === name) button.setAttribute('aria-current', 'step');
      else button.removeAttribute('aria-current');
    });
    if (name === 'review') refreshAudio().catch(error => status(error.message, true));
    if (name === 'finish') $('guidedFinalInfo').textContent = source ? `${source.config.project} · ${source.config.scenes.length} cenas` : '';
    dialog.scrollTop = 0;
  }
  dialog.querySelectorAll('[data-step]').forEach(button => { button.onclick = () => step(button.dataset.step); });
  function invalidatePreview() { preview = null; $('guidedCreate').disabled = true; $('guidedCards').hidden = true; $('guidedPlan').textContent = ''; }
  form.addEventListener('input', invalidatePreview);
  async function refreshSource(resetForm = false) {
    source = await json(endpoint(''));
    $('guidedProject').textContent = `Projeto: ${source.config.project}`;
    $('guidedScript').value = source.script_text || $('guidedScript').value;
    $('guidedRegenerating').hidden = !source.config.presentation;
    invalidatePreview();
    if (resetForm) {
      const saved = source.config.presentation?.settings;
      const base = source.background_scenes;
      const duration = base.reduce((sum, scene) => sum + Number(scene.duration), 0);
      const defaults = {
        title: `${source.config.project.slice(0, 120)} · apresentação`, institution: '',
        headline: source.config.project.slice(0, 90), year: '', subtitle: '',
        closing_headline: 'Uma história construída em conjunto', closing_text: '', credits: '',
        opening: true, ending: true,
        opening_duration: Math.max(1, Math.min(6, Math.round(duration * .1 * 10) / 10)),
        ending_duration: Math.max(1, Math.min(9, Math.round(duration * .12 * 10) / 10)),
        opening_image: 0, ending_image: Math.max(0, base.length - 1), ...saved
      };
      for (const name of ['opening_image', 'ending_image']) {
        const select = form.elements[name]; select.replaceChildren();
        base.forEach((scene, i) => select.add(new Option(`Cena ${i + 1}`, String(i))));
      }
      for (const [name, value] of Object.entries(defaults)) {
        const input = form.elements[name];
        if (!input) continue;
        if (input.type === 'checkbox') input.checked = Boolean(value); else input.value = value;
      }
    }
  }
  async function activate(record) {
    stopWatching(); viewVersion++; currentAudio = null;
    await json(`/api/projects/${record.id}/open`, {method: 'POST'});
    await activateVideoRecord(record);
    sourceId = record.id;
    await refreshSource(true);
  }
  async function show(existing) {
    if (!await prepareVideoSwitch()) return;
    stopWatching(); viewVersion++;
    sourceId = existing ? project?._studio_project_id || 'legacy' : null;
    source = null; generation = null; reference = null; currentAudio = null;
    $('guidedNarrationFile').value = '';
    $('guidedProjectAudio').pause(); $('guidedProjectAudio').hidden = true; $('guidedAudioInfo').textContent = '';
    $('guidedReference').pause(); $('guidedReference').hidden = true; $('guidedTranscript').value = '';
    $('guidedGeneratedAudio').hidden = true; $('guidedAttach').hidden = true;
    $('guidedFidelity').hidden = true; $('guidedVoiceResult').textContent = '';
    $('guidedScript').value = ''; $('guidedProject').textContent = '';
    $('guidedReferenceConfirmed').checked = false;
    dialog.showModal(); status(''); updateGenerate(); updateAudioControls();
    if (sourceId) {
      await operation('Carregando projeto…', async () => { await refreshSource(true); step('voice'); status('Escolha uma etapa para continuar esta produção.'); });
    } else step('import');
    let pending;
    try { pending = JSON.parse(sessionStorage.getItem('studio.production.voice') || 'null'); }
    catch (_) { sessionStorage.removeItem('studio.production.voice'); }
    if (pending?.project === sourceId) {
      await operation('Consultando a última geração…', async () => {
        const job = await json(`${api}/voice/jobs/${pending.job}`);
        if (job.status === 'completed' && job.result) await generated(job.result);
        else if (['running', 'cancelling'].includes(job.status)) {
          watchJob(pending.job); status('A narração continua no módulo Voz. Acompanhe o andamento ou interrompa a geração.');
        } else status(`Última geração: ${job.status}.`);
      });
    }
  }
  $('guidedStart').onclick = () => show(false).catch(error => toast(error.message));
  $('guidedExisting').onclick = () => show(true).catch(error => toast(error.message));
  function close() {
    if (window.videoProductionBusy) return;
    dialog.querySelectorAll('audio').forEach(player => player.pause()); dialog.close();
  }
  $('guidedClose').onclick = close;
  dialog.addEventListener('cancel', event => { if (window.videoProductionBusy) event.preventDefault(); });
  dialog.addEventListener('close', () => {
    stopWatching(); viewVersion++;
    dialog.querySelectorAll('audio').forEach(player => player.pause());
  });
  $('guidedInspect').onclick = () => operation('Conferindo arquivos e preparando as imagens. Aguarde…', async () => {
    const file = $('guidedZip').files[0]; if (!file) throw new Error('Selecione o ZIP de mídias.');
    if (inspected) { await json(`${api}/import/${inspected.import_id}`, {method: 'DELETE'}); inspected = null; }
    $('guidedImportSummary').hidden = true;
    const data = new FormData(); data.append('file', file); if ($('guidedTitle').value.trim()) data.append('title', $('guidedTitle').value.trim());
    inspected = await json(`${api}/import/inspect`, {method: 'POST', body: data});
    $('guidedInventory').textContent = `${inspected.title} · ${inspected.scenes} cenas · ${inspected.duration_seconds.toFixed(2)} s · ${inspected.inventory.length} arquivos · ${inspected.subtitles ? 'com legendas' : 'sem legendas'}. SHA-256: ${inspected.archive_sha256}`;
    $('guidedDiagnostics').textContent = inspected.diagnostics.join(' ');
    $('guidedImportedScript').textContent = inspected.script_text || 'Sem roteiro de narração no pacote.';
    $('guidedGallery').replaceChildren();
    for (let i = 0; i < Math.min(20, inspected.scenes); i++) {
      const image = document.createElement('img'); image.src = `${api}/import/${inspected.import_id}/image/${i}`; image.alt = `Cena ${i + 1}`; image.loading = 'lazy'; $('guidedGallery').append(image);
    }
    $('guidedImportSummary').hidden = false; status('Pacote validado. Confira as cenas e constitua o projeto. A inspeção expira em 30 minutos.');
  });
  $('guidedCancelImport').onclick = () => operation('Descartando inspeção…', async () => {
    if (inspected) await json(`${api}/import/${inspected.import_id}`, {method: 'DELETE'});
    inspected = null; $('guidedImportSummary').hidden = true; status('Inspeção descartada.');
  });
  $('guidedCommit').onclick = () => operation('Constituindo projeto independente…', async () => {
    if (!inspected) throw new Error('Inspecione o pacote primeiro.');
    const result = await post(`${api}/import/${inspected.import_id}/commit`, {archive_sha256: inspected.archive_sha256});
    await activate(result.record); inspected = null; $('guidedImportSummary').hidden = true;
    $('guidedZip').value = ''; step('voice'); status('Projeto constituído. Revise o roteiro e escolha a voz.');
  });
  $('guidedLoadVoices').onclick = () => operation('Consultando as vozes locais…', async () => {
    const [voices, engines] = await Promise.all([json(`${api}/voice/voices`), json(`${api}/voice/engines`)]);
    voiceItems = voices.custom.filter(voice => voice.speaker_reference_available && voice.engines?.length);
    engineItems = engines.items.filter(engine => engine.available);
    $('guidedVoice').replaceChildren(new Option('Selecione uma voz', ''));
    voiceItems.forEach(voice => $('guidedVoice').add(new Option(voice.label, voice.value)));
    $('guidedEngine').replaceChildren();
    engineItems.forEach(engine => $('guidedEngine').add(new Option(engine.label, engine.id)));
    $('guidedEngine').value = engines.default; reference = null;
    $('guidedReferenceConfirmed').checked = false; $('guidedReference').hidden = true; $('guidedTranscript').value = '';
    status(voiceItems.length ? 'Selecione a voz e confira sua referência.' : 'Nenhum perfil com referência disponível. Cadastre uma voz no módulo Voz.');
  });
  $('guidedVoice').onchange = () => operation('Abrindo a referência da voz…', async () => {
    reference = null; $('guidedReferenceConfirmed').checked = false; $('guidedReference').pause(); $('guidedReference').hidden = true; $('guidedTranscript').value = '';
    const value = $('guidedVoice').value; if (!value) return;
    const id = value.slice('profile:'.length);
    reference = await json(`${api}/voice/reference/${id}/details`);
    $('guidedReference').src = `${api}/voice/reference/${id}/audio`; $('guidedReference').hidden = false;
    $('guidedTranscript').value = reference.transcript;
    const supported = voiceItems.find(voice => voice.value === value).engines;
    [...$('guidedEngine').options].forEach(option => { option.disabled = !supported.includes(option.value); });
    if (!supported.includes($('guidedEngine').value)) $('guidedEngine').value = supported.find(engine => engineItems.some(item => item.id === engine)) || '';
    status('Ouça a referência e confira a transcrição antes de confirmar.');
  });
  $('guidedReferenceConfirmed').onchange = updateGenerate;
  $('guidedScript').oninput = updateGenerate;
  $('guidedEngine').onchange = updateGenerate;
  function watchJob(id) {
    stopWatching();
    const version = viewVersion;
    let checking = false;
    $('guidedCancelVoice').hidden = false; $('guidedCancelVoice').disabled = false;
    $('guidedCancelVoice').onclick = async () => {
      try { await post(`${api}/voice/jobs/${id}/cancel`, {}); status('Interrupção solicitada ao módulo Voz.'); } catch (error) { status(error.message, true); }
    };
    jobTimer = setInterval(async () => {
      if (checking) return;
      checking = true;
      try {
        const job = await json(`${api}/voice/jobs/${id}`);
        if (version !== viewVersion || !dialog.open) return;
        status(`Narração: ${job.status}${job.phase ? ' · ' + job.phase : ''}. A geração pode levar alguns minutos.`);
        if (!['running', 'cancelling'].includes(job.status)) {
          stopWatching();
          if (job.status === 'completed' && job.result && generation?.id !== job.result.id) await generated(job.result);
        }
      } catch (error) {
        if (version === viewVersion && dialog.open) status(`Não foi possível consultar a narração: ${error.message}. A consulta será repetida.`, true);
      } finally { checking = false; }
    }, 3000);
  }
  async function generated(result) {
    if (!/^[a-f0-9-]{36}$/.test(result.id)) throw new Error('Resultado vocal inválido.');
    const version = viewVersion;
    generation = result;
    $('guidedGeneratedAudio').src = `${api}/voice/output/${result.id}.wav`;
    $('guidedGeneratedAudio').hidden = false; $('guidedAttach').hidden = false;
    $('guidedVoiceResult').textContent = `Narração gerada · ${Number(result.duration).toFixed(2)} s. A escuta e aprovação do resultado ainda dependem de você.`;
    step('review');
    try {
      const fidelity = await json(`${api}/voice/fidelity/${result.id}`);
      if (version !== viewVersion || generation?.id !== result.id) return;
      const lines = (fidelity.segments || []).map((segment, index) => `Trecho ${index + 1}\nPrevisto: ${segment.expected_text || segment.text || ''}\nReconhecido: ${segment.recognized_text || segment.asr_text || ''}\nDiagnóstico: ${segment.status || segment.quality_status || ''}`);
      $('guidedFidelityText').textContent = lines.length ? lines.join('\n\n') : JSON.stringify(fidelity, null, 2);
      $('guidedFidelity').hidden = false;
    } catch (_) { if (version === viewVersion) $('guidedFidelity').hidden = true; }
    if (version !== viewVersion) return;
    status('Narração disponível para ouvir. Associe ao projeto somente depois de revisar.');
  }
  $('guidedGenerate').onclick = () => operation('Preparando a geração vocal…', async () => {
    if (!reference || !$('guidedReferenceConfirmed').checked) throw new Error('Confira e confirme a referência vocal.');
    const id = uuid(); sessionStorage.setItem('studio.production.voice', JSON.stringify({project: sourceId, job: id}));
    generation = null; watchJob(id);
    try {
      const script = $('guidedScript').value;
      const result = await post(`${api}/voice/generate`, {
        text: script, language: 'portuguese', voice: $('guidedVoice').value,
        engine: $('guidedEngine').value, paragraph_pause_ms: 650, temperature: 0.7, non_streaming_mode: true,
        reference_confirmed: true, reference_audio_sha256: reference.audio_sha256,
        reference_transcript: reference.transcript, job_id: id
      });
      result.script_text = script;
      if (generation?.id !== result.id) await generated(result);
    } finally { stopWatching(); }
  });
  async function refreshAudio() {
    const version = viewVersion;
    const audioUrl = endpoint('/audio');
    $('guidedProjectAudio').pause(); $('guidedProjectAudio').ontimeupdate = null;
    try {
      const audio = await json(audioUrl);
      if (version !== viewVersion) return;
      currentAudio = audio;
      $('guidedProjectAudio').src = `/api/audio/narration?project=${sourceId}&v=${currentAudio.audio_sha256}`;
      $('guidedProjectAudio').hidden = false;
      $('guidedAudioInfo').textContent = `Narração do projeto: ${currentAudio.duration_seconds.toFixed(2)} s. SHA-256: ${currentAudio.audio_sha256}`;
    } catch (error) {
      if (version !== viewVersion) return;
      currentAudio = null; $('guidedProjectAudio').hidden = true;
      $('guidedAudioInfo').textContent = error.status === 404 ? 'Nenhuma narração associada ao projeto.' : error.message;
    }
    updateAudioControls();
  }
  async function attachNarration(file, result) {
    await refreshSource();
    const data = new FormData();
    data.append('file', file, 'narracao.wav'); data.append('source_sha256', source.source_sha256);
    if (result) {
      data.append('generation_id', result.id);
      if (result.script_text) data.append('script_text', result.script_text);
    }
    await json(endpoint('/narration'), {method: 'POST', body: data});
    await loadProject(); await poll(); await refreshSource(); await refreshAudio();
    status('Narração associada. Cenas e legendas ajustadas proporcionalmente; confira o resultado.');
  }
  $('guidedAttach').onclick = () => operation('Associando a narração e ajustando a linha do tempo…', async () => {
    if (!generation) throw new Error('Gere e revise uma narração primeiro.');
    const response = await fetch(`${api}/voice/output/${generation.id}.wav`);
    if (!response.ok) throw new Error('Não foi possível obter o WAV gerado.');
    await attachNarration(await response.blob(), generation);
  });
  $('guidedNarrationFile').onchange = updateAudioControls;
  $('guidedUploadNarration').onclick = () => operation('Associando o WAV e ajustando a linha do tempo…', async () => {
    const file = $('guidedNarrationFile').files[0];
    if (!file) throw new Error('Selecione uma narração WAV.');
    if (file.size > 96 * 1048576) throw new Error('A narração excede 96 MiB.');
    await attachNarration(file);
    $('guidedNarrationFile').value = '';
  });
  $('guidedListenCut').onclick = async () => {
    const player = $('guidedProjectAudio'); const start = Number($('guidedCutStart').value), end = Number($('guidedCutEnd').value);
    if (!currentAudio || !(end > start && start >= 0 && end <= currentAudio.duration_seconds)) { status('Informe um intervalo válido em segundos.', true); return; }
    player.currentTime = start; player.ontimeupdate = () => { if (player.currentTime >= end) { player.pause(); player.ontimeupdate = null; } }; await player.play();
  };
  $('guidedTrim').onclick = () => operation('Removendo o trecho e preservando o áudio anterior…', async () => {
    if (!currentAudio) throw new Error('Nenhuma narração disponível.');
    const cuts = [[Number($('guidedCutStart').value), Number($('guidedCutEnd').value)]];
    await post(endpoint('/trim'), {audio_sha256: currentAudio.audio_sha256, cuts});
    await loadProject(); await poll(); await refreshSource(); await refreshAudio();
    status('Trecho removido. Ouça a versão editada e confira cenas e legendas.');
  });
  $('guidedAlign').onclick = () => operation('Ajustando os tempos à narração…', async () => {
    if (!currentAudio) throw new Error('Nenhuma narração disponível.');
    await post(endpoint('/align'), {audio_sha256: currentAudio.audio_sha256});
    await loadProject(); await poll(); await refreshSource(); await refreshAudio();
    status('Tempos ajustados proporcionalmente. Confira a correspondência entre imagem, texto e voz.');
  });
  function getSettings() {
    const values = {};
    for (const input of form.elements) {
      if (!input.name) continue;
      values[input.name] = input.type === 'checkbox' ? input.checked : ['opening_duration', 'ending_duration', 'opening_image', 'ending_image'].includes(input.name) ? Number(input.value) : input.value.trim();
    }
    return values;
  }
  async function photo(index) {
    const image = new Image(); image.src = endpoint(`/background/${index}`) + '?v=' + source.source_sha256; await image.decode(); return image;
  }
  function lines(context, text, x, y, width, fontSize, lineHeight, maxLines, weight = 600) {
    context.font = `${weight} ${fontSize}px "DejaVu Sans",sans-serif`;
    const result = [];
    for (const paragraph of text.split('\n')) {
      let row = '';
      for (const word of paragraph.split(/\s+/).filter(Boolean)) {
        if (context.measureText(word).width > width) throw new Error('Há uma palavra longa demais para o cartão. Abrevie o texto.');
        if (row && context.measureText(row + ' ' + word).width > width) { result.push(row); row = word; } else row += (row ? ' ' : '') + word;
      }
      result.push(row);
    }
    if (result.length > maxLines) throw new Error('O texto não cabe no cartão. Reduza o texto e prepare a prévia novamente.');
    result.forEach((row, index) => context.fillText(row, x, y + index * lineHeight));
    return result.length * lineHeight;
  }
  function draw(canvas, image, settings, ending) {
    const c = canvas.getContext('2d'); canvas.width = 1920; canvas.height = 1080;
    c.drawImage(image, 0, 0, 1920, 1080);
    const gradient = c.createLinearGradient(0, 0, 1920, 500);
    gradient.addColorStop(0, 'rgba(8,23,43,.97)'); gradient.addColorStop(.55, 'rgba(8,23,43,.86)'); gradient.addColorStop(1, 'rgba(8,23,43,.3)');
    c.fillStyle = gradient; c.fillRect(0, 0, 1920, 1080);
    c.strokeStyle = 'rgba(255,255,255,.2)'; c.lineWidth = 2; c.strokeRect(52, 52, 1816, 976);
    c.fillStyle = '#c4e582'; c.fillRect(115, 141, 110, 7);
    c.fillStyle = '#e6efee'; lines(c, settings.institution, 115, 210, 1450, 28, 36, 2);
    c.fillStyle = '#c4e582'; lines(c, settings.year, 115, 320, 800, 68, 80, 1, 500);
    c.fillStyle = '#fff'; const height = lines(c, ending ? settings.closing_headline : settings.headline, 115, 440, 1180, 74, 90, 3, 700);
    c.fillStyle = '#d9e2ea'; lines(c, ending ? settings.closing_text : settings.subtitle, 120, 460 + height, 1120, 29, 40, 3, 400);
    if (ending && settings.credits) {
      c.fillStyle = 'rgba(8,23,43,.8)'; c.fillRect(1360, 350, 440, 580);
      c.fillStyle = '#c4e582'; lines(c, 'CRÉDITOS', 1390, 405, 380, 24, 30, 1);
      c.fillStyle = '#edf2f6'; lines(c, settings.credits, 1390, 460, 380, 24, 34, 12, 400);
    }
    c.fillStyle = '#c4e582'; c.fillRect(115, 964, 70, 3);
    return canvas;
  }
  form.onsubmit = event => {
    event.preventDefault(); operation('Preparando os cartões para revisão…', async () => {
      invalidatePreview(); const settings = getSettings();
      const plan = await post(endpoint('/presentation/plan'), {settings});
      const images = await Promise.all([settings.opening ? photo(settings.opening_image) : null, settings.ending ? photo(settings.ending_image) : null]);
      for (const [index, role] of ['opening', 'ending'].entries()) {
        const canvas = $(role === 'opening' ? 'guidedOpening' : 'guidedEnding'); canvas.parentElement.hidden = !settings[role];
        if (images[index]) draw(canvas, images[index], settings, role === 'ending');
      }
      preview = {settings, plan, request_id: token()}; $('guidedCards').hidden = false;
      $('guidedPlan').textContent = `${plan.scene_count} cenas · ${plan.duration_seconds.toFixed(2)} s. ${plan.diagnostics.join(' ')}`;
      status('Confira a prévia e os créditos. Criar a versão preservará o projeto anterior.');
    });
  };
  const png = canvas => new Promise((resolve, reject) => canvas.toBlob(blob => blob ? resolve(blob) : reject(new Error('Não foi possível gerar o cartão.')), 'image/png'));
  $('guidedCreate').onclick = () => operation('Constituindo a nova versão com os cartões…', async () => {
    if (!preview) throw new Error('Prepare e revise a prévia primeiro.');
    const data = new FormData(); data.append('payload', JSON.stringify({settings: preview.settings, request_id: preview.request_id, source_sha256: preview.plan.source_sha256}));
    for (const role of ['opening', 'ending']) if (preview.settings[role]) data.append(role, await png($(role === 'opening' ? 'guidedOpening' : 'guidedEnding')), role + '.png');
    const result = await json(endpoint('/presentation'), {method: 'POST', body: data});
    await activate(result.record); step('finish'); status('Nova versão criada. O projeto de origem permanece na biblioteca.');
  });
  $('guidedEdit').onclick = () => { close(); location.hash = 'scenes'; };
  $('guidedRender').onclick = () => { close(); location.hash = 'production'; $('render').click(); };
})();
