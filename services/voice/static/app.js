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
  if(!active){$("#voiceProgress").hidden=true;$("#voiceProgressLabel").textContent="";$("#cancelGeneration").hidden=true;$("#cancelGeneration").disabled=false;}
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
  window.SpeakerTranscript?.profiles(customVoices);
  const builtin=defaultVoices[language.value];
  const selectedEngine=engine.value;
  voice.innerHTML="";
  const builtinOption=new Option(`${voiceNames[builtin]} · voz padrão (requer perfil)`,builtin);
  builtinOption.disabled=true;
  voice.add(builtinOption);
  if(customVoices.length){
    const group=document.createElement("optgroup");group.label="Vozes personalizadas";
    customVoices.forEach(item=>{
      const option=new Option(item.label,item.value);
      option.dataset.engines=(item.engines||[]).join(",");
      option.disabled=!item.engines?.includes(selectedEngine);
      group.append(option);
    });
    voice.append(group);
  }
  const selectedOption=[...voice.options].find(option=>option.value===selected&&!option.disabled);
  const firstEnabled=[...voice.options].find(option=>!option.disabled);
  if(selectedOption)voice.value=selectedOption.value;
  else if(firstEnabled)voice.value=firstEnabled.value;
  else{const placeholder=new Option("Crie um perfil vocal com transcrição abaixo","",true,true);placeholder.disabled=true;voice.add(placeholder,0)}
  $("#voiceHint").textContent=firstEnabled?"Perfil vocal selecionado e pronto para a locução.":"Crie um perfil no Laboratório de Voz com áudio e transcrição correspondente.";
  updateVoiceActions();
}

function updateVoiceActions(){
  const custom=voice.value.startsWith("profile:");
  $("#profileActions").hidden=!custom;
  $("#suppressVoice").disabled=!custom;
  updateEngineState();
}

let qwenReference=null;
let qwenReferenceRequest=0;
let qwenReferenceProfile="";
async function refreshQwenReference(){
  const selected=voice.value;
  const active=engine.value.startsWith("qwen3-tts-")&&selected.startsWith("profile:");
  $("#qwenReferencePanel").hidden=!active;
  if(!active){qwenReference=null;qwenReferenceProfile="";++qwenReferenceRequest;$("#qwenReferenceConfirmed").checked=false;$("#qwenReferenceAudio").pause();return;}
  if(qwenReferenceProfile===selected)return;
  qwenReferenceProfile=selected;qwenReference=null;
  const request=++qwenReferenceRequest;
  $("#qwenReferenceConfirmed").checked=false;$("#qwenReferenceConfirmed").disabled=true;
  $("#qwenReferenceText").value="";$("#qwenReferenceAudio").pause();$("#qwenReferenceAudio").removeAttribute("src");
  $("#qwenReferenceStatus").textContent="Carregando referência original…";
  try{
    const response=await fetch(`/api/voices/${selected.slice(8)}/reference-details`,{cache:"no-store"});
    if(!response.ok)throw new Error(await errorMessage(response));
    const data=await response.json();if(request!==qwenReferenceRequest)return;
    qwenReference={...data,profile:selected};
    $("#qwenReferenceAudio").src=data.audio_url;$("#qwenReferenceText").value=data.transcript;
    $("#qwenReferenceConfirmed").disabled=false;
    $("#qwenReferenceStatus").textContent=`Referência original completa · ${data.duration_seconds.toLocaleString("pt-BR",{maximumFractionDigits:2})} s. Este áudio será enviado integralmente, com a transcrição abaixo. Confira e corrija antes de confirmar.`;
  }catch(error){if(request===qwenReferenceRequest){$("#qwenReferenceStatus").textContent=error.message;qwenReferenceProfile="";}}
}

function updateEngineState(){
  engine.querySelectorAll('option').forEach(opt=>{
    if(opt.dataset.available)opt.disabled=opt.dataset.available!=="true";
  });
  if(engine.selectedOptions[0]?.disabled){
    const firstActive=[...engine.options].find(o=>!o.disabled);
    if(firstActive)engine.value=firstActive.value;
  }
  $("#activeVoiceModel").textContent=engine.selectedOptions[0]?.textContent||"Nenhum modelo disponível";
  const isQwen=engine.value.startsWith("qwen3-tts-");
  const hw=window.systemHardware;
  const isGpu=hw&&hw.gpu&&hw.gpu.available;
  const gpuName=isGpu?hw.gpu.name:"";

  if(isGpu){
    $("#engineHint").textContent=`Qwen3-TTS · acelerado por GPU (${gpuName}). Alta fidelidade e síntese rápida.`;
  }else{
    $("#engineHint").textContent="Qwen3-TTS · modo CPU adaptativo local com transcrição de referência.";
  }
  $("#temperatureValue").textContent="Equilibrada";
  refreshQwenReference();
}

