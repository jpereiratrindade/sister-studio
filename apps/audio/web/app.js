function apiUrl(path) {
  const prefix = location.pathname.startsWith("/integrations/studio") ? "/integrations/studio" : "";
  return prefix + (path.startsWith("/") ? path : "/" + path);
}

const state = {
  presets: [],
  generation: null,
  audioElement: null,
  startedAt: 0,
  duration: 0,
};

const $ = (selector) => document.querySelector(selector);
const $$ = (selector) => [...document.querySelectorAll(selector)];
const instrumentRoles = ["drums", "percussion", "bass", "harmony", "melody", "texture"];
let ensembleInstruments = {
  studio: {drums: "Bateria", percussion: "Percussão sintetizada", bass: "Baixo", harmony: "Harmonia", melody: "Melodia", texture: "Textura ambiente"},
  acoustic: {drums: "Bateria acústica", percussion: "Bloco de madeira", bass: "Contrabaixo acústico", harmony: "Violão de nylon", melody: "Flauta", texture: "Acordeão suave"},
  jazz: {drums: "Bateria jazz", percussion: "Vibrafone", bass: "Baixo fretless", harmony: "Rhodes", melody: "Sax alto", texture: "Trompete com surdina"},
  orchestral: {drums: "Percussão orquestral", percussion: "Tímpanos", bass: "Contrabaixo", harmony: "Cordas", melody: "Oboé", texture: "Trompa"},
  pop: {drums: "Bateria room", percussion: "Marimba", bass: "Baixo dedilhado", harmony: "Piano Yamaha", melody: "Guitarra limpa", texture: "Pad quente"},
  rock: {drums: "Bateria power", percussion: "Agogô", bass: "Baixo com palheta", harmony: "Guitarra com overdrive", melody: "Guitarra com distorção", texture: "Órgão Hammond"},
  blues: {drums: "Bateria com vassourinhas", percussion: "Vibrafone", bass: "Baixo dedilhado", harmony: "Piano elétrico", melody: "Gaita", texture: "Guitarra limpa"},
  chamber: {drums: "Percussão orquestral", percussion: "Tímpanos", bass: "Violoncelo", harmony: "Cordas de câmara", melody: "Clarinete", texture: "Trompa"},
  folk: {drums: "Bateria acústica", percussion: "Bloco de madeira", bass: "Contrabaixo acústico", harmony: "Violão de aço", melody: "Rabeca", texture: "Acordeão"},
  brazilian: {drums: "Bateria acústica", percussion: "Agogô", bass: "Contrabaixo acústico", harmony: "Violão de nylon", melody: "Acordeão", texture: "Flauta"},
  electronic: {drums: "Bateria eletrônica", percussion: "Bateria sintetizada", bass: "Baixo sintetizado", harmony: "Pad quente", melody: "Lead serrilhado", texture: "Pad new age"},
};
async function loadEnsembles() {
  const response = await fetch(apiUrl("/api/ensembles"));
  if (!response.ok) throw new Error("Não foi possível carregar os conjuntos instrumentais.");
  const ensembles = await response.json();
  ensembleInstruments = Object.fromEntries(ensembles.map((ensemble) => [
    ensemble.id,
    Object.fromEntries(Object.entries(ensemble.instruments).map(([role, instrument]) => [role, instrument.name])),
  ]));
}

function updateEnsembleLabels() {
  const instruments = ensembleInstruments[$("#ensemble").value] || ensembleInstruments.studio;
  Object.entries(instruments).forEach(([role, name]) => {
    $(`#${role}-instrument-label`).textContent = name;
  });
}

function syncInstrumentControls() {
  instrumentRoles.forEach((role) => {
    const enabled = $(`#${role}`).checked;
    const volume = $(`#${role}-volume`);
    volume.disabled = !enabled;
    volume.closest(".instrument-control").classList.toggle("is-muted", !enabled);
  });
}

async function loadPresets() {
  const response = await fetch(apiUrl("/api/presets"));
  if (!response.ok) throw new Error("Não foi possível carregar os presets.");
  state.presets = await response.json();
  $('#composition-presets').textContent=state.presets.length;
  renderPresets();
  applyPreset($("#style").value);
}

