const $ = (selector) => document.querySelector(selector);
const text = $("#text");
const language = $("#language");
const voice = $("#voice");
const engine = $("#engine");
const defaultVoices = {portuguese:"rafael",english:"alba",spanish:"lola",french:"estelle",german:"juergen",italian:"giovanni"};
const voiceNames = {rafael:"Rafael",alba:"Alba",lola:"Lola",estelle:"Estelle",juergen:"Jürgen",giovanni:"Giovanni"};
let customVoices = [];
let mediaRecorder = null;
let recordingChunks = [];
let recordedBlob = null;
let recordingTimer = null;
let recordingSeconds = 0;
let toastTimer = null;

function updateTemperatureLabel(){
  const value=Number($("#temperature").value);
  $("#temperatureValue").textContent=value<=0.5?"Estável":value<=0.8?"Equilibrada":value<=1?"Expressiva":"Muito variada";
}

function updateTextStats(){
  const value=text.value;
  $("#charCount").textContent=value.length.toLocaleString("pt-BR");
  const words=value.trim()?value.trim().split(/\s+/).length:0;
  $("#wordCount").textContent=`${words} ${words===1?"palavra":"palavras"}`;
}

function insertPause(milliseconds){
  const marker=` [[pausa:${milliseconds}]] `;
  const start=text.selectionStart;const end=text.selectionEnd;
  text.setRangeText(marker,start,end,"end");text.focus();updateTextStats();
  notify(`Pausa de ${(milliseconds/1000).toLocaleString("pt-BR")} s inserida no roteiro.`);
}

function getSampleScriptText(){
  const paragraphs=Array.from(document.querySelectorAll("#sampleText p")).map(p=>p.textContent.trim());
  return paragraphs.filter(Boolean).join("\n\n");
}

async function copySampleText(){
  const sample=getSampleScriptText();
  try{await navigator.clipboard.writeText(sample);notify("Roteiro de leitura copiado.");}
  catch{const range=document.createRange();range.selectNodeContents($("#sampleText"));const selection=getSelection();selection.removeAllRanges();selection.addRange(range);notify("Roteiro selecionado. Use Ctrl+C para copiar.");}
}

function notify(message,type=""){
  const toast=$("#toast");
  toast.textContent=message;toast.className=`toast show ${type}`;
  clearTimeout(toastTimer);toastTimer=setTimeout(()=>toast.className="toast",4500);
}

function setLoading(active,title="Processando locução",message="O modelo está preparando seu áudio..."){
  $("#loadingTitle").textContent=title;$("#loadingMessage").textContent=message;
  $("#loading").hidden=!active;$("#generate").disabled=active;
}

async function errorMessage(response){
  try{const data=await response.json();return data.detail||"Não foi possível concluir a operação."}catch{return "Não foi possível concluir a operação."}
}

async function downloadFile(url,filename){
  const downloadUrl=new URL(url,location.href);downloadUrl.searchParams.set("download","true");
  notify("Preparando download…");
  try{
    const response=await fetch(downloadUrl,{cache:"no-store"});
    if(!response.ok)throw new Error(await errorMessage(response));
    const objectUrl=URL.createObjectURL(await response.blob());
    const link=document.createElement("a");link.href=objectUrl;link.download=filename;link.hidden=true;
    document.body.append(link);link.click();link.remove();setTimeout(()=>URL.revokeObjectURL(objectUrl),30000);
    notify("Download iniciado.");
  }catch(error){notify(`Não foi possível baixar o arquivo: ${error.message}`,"error");}
}