async function loadSystem(){
  try{
    const [statusResponse,voicesResponse,meResponse,enginesResponse]=await Promise.all([fetch("/api/status"),fetch("/api/voices"),fetch("/api/me"),fetch("/api/engines")]);
    if(!statusResponse.ok||!voicesResponse.ok||!meResponse.ok||!enginesResponse.ok)throw new Error();
    const status=await statusResponse.json();const voicesData=await voicesResponse.json();const me=await meResponse.json();const enginesData=await enginesResponse.json();
    window.systemHardware=enginesData.hardware||null;
    engine.replaceChildren(...enginesData.items.map(item=>{
      const tierBadge=item.recommended?" ★ recomendado":item.hardware_tier==="gpu_recommended"?" ⚡ GPU":"";
      const option=new Option(`${item.label}${tierBadge}${item.available?"":" · indisponível"}`,item.id);
      option.dataset.available=String(item.available);
      option.disabled=!item.available;
      return option;
    }));
    const rememberedEngine=sessionStorage.getItem("sisterVoiceEngine");
    if([...engine.options].some(option=>option.value===rememberedEngine&&!option.disabled)){
      engine.value=rememberedEngine;
    }else if(enginesData.default&&[...engine.options].some(option=>option.value===enginesData.default&&!option.disabled)){
      engine.value=enginesData.default;
    }
    customVoices=voicesData.custom||[];refreshVoiceSelect(sessionStorage.getItem("sisterVoiceProfile"));updateEngineState();
    $("#voiceCount").textContent=status.voices;$("#engineStatus").classList.add("online");
    const hwLabel=window.systemHardware?.gpu?.available?` · ⚡ ${window.systemHardware.gpu.name}`:"";
    $("#engineStatus span").textContent=`${status.engine} online${hwLabel}`;
    $("#currentUser").textContent="Rede local · sem login";
    fetch("/api/system/update").then(r=>r.ok?r.json():null).then(data=>{
      if(!data)return;
      const vb=$("#versionBadge");
      if(vb){
        vb.textContent=data.current_version||"v0.3.0";
        if(data.update_available){
          vb.classList.add("has-update");
          vb.title=`Atualização disponível: ${data.latest_release_tag||"Nova versão"}\nExecute ./sister update para atualizar.`;
          vb.textContent=`${data.current_version} · Atualização disponível!`;
        }
      }
    }).catch(()=>{});
  }catch{$("#engineStatus").classList.add("offline");$("#engineStatus span").textContent="Sistema indisponível";}
}

function showGeneration(data){
    openVoiceStudio();
    $("#fidelityBtn").hidden=!data.fidelity_available;
    $("#fidelityBtn").onclick=()=>showFidelity(data.id);
    $("#downloadExecution").hidden=!data.execution_url;
    if(data.execution_url)$("#downloadExecution").href=data.execution_url;
    $("#audioPlayer").src=data.audio_url;$("#downloadAudio").href=data.audio_download_url;$("#downloadAudio").dataset.url=data.audio_download_url;$("#downloadSrt").href=data.subtitle_url;$("#downloadSrt").dataset.url=data.subtitle_url;
    if(data.can_compare){
      $("#compareBtn").hidden=false;
      $("#compareBtn").onclick=()=>showComparison(data.id);
    }else{
      $("#compareBtn").hidden=true;
    }
    const pauseInfo=data.directed_pauses?` · ${data.directed_pauses} ${data.directed_pauses===1?"pausa aplicada":"pausas aplicadas"}`:"";
    const engineName=data.engine==="qwen3-tts-0.6b-base"?"Qwen3-TTS 0.6B":data.engine==="qwen3-tts-1.7b-base"?"Qwen3-TTS 1.7B":data.engine.startsWith("qwen3-tts-")?data.engine.replace("qwen3-tts-","Qwen3-TTS "):data.engine==="chatterbox-v3-pt-br"?"Chatterbox V3 PT-BR":"Pocket TTS 2";
    $("#resultMeta").textContent=`${engineName} · ${data.duration.toLocaleString("pt-BR")} segundos${pauseInfo} · SRT derivado do roteiro · fidelidade pendente de conferência`;
    $("#resultPanel").hidden=false;$("#resultPanel").scrollIntoView({behavior:"smooth",block:"center"});
    $("#audioPlayer").play().catch(error=>{
      notify(`Locução pronta, mas o navegador bloqueou a reprodução automática: ${error.message}`,"error");
    });loadFiles();notify("Áudio gerado. Confira a fala antes de aprovar.");
}

let currentVoiceJob=null;
let voiceJobPoll=null;

async function monitorVoiceJob(id,missing=0){
  currentVoiceJob=id;
  setLoading(true,"Gerando locução","Recuperando o estado da execução...");
  $("#cancelGeneration").hidden=false;
  try{
    const response=await fetch(`/api/voice-jobs/${id}`,{cache:"no-store"});
    if(!response.ok)throw new Error(await errorMessage(response));
    const job=await response.json();
    if(!job){
      if(missing>=10)throw new Error("A execução não foi iniciada. Verifique a conexão antes de tentar novamente.");
      voiceJobPoll=setTimeout(()=>monitorVoiceJob(id,missing+1),1000);return;
    }
    if(!["running","cancelling"].includes(job.status)){
      currentVoiceJob=null;sessionStorage.removeItem("sisterVoiceJob");setLoading(false);
      if(job.status==="completed"&&job.result)showGeneration(job.result);
      else notify(job.status==="cancelled"?"Locução interrompida.":"A execução foi encerrada sem concluir o áudio.",job.status==="cancelled"?"info":"error");
      loadFiles();return;
    }
    const progress=job.progress;
    const elapsed=Math.max(0,Math.floor(Date.now()/1000-job.started_at));
    const cancelling=job.status==="cancelling";
    $("#loadingTitle").textContent=cancelling?"Interrompendo locução":"Gerando locução";
    $("#cancelGeneration").disabled=cancelling;
    $("#voiceProgress").hidden=false;
    const percent=progress?.percent;
    if(percent==null)$("#voiceProgress").removeAttribute("value");
    else $("#voiceProgress").value=percent;
    $("#voiceProgressLabel").textContent=progress?.phase==="analyzing_output"?`Analisando o WAV · ${progress.analyzed_segments||0}/${progress.analysis_total_segments||1} trechos · pronúncia exige escuta`:percent==null?(progress?.phase==="synthesizing"?`${progress.completed_steps??progress.completed_tokens??0} chamadas de inferência · trecho ${(progress.item||0)+1}/${progress.total_items||1}`:progress?.phase==="finalizing"?"Finalizando o áudio…":progress?.phase==="preparing"?"Preparando a referência…":progress?.phase==="downloading"?"Baixando os pesos do modelo…":progress?.phase==="checking_model"?"Consultando arquivos que faltam no modelo…":"Carregando o modelo…"):`${percent}% dos trechos concluídos · ${progress.completed_steps??progress.completed_tokens??0} chamadas de inferência · trecho ${(progress.item||0)+1}/${progress.total_items||1}`;
    const phase=cancelling?"Aguardando a etapa atual parar.":progress?.phase==="synthesizing"?"Gerando o áudio.":progress?.phase==="finalizing"?"Finalizando o áudio.":progress?.phase==="downloading"?"Baixando os pesos do primeiro uso.":"Preparando o modelo e a referência.";
    $("#loadingMessage").textContent=`${phase} Tempo decorrido: ${Math.floor(elapsed/60)} min ${elapsed%60} s. Você pode atualizar a página; o acompanhamento será recuperado.`;
    voiceJobPoll=setTimeout(()=>monitorVoiceJob(id),1500);
  }catch(error){
    $("#loadingMessage").textContent=`Não foi possível consultar a execução: ${error.message} Tentando reconectar…`;
    voiceJobPoll=setTimeout(()=>monitorVoiceJob(id,missing),3000);
  }
}