function applyPreset(id) {
  const preset = state.presets.find((item) => item.id === id);
  if (!preset) return;
  $("#bpm").value = preset.bpm;
  $("#intensity").value = Math.round(preset.intensity * 100);
  $("#complexity").value = Math.round(preset.complexity * 100);
  $("#scale").value = preset.scale;
  $("#progression").value = preset.progression;
  $("#register").value = preset.register;
  $("#voicing").value = preset.voicing;
  $("#harmonic-tension").value = Math.round(preset.harmonic_tension * 100);
  Object.entries(preset.layers).forEach(([layer, enabled]) => { $(`#${layer}`).checked = enabled; });
  Object.entries(preset.volumes || {}).forEach(([track, volume]) => {
    $(`#${track}-volume`).value = Math.round(volume * 100);
  });
  $("#preset-description").textContent = preset.description;
  updateRangeLabels();
  syncInstrumentControls();
}

function requestFromForm() {
  return {
    bpm: Number($("#bpm").value),
    duration_seconds: Number($("#duration").value),
    style: $("#style").value,
    intensity: Number($("#intensity").value) / 100,
    complexity: Number($("#complexity").value) / 100,
    key: $("#key").value,
    scale: $("#scale").value,
    progression: $("#progression").value,
    register: $("#register").value,
    voicing: $("#voicing").value,
    harmonic_tension: Number($("#harmonic-tension").value) / 100,
    seed: Number($("#seed").value),
    renderer: $("#renderer").value,
    ensemble: $("#ensemble").value,
    layers: {
      drums: $("#drums").checked,
      percussion: $("#percussion").checked,
      bass: $("#bass").checked,
      harmony: $("#harmony").checked,
      melody: $("#melody").checked,
      texture: $("#texture").checked,
    },
    drums_volume: Number($("#drums-volume").value) / 100,
    percussion_volume: Number($("#percussion-volume").value) / 100,
    bass_volume: Number($("#bass-volume").value) / 100,
    harmony_volume: Number($("#harmony-volume").value) / 100,
    melody_volume: Number($("#melody-volume").value) / 100,
    texture_volume: Number($("#texture-volume").value) / 100,
  };
}

function updateRangeLabels() {
  $("#intensity-value").textContent = `${$("#intensity").value}%`;
  $("#complexity-value").textContent = `${$("#complexity").value}%`;
  $("#harmonic-tension-value").textContent = `${$("#harmonic-tension").value}%`;
  instrumentRoles.forEach((track) => {
    $(`#${track}-volume-value`).textContent = `${$(`#${track}-volume`).value}%`;
  });
  $("#active-seed").textContent = $("#seed").value;
}

async function generate(event) {
  event.preventDefault();
  stopPlayback();
  const button = $("#generate-button");
  const message = $("#form-message");
  button.disabled = true;
  message.textContent = "Compondo eventos e renderizando MIDI, WAV e OGG…";
  try {
    const request = requestFromForm();
    const response = await fetch(apiUrl("/api/generations"), {
      method: "POST",
      headers: {"Content-Type": "application/json"},
      body: JSON.stringify(request),
    });
    const payload = await response.json();
    if (!response.ok) throw new Error(payload.error?.message || "Falha na geração.");
    state.generation = payload;
    renderGeneration(payload);
    saveHistory(request);
    message.textContent = "Composição concluída e pronta para reprodução.";
  } catch (error) {
    message.textContent = error.message;
    $("#result-state").textContent = "Falha na geração";
  } finally {
    button.disabled = false;
  }
}