function refreshVoiceSelect(selected){
  const builtin=defaultVoices[language.value];
  const selectedEngine=engine.value;const chatterbox=selectedEngine!=="pocket-tts";
  voice.innerHTML="";
  const builtinOption=new Option(`${voiceNames[builtin]} · voz padrão`,builtin);
  builtinOption.disabled=chatterbox;voice.add(builtinOption);
  if(customVoices.length){
    const group=document.createElement("optgroup");group.label="Vozes personalizadas";
    customVoices.forEach(item=>{const option=new Option(item.label,item.value);option.dataset.engines=(item.engines||["pocket-tts"]).join(",");option.disabled=chatterbox&&!item.engines?.includes(selectedEngine);group.append(option)});
    voice.append(group);
  }
  const selectedOption=[...voice.options].find(option=>option.value===selected&&!option.disabled);
  const firstEnabled=[...voice.options].find(option=>!option.disabled);
  if(selectedOption)voice.value=selectedOption.value;
  else if(firstEnabled)voice.value=firstEnabled.value;
  else{const placeholder=new Option("Crie um novo perfil PT-BR abaixo","",true,true);placeholder.disabled=true;voice.add(placeholder,0)}
  $("#voiceHint").textContent=chatterbox
    ?firstEnabled?"Perfil com referência WAV pronto para Chatterbox.":"Chatterbox precisa de um novo perfil. Grave ou envie uma amostra abaixo."
    :`${voiceNames[builtin]} é a voz padrão para ${language.options[language.selectedIndex].text.toLowerCase()}.`;
  updateVoiceActions();
}

function updateVoiceActions(){
  const custom=voice.value.startsWith("profile:");
  $("#profileActions").hidden=!custom;
  $("#suppressVoice").disabled=!custom;
  updateEngineState();
}

function updateEngineState(){
  const chatterbox=engine.querySelector('option[value="chatterbox-v3-pt-br"]');
  const qwen=engine.querySelector('option[value="qwen3-tts-1.7b-base"]');
  const f5=engine.querySelector('option[value="f5-tts-base"]');
  if(chatterbox)chatterbox.disabled=chatterbox.dataset.available!=="true";
  if(qwen)qwen.disabled=qwen.dataset.available!=="true";
  if(f5)f5.disabled=f5.dataset.available!=="true";
  if(engine.selectedOptions[0]?.disabled)engine.value="pocket-tts";
  const experimental=engine.value==="chatterbox-v3-pt-br";
  const isQwen=engine.value==="qwen3-tts-1.7b-base";
  const isF5=engine.value==="f5-tts-base";
  $("#engineHint").textContent=isF5?"F5-TTS Base · Flow Matching leve e rápido, ideal para CPU com clonagem precisa.":isQwen?"Qwen 1.7B na Radeon · exige transcrição e possui alta latência.":experimental?"Experimental · pode alterar sotaque. Compare antes de usar em produção.":"Motor padrão local, otimizado para CPU.";
  $("#temperatureValue").textContent=experimental?"Naturalidade":"Equilibrada";
  const cbControls=$("#chatterboxControls");
  if(cbControls)cbControls.hidden=!experimental;
}

async function loadSystem(){
  try{
    const [statusResponse,voicesResponse,meResponse,enginesResponse]=await Promise.all([fetch("/api/status"),fetch("/api/voices"),fetch("/api/me"),fetch("/api/engines")]);
    if(!statusResponse.ok||!voicesResponse.ok||!meResponse.ok||!enginesResponse.ok)throw new Error();
    const status=await statusResponse.json();const voicesData=await voicesResponse.json();const me=await meResponse.json();const enginesData=await enginesResponse.json();
    engine.replaceChildren(...enginesData.items.map(item=>{const option=new Option(`${item.label}${item.available?"":" · indisponível"}`,item.id);option.dataset.available=String(item.available);option.disabled=!item.available;return option}));
    customVoices=voicesData.custom||[];refreshVoiceSelect();
    $("#voiceCount").textContent=status.voices;$("#engineStatus").classList.add("online");
    $("#engineStatus span").textContent=`${status.engine} online`;
    $("#currentUser").textContent="Rede local · sem login";
  }catch{$("#engineStatus").classList.add("offline");$("#engineStatus span").textContent="Sistema indisponível";}
}

