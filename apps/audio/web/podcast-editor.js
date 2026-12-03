'use strict';
// Browser-only audition and editing controls. The C++ render remains authoritative.
class PodcastEditor {
  constructor(host) {
    this.host = host; this.index = 0; this.cursor = 0; this.zoom = 1;
    this.undoStack = []; this.redoStack = []; this.last = host.snapshot();
    this.buffers = new Map(); this.sources = []; this.generation = 0;
    this.dialog = document.getElementById('clip-dialog');
    document.getElementById('close-clip-dialog').onclick = () => this.dialog.close();
    document.getElementById('done-clip-dialog').onclick = () => this.dialog.close();
    document.getElementById('dialog-undo').onclick = () => this.restore(false);
    document.getElementById('dialog-redo').onclick = () => this.restore(true);
    this.dialog.addEventListener('close', () => { this.host.stopPreview(); document.body.classList.remove('editing-clip'); document.querySelectorAll('.timeline-segment')[this.index]?.focus(); });
    this.video = document.getElementById('clip-video');
    this.video.ontimeupdate = () => {
      const clip = this.host.clips()[this.index]; if (!clip || this.video.hidden) return;
      if (this.video.currentTime >= clip.out) this.video.pause();
      this.cursor = Math.max(clip.in, Math.min(clip.out, this.video.currentTime)); this.paint();
    };
    this.video.onplay = () => { this.host.stopPreview(); const clip = this.host.clips()[this.index]; if (this.video.currentTime < clip.in || this.video.currentTime >= clip.out) this.video.currentTime = clip.in; };
    this.dialog.addEventListener('close', () => this.video.pause());
    this.canvas = document.getElementById('waveform');
    this.canvas.onclick = event => {
      const clip = this.host.clips()[this.index]; if (!clip || !this.view) return;
      const box = this.canvas.getBoundingClientRect();
      this.cursor = this.view.start + Math.max(0, Math.min(1, (event.clientX - box.left) / box.width)) * this.view.length;
      if (!this.video.hidden) this.video.currentTime = this.cursor;
      this.paint();
    };
    this.canvas.onkeydown = event => {
      if (!['ArrowLeft','ArrowRight'].includes(event.key)) return;
      event.preventDefault(); const clip = this.host.clips()[this.index]; if (!clip) return;
      this.cursor = Math.max(clip.in, Math.min(clip.out, this.cursor + (event.key === 'ArrowLeft' ? -1 : 1) * (event.shiftKey ? 1 : .01))); this.paint();
    };
    document.getElementById('wave-zoom').oninput = event => { this.zoom = Number(event.target.value); this.paint(); };
    document.getElementById('split-clip').onclick = () => { try { this.split(); } catch (error) { host.notice(error.message); } };
    document.getElementById('undo-edit').onclick = () => this.restore(false);
    document.getElementById('redo-edit').onclick = () => this.restore(true);
    document.getElementById('sequence-play').onclick = () => this.play().catch(error => host.notice(error.message));
    document.getElementById('sequence-stop').onclick = () => this.stop();
    document.getElementById('sequence-seek').oninput = event => { this.stop(); this.position = Number(event.target.value); this.transport(); };
    this.resize = new ResizeObserver(() => this.paint()); this.resize.observe(this.canvas);
    document.addEventListener('keydown', event => {
      if (!(event.ctrlKey || event.metaKey) || event.altKey || /INPUT|TEXTAREA|SELECT/.test(event.target.tagName)) return;
      if (event.key.toLowerCase() === 'z') { event.preventDefault(); this.restore(event.shiftKey); }
      else if (event.key.toLowerCase() === 'y') { event.preventDefault(); this.restore(true); }
    });
    this.update();
  }
  open(index) {
    this.stop(); this.host.stopPreview(); document.getElementById('clip-notice').textContent = '';
    if (!this.dialog.open) this.dialog.showModal();
    document.body.classList.add('editing-clip'); this.select(index);
  }
  context() { return this.audio ||= new (window.AudioContext || window.webkitAudioContext)(); }
  record() {
    const next = this.host.snapshot(); if (next === this.last) return;
    this.undoStack.push(this.last); if (this.undoStack.length > 60) this.undoStack.shift();
    this.redoStack = []; this.last = next; this.stop(); this.update();
  }
  restore(redo) {
    const from = redo ? this.redoStack : this.undoStack, to = redo ? this.undoStack : this.redoStack;
    if (!from.length) return;
    to.push(this.last); this.last = from.pop(); this.stop(); this.host.restore(this.last); this.update();
  }
  reset() { this.stop(); this.undoStack = []; this.redoStack = []; this.last = this.host.snapshot(); if (!this.host.assets().some(asset => asset.id === this.wave?.id)) this.wave = null; this.update(); }
  update() {
    document.getElementById('undo-edit').disabled = !this.undoStack.length;
    document.getElementById('redo-edit').disabled = !this.redoStack.length;
    document.getElementById('dialog-undo').disabled = !this.undoStack.length;
    document.getElementById('dialog-redo').disabled = !this.redoStack.length;
    if (!this.host.clips().length && this.dialog.open) this.dialog.close();
    this.index = Math.min(this.index, Math.max(0, this.host.clips().length - 1));
    document.getElementById('sequence-play').disabled = !this.host.clips().length;
    this.transport();
    const clip = this.host.clips()[this.index];
    if (this.dialog.open && clip && this.selectedAsset !== clip.asset_id) this.select(this.index);
    else this.paint();
  }
  async buffer(id) {
    if (this.buffers.has(id)) return this.buffers.get(id);
    const response = await fetch(`/api/podcast/assets/${id}/audio`, {credentials:'same-origin'});
    if (!response.ok) throw new Error('Não foi possível carregar o áudio para edição.');
    const asset = this.host.assets().find(item => item.id === id);
    if (asset && asset.duration * asset.sample_rate * Math.max(2, asset.channels || 2) * 4 > 512 * 1024 * 1024)
      throw new Error('Áudio grande demais para pré-escuta no navegador. Use a montagem para ouvir este arquivo.');
    const result = await this.context().decodeAudioData(await response.arrayBuffer());
    // Keep at most two decoded originals, only in memory.
    if (this.buffers.size >= 2) this.buffers.delete(this.buffers.keys().next().value);
    this.buffers.set(id, result); return result;
  }
  async select(index) {
    this.index = index; const clip = this.host.clips()[index]; if (!clip) return;
    this.video.pause();
    const asset = this.host.assets().find(item => item.id === clip.asset_id);
    this.video.hidden = !asset?.has_video;
    if (asset?.has_video) {
      attachVideoSource(this.video,clip.asset_id,message=>document.getElementById('clip-notice').textContent=message);
      this.video.onloadedmetadata = () => { this.video.currentTime = clip.in; };
    } else { this.video.removeAttribute('src'); this.video.load(); }
    this.selectedAsset = clip.asset_id;
    const selection = this.selection = (this.selection || 0) + 1;
    this.waveState = 'loading'; this.cursor = clip.in; this.wave = null; this.paint();
    try {
      const buffer = await this.buffer(clip.asset_id);
      if (this.selection !== selection || this.host.clips()[this.index]?.asset_id !== clip.asset_id) return;
      this.waveState = 'ready'; this.wave = {id:clip.asset_id, buffer}; this.paint();
    } catch (error) { if (this.selection !== selection) return; this.waveState = 'error'; this.host.notice(error.message); this.paint(); }
  }
  paint() {
    const clip = this.host.clips()[this.index], canvas = this.canvas;
    const asset = clip && this.host.assets().find(item => item.id === clip.asset_id);
    document.getElementById('selected-clip-name').textContent = clip ? `Trecho ${this.index + 1} · ${clip.participant || asset?.name || 'Áudio'}` : 'Seu áudio aparece aqui';
    document.querySelectorAll('.timeline-segment').forEach((node, index) => { node.setAttribute('aria-pressed', String(index === this.index)); });
    document.querySelectorAll('.clip').forEach((node, index) => { node.classList.toggle('is-selected', index === this.index); node.hidden = index !== this.index; });
    const width = Math.max(1, canvas.clientWidth), height = 120;
    canvas.width = width * devicePixelRatio; canvas.height = height * devicePixelRatio;
    const ctx = canvas.getContext('2d'); ctx.scale(devicePixelRatio, devicePixelRatio); ctx.clearRect(0,0,width,height);
    document.getElementById('split-clip').disabled = !clip || this.host.clips().length >= 20 || this.cursor <= clip.in || this.cursor >= clip.out;
    if (!clip) { document.getElementById('wave-status').textContent = 'Selecione um trecho na linha do tempo.'; return; }
    this.cursor = Math.max(clip.in, Math.min(clip.out, this.cursor));
    const length = Math.max(.001, (clip.out - clip.in) / this.zoom);
    const start = Math.max(clip.in, Math.min(clip.out - length, this.cursor - length / 2)); this.view = {start, length};
    document.getElementById('wave-status').textContent = `Trecho ${this.index + 1} · ${start.toFixed(2)}–${(start + length).toFixed(2)} s · cursor ${this.cursor.toFixed(2)} s do original`;
    if (!this.wave || this.wave.id !== clip.asset_id) {
      const message = this.waveState === 'error' ? 'Forma de onda indisponível. Selecione o trecho para tentar novamente.' : 'Carregando forma de onda…';
      document.getElementById('wave-status').textContent = message;
      ctx.fillStyle = '#526680'; ctx.font = '13px sans-serif'; ctx.fillText(message, 12, 64);
    }
    if (this.wave?.id === clip.asset_id) {
      const buffer = this.wave.buffer, channels = Array.from({length:buffer.numberOfChannels}, (_, i) => buffer.getChannelData(i));
      ctx.strokeStyle = '#168c89'; ctx.beginPath();
      for (let x = 0; x < width; x++) {
        const first = Math.floor((start + x / width * length) * buffer.sampleRate), end = Math.min(buffer.length, Math.ceil((start + (x+1) / width * length) * buffer.sampleRate));
        let low = 0, high = 0;
        for (let i = first; i < end; i++) for (const samples of channels) { low = Math.min(low, samples[i]); high = Math.max(high, samples[i]); }
        ctx.moveTo(x,60 + low * 55); ctx.lineTo(x,60 + high * 55);
      }
      ctx.stroke();
    }
    const x = (this.cursor - start) / length * width; ctx.strokeStyle = '#b33944'; ctx.beginPath(); ctx.moveTo(x,0); ctx.lineTo(x,height); ctx.stroke();
  }
  split() {
    const clips = this.host.clips(), clip = clips[this.index], at = this.cursor;
    if (!clip || clips.length >= 20 || at <= clip.in || at >= clip.out) return;
    const previous = clips[this.index - 1];
    if ((previous?.transition === 'crossfade' && at - clip.in <= previous.crossfade_ms / 1000) ||
        (this.index < clips.length - 1 && clip.transition === 'crossfade' && clip.out - at <= clip.crossfade_ms / 1000))
      throw new Error('Mova o cursor para fora da sobreposição antes de dividir.');
    const right = {...clip, in:at}; clip.out = at; clip.transition = 'pause'; clip.pause_ms = 0;
    clips.splice(this.index + 1, 0, right); this.host.changed(); this.host.draw(); this.select(this.index + 1);
  }
  layout() {
    let end = 0;
    return this.host.clips().map((clip, index, all) => {
      const start = end, duration = clip.out - clip.in; end = start + duration;
      const overlap = index < all.length - 1 && clip.transition === 'crossfade' ? clip.crossfade_ms / 1000 : 0;
      const incoming = index && all[index-1].transition === 'crossfade' ? all[index-1].crossfade_ms / 1000 : 0;
      if (index < all.length - 1) end += overlap ? -overlap : clip.pause_ms / 1000;
      return {clip, start, duration, incoming, overlap, end};
    });
  }
  time(seconds) { const total = Math.max(0, Math.round(seconds * 100)); return `${String(Math.floor(total / 6000)).padStart(2,'0')}:${String(Math.floor(total / 100) % 60).padStart(2,'0')}.${String(total % 100).padStart(2,'0')}`; }
  transport() {
    const duration = this.layout().at(-1)?.end || 0;
    this.position = Math.max(0, Math.min(this.position || 0, Math.max(0,duration)));
    const seek = document.getElementById('sequence-seek'); seek.max = Math.max(0,duration); seek.value = this.position;
    document.getElementById('sequence-time').textContent = `${this.time(this.position)} / ${this.time(Math.max(0,duration))}`;
  }
  stop() {
    this.generation++; for (const source of this.sources) { try { source.stop(); } catch {} } this.sources = [];
    document.querySelectorAll('#sequence-monitor video').forEach(video => video.pause());
    cancelAnimationFrame(this.frame); document.getElementById('sequence-play').textContent = 'Ouvir sequência';
  }
  monitor(layout, position) {
    const container = document.getElementById('sequence-monitor');
    const assets = this.host.assets();
    container.hidden = !layout.some(item => assets.find(asset => asset.id === item.clip.asset_id)?.has_video);
    const active = layout.filter(item => position >= item.start && position < item.start + item.duration).slice(-2);
    container.querySelectorAll('video').forEach((video, index) => {
      const item = active[index], asset = item && assets.find(asset => asset.id === item.clip.asset_id);
      video.hidden = !asset?.has_video;
      if (!asset?.has_video) { video.pause(); return; }
      const time = item.clip.in + position - item.start;
      if (video.dataset.asset !== asset.id) {
        attachVideoSource(video,asset.id,this.host.notice);
        video.onloadedmetadata = () => { video.currentTime = time; };
      } else if (video.readyState && Math.abs(video.currentTime - time) > .15) video.currentTime = time;
      const elapsed = position - item.start;
      video.style.opacity = String(Math.max(0, Math.min(1, item.incoming ? elapsed / item.incoming : 1, item.overlap ? (item.duration - elapsed) / item.overlap : 1)));
      if (video.paused) video.play().catch(() => {});
    });
  }
  async play() {
    this.stop(); this.host.stopPreview(); this.host.validate();
    const generation = this.generation, context = this.context(); await context.resume();
    const layout = this.layout(), duration = layout.at(-1)?.end || 0;
    if (this.position >= duration) this.position = 0;
    const position = this.position || 0;
    document.getElementById('sequence-play').textContent = 'Carregando…';
    try {
      // Decode sequentially to bound parallel memory pressure.
      const loaded = []; let decodedBytes = 0;
      for (const item of layout) {
        if (item.start + item.duration <= position) continue;
        const buffer = await this.buffer(item.clip.asset_id);
        if (!loaded.some(other => other.buffer === buffer)) decodedBytes += buffer.length * buffer.numberOfChannels * 4;
        if (decodedBytes > 512 * 1024 * 1024) throw new Error('Pré-escuta excede a memória permitida. Use “Montar e ouvir” para este episódio.');
        loaded.push({...item, buffer});
        if (generation !== this.generation) return;
      }
      const epoch = context.currentTime + .05;
      for (const item of loaded) {
        const offset = Math.max(0,position - item.start), remaining = item.duration - offset;
        const when = epoch + Math.max(0,item.start - position), source = context.createBufferSource(), gain = context.createGain();
        source.buffer = item.buffer; source.connect(gain); gain.connect(context.destination);
        const amplitude = Math.pow(10,item.clip.gain_db / 20);
        const envelope = time => Math.max(0, Math.min(1, item.incoming ? time / item.incoming : 1, item.overlap ? (item.duration - time) / item.overlap : 1));
        gain.gain.setValueAtTime(amplitude * envelope(offset),when);
        const points = [item.incoming, item.duration - item.overlap, item.duration].filter(t=>t>offset).sort((a,b)=>a-b);
        for (const time of points) gain.gain.linearRampToValueAtTime(amplitude * envelope(time),when + time - offset);
        source.start(when,item.clip.in + offset,remaining); this.sources.push(source);
      }
      document.getElementById('sequence-play').textContent = 'Reiniciar escuta';
      const tick = () => {
        if (generation !== this.generation) return;
        this.position = Math.min(duration,position + Math.max(0,context.currentTime - epoch)); this.transport(); this.monitor(layout, this.position);
        if (this.position >= duration) { this.stop(); return; }
        this.frame = requestAnimationFrame(tick);
      }; tick();
    } catch (error) { this.stop(); throw error; }
  }
}