async function restoreVoiceJob(){
  try{
    const remembered=sessionStorage.getItem("sisterVoiceJob");
    if(remembered){monitorVoiceJob(remembered);return;}
    const response=await fetch("/api/voice-jobs/active",{cache:"no-store"});
    if(!response.ok)return;
    const job=await response.json();
    if(job&&["running","cancelling"].includes(job.status)){
      sessionStorage.setItem("sisterVoiceJob",job.id);monitorVoiceJob(job.id);
    }
  }catch(error){notify("Não foi possível recuperar o estado das locuções. Atualize a página para consultar novamente.","error");}
}

async function interruptVoiceJob(){
  if(!currentVoiceJob)return;
  $("#cancelGeneration").disabled=true;
  try{
    const response=await fetch(`/api/voice-jobs/${currentVoiceJob}/cancel`,{method:"POST"});
    if(!response.ok)throw new Error(await errorMessage(response));
    clearTimeout(voiceJobPoll);monitorVoiceJob(currentVoiceJob);
  }catch(error){notify(error.message,"error");$("#cancelGeneration").disabled=false;}
}

async function generateAudio(){
  if(!text.value.trim()){notify("Digite um texto antes de gerar a locução.","error");text.focus();return;}
  if(engine.value==="chatterbox-v3-pt-br"&&!voice.value.startsWith("profile:")){notify("Crie um novo perfil PT-BR para usar Chatterbox.","error");location.hash="voiceLab";return;}
  if(engine.value.startsWith("qwen3-tts-")&&!voice.value.startsWith("profile:")){notify("Crie um perfil com transcrição exata para usar Qwen.","error");location.hash="voiceLab";return;}
  if(engine.value.startsWith("qwen3-tts-")&&(!qwenReference||qwenReference.profile!==voice.value||!$("#qwenReferenceConfirmed").checked||!$("#qwenReferenceText").value.trim())){
    notify("Confira a referência original e sua transcrição e confirme a correspondência antes de gerar.","error");$("#qwenReferencePanel").scrollIntoView({behavior:"smooth",block:"center"});return;
  }
  const form=new FormData();form.append("text",text.value);form.append("language",language.value);form.append("voice",voice.value);
  form.append("engine",engine.value);
  form.append("paragraph_pause_ms",$("#paragraphPause").value);form.append("temperature",$("#temperature").value);
  if(engine.value==="chatterbox-v3-pt-br"){
    form.append("cfg_weight",$("#cfgWeight")?.value||"0.5");
    form.append("exaggeration",$("#exaggeration")?.value||"0.5");
  }
  if(engine.value.startsWith("qwen3-tts-")){
    form.append("non_streaming_mode",$("#qwenTextMode").value);
    form.append("reference_transcript",$("#qwenReferenceText").value);
    form.append("reference_confirmed",String($("#qwenReferenceConfirmed").checked));
    form.append("reference_audio_sha256",qwenReference.audio_sha256);
    const id=crypto.randomUUID();form.append("job_id",id);
    sessionStorage.setItem("sisterVoiceJob",id);
    monitorVoiceJob(id);
    fetch("/api/generate",{method:"POST",body:form}).then(async response=>{
      if(!response.ok){
        const message=await errorMessage(response);notify(message,"error");
        const status=await fetch(`/api/voice-jobs/${id}`,{cache:"no-store"});
        if(status.ok&&!(await status.json())){
          clearTimeout(voiceJobPoll);currentVoiceJob=null;sessionStorage.removeItem("sisterVoiceJob");setLoading(false);
          restoreVoiceJob();
        }
      }
    }).catch(()=>notify("Conexão interrompida. O acompanhamento tentará recuperar a execução.","error"));
    return;
  }
  const started=Date.now();
  const waitingMessage=engine.value.startsWith("qwen3-tts-")?"O Qwen3-TTS pode levar vários minutos em CPU. Aguarde a conclusão.":"O modelo está preparando seu áudio...";
  setLoading(true,"Gerando locução",waitingMessage);
  const elapsedTimer=setInterval(()=>{
    const elapsed=Math.floor((Date.now()-started)/1000);
    $("#loadingMessage").textContent=`${waitingMessage} Tempo decorrido: ${Math.floor(elapsed/60)} min ${elapsed%60} s.`;
  },1000);
  try{
    const response=await fetch("/api/generate",{method:"POST",body:form});
    if(!response.ok)throw new Error(await errorMessage(response));
    const data=await response.json();
    showGeneration(data);
  }catch(error){notify(error.message,"error");}finally{clearInterval(elapsedTimer);setLoading(false);}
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
  form.append("profile_name",$("#newVoiceName").value);
  form.append("speaker_name",$("#newVoiceSpeaker").value);
  form.append("notes",$("#newVoiceNotes").value);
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
  row.dataset.recordTitle=item.name||'';row.dataset.recordTime=Date.parse(item.created_at)||0;
  row.dataset.recordSearch=[item.name,item.speaker_name,item.notes,item.source_name,item.engine].filter(Boolean).join(' ');
  const copy=document.createElement("div");const title=document.createElement("strong");title.textContent=item.name||"Arquivo";
  const meta=document.createElement("span");
  const original=kind==="uploaded"&&item.source_name?` · arquivo original: ${item.source_name}`:"";
  const modelNames={"qwen3-tts-0.6b-base":"Qwen3-TTS 0.6B","qwen3-tts-1.7b-base":"Qwen3-TTS 1.7B","pocket-tts":"Pocket TTS 2","chatterbox-v3-pt-br":"Chatterbox PT-BR"};
  const generatedMeta=kind==="generated"?` · ${modelNames[item.engine]||item.engine} · ${Number(item.duration).toLocaleString("pt-BR")} s`:"";
  meta.textContent=`${new Date(item.created_at).toLocaleString("pt-BR")}${original}${generatedMeta}`;
  copy.append(title,meta);const actions=document.createElement("div");
  if(kind==="uploaded"){
    const speaker=document.createElement("span");speaker.textContent=item.speaker_name?`Falante: ${item.speaker_name}`:"Falante não informado";copy.append(speaker);
    const edit=document.createElement("button");edit.type="button";edit.textContent="Editar perfil";edit.onclick=()=>editVoiceMetadata(item);actions.append(edit);
    const use=document.createElement('button');use.type='button';use.textContent='Usar voz';use.onclick=()=>{refreshVoiceSelect(`profile:${item.id}`);openVoiceStudio();$('#voice').dispatchEvent(new Event('change'));};actions.append(use);
  }
  if(kind==="generated"){
    const rename=document.createElement('button');rename.type='button';rename.textContent='Renomear';
    rename.onclick=async()=>{const title=await window.StudioDialog.name('Renomear locução',item.name);if(title===null)return;rename.disabled=true;try{const response=await fetch(`/api/files/generated/${item.id}`,{method:'PATCH',headers:{'Content-Type':'application/json'},body:JSON.stringify({title,version:item.label_version||0})});if(!response.ok)throw Error(await errorMessage(response));await loadFiles();notify('Locução renomeada.');}catch(error){notify(error.message,'error');}finally{rename.disabled=false;}};actions.append(rename);
    if(item.fidelity_available){const button=document.createElement("button");button.type="button";button.textContent="Conferir fala";button.onclick=()=>showFidelity(item.id);actions.append(button);}
    if(item.can_compare){
      const compBtn=document.createElement("button");compBtn.type="button";compBtn.style.color="var(--teal)";compBtn.style.background="#edf3ff";compBtn.style.borderColor="#d4e0f4";compBtn.textContent="Comparar";compBtn.onclick=()=>showComparison(item.id);actions.append(compBtn);
    }
    [["WAV",item.audio_download_url||item.audio_url,"wav"],["SRT",item.subtitle_url,"srt"],...(item.execution_url?[["Execução",item.execution_url,"json"]]:[])].forEach(([label,url,extension])=>{const link=document.createElement("a");link.href=url;link.download=`sister-studio-voz-${item.id}.${extension}`;link.textContent=label;link.onclick=event=>{event.preventDefault();downloadFile(url,link.download)};actions.append(link)});
  } else if(kind==="uploaded"&&item.reference_audio_url){
    const refLink=document.createElement("a");refLink.href=item.reference_audio_url;refLink.textContent="Ouvir WAV";refLink.onclick=event=>{event.preventDefault();openVoiceStudio();$("#audioPlayer").src=item.reference_audio_url;$("#resultMeta").textContent=`${item.name} · Amostra WAV original`;$("#resultPanel").hidden=false;$("#compareBtn").hidden=true;$("#resultPanel").scrollIntoView({behavior:"smooth",block:"center"});$("#audioPlayer").play().catch(()=>{});};actions.append(refLink);
  }
  const remove=document.createElement("button");remove.type="button";remove.className='danger';remove.textContent="Excluir";remove.onclick=()=>deleteFile(kind,item.id);actions.append(remove);
  row.append(copy);
  const audioUrl=kind==='generated'?item.audio_url:item.reference_audio_url;
  if(audioUrl){const player=document.createElement('audio');player.controls=true;player.preload='none';player.src=audioUrl;player.setAttribute('aria-label',`Ouvir ${item.name||'áudio'}`);row.append(player);}
  row.append(actions);return row;
}