async function generateAudio(){
  if(!text.value.trim()){notify("Digite um texto antes de gerar a locução.","error");text.focus();return;}
  if(engine.value==="chatterbox-v3-pt-br"&&!voice.value.startsWith("profile:")){notify("Crie um novo perfil PT-BR para usar Chatterbox.","error");location.hash="voiceLab";return;}
  if(engine.value==="qwen3-tts-1.7b-base"&&!voice.value.startsWith("profile:")){notify("Crie um perfil com transcrição exata para usar Qwen.","error");location.hash="voiceLab";return;}
  if(engine.value==="f5-tts-base"&&!voice.value.startsWith("profile:")){notify("Selecione um perfil de voz criado no Laboratório para usar F5-TTS.","error");location.hash="voiceLab";return;}
  const form=new FormData();form.append("text",text.value);form.append("language",language.value);form.append("voice",voice.value);
  form.append("engine",engine.value);
  form.append("paragraph_pause_ms",$("#paragraphPause").value);form.append("temperature",$("#temperature").value);
  if(engine.value==="chatterbox-v3-pt-br"){
    form.append("cfg_weight",$("#cfgWeight")?.value||"0.5");
    form.append("exaggeration",$("#exaggeration")?.value||"0.5");
  }
  setLoading(true);
  try{
    const response=await fetch("/api/generate",{method:"POST",body:form});
    if(!response.ok)throw new Error(await errorMessage(response));
    const data=await response.json();
    $("#audioPlayer").src=data.audio_url;$("#downloadAudio").href=data.audio_download_url;$("#downloadAudio").dataset.url=data.audio_download_url;$("#downloadSrt").href=data.subtitle_url;$("#downloadSrt").dataset.url=data.subtitle_url;
    if(data.can_compare){
      $("#compareBtn").hidden=false;
      $("#compareBtn").onclick=()=>showComparison(data.id);
    }else{
      $("#compareBtn").hidden=true;
    }
    const pauseInfo=data.directed_pauses?` · ${data.directed_pauses} ${data.directed_pauses===1?"pausa aplicada":"pausas aplicadas"}`:"";
    const engineName=data.engine==="f5-tts-base"?"F5-TTS Base":data.engine==="qwen3-tts-1.7b-base"?"Qwen3-TTS 1.7B":data.engine==="chatterbox-v3-pt-br"?"Chatterbox V3 PT-BR":"Pocket TTS 2";
    $("#resultMeta").textContent=`${engineName} · ${data.duration.toLocaleString("pt-BR")} segundos${pauseInfo} · WAV com legenda SRT`;
    $("#resultPanel").hidden=false;$("#resultPanel").scrollIntoView({behavior:"smooth",block:"center"});
    $("#audioPlayer").play().catch(error=>{
      notify(`Locução pronta, mas o navegador bloqueou a reprodução automática: ${error.message}`,"error");
    });loadFiles();notify("Locução gerada com sucesso.");
  }catch(error){notify(error.message,"error");}finally{setLoading(false);}
}

async function autoTranscribeBlob(blob, targetInput){
  const form=new FormData();
  const extension=blob.type.includes("ogg")?"ogg":"webm";
  form.append("audio_file",new File([blob],`audio.${extension}`,{type:blob.type}));
  form.append("language","portuguese");
  notify("Transcrevendo áudio via Whisper local...","info");
  try{
    const res=await fetch("/api/transcribe",{method:"POST",body:form});
    if(!res.ok)throw new Error(await errorMessage(res));
    const data=await res.json();
    if(targetInput)targetInput.value=data.text;
    notify("Transcrição exata obtida via Whisper local.");
  }catch(err){notify(`Não foi possível transcrever automaticamente: ${err.message}`,"error");}
}

async function startRecording(){
  if(!window.isSecureContext){notify("O microfone exige HTTPS. Abra o endereço seguro informado pelo servidor.","error");return;}
  if(!navigator.mediaDevices?.getUserMedia){notify("O navegador não disponibilizou o microfone. Confira a permissão do site.","error");return;}
  try{
    const stream=await navigator.mediaDevices.getUserMedia({audio:{echoCancellation:true,noiseSuppression:true}});
    recordingChunks=[];recordedBlob=null;
    const supportedTypes=["audio/webm;codecs=opus","audio/ogg;codecs=opus","audio/webm"];
    const mimeType=supportedTypes.find(type=>MediaRecorder.isTypeSupported(type));
    mediaRecorder=new MediaRecorder(stream,mimeType?{mimeType}:{});
    mediaRecorder.ondataavailable=event=>{if(event.data.size)recordingChunks.push(event.data)};
    mediaRecorder.onstop=()=>{
      recordedBlob=new Blob(recordingChunks,{type:mediaRecorder.mimeType||"audio/webm"});
      const preview=$("#recordingPreview");preview.src=URL.createObjectURL(recordedBlob);preview.hidden=false;
      const transcriptWrap=$("#recordingTranscriptWrap");
      if(transcriptWrap)transcriptWrap.hidden=false;
      $("#useRecording").disabled=false;
      stream.getTracks().forEach(track=>track.stop());
      autoTranscribeBlob(recordedBlob,$("#recordingReferenceText"));
    };
    mediaRecorder.start(250);recordingSeconds=0;updateRecordingTime();
    recordingTimer=setInterval(()=>{recordingSeconds+=1;updateRecordingTime();if(recordingSeconds>=30)stopRecording();},1000);
    $(".recorder-state").classList.add("recording");$("#recordingLabel").textContent="Gravando sua amostra";
    $("#startRecording").disabled=true;$("#stopRecording").disabled=false;$("#useRecording").disabled=true;
  }catch(err){notify(`Não foi possível acessar o microfone: ${err.message}`,"error");}
}

