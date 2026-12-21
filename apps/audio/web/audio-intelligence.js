"use strict";
(() => {
  const $ = id => document.getElementById(id);
  const base = "api/sound-lab/intelligence/";
  let file = null, objectUrl = null, result = null, busy = false, available = false, generation = 0;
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
    draw([]); controls();
  }
  $("audio-file").addEventListener("change", async () => {
    const epoch = ++generation;
    file = null; clearResult(); $("file-info").textContent="";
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
        draw(peaks); file=candidate; objectUrl=URL.createObjectURL(file); $("player").src=objectUrl;
        $("file-info").textContent=file.name+" · "+audio.duration.toFixed(2)+" s";
        say("Pronto para analisar.");
      } finally { await ac.close(); }
    } catch(e) { if(epoch===generation) say(e.message); }
    controls();
  });
  function show(data) {
    result=data; const v=data.evidence, s=data.semantic;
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
  $("dsp").onclick=()=>analyze("dsp");
  $("semantic").onclick=()=>analyze("semantic");
  $("unload").onclick=async()=>{busy=true;controls();try{await api("unload",{method:"POST"});say("Processo encerrado; consulte a telemetria GPU para confirmar VRAM.");}catch(e){say(e.message);}finally{busy=false;controls();await status();}};
  $("export").onclick=()=>{if(!result)return;const url=URL.createObjectURL(new Blob([JSON.stringify(result,null,2)],{type:"application/json"}));const a=document.createElement("a");a.href=url;a.download="sis-audio-ir.json";a.click();setTimeout(()=>URL.revokeObjectURL(url),1000);};
  window.addEventListener("pagehide",()=>{if(objectUrl)URL.revokeObjectURL(objectUrl);});
  status();
})();


// SIS AUDIO: keyboard submission
document.getElementById('prompt').addEventListener(
    'keydown', (event) => {
        if (event.key !== 'Enter' ||
            event.shiftKey ||
            event.isComposing) return;

        event.preventDefault();

        const button = document.getElementById('semantic');
        if (!button.disabled &&
            event.currentTarget.value.trim()) {
            button.click();
        }
    }
);
