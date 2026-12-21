"use strict";
(() => {
  const $ = id => document.getElementById(id);
  const base = "api/sound-lab/intelligence/";
  let file = null, objectUrl = null, result = null, busy = false, available = false, generation = 0;
  let sessionHistory = [];
  let projectId = null, projectTitle = "", historyDb = null, saveTimer = null, restoring = false, projectEpoch = 0;
  const activeSaves = new Set();
  const defaultPrompt = $("prompt").value;
  function openHistoryDb() {
    return new Promise((resolve, reject) => {
      const request = indexedDB.open("sister-studio-intelligence", 1);
      request.onupgradeneeded = () => request.result.createObjectStore("projects", {keyPath:"id"});
      request.onsuccess = () => resolve(request.result);
      request.onerror = () => reject(request.error);
    });
  }
  function historyRequest(mode, operation) {
    return new Promise((resolve, reject) => {
      const tx = historyDb.transaction("projects", mode);
      const request = operation(tx.objectStore("projects"));
      let value;
      request.onsuccess = () => { value=request.result; };
      tx.oncomplete = () => resolve(value);
      request.onerror = () => reject(request.error);
      tx.onabort = () => reject(tx.error);
    });
  }
  const getProject = id => historyRequest("readonly", store => store.get(id));
  const listProjects = () => historyRequest("readonly", store => store.getAll());
  const putProject = value => historyRequest("readwrite", store => store.put(value));
  const deleteProject = id => historyRequest("readwrite", store => store.delete(id));
  const historyError = error => { $("history-status").textContent = "Histórico indisponível: " + (error?.name === "QuotaExceededError" ? "espaço esgotado; exclua projetos antigos." : error?.message || error); };
  async function saveProject() {
    if (!historyDb || !projectId || !file || restoring) return;
    const id=projectId, epoch=projectEpoch;
    const work=(async()=>{
    try {
      const prior = await getProject(id);
      if(id!==projectId || epoch!==projectEpoch)return;
      const now = new Date().toISOString();
      await putProject({id,title:projectTitle || file.name,created_at:prior?.created_at || now,
        updated_at:now,file,result,history:sessionHistory,prompt:$("prompt").value,edits:settings()});
      $("history-status").textContent = "Projeto salvo neste navegador.";
      await renderHistory();
    } catch(error) { historyError(error); }
    })();
    activeSaves.add(work);
    try {await work;} finally {activeSaves.delete(work);}
  }
  function queueSave() { if(restoring) return; clearTimeout(saveTimer); saveTimer=setTimeout(saveProject,300); }
  const token = () => Array.from(crypto.getRandomValues(new Uint8Array(16)), x => x.toString(16).padStart(2,"0")).join("");
  const local = ["localhost","127.0.0.1"].includes(location.hostname) && location.protocol === "http:";
  const say = message => { $("progress").textContent = message; $("studio-status").textContent = message; };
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
  async function renderHistory() {
    const target = $("conversation-history");
    target.replaceChildren();
    if (!historyDb) { target.textContent="Armazenamento local indisponível."; return; }
    let projects;
    try { projects = (await listProjects()).sort((a,b)=>b.updated_at.localeCompare(a.updated_at)); }
    catch(error) { historyError(error); return; }
    if (!projects.length) {
      const empty = document.createElement("p");
      empty.className = "history-empty";
      empty.textContent = "Nenhum projeto salvo. Importe um WAV para começar.";
      target.append(empty);
      return;
    }
    for (const entry of projects) {
      const card = document.createElement("article");
      card.className = "history-entry";
      if(entry.id===projectId) card.classList.add("current");
      const name=document.createElement("strong");name.textContent=entry.title;
      const meta=document.createElement("small");meta.textContent=new Date(entry.updated_at).toLocaleString("pt-BR")+" · "+(entry.history?.length || 0)+" análise(s)";
      const actions=document.createElement("div");actions.className="history-actions";
      const reopen=document.createElement("button");reopen.textContent="Abrir e continuar";reopen.onclick=()=>restoreProject(entry.id);
      const rename=document.createElement("button");rename.textContent="Renomear";rename.onclick=async()=>{
        const title=prompt("Nome do projeto",entry.title)?.trim();if(!title || title.length>120) return;
        entry.title=title;entry.updated_at=new Date().toISOString();
        try {await putProject(entry);if(entry.id===projectId)projectTitle=title;await renderHistory();}catch(error){historyError(error);}
      };
      const remove=document.createElement("button");remove.textContent="Excluir";remove.onclick=async()=>{
        if(!confirm("Excluir projeto, WAV, edição e análises salvos?"))return;
        try {clearTimeout(saveTimer);if(entry.id===projectId)projectEpoch++;await Promise.all(activeSaves);await deleteProject(entry.id);if(entry.id===projectId)clearWorkspace();await renderHistory();}catch(error){historyError(error);}
      };
      actions.append(reopen,rename,remove);card.append(name,meta,actions);
      if(entry.history?.length) {
        const turns=document.createElement("details");const summary=document.createElement("summary");summary.textContent="Ver análises e perguntas";turns.append(summary);
        for(const [index,turn] of entry.history.entries()){const row=document.createElement("div");row.className="history-turn";
          const title=document.createElement("strong");title.textContent=turn.question || "Medição acústica";
          const answer=document.createElement("p");answer.textContent=turn.answer || "Dados acústicos disponíveis em Resultados.";
          const actions=document.createElement("div");actions.className="history-actions";
          const view=document.createElement("button");view.textContent="Ver resultado";view.onclick=async()=>{await restoreProject(entry.id);show(turn.result);openWindow("audio-results",view);};
          const again=document.createElement("button");again.textContent="Continuar pergunta";again.onclick=async()=>{await restoreProject(entry.id);$("prompt").value=turn.question || defaultPrompt;openWindow("audio-analysis",again);$("prompt").focus();};
          const edit=document.createElement("button");edit.textContent="Editar pergunta";edit.onclick=async()=>{const question=prompt("Pergunta registrada",turn.question || "")?.trim();if(question===undefined || question.length>1000)return;entry.history[index].question=question;entry.updated_at=new Date().toISOString();await putProject(entry);if(entry.id===projectId)sessionHistory=entry.history;await renderHistory();};
          const drop=document.createElement("button");drop.textContent="Excluir análise";drop.onclick=async()=>{if(!confirm("Excluir esta análise do histórico?"))return;entry.history.splice(index,1);entry.result=entry.history.at(-1)?.result || null;entry.updated_at=new Date().toISOString();await putProject(entry);if(entry.id===projectId){sessionHistory=entry.history;result=entry.result;if(result)show(result);else clearResult();}await renderHistory();};
          actions.append(view,again,edit,drop);row.append(title,answer,actions);turns.append(row);
        }card.append(turns);
      }
      target.append(card);
    }
  }
  function clearWorkspace() {
    ++generation;++projectEpoch;clearTimeout(saveTimer);projectId=null;projectTitle="";sessionHistory=[];result=null;
    resetSource();file=null;clearResult();$("audio-file").value="";$("prompt").value=defaultPrompt;
    if(objectUrl) URL.revokeObjectURL(objectUrl);objectUrl=null;
    $("player").removeAttribute("src");$("player").load();$("file-info").textContent="Importe um arquivo para começar.";
    say("Novo projeto pronto.");controls();
  }
  async function restoreProject(id) {
    try {
      clearWorkspace();const saved=await getProject(id);if(!saved)return;
      restoring=true;projectId=id;projectTitle=saved.title;
      await loadFile(saved.file);
      if(!file)throw Error("WAV salvo não pôde ser aberto.");
      restore(saved.edits);refreshRestored();
      sessionHistory=saved.history || [];$("prompt").value=saved.prompt || defaultPrompt;
      if(saved.result) show(saved.result);
      $("history-status").textContent="Projeto recuperado. Continue edição ou análise.";
      await renderHistory();
    } catch(error) {historyError(error);clearWorkspace();}
    finally {restoring=false;}
  }
  $("audio-file").addEventListener("change", async () => {
    const candidate = $("audio-file").files[0];
    clearWorkspace();
    if(!candidate)return;
    projectId=token();projectTitle=candidate.name;
    await loadFile(candidate);
    if(file) await saveProject();
  });
  async function loadFile(candidate) {
    const epoch = ++generation;
    resetSource(); file = null; clearResult(); $("file-info").textContent="";
    if (objectUrl) URL.revokeObjectURL(objectUrl);
    $("player").removeAttribute("src"); $("player").load();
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
  }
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

  function show(data, recordTurn = false, question = "") {
    result=data; const v=data.evidence, s=data.semantic;
    drawEnergyBands(v.energy_bands);
    showDiagnostics(v.diagnostics);
    if (recordTurn) {
      sessionHistory.push({
        question: s.state === "not_requested" ? "" : question,
        answer: s.state === "complete" ? s.text : s.state === "error" ? "Inferência falhou: " + s.code : "Medição acústica",
        elapsed: s.state === "complete" ? s.elapsed_s.toFixed(2) + " s" : "",
        source_sha256: data.source_sha256 || null,
        created_at: new Date().toISOString(),result:data
      });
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
    const id=token(), question=$("prompt").value.trim(), selectedProject=projectId;
    try {
      await api("analyze",{method:"POST",body:file,headers:{"Content-Type":"application/octet-stream","X-SIS-Mode":mode,"X-SIS-Prompt":encodeURIComponent($("prompt").value)}},id);
      say("Processando. O carregamento inicial pode demorar.");
      for(let i=0;i<620;i++){
        await new Promise(r=>setTimeout(r,1000));
        const data=await api("result",{},id);
        if(data.state==="running") continue;
        if(data.error) throw Error(data.error);
        if(selectedProject!==projectId)return;
        show(data,true,question);await saveProject();say(data.semantic.state==="error"?"DSP concluído; inferência falhou.":"Análise concluída.");return;
      }
      throw Error("Tempo de espera excedido.");
    } catch(e){say("Erro: "+e.message);}
    finally {busy=false;controls();await status();}
  }

  let originalBuffer = null, previewUrl = null;
  let bypass = false, undo = [], redo = [], committed = null;
  const eqFrequencies = [31.25,62.5,125,250,500,1000,2000,4000,8000,16000];
  const eqDefaults = [true,0,24000,...eqFrequencies.map(()=>0)];
  eqFrequencies.forEach((hz,i) => {
    const label=document.createElement("label");
    label.innerHTML=`<output id="eq-value-${i}">0 dB</output><input id="eq-band-${i}" type="range" min="-12" max="12" step="0.5" value="0" aria-label="Ganho ${hz} Hz"><span>${hz>=1000?hz/1000+"k":Math.round(hz)} Hz</span>`;
    $("eq-bands").append(label);
  });
  const eqIds=["eq-enabled","eq-lowcut","eq-highcut",...eqFrequencies.map((_,i)=>"eq-band-"+i)];
  const editIds = ["trim-start", "trim-end", "fade-in", "fade-out", "gain-control", "normalize-edit", ...eqIds];
  const settings = () => editIds.map(id => $(id).type === "checkbox" ? $(id).checked : Number($(id).value));
  function stopMonitor() {
    $("player").pause();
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
    eqIds.forEach((id,i)=>{if($(id).type==="checkbox") $(id).checked=eqDefaults[i]; else $(id).value=eqDefaults[i];});
    $("eq-preset").value="flat"; drawEqCurve();
    $("trim-end").value = originalBuffer.duration.toFixed(5);
    for (const id of ["trim-start", "trim-end", "fade-in", "fade-out"]) $(id).max = originalBuffer.duration;
    bypass = false; undo = []; redo = []; committed = settings();
    $("realtime-ab").textContent = "A/B: Editado"; $("realtime-ab").setAttribute("aria-pressed", "false");
    $("gain-value").textContent = "0 dB";
    for (const id of ["preview-edit", "export-edit", "realtime-play", "realtime-pause", "realtime-ab", "reset-edit"]) $(id).disabled = false;
    $("edit-status").textContent = "Pronto para editar. Original preservado.";
  }
  function eqCoefficients(rate) {
    if(!$("eq-enabled").checked) return [];
    const result=[];
    function biquad(type,hz,db=0) {
      if(hz>=rate/2*.98) return;
      const w=2*Math.PI*hz/rate, cos=Math.cos(w), sin=Math.sin(w);
      const alpha=sin/(2*(type==="peak"?Math.SQRT2:Math.SQRT1_2)), A=Math.pow(10,db/40);
      let b0,b1,b2,a0,a1,a2;
      if(type==="peak") {b0=1+alpha*A;b1=-2*cos;b2=1-alpha*A;a0=1+alpha/A;a1=-2*cos;a2=1-alpha/A;}
      else {const high=type==="highpass"; b0=(1+(high?cos:-cos))/2;b1=high?-(1+cos):1-cos;b2=b0;a0=1+alpha;a1=-2*cos;a2=1-alpha;}
      result.push([b0/a0,b1/a0,b2/a0,a1/a0,a2/a0]);
    }
    eqFrequencies.forEach((hz,i)=>{const db=Number($("eq-band-"+i).value);if(db)biquad("peak",hz,db);});
    const low=Number($("eq-lowcut").value), high=Number($("eq-highcut").value);
    if(!Number.isFinite(low)||!Number.isFinite(high)||low<0||low>1000||high<1000||high>24000||low>=high) throw Error("Confira frequências de corte do EQ.");
    if(low>0) biquad("highpass",low);
    if(high<rate/2*.98) biquad("lowpass",high);
    return result;
  }
  function filterSamples(samples,c) {
    const [b0,b1,b2,a1,a2]=c;let x1=0,x2=0,y1=0,y2=0;
    for(let i=0;i<samples.length;i++) {const x=samples[i], y=b0*x+b1*x1+b2*x2-a1*y1-a2*y2;x2=x1;x1=x;y2=y1;y1=y;samples[i]=y;}
  }
  function drawEqCurve() {
    eqFrequencies.forEach((_,i)=>$("eq-value-"+i).textContent=$("eq-band-"+i).value+" dB");
    $("eq-preset").value=Object.keys(presets).find(name=>presets[name].every((v,i)=>v===Number($("eq-band-"+i).value))) || "custom";
    const canvas=$("eq-curve"),ctx=canvas.getContext("2d"),rate=originalBuffer?.sampleRate||48000;
    ctx.fillStyle="#0b1728";ctx.fillRect(0,0,canvas.width,canvas.height);
    ctx.font="11px sans-serif";ctx.fillStyle="#8094ad";
    for(const db of [-12,0,12]) {const y=canvas.height/2-db*4;ctx.strokeStyle="#27384d";ctx.beginPath();ctx.moveTo(0,y);ctx.lineTo(canvas.width,y);ctx.stroke();ctx.fillText(db+" dB",5,y-4);}
    let coefficients;try {coefficients=eqCoefficients(rate);}catch(_){return;}
    ctx.strokeStyle="#5ce0c5";ctx.lineWidth=2;ctx.beginPath();
    for(let x=0;x<canvas.width;x++) {
      const f=20*Math.pow(1000,x/(canvas.width-1)),w=2*Math.PI*Math.min(f,rate/2)/rate;let db=0;
      for(const [b0,b1,b2,a1,a2] of coefficients) {
        const numerator=Math.hypot(b0+b1*Math.cos(w)+b2*Math.cos(2*w),b1*Math.sin(w)+b2*Math.sin(2*w));
        const denominator=Math.hypot(1+a1*Math.cos(w)+a2*Math.cos(2*w),a1*Math.sin(w)+a2*Math.sin(2*w));
        db+=20*Math.log10(Math.max(1e-9,numerator/denominator));
      }
      const y=Math.max(0,Math.min(canvas.height,canvas.height/2-db*4));if(x)ctx.lineTo(x,y);else ctx.moveTo(x,y);
    }ctx.stroke();
  }
  const presets={flat:[0,0,0,0,0,0,0,0,0,0],voice:[-6,-4,-2,-1,0,2,3,2,0,-2],warm:[2,3,2,1,0,0,-1,-1,-2,-2],bass:[5,4,3,1,0,0,0,0,-1,-1],bright:[-2,-1,0,0,0,1,2,3,3,2]};
  $("eq-preset").onchange=()=>{const values=presets[$("eq-preset").value];if(values){values.forEach((v,i)=>$("eq-band-"+i).value=v);changed();}};
  $("eq-reset").onclick=()=>{eqIds.forEach((id,i)=>{if($(id).type==="checkbox")$(id).checked=eqDefaults[i];else $(id).value=eqDefaults[i];});$("eq-preset").value="flat";changed();};
  eqIds.forEach(id=>$(id).addEventListener("input",drawEqCurve));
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
        target[i] = source[first+i] * envelope;
      }
    }
    for(let ch=0;ch<output.numberOfChannels;ch++) {
      const samples=output.getChannelData(ch);
      for(const c of eqCoefficients(output.sampleRate)) filterSamples(samples,c);
      for(const v of samples) peak=Math.max(peak,Math.abs(v));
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
      const player = $("player");
      if (!file) return;
      if (!bypass && !previewUrl) {
        previewUrl = URL.createObjectURL(audioBufferToWav(renderEdit()));
      }
      const selected = bypass ? objectUrl : previewUrl;
      if (player.src !== selected) {
        player.src = selected;
        player.currentTime = 0;
      } else if (player.ended) {
        player.currentTime = 0;
      }
      await player.play();
      $("realtime-status").textContent = bypass ? "Ouvindo original" : "Ouvindo edição";
    } catch(e) { $("realtime-status").textContent = "Falha na reprodução"; $("edit-status").textContent = e.message; }
  }
  function changed() {
    drawEqCurve();
    if (!originalBuffer) return;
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
    queueSave();
  }
  function restore(values) { editIds.forEach((id,i) => { if($(id).type === "checkbox") $(id).checked=values[i]; else $(id).value=values[i]; }); }
  editIds.forEach(id => $(id).addEventListener("change",changed));
  $("gain-control").oninput = () => { $("gain-value").textContent = $("gain-control").value+" dB"; };
  $("undo-edit").onclick = () => { if(!undo.length)return; redo.push(committed); committed=undo.pop(); restore(committed); refreshRestored(); };
  $("redo-edit").onclick = () => { if(!redo.length)return; undo.push(committed); committed=redo.pop(); restore(committed); refreshRestored(); };
  function refreshRestored() {
    drawEqCurve();
    stopMonitor(); $("player").pause(); if(objectUrl) $("player").src=objectUrl;
    $("gain-value").textContent=$("gain-control").value+" dB";
    $("undo-edit").disabled=!undo.length; $("redo-edit").disabled=!redo.length;
    $("realtime-status").textContent="Edição alterada · reproduza para conferir";
    try {renderEdit();} catch(e) {$("edit-status").textContent=e.message;}
    queueSave();
  }
  $("reset-edit").onclick = () => { restore([0,originalBuffer.duration,0,0,0,false,...eqDefaults]); changed(); };
  $("realtime-play").onclick = playMonitor;
  $("realtime-pause").onclick = () => { $("player").pause(); $("realtime-status").textContent="Pausado";};
  $("realtime-ab").onclick = () => {
    const player = $("player"), wasPlaying = !player.paused, position = player.currentTime;
    bypass=!bypass;
    $("realtime-ab").textContent=bypass?"A/B: Original":"A/B: Editado";
    $("realtime-ab").setAttribute("aria-pressed",String(bypass));
    if (!file) return;
    try {
      if (!bypass && !previewUrl) previewUrl=URL.createObjectURL(audioBufferToWav(renderEdit()));
      player.src=bypass?objectUrl:previewUrl;
      player.currentTime=Math.min(position, bypass?originalBuffer.duration:Math.max(0,Number($("trim-end").value)-Number($("trim-start").value)));
      if (wasPlaying) playMonitor();
      else $("realtime-status").textContent=bypass?"Original selecionado":"Edição selecionada";
    } catch(e) {$("edit-status").textContent=e.message;}
  };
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
  $("prompt").addEventListener("input",queueSave);
  $("player").addEventListener("ended",()=>{$("realtime-status").textContent="Reprodução concluída";});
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
  $("new-history").onclick=()=>{clearWorkspace();renderHistory();};
  window.addEventListener("pagehide",()=>{stopMonitor(); if(previewUrl) URL.revokeObjectURL(previewUrl); if(objectUrl)URL.revokeObjectURL(objectUrl);});
  let windowZ=100, windowCount=0;
  const windows=new Map();
  for(const id of ["audio-editing","audio-equalizer","audio-spectrum","audio-analysis","audio-results","audio-history"]) {
    const panel=$(id), dialog=document.createElement("dialog");
    dialog.className="studio-window";dialog.id="window-"+id;dialog.setAttribute("aria-label",panel.querySelector("h2")?.textContent || "Resultados");
    const bar=document.createElement("div");bar.className="window-titlebar";
    const title=document.createElement("strong");title.textContent=id==="audio-results"?"Resultados da análise":panel.querySelector("h2")?.textContent;
    const close=document.createElement("button");close.textContent="×";close.setAttribute("aria-label","Fechar "+title.textContent);bar.append(title,close);
    dialog.append(bar,panel);document.body.append(dialog);windows.set(id,dialog);
    close.onclick=()=>dialog.close();
    dialog.addEventListener("pointerdown",()=>dialog.style.zIndex=++windowZ);
    dialog.addEventListener("keydown",event=>{if(event.key==="Escape"){event.preventDefault();dialog.close();}});
    let drag=null;
    bar.addEventListener("pointerdown",event=>{if(event.target.closest("button")||event.button!==0)return;const r=dialog.getBoundingClientRect();drag={x:event.clientX-r.left,y:event.clientY-r.top};bar.setPointerCapture(event.pointerId);});
    bar.addEventListener("pointermove",event=>{if(!drag)return;const edge=innerWidth>=900?224:8;dialog.style.left=Math.max(edge,Math.min(innerWidth-dialog.offsetWidth-8,event.clientX-drag.x))+"px";dialog.style.top=Math.max(56,Math.min(innerHeight-48,event.clientY-drag.y))+"px";});
    bar.addEventListener("pointerup",()=>drag=null);bar.addEventListener("pointercancel",()=>drag=null);
  }
  function openWindow(id,opener) {
    const dialog=windows.get(id);if(!dialog)return;
    if(!dialog.open) {dialog.show();const edge=innerWidth>=900?224:8;dialog.style.left=Math.max(edge,Math.min(innerWidth-dialog.offsetWidth-8,edge+16+(windowCount%4)*28))+"px";dialog.style.top=90+(windowCount++%4)*24+"px";}
    dialog.style.zIndex=++windowZ;dialog.querySelector("button").focus();
    dialog.onclose=()=>opener?.focus();
  }
  document.querySelectorAll("[data-window]").forEach(button=>button.onclick=()=>openWindow(button.dataset.window,button));
  document.querySelectorAll('.sidebar a[href^="#"]').forEach(link=>link.onclick=event=>{event.preventDefault();openWindow(link.hash.slice(1),link);});
  window.addEventListener("resize",()=>{for(const dialog of windows.values()) if(dialog.open) {const r=dialog.getBoundingClientRect(),edge=innerWidth>=900?224:8;dialog.style.left=Math.max(edge,Math.min(r.left,innerWidth-dialog.offsetWidth-8))+"px";dialog.style.top=Math.max(60,Math.min(r.top,innerHeight-100))+"px";}});
  $("audio-engine").classList.add("studio-export");$("audio-analysis").append($("audio-engine"));
  drawEqCurve();
  openHistoryDb().then(db=>{historyDb=db;renderHistory();}).catch(historyError);
  status();
})();