function updateRecordingTime(){const m=String(Math.floor(recordingSeconds/60)).padStart(2,"0");const s=String(recordingSeconds%60).padStart(2,"0");$("#recordingTime").textContent=`${m}:${s}`;}
function stopRecording(){
  if(mediaRecorder&&mediaRecorder.state!=="inactive")mediaRecorder.stop();
  clearInterval(recordingTimer);$(".recorder-state").classList.remove("recording");$("#recordingLabel").textContent="Amostra pronta para revisar";
  $("#startRecording").disabled=false;$("#stopRecording").disabled=true;
}

async function createVoice(file,referenceText=""){
  const form=new FormData();form.append("voice_file",file);form.append("language",language.value);
  form.append("reference_text",referenceText);
  setLoading(true,"Criando perfil de voz","A amostra está sendo analisada localmente...");
  try{
    const response=await fetch("/voice/export",{method:"POST",body:form});
    if(!response.ok)throw new Error(await errorMessage(response));
    const data=await response.json();
    const voicesResponse=await fetch("/api/voices");customVoices=(await voicesResponse.json()).custom||[];
    refreshVoiceSelect(data.voice_path);$("#voiceCount").textContent=customVoices.length;
    notify("Perfil criado e selecionado. Já pode gerar sua locução.");loadFiles();window.location.hash="studio";
  }catch(error){notify(error.message,"error");}finally{setLoading(false);}
}

async function deleteFile(kind,id){
  const message=kind==="uploaded"
    ?"Suprimir permanentemente este padrão de voz? As locuções já geradas serão preservadas."
    :"Excluir permanentemente este arquivo da sua conta?";
  if(!confirm(message))return;
  const response=await fetch(`/api/files/${kind}/${id}`,{method:"DELETE"});
  if(!response.ok){notify(await errorMessage(response),"error");return;}
  if(kind==="uploaded"){
    const voicesResponse=await fetch("/api/voices");customVoices=(await voicesResponse.json()).custom||[];refreshVoiceSelect();$("#voiceCount").textContent=customVoices.length;
  }
  await loadFiles();notify("Arquivo excluído.");
}

function fileRow(item,kind){
  const row=document.createElement("div");row.className="file-row";
  const copy=document.createElement("div");const title=document.createElement("strong");title.textContent=item.name||"Arquivo";
  const meta=document.createElement("span");
  const original=kind==="uploaded"&&item.source_name?` · arquivo original: ${item.source_name}`:"";
  meta.textContent=`${new Date(item.created_at).toLocaleString("pt-BR")}${original}`;
  copy.append(title,meta);const actions=document.createElement("div");
  if(kind==="generated"){
    if(item.can_compare){
      const compBtn=document.createElement("button");compBtn.type="button";compBtn.style.color="var(--teal)";compBtn.style.background="#eff9f8";compBtn.style.borderColor="#cce8e6";compBtn.textContent="Comparar";compBtn.onclick=()=>showComparison(item.id);actions.append(compBtn);
    }
    [["WAV",item.audio_download_url||item.audio_url,"wav"],["SRT",item.subtitle_url,"srt"]].forEach(([label,url,extension])=>{const link=document.createElement("a");link.href=url;link.download=`sister-studio-voz-${item.id}.${extension}`;link.textContent=label;link.onclick=event=>{event.preventDefault();downloadFile(url,link.download)};actions.append(link)});
  } else if(kind==="uploaded"&&item.reference_audio_url){
    const refLink=document.createElement("a");refLink.href=item.reference_audio_url;refLink.textContent="Ouvir WAV";refLink.onclick=event=>{event.preventDefault();$("#audioPlayer").src=item.reference_audio_url;$("#resultMeta").textContent=`${item.name} · Amostra WAV original`;$("#resultPanel").hidden=false;$("#compareBtn").hidden=true;$("#resultPanel").scrollIntoView({behavior:"smooth",block:"center"});$("#audioPlayer").play().catch(()=>{});};actions.append(refLink);
  }
  const remove=document.createElement("button");remove.type="button";remove.textContent="Excluir";remove.onclick=()=>deleteFile(kind,item.id);actions.append(remove);
  row.append(copy,actions);return row;
}