function renderGeneration(generation) {
  const {song, request} = generation;
  $("#empty-state").classList.add("hidden");
  $("#timeline").classList.remove("hidden");
  $("#result-state").textContent = "Áudio concluído";
  $("#track-title").textContent = `${request.style.toUpperCase()} · ${request.key} ${request.scale === "minor" ? "menor" : "maior"}`;
  $("#track-summary").textContent = `${request.bpm} BPM · ${request.ensemble || "studio"} · seed ${generation.seed} · ${song.bars} compassos`;
  const downloads = {
    "#download-midi": generation.midi_url,
    "#download-wav": generation.wav_url,
    "#download-ogg": generation.ogg_url,
  };
  Object.entries(downloads).forEach(([selector, url]) => {
    const link = $(selector);
    link.href = url || "#";
    link.classList.toggle("disabled", !url);
    link.setAttribute("aria-disabled", String(!url));
  });
  ["play", "pause", "stop"].forEach((name) => { $(`#${name}-button`).disabled = false; });
  $("#bars-metric").textContent = song.bars;
  $("#layers-metric").textContent = song.tracks.length;
  const events = song.tracks.reduce((total, track) => total + track.notes.length, 0);
  $("#events-metric").textContent = events;
  state.duration = song.bars * song.beats_per_bar * 60 / song.bpm;
  $("#half-time").textContent = formatTime(state.duration / 2);
  $("#total-time").textContent = formatTime(state.duration);
  $("#playhead").style.setProperty("--play-duration", `${state.duration}s`);

  const tracks = $("#tracks");
  tracks.replaceChildren();
  const totalTicks = song.bars * song.beats_per_bar * song.ticks_per_quarter;
  song.tracks.forEach((track) => {
    const row = document.createElement("div");
    row.className = "track-row";
    const label = document.createElement("span");
    label.className = "track-label";
    label.textContent = track.name;
    row.append(label);
    track.notes.slice(0, 180).forEach((note) => {
      const block = document.createElement("i");
      block.className = `note-block role-${track.role}`;
      block.style.left = `${note.start_tick / totalTicks * 100}%`;
      block.style.width = `${Math.max(.45, note.duration_ticks / totalTicks * 100)}%`;
      block.style.top = `${6 + (127 - note.pitch) % 36}px`;
      row.append(block);
    });
    tracks.append(row);
  });
}

async function play() {
  if (!state.generation) return;
  if (state.audioElement?.paused && state.audioElement.currentTime > 0) {
    await state.audioElement.play();
    $("#playhead").style.animationPlayState = "running";
    $("#result-state").textContent = `Reproduzindo ${state.generation.renderer.id}`;
    return;
  }
  stopPlayback();
  state.audioElement = new Audio(state.generation.wav_url);
  state.audioElement.addEventListener("ended", () => {
    state.audioElement = null;
    $("#playhead").classList.remove("playing");
    $("#result-state").textContent = "Áudio concluído";
  });
  await state.audioElement.play();
  state.startedAt = performance.now();
  const playhead = $("#playhead");
  playhead.classList.remove("playing");
  void playhead.offsetWidth;
  playhead.classList.add("playing");
  $("#result-state").textContent = `Reproduzindo ${state.generation.renderer.id}`;
}

function pause() {
  if (!state.audioElement || state.audioElement.paused) return;
  state.audioElement.pause();
  $("#playhead").style.animationPlayState = "paused";
  $("#result-state").textContent = "Áudio pausado";
}

function stopPlayback() {
  if (state.audioElement) {
    state.audioElement.pause();
    state.audioElement.currentTime = 0;
  }
  state.audioElement = null;
  const playhead = $("#playhead");
  playhead?.classList.remove("playing");
  if (playhead) playhead.style.animationPlayState = "";
  if (state.generation) $("#result-state").textContent = "Áudio concluído";
}

function saveHistory() {
  renderHistory();
}

function applyRequest(request) {
  ["style", "bpm", "duration_seconds", "intensity", "complexity", "key", "scale", "progression",
    "register", "voicing", "harmonic_tension", "seed", "renderer", "ensemble"].forEach((key) => {
    const elementId = key === "duration_seconds" ? "duration" :
      key === "harmonic_tension" ? "harmonic-tension" : key;
    let value = request[key];
    if (value === undefined) return;
    if (key === "intensity" || key === "complexity" || key === "harmonic_tension") {
      value = Math.round(value * 100);
    }
    if ($(`#${elementId}`)) $(`#${elementId}`).value = value;
  });
  Object.entries(request.layers || {}).forEach(([key, value]) => { $(`#${key}`).checked = value; });
  Object.entries(request.volumes || {}).forEach(([track, volume]) => {
    $(`#${track}-volume`).value = Math.round(volume * 100);
  });
  updateRangeLabels();
  updateEnsembleLabels();
  syncInstrumentControls();
  showView("studio");
}