let editingVoiceId=null;
function editVoiceMetadata(item){
  editingVoiceId=item.id;$("#editVoiceName").value=item.name||"";$("#editVoiceSpeaker").value=item.speaker_name||"";$("#editVoiceNotes").value=item.notes||"";
  $("#voiceMetadataDialog").showModal();
}
$("#cancelVoiceMetadata").onclick=()=>$("#voiceMetadataDialog").close();
$("#voiceMetadataForm").addEventListener("submit",async event=>{
  event.preventDefault();const button=$("#saveVoiceMetadata");button.disabled=true;
  try{
    const response=await fetch(`/api/voices/${editingVoiceId}/metadata`,{method:"PATCH",headers:{"Content-Type":"application/json"},body:JSON.stringify({name:$("#editVoiceName").value,speaker_name:$("#editVoiceSpeaker").value,notes:$("#editVoiceNotes").value})});
    if(!response.ok)throw new Error(await errorMessage(response));
    const selected=voice.value;const voicesResponse=await fetch("/api/voices");if(!voicesResponse.ok)throw new Error(await errorMessage(voicesResponse));
    customVoices=(await voicesResponse.json()).custom||[];refreshVoiceSelect(selected);await loadFiles();$("#voiceMetadataDialog").close();notify("Perfil atualizado.");
  }catch(error){notify(error.message,"error");}finally{button.disabled=false;}
});