async function loadFiles(){
  const generated=$("#generatedFiles"),uploaded=$("#uploadedFiles");
  try{
    const response=await fetch("/api/files");if(!response.ok)throw new Error(await errorMessage(response));
    const files=await response.json();
    generated.replaceChildren(...(files.generated.length?files.generated.map(item=>fileRow(item,"generated")):[Object.assign(document.createElement("p"),{className:"file-empty",textContent:"Nenhuma locução gerada."})]));
    uploaded.replaceChildren(...(files.uploaded.length?files.uploaded.map(item=>fileRow(item,"uploaded")):[Object.assign(document.createElement("p"),{className:"file-empty",textContent:"Nenhum perfil carregado."})]));
  }catch(error){generated.textContent=uploaded.textContent="Não foi possível carregar os arquivos.";}
}

async function showComparison(generationId){
  setLoading(true);
  try{
    const res=await fetch(`/api/generations/${generationId}/comparison`);
    if(!res.ok)throw new Error(await errorMessage(res));
    const comp=await res.json();
    if(!comp.available){notify(comp.message,"error");return;}
    $("#refPlayer").src=comp.reference_audio_url;
    $("#candPlayer").src=comp.cloned_audio_url;
    $("#refVoiceTitle").textContent=`${comp.voice_name} · Amostra original`;
    $("#candVoiceTitle").textContent=`Locução gerada · ${comp.engine}`;
    $("#refMetaText").textContent=`Pitch médio: ${comp.reference.pitch.mean_hz} Hz · ${comp.reference.temporal.duration_seconds} s (${comp.reference.temporal.pause_ratio_percent}% silêncio)`;
    $("#candMetaText").textContent=`Pitch médio: ${comp.candidate.pitch.mean_hz} Hz · ${comp.candidate.temporal.duration_seconds} s (${comp.candidate.temporal.pause_ratio_percent}% silêncio)`;

    const sim=comp.metrics.speaker_similarity_percent;
    $("#similarityValue").textContent=`${sim.toLocaleString("pt-BR")}%`;
    $("#similarityMeterFill").style.width=`${Math.min(100, Math.max(0, sim))}%`;

    const badge=$("#similarityBadge");
    badge.textContent=comp.verdict.identity;
    badge.className="verdict-badge"+(sim>=85?"":sim>=75?" warn":" danger");

    const f0Diff=comp.metrics.f0_diff_mean_hz;
    $("#pitchValue").textContent=`${comp.candidate.pitch.mean_hz} Hz`;
    $("#pitchDiffText").textContent=`Desvio: ${f0Diff>0?"+":""}${f0Diff.toLocaleString("pt-BR")} Hz (${comp.verdict.pitch})`;

    const pauseDiff=comp.metrics.pause_ratio_diff_percent;
    $("#pauseValue").textContent=`${comp.candidate.temporal.pause_ratio_percent}%`;
    $("#pauseDiffText").textContent=`Desvio de ${pauseDiff>0?"+":""}${pauseDiff.toLocaleString("pt-BR")}% em relação à referência`;

    $("#comparisonSection").hidden=false;
    $("#comparisonSection").scrollIntoView({behavior:"smooth",block:"start"});
    notify("Análise comparativa carregada.");
  }catch(err){notify(err.message,"error");}finally{setLoading(false);}
}