async function renderHistory() {
  const container = $("#history-list");
  container.replaceChildren();
  let history = [];
  try {
    const response = await fetch(apiUrl("/api/generations"));
    if (!response.ok) throw new Error();
    history = await response.json();
  } catch {
    const empty = document.createElement("div");
    empty.className = "empty-history";
    empty.textContent = "Não foi possível carregar seus arquivos.";
    container.append(empty);
    return;
  }
  if (!history.length) {
    $('#composition-total').textContent='0';
    const empty = document.createElement("div");
    empty.className = "empty-history";
    empty.textContent = "Você ainda não gerou composições nesta sessão.";
    container.append(empty);
    return;
  }
  history.forEach((generation) => {
    const item = generation.request;
    const row = document.createElement("article");
    row.className = "history-item";
    row.dataset.recordTitle=generation.title||item.style;
    row.dataset.recordTime=parseInt(generation.id.split('-')[1]||'0',16)||0;
    const copy = document.createElement("div");
    const title = document.createElement("strong");
    title.textContent = generation.title||`${item.style.toUpperCase()} · ${item.key} · ${item.bpm} BPM`;
    const summary = document.createElement("p");
    summary.textContent = `Seed ${item.seed} · ${item.duration_seconds}s`;
    const actions = document.createElement("div");
    actions.className = "history-actions";
    const rename=document.createElement('button');rename.type='button';rename.textContent='Renomear';
    rename.onclick=async()=>{
      const title=await window.StudioDialog.name('Renomear composição',generation.title||`${item.style} · ${item.key}`);
      if(title===null)return;
      rename.disabled=true;
      try{
        const response=await fetch(apiUrl(`/api/generations/${generation.id}`),{method:'PATCH',headers:{'Content-Type':'application/json'},body:JSON.stringify({title,version:generation.record_version||0})});
        if(!response.ok){const error=await response.json();throw Error(error.message||'Não foi possível renomear.');}
        await renderHistory();
      }catch(error){await window.StudioDialog.message('Não foi possível salvar',error.message);}finally{rename.disabled=false;}
    };actions.append(rename);
    [["MIDI", generation.midi_url], ["WAV", generation.wav_url], ["OGG", generation.ogg_url]].forEach(([label, url]) => {
      if (!url) return;
      const link = document.createElement("a");
      link.textContent = label;
      link.href = url;
      link.download = "";
      actions.append(link);
    });
    copy.append(title, summary);
    const button = document.createElement("button");
    button.type = "button";
    button.textContent = "Reutilizar";
    button.addEventListener("click", () => applyRequest(item));
    const remove = document.createElement("button");
    remove.type = "button";
    remove.textContent = "Excluir";
    remove.className = "danger";
    remove.addEventListener("click", async () => {
      if (!confirm("Excluir permanentemente esta composição e todos os formatos?")) return;
      const response = await fetch(`/api/generations/${generation.id}`, {method: "DELETE"});
      if (response.ok) renderHistory();
    });
    actions.append(button, remove);
    row.append(copy);
    if(generation.wav_url){const player=document.createElement('audio');player.controls=true;player.preload='none';player.src=apiUrl(generation.wav_url);player.setAttribute('aria-label',`Ouvir ${title.textContent}`);row.append(player);}
    row.append(actions);
    container.append(row);
  });
  $('#composition-total').textContent=history.length;
}

function renderPresets() {
  const container = $("#preset-grid");
  container.replaceChildren();
  state.presets.forEach((preset, index) => {
    const card = document.createElement("article");
    card.className = "preset-card panel";
    const number = document.createElement("span");
    number.className = "preset-number";
    number.textContent = `PRESET 0${index + 1}`;
    const title = document.createElement("h2");
    title.textContent = preset.name;
    const copy = document.createElement("p");
    copy.textContent = preset.description;
    const button = document.createElement("button");
    button.type = "button";
    button.textContent = `Usar ${preset.name}`;
    button.addEventListener("click", () => {
      $("#style").value = preset.id;
      applyPreset(preset.id);
      showView("studio");
    });
    card.append(number, title, copy, button);
    container.append(card);
  });
}

function showView(name) {
  const selected=['home','studio','presets','history','about'].includes(name)?name:'home';
  if(location.hash.slice(1)!==selected){location.hash=selected;return;}
  name=selected;
  window.scrollTo({top:0,behavior:'instant'});
  $$(".view").forEach((view) => view.classList.toggle("active", view.id === `view-${name}`));
  $$("[data-view]").forEach(
    (button) => button.classList.toggle("selected", button.dataset.view === name),
  );
  $('.nav-item.app-item[data-studio="composition"]').classList.add("selected");
}
window.addEventListener('hashchange',()=>showView(location.hash.slice(1)));

function formatTime(seconds) {
    const rounded = Math.round(seconds);
    return `${Math.floor(rounded / 60)}:${String(rounded % 60).padStart(2, "0")}`;
}