async function loadFiles(){
  const generated=$("#generatedFiles"),uploaded=$("#uploadedFiles");
  try{
    const response=await fetch("/api/files");if(!response.ok)throw new Error(await errorMessage(response));
    const files=await response.json();
    document.dispatchEvent(new CustomEvent('studio:files',{detail:files}));
    generated.replaceChildren(...(files.generated.length?files.generated.map(item=>fileRow(item,"generated")):[Object.assign(document.createElement("p"),{className:"file-empty",textContent:"Nenhuma locução gerada."})]));
    uploaded.replaceChildren(...(files.uploaded.length?files.uploaded.map(item=>fileRow(item,"uploaded")):[Object.assign(document.createElement("p"),{className:"file-empty",textContent:"Nenhum perfil carregado."})]));
  }catch(error){generated.textContent=uploaded.textContent="Não foi possível carregar os arquivos.";}
}

let currentComparisonId=null;
let currentQualityReport=null;
async function showComparison(generationId,neural=false){
  openVoiceStudio();
  currentComparisonId=generationId;
  setLoading(true,"Comparando a locução",neural?"Calculando similaridade e transcrevendo localmente. O primeiro uso pode baixar os modelos de avaliação.":"Medindo duração, volume, saturação e silêncio...");
  try{
    const res=await fetch(`/api/generations/${generationId}/comparison${neural?"?neural=true&transcribe=true":""}`);
    if(!res.ok)throw new Error(await errorMessage(res));
    const comp=await res.json();
    if(!comp.available){notify(comp.message,"error");return;}
    const quality=comp.quality;currentQualityReport=comp;
    $("#refPlayer").src=comp.reference_audio_url;$("#candPlayer").src=comp.cloned_audio_url;
    $("#refVoiceTitle").textContent=`${comp.voice_name} · Amostra original`;
    $("#candVoiceTitle").textContent=`Locução gerada · ${comp.engine}`;
    const description=audio=>`${audio.duration_seconds.toFixed(2)} s · RMS ${audio.rms_dbfs.toFixed(1)} dBFS · ${audio.silence_percent.toFixed(1)}% de silêncio`;
    $("#refMetaText").textContent=description(quality.reference);
    $("#candMetaText").textContent=description(quality.candidate);
    const speaker=quality.speaker;
    $("#similarityValue").textContent=speaker.available?speaker.cosine_similarity.toFixed(3):"Não calculada";
    $("#similarityMeterFill").style.width=speaker.available?`${100*Math.max(0,speaker.cosine_similarity)}%`:"0%";
    $("#similarityBadge").textContent=speaker.available?"Exploratória · sem calibração PT-BR":"Use a avaliação neural abaixo";
    $("#similarityBadge").className="verdict-badge warn";
    $("#pitchValue").textContent=`${quality.candidate.clipping_percent.toFixed(3)}% saturado`;
    $("#pitchDiffText").textContent=`Pico ${quality.candidate.peak_dbfs.toFixed(1)} dBFS · RMS ${quality.candidate.rms_dbfs.toFixed(1)} dBFS`;
    const pronunciation=quality.pronunciation;
    $("#pauseValue").textContent=pronunciation.available?`${(100*pronunciation.wer).toFixed(1)}% WER`:"Não calculado";
    $("#pauseDiffText").textContent=pronunciation.available?`CER ${(100*pronunciation.cer).toFixed(1)}% · ${pronunciation.substitutions} substituições, ${pronunciation.deletions} omissões, ${pronunciation.insertions} inserções`:"Requer transcrição local do áudio gerado";
    $("#evaluationTranscript").textContent=pronunciation.available?pronunciation.recognized_text||"(sem fala reconhecida)":"Transcrição ainda não calculada.";
    $("#comparisonSection").hidden=false;$("#comparisonSection").scrollIntoView({behavior:"smooth",block:"start"});
    notify("Relatório de comparação atualizado.");
  }catch(err){notify(err.message,"error");}finally{setLoading(false);}
}


text.addEventListener("input",updateTextStats);
document.querySelectorAll("[data-pause]").forEach(button=>button.addEventListener("click",()=>insertPause(Number(button.dataset.pause))));
$("#clearText").addEventListener("click",()=>{text.value="";updateTextStats();text.focus()});
language.addEventListener("change",()=>{if(engine.value!=="pocket-tts")language.value="portuguese";refreshVoiceSelect()});
voice.addEventListener("change",()=>{sessionStorage.setItem("sisterVoiceProfile",voice.value);updateVoiceActions()});
engine.addEventListener("change",()=>{sessionStorage.setItem("sisterVoiceEngine",engine.value);if(engine.value!=="pocket-tts")language.value="portuguese";refreshVoiceSelect();updateEngineState()});
$("#suppressVoice").addEventListener("click",()=>{
  if(voice.value.startsWith("profile:"))deleteFile("uploaded",voice.value.slice("profile:".length));
});
$("#generate").addEventListener("click",generateAudio);
$("#cancelGeneration").addEventListener("click",interruptVoiceJob);
$("#downloadAudio").addEventListener("click",event=>{event.preventDefault();const url=event.currentTarget.dataset.url;if(url)downloadFile(url,"sister-studio-voz.wav")});
$("#downloadSrt").addEventListener("click",event=>{event.preventDefault();const url=event.currentTarget.dataset.url;if(url)downloadFile(url,"sister-studio-legenda.srt")});
$("#downloadQualityReport")?.addEventListener("click",()=>{
  if(!currentQualityReport)return;
  const url=URL.createObjectURL(new Blob([JSON.stringify(currentQualityReport,null,2)],{type:"application/json"}));
  const anchor=document.createElement("a");anchor.href=url;anchor.download="comparacao-de-voz.json";
  document.body.append(anchor);anchor.click();anchor.remove();setTimeout(()=>URL.revokeObjectURL(url),1000);
});
$("#evaluateNeural")?.addEventListener("click",()=>{if(currentComparisonId)showComparison(currentComparisonId,true);});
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
const studioHost=location.hostname;$("#podcastLink").href=`http://${studioHost}:18013/podcast.html`;$("#compositionHome").href=`http://${studioHost}:18013/`;$("#compositionLink").href=`http://${studioHost}:18013/composition.html`;$("#videoLink").href=`http://${studioHost}:18014/`;if($("#animationLink"))$("#animationLink").href=`http://${studioHost}:18014/animation`;