text.addEventListener("input",updateTextStats);
document.querySelectorAll("[data-pause]").forEach(button=>button.addEventListener("click",()=>insertPause(Number(button.dataset.pause))));
$("#clearText").addEventListener("click",()=>{text.value="";updateTextStats();text.focus()});
language.addEventListener("change",()=>{if(engine.value!=="pocket-tts")language.value="portuguese";refreshVoiceSelect()});
voice.addEventListener("change",updateVoiceActions);
engine.addEventListener("change",()=>{if(engine.value!=="pocket-tts")language.value="portuguese";refreshVoiceSelect();updateEngineState()});
$("#suppressVoice").addEventListener("click",()=>{
  if(voice.value.startsWith("profile:"))deleteFile("uploaded",voice.value.slice("profile:".length));
});
$("#generate").addEventListener("click",generateAudio);
$("#downloadAudio").addEventListener("click",event=>{event.preventDefault();const url=event.currentTarget.dataset.url;if(url)downloadFile(url,"sister-studio-voz.wav")});
$("#downloadSrt").addEventListener("click",event=>{event.preventDefault();const url=event.currentTarget.dataset.url;if(url)downloadFile(url,"sister-studio-legenda.srt")});
$("#closeComparison")?.addEventListener("click",()=>{$("#comparisonSection").hidden=true;});
$("#temperature").addEventListener("input",updateTemperatureLabel);
$("#cfgWeight")?.addEventListener("input",e=>{$("#cfgWeightValue").textContent=e.target.value;});
$("#exaggeration")?.addEventListener("input",e=>{$("#exaggerationValue").textContent=e.target.value;});
$("#startRecording").addEventListener("click",startRecording);
$("#copySample").addEventListener("click",copySampleText);
$("#stopRecording").addEventListener("click",stopRecording);
$("#useRecording").addEventListener("click",()=>{
  if(!recordedBlob)return;
  const extension=recordedBlob.type.includes("ogg")?"ogg":"webm";
  const refText=$("#recordingReferenceText")?.value.trim()||getSampleScriptText();
  createVoice(new File([recordedBlob],`minha-voz.${extension}`,{type:recordedBlob.type}),refText);
});
$("#pasteRecSample")?.addEventListener("click",()=>{
  $("#recordingReferenceText").value=getSampleScriptText();
  notify("Roteiro sugerido inserido na transcrição.");
});
$("#autoTranscribeRecBtn")?.addEventListener("click",()=>{
  if(recordedBlob)autoTranscribeBlob(recordedBlob,$("#recordingReferenceText"));
});
$("#pasteSample")?.addEventListener("click",()=>{
  $("#referenceText").value=getSampleScriptText();
  notify("Roteiro sugerido inserido na transcrição.");
});
$("#voiceFile").addEventListener("change",event=>{
  const file=event.target.files[0];
  $("#fileLabel").textContent=file?file.name:"Escolher arquivo de voz";
  $("#useFile").disabled=!file;
  $("#autoTranscribeBtn").hidden=!file;
});
$("#autoTranscribeBtn")?.addEventListener("click",async()=>{
  const file=$("#voiceFile").files[0];
  if(!file)return;
  autoTranscribeBlob(file,$("#referenceText"));
});
$("#useFile").addEventListener("click",()=>{
  const file=$("#voiceFile").files[0];
  if(file)createVoice(file,$("#referenceText").value.trim());
});
const dropZone=$(".drop-zone");["dragenter","dragover"].forEach(name=>dropZone.addEventListener(name,event=>{event.preventDefault();dropZone.classList.add("dragging")}));
;["dragleave","drop"].forEach(name=>dropZone.addEventListener(name,event=>{event.preventDefault();dropZone.classList.remove("dragging")}));
dropZone.addEventListener("drop",event=>{const file=event.dataTransfer.files[0];if(!file)return;const transfer=new DataTransfer();transfer.items.add(file);$("#voiceFile").files=transfer.files;$("#fileLabel").textContent=file.name;$("#useFile").disabled=false;$("#autoTranscribeBtn").hidden=false;});
document.querySelectorAll(".context-link").forEach(link=>link.addEventListener("click",()=>{document.querySelectorAll(".context-link").forEach(item=>item.classList.remove("active"));link.classList.add("active")}));
const studioHost=location.hostname;$("#compositionHome").href=`http://${studioHost}:18013/`;$("#compositionLink").href=`http://${studioHost}:18013/`;$("#videoLink").href=`http://${studioHost}:18014/`;

