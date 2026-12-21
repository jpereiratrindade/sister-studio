"use strict";
(() => {
  const $ = id => document.getElementById(id);
  const base = "api/sound-lab/intelligence/";
  let file = null, objectUrl = null, result = null, busy = false, available = false, generation = 0;
  let sessionHistory = [];
  const token = () => Array.from(crypto.getRandomValues(new Uint8Array(16)), x => x.toString(16).padStart(2,"0")).join("");
  const local = ["localhost","127.0.0.1"].includes(location.hostname) && location.protocol === "http:";
  const say = message => { $("progress").textContent = message; };
  function controls() {
    $("audio-file").disabled = busy;
    $("prompt").disabled = busy;
    $("dsp").disabled = $("semantic").disabled = !file || busy || !available;
    $("unload").disabled = busy || !available;
    $("export").disabled = !result || busy;
  }
  async function api(action, options = {}, id = token()) {
    const response = await fetch(base + action, {
      ...options, cache:"no-store", headers:{"X-SIS-Audio":"exp01-b","X-SIS-Job":id,...options.headers}
    });
    const data = await response.json();
    if (!response.ok) throw Error(data.error || "HTTP " + response.status);
    return data;
  }
  async function status() {
    if (!local) { $("runtime-status").textContent = "Abra diretamente em http://127.0.0.1:18013/audio-intelligence.html"; return; }
    try {
      const s = await api("status");
      available = s.available;
      $("runtime-status").textContent = !available ? "Runtime não instalado" : s.busy ? "Motor ocupado" : s.resident_process ? "Processo residente" : "Motor disponível";
    } catch (_) { available = false; $("runtime-status").textContent = "Motor indisponível"; }
    controls();
  }
  function spectrumAt(data, start, size = 1024) {
    const real = new Float64Array(size), imag = new Float64Array(size);
    for(let i=0;i<size;i++) real[i]=(data[start+i] || 0)*(.5-.5*Math.cos(2*Math.PI*i/(size-1)));
    for(let i=1,j=0;i<size;i++) {let bit=size>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)[real[i],real[j]]=[real[j],real[i]];}
    for(let len=2;len<=size;len<<=1) {
      for(let i=0;i<size;i+=len) for(let j=0;j<len/2;j++) {
        const angle=-2*Math.PI*j/len, c=Math.cos(angle), d=Math.sin(angle), k=i+j, l=k+len/2;
        const r=real[l]*c-imag[l]*d, im=real[l]*d+imag[l]*c;
        real[l]=real[k]-r;imag[l]=imag[k]-im;real[k]+=r;imag[k]+=im;
      }
    }
    return Float64Array.from({length:size/2},(_,i)=>Math.hypot(real[i],imag[i]));
  }
  function drawSpectrum(buffer) {
    const canvas=$("spectrum"), ctx=canvas.getContext("2d"), data=buffer.getChannelData(0), size=2048;
    const bins=new Float64Array(size/2);
    const frames=Math.min(32,Math.max(1,Math.ceil(data.length/size)));
    for(let frame=0;frame<frames;frame++) {
      const values=spectrumAt(data,Math.floor(frame*Math.max(0,data.length-size)/Math.max(1,frames-1)),size);
      values.forEach((v,i)=>bins[i]+=v/frames);
    }
    let dominant=1;for(let i=2;i<bins.length;i++)if(bins[i]>bins[dominant])dominant=i;
    const maximum=Math.max(...bins,1e-9);
    ctx.fillStyle="#10213b";ctx.fillRect(0,0,canvas.width,canvas.height);ctx.strokeStyle="#6dcad2";ctx.beginPath();
    bins.forEach((v,i)=>{const x=i/bins.length*canvas.width,y=canvas.height-5-v/maximum*(canvas.height-10);if(i)ctx.lineTo(x,y);else ctx.moveTo(x,y);});ctx.stroke();
    $("spectrum-info").textContent=maximum>1e-8?"Espectro médio · pico: "+(dominant*buffer.sampleRate/size).toFixed(1)+" Hz · resolução: "+(buffer.sampleRate/size).toFixed(1)+" Hz":"Sem pico detectável (silêncio).";
  }
  function drawSpectrogram(buffer) {
    const canvas=$("spectrogram"), ctx=canvas.getContext("2d"), data=buffer.getChannelData(0);
    const columns=300, width=canvas.width, height=canvas.height;
    for(let x=0;x<columns;x++) {
      const bins=spectrumAt(data,Math.floor(x*Math.max(0,data.length-1024)/(columns-1)));
      for(let y=0;y<height;y++) {
        const bin=Math.min(bins.length-1,Math.floor((1-y/height)*(bins.length-1)));
        const intensity=Math.max(0,Math.min(1,(20*Math.log10(Math.max(1e-9,bins[bin]/256))+85)/85));
        ctx.fillStyle=`rgb(${Math.round(16+90*intensity)},${Math.round(33+180*intensity)},${Math.round(59+170*intensity)})`;
        ctx.fillRect(x*width/columns,y,Math.ceil(width/columns),1);
      }
    }
  }

  function drawEnergyBands(bands) {
    const target = $("energy-bands");
    if (!target || !bands) return;

    target.replaceChildren();

    for (const [name, value] of Object.entries(bands)) {
      const row = document.createElement("div");
      row.className = "energy-band";

      const label = document.createElement("span");
      label.textContent = name.replace("_", " ");

      const bar = document.createElement("div");
      bar.className = "energy-bar";

      const fill = document.createElement("span");
      fill.style.width = `${Math.min(100, value * 100)}%`;
      bar.append(fill);

      const percent = document.createElement("strong");
      percent.textContent = `${(value * 100).toFixed(1)}%`;

      row.append(label, bar, percent);
      target.append(row);
    }
  }

  function draw(peaks) {
    const c = $("wave"), ctx = c.getContext("2d");
    ctx.clearRect(0,0,c.width,c.height);
    ctx.strokeStyle = "#39576b"; ctx.beginPath(); ctx.moveTo(0,c.height/2); ctx.lineTo(c.width,c.height/2);ctx.stroke();
    ctx.fillStyle = "#6dced3";
    peaks.forEach((p,i) => {
      const w = c.width/peaks.length, h = Math.max(1,Math.min(1,p)*c.height);
      ctx.fillRect(i*w,c.height/2-h/2,Math.max(1,w-1),h);
    });
  }
  function clearResult() {
    result=null; $("metrics").replaceChildren(); $("interpretation").textContent="Aguardando análise";
    $("timing").textContent=""; $("uncertainty").textContent="A interpretação do modelo não é uma medição acústica.";
    controls();
  }
  function renderHistory() {
    const target = $("conversation-history");
    target.replaceChildren();
    if (!sessionHistory.length) {
      const empty = document.createElement("p");
      empty.className = "history-empty";
      empty.textContent = "Nenhuma pergunta enviada ainda.";
      target.append(empty);
      return;
    }
    for (const entry of sessionHistory) {
      const card = document.createElement("article");
      card.className = "history-entry";
      const question = document.createElement("div");
      question.className = "history-question";
      question.textContent = "Pergunta: " + entry.question;
      const answer = document.createElement("div");
      answer.className = "history-answer";
      answer.textContent = entry.answer;
      const meta = document.createElement("div");
      meta.className = "history-meta";
      meta.textContent = "Qwen2-Audio · " + entry.elapsed;
      card.append(question, answer, meta);
      target.append(card);
    }
  }
  $("audio-file").addEventListener("change", async () => {
    const epoch = ++generation;
    resetSource(); file = null; clearResult(); $("file-info").textContent="";
    if (objectUrl) URL.revokeObjectURL(objectUrl);
    $("player").removeAttribute("src"); $("player").load();
    const candidate = $("audio-file").files[0];
    if (!candidate || candidate.size > 8*1024*1024) { say("Arquivo ausente ou maior que 8 MiB."); return; }
    try {
      const bytes = await candidate.arrayBuffer();
      const header = new DataView(bytes);
      if (bytes.byteLength < 44 || header.getUint32(0) !== 0x52494646 || header.getUint32(8) !== 0x57415645) throw Error("WAV inválido");
      const ac = new AudioContext();
      try {
        const audio = await ac.decodeAudioData(bytes.slice(0));
        if (epoch !== generation) return;
        if (audio.duration > 30 || audio.duration <= 0) throw Error("Duração fora do limite");
        const peaks = Array.from({length:240}, (_,i) => {
          let peak=0;
          for(let ch=0; ch<audio.numberOfChannels; ch++){
            const a=audio.getChannelData(ch);
            for(let j=Math.floor(i*a.length/240);j<Math.floor((i+1)*a.length/240);j++) peak=Math.max(peak,Math.abs(a[j]));
          } return peak;
        });
        originalBuffer = audio; initializeEditor();
    draw(peaks); drawSpectrum(audio); drawSpectrogram(audio); file=candidate; objectUrl=URL.createObjectURL(file); $("player").src=objectUrl;
        $("file-info").textContent=file.name+" · "+audio.duration.toFixed(2)+" s";
        say("Pronto para analisar.");
      } finally { await ac.close(); }
    } catch(e) { if(epoch===generation) say(e.message); }
    controls();
  });
  function showDiagnostics(diagnostics) {
    if (!diagnostics) return;

    const target = $("diagnostic-metrics");
    const values = [
      ["Clipping", (diagnostics.clipping_ratio * 100).toFixed(3) + "%"],
      ["Silêncio", (diagnostics.silence_ratio * 100).toFixed(1) + "%"],
      ["Transientes", String(diagnostics.transient_count)],
      ["Dinâmica", diagnostics.dynamic_range_db.toFixed(2) + " dB"]
    ];

    target.replaceChildren();

    for (const [label, value] of values) {
      const dt = document.createElement("dt");
      const dd = document.createElement("dd");
      dt.textContent = label;
      dd.textContent = value;
      target.append(dt, dd);
    }
  }

  function show(data) {
    result=data; const v=data.evidence, s=data.semantic;
    drawEnergyBands(v.energy_bands);
    showDiagnostics(v.diagnostics);
    if (s.state === "complete") {
      sessionHistory.push({
        question: $("prompt").value.trim(),
        answer: s.text,
        elapsed: s.elapsed_s.toFixed(2) + " s",
        source_sha256: data.source_sha256 || null,
        created_at: new Date().toISOString()
      });
      renderHistory();
    }
    const values = [["Duração",v.duration_s,"s"],["Frequência dominante",v.dominant_hz,"Hz"],["Centroide",v.centroid_hz,"Hz"],["RMS",v.rms_linear,""],["Pico",v.peak_linear,""],["Taxa de amostragem",v.sample_rate_hz,"Hz"],["Resolução FFT",v.fft_bin_hz,"Hz"]];
    $("metrics").replaceChildren();
    for(const [name,value,unit] of values) {
      const dt=document.createElement("dt"), dd=document.createElement("dd");
      dt.textContent=name;dd.textContent=value===null?"Indefinido":Number(value).toFixed(3)+" "+unit;$("metrics").append(dt,dd);
    }
    draw(v.waveform_peak);
    $("interpretation").textContent=s.state==="complete"?s.text:s.state==="error"?"Falha semântica: "+s.code:"Somente DSP";
    $("uncertainty").textContent=data.uncertainties.join(" ");
    $("timing").textContent=s.state==="complete"?s.elapsed_s.toFixed(2)+" s · pico alocado "+s.peak_allocated_gib.toFixed(2)+" GiB":"";
  }
  async function analyze(mode) {
    if(busy||!file||!available) return;
    clearResult();busy=true;controls();say("Enviando áudio ao motor local…");
    const id=token();
    try {
      await api("analyze",{method:"POST",body:file,headers:{"Content-Type":"application/octet-stream","X-SIS-Mode":mode,"X-SIS-Prompt":encodeURIComponent($("prompt").value)}},id);
      say("Processando. O carregamento inicial pode demorar.");
      for(let i=0;i<620;i++){
        await new Promise(r=>setTimeout(r,1000));
        const data=await api("result",{},id);
        if(data.state==="running") continue;
        if(data.error) throw Error(data.error);
        show(data);say(data.semantic.state==="error"?"DSP concluído; inferência falhou.":"Análise concluída.");return;
      }
      throw Error("Tempo de espera excedido.");
    } catch(e){say("Erro: "+e.message);}
    finally {busy=false;controls();await status();}
  }

  let originalBuffer = null, previewUrl = null, monitor = null, monitorSource = null;
  let bypass = false, undo = [], redo = [], committed = null;
  const editIds = ["trim-start", "trim-end", "fade-in", "fade-out", "gain-control", "normalize-edit"];
  const settings = () => editIds.map(id => $(id).type === "checkbox" ? $(id).checked : Number($(id).value));
  function stopMonitor() {
    if (monitorSource) { monitorSource.onended = null; try { monitorSource.stop(); } catch (_) {} monitorSource.disconnect(); monitorSource = null; }
  }
  function resetSource() {
    stopMonitor(); originalBuffer = null;
    if (previewUrl) URL.revokeObjectURL(previewUrl);
    previewUrl = null;
    for (const id of [...editIds, "preview-edit", "export-edit", "realtime-play", "realtime-pause", "realtime-ab", "reset-edit", "undo-edit", "redo-edit"]) $(id).disabled = true;
    for (const id of ["wave", "spectrum", "spectrogram"]) { const c = $(id); c.getContext("2d").clearRect(0, 0, c.width, c.height); }
    $("energy-bands").textContent = "Bandas aguardando análise.";
    $("diagnostic-metrics").textContent = "Aguardando análise";
    $("spectrum-info").textContent = "Espectro aguardando áudio.";
    $("edit-status").textContent = "Importe um áudio para editar.";
    $("realtime-status").textContent = "Monitor desligado";
  }
  function initializeEditor() {
    editIds.forEach(id => { $(id).disabled = false; $(id).value = 0; });
    $("normalize-edit").checked = false;
    $("trim-end").value = originalBuffer.duration.toFixed(5);
    for (const id of ["trim-start", "trim-end", "fade-in", "fade-out"]) $(id).max = originalBuffer.duration;
    bypass = false; undo = []; redo = []; committed = settings();
    $("realtime-ab").textContent = "A/B: Editado"; $("realtime-ab").setAttribute("aria-pressed", "false");
    $("gain-value").textContent = "0 dB";
    for (const id of ["preview-edit", "export-edit", "realtime-play", "realtime-pause", "realtime-ab", "reset-edit"]) $(id).disabled = false;
    $("edit-status").textContent = "Pronto para editar. Original preservado.";
  }
  function renderEdit() {
    if (!originalBuffer) throw Error("Importe um áudio primeiro.");
    const [start, end, fadeIn, fadeOut, gain, normalize] = settings();
    const first = Math.round(start * originalBuffer.sampleRate);
    const last = Math.min(originalBuffer.length, Math.round(end * originalBuffer.sampleRate));
    if (![start,end,fadeIn,fadeOut,gain].every(Number.isFinite) || start < 0 || end > originalBuffer.duration + .00001 || last <= first || fadeIn < 0 || fadeOut < 0 || fadeIn + fadeOut > (last-first)/originalBuffer.sampleRate) throw Error("Confira o corte: fim após início; fades devem caber no trecho.");
    const output = new AudioBuffer({length:last-first, numberOfChannels:originalBuffer.numberOfChannels, sampleRate:originalBuffer.sampleRate});
    let peak = 0;
    for (let ch=0; ch<output.numberOfChannels; ch++) {
      const source = originalBuffer.getChannelData(ch), target = output.getChannelData(ch);
      for (let i=0; i<target.length; i++) {
        const envelope = Math.min(1, fadeIn ? i/(fadeIn*output.sampleRate) : 1, fadeOut ? (target.length-1-i)/(fadeOut*output.sampleRate) : 1);
        target[i] = source[first+i] * envelope; peak = Math.max(peak, Math.abs(target[i]));
      }
    }
    const factor = Math.pow(10,gain/20) * (normalize && peak > 0 ? Math.pow(10,-1/20)/peak : 1);
    let clipped = 0;
    for (let ch=0;ch<output.numberOfChannels;ch++) {
      const data=output.getChannelData(ch);
      for(let i=0;i<data.length;i++) { const value=data[i]*factor; if(Math.abs(value)>1) clipped++; data[i]=Math.max(-1,Math.min(1,value)); }
    }
    $("edit-status").textContent = output.duration.toFixed(2)+" s · "+gain+" dB · "+(clipped ? "Atenção: "+clipped+" amostras saturadas. Reduza o ganho." : "Sem saturação na edição.");
    return output;
  }
  async function playMonitor() {
    try {
      if (monitorSource && monitor?.state === "suspended") { await monitor.resume(); $("realtime-status").textContent = bypass ? "Ouvindo original" : "Ouvindo edição"; return; }
      const buffer = bypass ? originalBuffer : renderEdit();
      if (!buffer) return;
      stopMonitor(); $("player").pause();
      monitor ||= new AudioContext(); await monitor.resume();
      monitorSource = monitor.createBufferSource(); monitorSource.buffer = buffer;
      monitorSource.connect(monitor.destination);
      monitorSource.onended = () => { monitorSource = null; $("realtime-status").textContent = "Reprodução concluída"; };
      monitorSource.start(); $("realtime-status").textContent = bypass ? "Ouvindo original" : "Ouvindo edição";
    } catch(e) { $("edit-status").textContent = e.message; }
  }
  function changed() {
    const next = settings();
    if(JSON.stringify(next) === JSON.stringify(committed)) return;
    undo.push(committed); if(undo.length>100) undo.shift(); redo=[]; committed=next;
    $("undo-edit").disabled = !undo.length; $("redo-edit").disabled = true;
    $("gain-value").textContent = $("gain-control").value+" dB";
    stopMonitor(); $("player").pause();
    if (objectUrl) $("player").src = objectUrl;
    if (previewUrl) URL.revokeObjectURL(previewUrl); previewUrl = null;
    $("realtime-status").textContent = "Edição alterada · reproduza para conferir";
    try { renderEdit(); } catch(e) { $("edit-status").textContent=e.message; }
  }
  function restore(values) { editIds.forEach((id,i) => { if($(id).type === "checkbox") $(id).checked=values[i]; else $(id).value=values[i]; }); }
  editIds.forEach(id => $(id).addEventListener("change",changed));
  $("gain-control").oninput = () => { $("gain-value").textContent = $("gain-control").value+" dB"; };
  $("undo-edit").onclick = () => { if(!undo.length)return; redo.push(committed); committed=undo.pop(); restore(committed); refreshRestored(); };
  $("redo-edit").onclick = () => { if(!redo.length)return; undo.push(committed); committed=redo.pop(); restore(committed); refreshRestored(); };
  function refreshRestored() {
    stopMonitor(); $("player").pause(); if(objectUrl) $("player").src=objectUrl;
    $("gain-value").textContent=$("gain-control").value+" dB";
    $("undo-edit").disabled=!undo.length; $("redo-edit").disabled=!redo.length;
    $("realtime-status").textContent="Edição alterada · reproduza para conferir";
    try {renderEdit();} catch(e) {$("edit-status").textContent=e.message;}
  }
  $("reset-edit").onclick = () => { restore([0,originalBuffer.duration,0,0,0,false]); changed(); };
  $("realtime-play").onclick = playMonitor;
  $("realtime-pause").onclick = async () => { if(monitorSource) await monitor.suspend(); $("player").pause(); $("realtime-status").textContent="Pausado";};
  $("realtime-ab").onclick = () => { bypass=!bypass; $("realtime-ab").textContent=bypass?"A/B: Original":"A/B: Editado"; $("realtime-ab").setAttribute("aria-pressed",String(bypass)); if(monitorSource) { stopMonitor(); playMonitor(); } };
  function audioBufferToWav(buffer) {
    const channels = buffer.numberOfChannels;
    const length = buffer.length * channels * 2 + 44;
    const output = new ArrayBuffer(length);
    const view = new DataView(output);

    const write = (offset, text) => {
      for (let i = 0; i < text.length; i++) {
        view.setUint8(offset + i, text.charCodeAt(i));
      }
    };

    write(0, "RIFF");
    view.setUint32(4, length - 8, true);
    write(8, "WAVE");
    write(12, "fmt ");
    view.setUint32(16, 16, true);
    view.setUint16(20, 1, true);
    view.setUint16(22, channels, true);
    view.setUint32(24, buffer.sampleRate, true);
    view.setUint32(28, buffer.sampleRate * channels * 2, true);
    view.setUint16(32, channels * 2, true);
    view.setUint16(34, 16, true);
    write(36, "data");
    view.setUint32(40, length - 44, true);

    let offset = 44;

    for (let i = 0; i < buffer.length; i++) {
      for (let channel = 0; channel < channels; channel++) {
        const sample = Math.max(-1, Math.min(
          1,
          buffer.getChannelData(channel)[i]
        ));

        view.setInt16(
          offset,
          sample < 0 ? sample * 32768 : sample * 32767,
          true
        );

        offset += 2;
      }
    }

    return new Blob([view], {type: "audio/wav"});
  }

  $("preview-edit").onclick = async () => {
    try {
      const buffer = renderEdit(); stopMonitor();
      if(previewUrl) URL.revokeObjectURL(previewUrl);
      previewUrl=URL.createObjectURL(audioBufferToWav(buffer));
      $("player").src=previewUrl; await $("player").play();
    } catch(e) {$("edit-status").textContent=e.message;}
  };
  $("export-edit").onclick = () => {
    try {
      const url=URL.createObjectURL(audioBufferToWav(renderEdit()));
      const a=document.createElement("a"); a.href=url; a.download=(file.name.replace(/\.wav$/i,""))+"-editado.wav"; a.click();
      setTimeout(()=>URL.revokeObjectURL(url),1000);
    } catch(e) {$("edit-status").textContent=e.message;}
  };
  $("prompt").addEventListener("keydown", event => {
    if(event.key==="Enter"&&!event.shiftKey&&!event.isComposing) {event.preventDefault();if(!$("semantic").disabled&&$("prompt").value.trim()) analyze("semantic");}
  });
  $("player").addEventListener("play",stopMonitor);
  $("dsp").onclick=()=>analyze("dsp");
  $("semantic").onclick=()=>analyze("semantic");
  $("unload").onclick=async()=>{busy=true;controls();try{await api("unload",{method:"POST"});say("Processo encerrado; consulte a telemetria GPU para confirmar VRAM.");}catch(e){say(e.message);}finally{busy=false;controls();await status();}};
  $("export").onclick=()=>{
    if(!result) return;

    const exported = {
      ...result,
      session_history: sessionHistory,
      exported_at: new Date().toISOString()
    };

    const url = URL.createObjectURL(new Blob(
      [JSON.stringify(exported, null, 2)],
      {type:"application/json"}
    ));

    const a = document.createElement("a");
    a.href = url;
    a.download = "sis-audio-ir.json";
    a.click();

    setTimeout(() => URL.revokeObjectURL(url), 1000);
  };
  $("clear-history").onclick=()=>{
    sessionHistory=[];

    renderHistory();
  };
  window.addEventListener("pagehide",()=>{stopMonitor(); if(monitor) monitor.close(); if(previewUrl) URL.revokeObjectURL(previewUrl); if(objectUrl)URL.revokeObjectURL(objectUrl);});
  renderHistory();
  status();
})();