let currentTranscribedSrt = "";
let currentTranscribeFileName = "transcricao";
document.addEventListener("transcript-imported",event=>{
  currentTranscribedSrt=event.detail.srt;
  currentTranscribeFileName=event.detail.name.replace(/\.[^/.]+$/,"");
  displayedTranscriptionJob=null;
  $("#reanalyzeTranscriptBtn").hidden=true;
});

$("#transcribeFileInput")?.addEventListener("change", (e) => {
  const file = e.target.files[0];
  $("#transcribeFileLabel").textContent = file ? file.name : "Selecionar áudio ou vídeo";
  $("#startTranscribeBtn").disabled = !!transcriptionJobId || !file;
  if (file) {
    currentTranscribeFileName = file.name.replace(/\.[^/.]+$/, "");
  }
});

let transcriptionJobId = null;
let transcriptionPoll = null;
let transcriptionFile = null;
let transcriptionSelection = null;
let transcriptionMissing = 0;
let transcriptionKeepCurrentResult = false;
let displayedTranscriptionJob = null;
function displayTranscription(data, file, speakerRequest) {
    displayedTranscriptionJob = data.saved_job_id || null;
    $("#reanalyzeTranscriptBtn").hidden = !displayedTranscriptionJob || data.timestamp_granularity !== "word";
    if (!data.speaker_analysis && data.srt && window.SpeakerTranscript) {
      const recovered = window.SpeakerTranscript.parseSrt(data.srt);
      data = {...data,speaker_analysis:recovered.speaker_analysis};
    }
    const metaBox = $("#transcribeStatusMeta");
    const resultArea = $("#transcribeResultArea");
    const fullTextArea = $("#transcribedFullText");
    if (fullTextArea) {
      fullTextArea.value = data.text || "";
    }
    currentTranscribedSrt = data.srt || "";
    window.SpeakerTranscript?.clear();
    $("#transcriptTextEditor").open = !data.speaker_analysis;
    if (data.speaker_analysis) window.SpeakerTranscript.render(data, file, speakerRequest?.profiles || data.speaker_analysis.compared_profiles || [],
      srt => { currentTranscribedSrt = srt; });

    if (metaBox) {
      const audioSec = data.audio_seconds ? `${data.audio_seconds}s de áudio` : "";
      const transSec = data.transcription_seconds ? `processado em ${data.transcription_seconds}s` : "";
      const rtf = data.realtime_factor ? `(fator RTF: ${data.realtime_factor}x)` : "";
      metaBox.textContent = data.speaker_analysis?.reference_identification ? `Comparação por referências concluída · texto e revisões preservados · ${audioSec}` : data.transcription_reused ? `Separação automática de falantes concluída · texto reaproveitado · ${audioSec}` : `Transcrição concluída: ${[audioSec, transSec, rtf].filter(Boolean).join(" · ")}`;
      metaBox.hidden = false;
    }

    if (resultArea) resultArea.hidden = false;
}
let transcriptionHistoryRequest = 0;
async function refreshTranscriptions() {
  const request = ++transcriptionHistoryRequest;
  const message = $("#transcriptionHistoryStatus");
  try {
    const response = await fetch("/api/transcription-jobs", {cache:"no-store"});
    if (!response.ok) throw new Error(await errorMessage(response));
    const jobs = await response.json();
    if (request !== transcriptionHistoryRequest) return;
    document.dispatchEvent(new CustomEvent('studio:transcriptions',{detail:jobs}));
    const list = $("#transcriptionHistory");
    list.replaceChildren();
    message.textContent = jobs.length ? "" : "Nenhuma transcrição salva.";
    const labels = {running:"Em execução",cancelling:"Cancelando",completed:"Concluída",cancelled:"Cancelada",failed:"Falhou"};
    for (const job of jobs) {
      const row = document.createElement("div"), title = document.createElement("span");
      row.className='transcription-record';row.dataset.recordTitle=job.title||job.id;row.dataset.recordTime=job.started_at*1000;
      title.textContent = `${job.title||'Transcrição'} · ${new Date(job.started_at*1000).toLocaleString("pt-BR")} · ${labels[job.status] || job.status} `;
      row.append(title);
      const rename=document.createElement('button');rename.type='button';rename.className='outline-button';rename.textContent='Renomear';
      rename.onclick=async()=>{const title=await window.StudioDialog.name('Renomear transcrição',job.title||'Transcrição');if(title===null)return;try{const response=await fetch(`/api/transcription-jobs/${job.id}/title`,{method:'PATCH',headers:{'Content-Type':'application/json'},body:JSON.stringify({title,version:job.label_version||0})});if(!response.ok)throw Error(await errorMessage(response));await refreshTranscriptions();}catch(error){message.textContent=error.message;}};row.append(rename);
      const active = ["running","cancelling"].includes(job.status);
      if (job.status === "completed" || active) {
        const open = document.createElement("button");
        open.type = "button"; open.className = "outline-button";
        open.textContent = active ? "Acompanhar" : "Abrir resultado";
        open.addEventListener("click", async () => {
          open.disabled = true;
          try {
            window.location.hash='transcription';renderVoiceView();
            if (active) {
              clearTimeout(transcriptionPoll);
              transcriptionJobId = job.id;
              sessionStorage.setItem("sisterTranscriptionJob",job.id);
              await monitorTranscription(job.id);
            } else {
              const response = await fetch(`/api/transcription-jobs/${job.id}`,{cache:"no-store"});
              if (!response.ok) throw new Error(await errorMessage(response));
              const saved = await response.json();
              if (!saved?.result) throw new Error("Resultado não disponível. Atualize a lista.");
              currentTranscribeFileName = job.title || `transcricao-${job.id.slice(0,8)}`;
              displayTranscription({...saved.result,...(saved.audio_available ? {saved_job_id:job.id} : {})},null,null);
              $("#transcribeResultArea").scrollIntoView({block:"start"});
            }
          } catch (error) { message.textContent = `Não foi possível abrir: ${error.message}`; }
          finally { open.disabled = false; }
        });
        row.append(open);
      }
      if (!active) {
        const remove = document.createElement("button");
        remove.type = "button"; remove.className = "outline-button"; remove.textContent = "Excluir";
        remove.addEventListener("click",async () => {
          if (!confirm("Excluir permanentemente esta transcrição salva? Exporte o resultado antes se quiser manter uma cópia.")) return;
          remove.disabled = true;
          try {
            const response = await fetch(`/api/transcription-jobs/${job.id}`,{method:"DELETE"});
            if (!response.ok) throw new Error(await errorMessage(response));
            await refreshTranscriptions();
          } catch (error) { message.textContent = `Não foi possível excluir: ${error.message}`; remove.disabled = false; }
        });
        row.append(remove);
      }
      list.append(row);
    }
  } catch (error) { if (request === transcriptionHistoryRequest) message.textContent = `Lista indisponível: ${error.message}`; }
}
$("#refreshTranscriptions")?.addEventListener("click",refreshTranscriptions);
document.addEventListener("transcript-identify",async event=>{
  if(transcriptionJobId){notify("Aguarde a análise atual terminar.","error");return;}
  const source=event.detail.job_id,id=crypto.randomUUID(),form=new FormData();form.append("job_id",id);
  transcriptionJobId=id;transcriptionFile=null;transcriptionSelection=null;transcriptionKeepCurrentResult=true;
  sessionStorage.setItem("sisterTranscriptionJob",id);monitorTranscription(id);
  notify("Comparação local iniciada. Revisão e referências foram salvas; novo resultado aparecerá na lista de transcrições.");
  try{const response=await fetch(`/api/transcription-jobs/${source}/identify`,{method:"POST",body:form});if(!response.ok)throw new Error(await errorMessage(response));}
  catch(error){notify(`Identificação por referências: ${error.message}`,"error");}
});
$("#reanalyzeTranscriptBtn")?.addEventListener("click",async () => {
  if (!displayedTranscriptionJob || transcriptionJobId) { notify("Aguarde o trabalho atual terminar.","error"); return; }
  const count = $("#expectedTranscriptSpeakers").value.trim();
  if (count && (!Number.isInteger(Number(count)) || Number(count)<1 || Number(count)>8)) { notify("Informe de 1 a 8 pessoas esperadas ou deixe vazio.","error"); return; }
  const source = displayedTranscriptionJob, id = crypto.randomUUID(),form=new FormData();
  form.append("job_id",id);form.append("expected_speakers",count || "0");
  transcriptionJobId=id;transcriptionFile=null;transcriptionSelection=null;
  transcriptionKeepCurrentResult=true;
  sessionStorage.setItem("sisterTranscriptionJob",id);monitorTranscription(id);
  notify("Nova separação iniciada. Resultado anterior e suas revisões nesta página foram preservados; exporte o JSON para guardar os nomes antes de abrir o novo resultado.");
  try {
    const response=await fetch(`/api/transcription-jobs/${source}/reanalyze`,{method:"POST",body:form});
    if(!response.ok)throw new Error(await errorMessage(response));
  } catch(error) { notify(`Separação por turnos: ${error.message}`,"error"); }
});
$("#redoTranscriptBtn")?.addEventListener("click",() => {
  if (transcriptionJobId) { notify("Há uma transcrição em andamento. Acompanhe ou cancele antes de refazer.","error"); return; }
  $("#separateTranscriptSpeakers").checked = true;
  $("#transcribeFileInput").scrollIntoView({block:"center"});
  notify("Selecione o áudio ou vídeo original e clique em Transcrever arquivo. A separação de falantes está ativada.");
  $("#transcribeFileInput").click();
});
refreshTranscriptions();
async function monitorTranscription(id) {
  if (id !== transcriptionJobId) return;
  const panel = $("#transcriptionProgressPanel");
  panel.hidden = false;
  $("#startTranscribeBtn").disabled = true;
  try {
    const response = await fetch(`/api/transcription-jobs/${id}`, {cache:"no-store"});
    if (!response.ok) throw new Error(await errorMessage(response));
    const job = await response.json();
    if (!job) {
      if (++transcriptionMissing > 30) throw new Error("Execução não localizada. Verifique a conexão.");
    } else if (!["running", "cancelling"].includes(job.status)) {
      refreshTranscriptions();
      transcriptionJobId = null;
      sessionStorage.removeItem("sisterTranscriptionJob");
      $("#startTranscribeBtn").disabled = !$("#transcribeFileInput").files[0];
      $("#cancelTranscription").disabled = true;
      if (job.status === "completed" && job.result) {
        if (transcriptionKeepCurrentResult) {
          transcriptionKeepCurrentResult=false;
          $("#transcriptionProgressLabel").textContent="Análise de falantes concluída. Abra o novo resultado na lista de transcrições salvas; sua revisão anterior continua nesta página.";
          $("#transcriptionProgress").value=100;
          return;
        }
        try {
          displayTranscription({...job.result,...(job.audio_available ? {saved_job_id:id} : {})}, transcriptionFile, transcriptionSelection);
        } catch (error) {
          $("#transcriptionProgressLabel").textContent = `Transcrição concluída e salva. Falha ao exibir: ${error.message}. Use Abrir resultado na lista de transcrições salvas.`;
          return;
        }
        $("#transcriptionProgressLabel").textContent = "Transcrição concluída.";
        $("#transcriptionProgress").value = 100;
      } else {
        $("#transcriptionProgressLabel").textContent = job.status === "cancelled" ? "Transcrição cancelada." : "Não foi possível concluir a transcrição.";
        $("#transcriptionProgress").removeAttribute("value");
      }
      return;
    } else {
      transcriptionMissing = 0;
      const p = job.progress;
      const cancelling = job.status === "cancelling";
      $("#cancelTranscription").disabled = cancelling;
      const label = cancelling ? "Cancelamento solicitado. Aguardando o motor interromper…" :
        p?.phase === "identifying" ? `Comparando referências: ${p.completed}/${p.total} amostras (${p.percent}%)` :
        p?.phase === "diarizing" ? `Separando turnos de fala: ${p.completed}/${p.total} blocos (${p.percent}%)` :
        p?.phase === "speakers" ? `Analisando vozes: ${p.completed}/${p.total} trechos (${p.percent}%)` :
        p?.phase === "transcribing" ? `Reconhecendo texto · ${p.completed || 0} blocos processados` :
        p?.phase === "finalizing" ? "Finalizando a transcrição…" : "Preparando áudio e modelo…";
      $("#transcriptionProgressLabel").textContent = label;
      if (p?.percent != null && !cancelling) $("#transcriptionProgress").value = p.percent;
      else $("#transcriptionProgress").removeAttribute("value");
      const elapsed = Math.max(0, Math.floor(Date.now()/1000-job.started_at));
      $("#transcriptionElapsed").textContent = `Tempo decorrido: ${Math.floor(elapsed/60)} min ${elapsed%60} s. O acompanhamento pode ser recuperado ao atualizar a página.`;
    }
  } catch (error) {
    $("#transcriptionProgressLabel").textContent = `Aguardando conexão: ${error.message}`;
  }
  transcriptionPoll = setTimeout(() => monitorTranscription(id), 1500);
}
$("#cancelTranscription")?.addEventListener("click", async () => {
  if (!transcriptionJobId) return;
  $("#cancelTranscription").disabled = true;
  try {
    const response = await fetch(`/api/transcription-jobs/${transcriptionJobId}/cancel`, {method:"POST"});
    if (!response.ok) throw new Error(await errorMessage(response));
    clearTimeout(transcriptionPoll);
    monitorTranscription(transcriptionJobId);
  } catch (error) { notify(error.message, "error"); $("#cancelTranscription").disabled = false; }
});
async function restoreTranscription() {
  try {
    const remembered = sessionStorage.getItem("sisterTranscriptionJob");
    const response = await fetch("/api/transcription-jobs/active", {cache:"no-store"});
    if (!response.ok) return;
    const job = await response.json();
    const id = job && (["running", "cancelling"].includes(job.status) || job.id === remembered) ? job.id : null;
    if (id) { transcriptionJobId = id; monitorTranscription(id); }
  } catch {}
}
$("#startTranscribeBtn")?.addEventListener("click", async () => {
  if (transcriptionJobId) return;
  const file = $("#transcribeFileInput")?.files[0];
  if (!file) return;
  const speakerRequest = window.SpeakerTranscript?.selection();
  if (speakerRequest?.error) { notify(speakerRequest.error, "error"); return; }
  const form = new FormData();
  form.append("audio_file", file);
  form.append("language", $("#transcribeLangSelect")?.value || "portuguese");
  if (speakerRequest) {
    form.append("profile_ids", JSON.stringify(speakerRequest.ids));
    form.append("speaker_names", JSON.stringify(speakerRequest.names || {}));
    form.append("diarize", String(speakerRequest.diarize || false));
    form.append("expected_speakers", String(speakerRequest.expected_speakers || 0));
  }
  const id = crypto.randomUUID();
  form.append("job_id", id);
  transcriptionJobId = id;
  transcriptionKeepCurrentResult = false;
  transcriptionFile = file;
  transcriptionSelection = speakerRequest;
  sessionStorage.setItem("sisterTranscriptionJob", id);
  $("#transcribeStatusMeta").hidden = true;
  $("#transcribeResultArea").hidden = true;
  currentTranscribedSrt = "";
  window.SpeakerTranscript?.clear();
  monitorTranscription(id);
  try {
    const response = await fetch(speakerRequest ? "/api/transcribe-speakers" : "/api/transcribe", {method:"POST", body:form});
    if (!response.ok) throw new Error(await errorMessage(response));
    // Polling is the single source of completion, including after reconnecting.
  } catch (error) {
    notify(`Transcrição: ${error.message}. Consulte o acompanhamento.`, "error");
    const response = await fetch(`/api/transcription-jobs/${id}`).catch(()=>null);
    if (response?.ok && !(await response.json())) {
      clearTimeout(transcriptionPoll); transcriptionJobId = null;
      sessionStorage.removeItem("sisterTranscriptionJob");
      $("#transcriptionProgressLabel").textContent = error.message;
      $("#cancelTranscription").disabled = true;
      $("#startTranscribeBtn").disabled = false;
    }
  }
});
restoreTranscription();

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

$("#qwenReferenceText").addEventListener("input",()=>{$("#qwenReferenceConfirmed").checked=false;});
$("#reloadQwenReference").onclick=()=>{qwenReferenceProfile="";refreshQwenReference();};
updateTextStats();updateTemperatureLabel();loadSystem();loadFiles();restoreVoiceJob();
setInterval(()=>{if(!currentVoiceJob)restoreVoiceJob();},5000);
const micReady=window.isSecureContext&&Boolean(navigator.mediaDevices?.getUserMedia);$("#microphoneReadiness").classList.toggle("ready",micReady);$("#microphoneReadiness span").textContent=micReady?"Conexão segura: o navegador pode solicitar o microfone.":"Microfone bloqueado: acesse o estúdio por HTTPS.";