async function init() {
  showView(location.hash.slice(1)||'home');
  $("#voice-module-link").href = `https://${location.hostname}:18043/`;
  $("#video-module-link").href = `http://${location.hostname}:18014/`;
  if ($("#animation-module-link")) $("#animation-module-link").href = `http://${location.hostname}:18014/animation`;
  fetch(`https://${location.hostname}:18043/api/system/update`).then(r=>r.ok?r.json():null).then(data=>{
    if(!data)return;
    const vb=$("#versionBadge");
    if(vb){
      vb.textContent=data.current_version||"v0.3.0";
      if(data.update_available){
        vb.classList.add("has-update");
        vb.title=`Atualização disponível: ${data.latest_release_tag||"Nova versão"}\nExecute ./sister update para atualizar.`;
        vb.textContent=`${data.current_version} · Atualização!`;
      }
    }
  }).catch(()=>{});
  $$('[data-context="composition"] [data-view]').forEach(
    (button) => button.addEventListener("click", () => showView(button.dataset.view)),
  );
  $("#style").addEventListener("change", (event) => applyPreset(event.target.value));
  ["intensity", "complexity", "harmonic-tension", "seed", "drums-volume", "percussion-volume", "bass-volume",
    "harmony-volume", "melody-volume", "texture-volume"]
    .forEach((id) => $(`#${id}`).addEventListener("input", updateRangeLabels));
  instrumentRoles.forEach((role) => {
    $(`#${role}`).addEventListener("change", syncInstrumentControls);
  });
  $("#random-seed").addEventListener("click", () => {
    $("#seed").value = crypto.getRandomValues(new Uint32Array(1))[0];
    updateRangeLabels();
  });
  $("#generation-form").addEventListener("submit", generate);
  $("#renderer").addEventListener("change", () => {
    $("#renderer-description").textContent = $("#renderer").value === "soundfont"
      ? "Renderização instrumental pelo banco SoundFont configurado."
      : "Síntese interna estável da versão atual.";
  });
  $("#ensemble").addEventListener("change", () => {
    const descriptions = {
      studio: "Timbres originais com percussão sintetizada e textura ambiente.",
      acoustic: "Violão, contrabaixo, flauta, acordeão, bloco de madeira e bateria acústica.",
      jazz: "Rhodes, fretless, sax, trompete com surdina, vibrafone e kit Jazz.",
      orchestral: "Cordas, contrabaixo, oboé, trompa, tímpanos e percussão orquestral.",
      pop: "Piano, baixo, guitarra, pad, marimba e kit Room.",
      rock: "Guitarras, baixo com palheta, órgão Hammond, agogô e kit Power.",
      blues: "Piano elétrico, baixo, gaita, guitarra, vibrafone e vassourinhas.",
      chamber: "Cordas, violoncelo, clarinete, trompa, tímpanos e percussão orquestral.",
      folk: "Violão de aço, contrabaixo, rabeca, acordeão, bloco de madeira e bateria.",
      brazilian: "Violão, contrabaixo, acordeão, flauta, agogô e bateria acústica.",
      electronic: "Pad, synth bass, lead, pad new age, synth drums e kit eletrônico.",
    };
    $("#ensemble-description").textContent = descriptions[$("#ensemble").value];
    updateEnsembleLabels();
    syncInstrumentControls();
  });
  $("#play-button").addEventListener("click", () => play().catch(() => {
    $("#result-state").textContent = "Não foi possível reproduzir o WAV";
  }));
  $("#pause-button").addEventListener("click", pause);
  $("#stop-button").addEventListener("click", stopPlayback);
  renderHistory();
  try {
    const health = await fetch(apiUrl("/api/health")).then((response) => response.json());
    $("#service-status").textContent = health.status === "ok" ? "Motor C++ disponível" : "Motor indisponível";
    $(".status-dot").classList.toggle("online", health.status === "ok");
    const soundfont = (health.audio_renderers || []).find((renderer) => renderer.id === "soundfont");
    const option = $('#renderer option[value="soundfont"]');
    option.disabled = !soundfont?.available;
    option.textContent = soundfont?.available
      ? `Natural · ${soundfont.soundfont}`
      : "Natural · requer FluidSynth + SoundFont";
    await loadEnsembles();
    await loadPresets();
    updateEnsembleLabels();
    syncInstrumentControls();
  } catch (error) {
    $("#service-status").textContent = "Motor indisponível";
    $("#form-message").textContent = error.message;
  }
}

init();

for (const [id,path] of [['podcast-module-link','podcast.html'],['media-settings-link','settings.html']]) { const link=document.getElementById(id); if(link) link.href=`http://${location.hostname}:18013/${path}`; }