let currentTranscribedSrt = "";
let currentTranscribeFileName = "transcricao";

$("#transcribeFileInput")?.addEventListener("change", (e) => {
  const file = e.target.files[0];
  $("#transcribeFileLabel").textContent = file ? file.name : "Selecionar áudio";
  $("#startTranscribeBtn").disabled = !file;
  if (file) {
    currentTranscribeFileName = file.name.replace(/\.[^/.]+$/, "");
  }
});

$("#startTranscribeBtn")?.addEventListener("click", async () => {
  const file = $("#transcribeFileInput")?.files[0];
  if (!file) return;

  const lang = $("#transcribeLangSelect")?.value || "portuguese";
  const form = new FormData();
  form.append("audio_file", file);
  form.append("language", lang);

  setLoading(true, "Transcrevendo áudio", "O Whisper local está processando sua gravação...");
  const metaBox = $("#transcribeStatusMeta");
  const resultArea = $("#transcribeResultArea");
  if (metaBox) metaBox.hidden = true;

  try {
    const res = await fetch("/api/transcribe", { method: "POST", body: form });
    if (!res.ok) throw new Error(await errorMessage(res));
    const data = await res.json();

    const fullTextArea = $("#transcribedFullText");
    if (fullTextArea) {
      fullTextArea.value = data.text || "";
    }
    currentTranscribedSrt = data.srt || "";

    if (metaBox) {
      const audioSec = data.audio_seconds ? `${data.audio_seconds}s de áudio` : "";
      const transSec = data.transcription_seconds ? `processado em ${data.transcription_seconds}s` : "";
      const rtf = data.realtime_factor ? `(fator RTF: ${data.realtime_factor}x)` : "";
      metaBox.textContent = `Transcrição concluída: ${[audioSec, transSec, rtf].filter(Boolean).join(" · ")}`;
      metaBox.hidden = false;
    }

    if (resultArea) resultArea.hidden = false;
    notify("Transcrição concluída com sucesso.");
  } catch (err) {
    notify(`Falha ao transcrever áudio: ${err.message}`, "error");
  } finally {
    setLoading(false);
  }
});

$("#copyTranscriptBtn")?.addEventListener("click", async () => {
  const text = $("#transcribedFullText")?.value || "";
  if (!text) return;
  try {
    await navigator.clipboard.writeText(text);
    notify("Texto copiado para a área de transferência.");
  } catch {
    notify("Não foi possível copiar automaticamente.", "error");
  }
});

$("#downloadTranscriptTxtBtn")?.addEventListener("click", () => {
  const text = $("#transcribedFullText")?.value || "";
  if (!text) return;
  const blob = new Blob([text], { type: "text/plain;charset=utf-8" });
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = `${currentTranscribeFileName}.txt`;
  a.click();
  notify("Download do arquivo TXT iniciado.");
});

$("#downloadTranscriptSrtBtn")?.addEventListener("click", () => {
  if (!currentTranscribedSrt) {
    notify("Nenhuma legenda SRT disponível para este áudio.", "error");
    return;
  }
  const blob = new Blob([currentTranscribedSrt], { type: "application/x-subrip;charset=utf-8" });
  const a = document.createElement("a");
  a.href = URL.createObjectURL(blob);
  a.download = `${currentTranscribeFileName}.srt`;
  a.click();
  notify("Download da legenda SRT iniciado.");
});

$("#sendToStudioBtn")?.addEventListener("click", () => {
  const transcript = $("#transcribedFullText")?.value || "";
  if (!transcript) return;
  const studioTextArea = $("#text");
  if (studioTextArea) {
    studioTextArea.value = transcript;
    studioTextArea.dispatchEvent(new Event("input"));
    updateTextStats();
  }
  window.location.hash = "studio";
  notify("Texto transcrito enviado para o Estúdio de Voz.");
});

updateTextStats();updateTemperatureLabel();loadSystem();loadFiles();
const micReady=window.isSecureContext&&Boolean(navigator.mediaDevices?.getUserMedia);$("#microphoneReadiness").classList.toggle("ready",micReady);$("#microphoneReadiness span").textContent=micReady?"Conexão segura: o navegador pode solicitar o microfone.":"Microfone bloqueado: acesse o estúdio por HTTPS.";
