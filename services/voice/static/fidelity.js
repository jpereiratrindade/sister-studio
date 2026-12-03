/* Review the actual WAV. ASR text and timing remain fallible evidence. */
function fidelityListen(player,url,start,end){
  if(player.fidelityStop)player.removeEventListener("timeupdate",player.fidelityStop);
  if(player.fidelitySeek)player.removeEventListener("loadedmetadata",player.fidelitySeek);
  document.querySelectorAll("audio").forEach(other=>{if(other!==player)other.pause();});
  player.pause();
  if(player.getAttribute("src")!==url)player.src=url;
  const seek=()=>{player.currentTime=start;player.play().catch(()=>notify("Use o botão de reprodução para ouvir.","error"));};
  player.fidelityStop=()=>{if(player.currentTime>=end)player.pause();};
  player.addEventListener("timeupdate",player.fidelityStop);
  player.fidelitySeek=seek;
  if(player.readyState>=1)seek();else player.addEventListener("loadedmetadata",seek,{once:true});
}

function fidelityNode(tag,text){const node=document.createElement(tag);node.textContent=text;return node;}

function updateFidelityApproval(report){
  const approved=report.human_approval?.status==="approved_by_operator";
  $("#fidelityApprovalStatus").textContent=approved?"Fala aprovada pelo operador após revisão auditiva. Não é certificação automática.":"Áudio gerado. Aprovação por escuta pendente.";
  const button=$("#approveFidelity");
  button.disabled=approved||!report.segments.length||!report.segments.every(segment=>["no_issue_heard","asr_error"].includes(segment.human_review?.status));
  button.onclick=async()=>{
    button.disabled=true;
    try{
      const response=await fetch(`/api/generations/${report.generation_id}/fidelity/approve`,{method:"POST"});
      if(!response.ok)throw new Error(await errorMessage(response));
      renderFidelity(await response.json());
    }catch(error){updateFidelityApproval(report);$("#fidelityApprovalStatus").textContent=error.message;}
  };

}

function renderFidelity(report){
  const id=report.generation_id;
  const url=`/outputs/${id}.wav`;
  updateFidelityApproval(report);
  const player=$("#fidelityPlayer");
  player.pause();
  if(player.fidelityStop)player.removeEventListener("timeupdate",player.fidelityStop);
  if(player.fidelitySeek)player.removeEventListener("loadedmetadata",player.fidelitySeek);
  player.src=url;
  const status={complete:"Comparação ASR concluída. Pronúncia exige revisão auditiva.",partial:"Análise parcial: alguns trechos ficaram indisponíveis.",unavailable:"ASR indisponível. O WAV foi preservado."};
  $("#fidelityStatus").textContent=status[report.status]||"Análise não concluída.";
  const divergent=report.segments.filter(segment=>segment.differences?.length>0).length;
  const summary=$("#fidelityStatus");
  summary.className="fidelity-summary";
  if(divergent){
    summary.className+=" needs-review";
    summary.textContent=`Atenção: o ASR encontrou divergências em ${divergent} de ${report.segments.length} trechos. Ouça e compare com o roteiro antes de aprovar.`;
  }
  $("#downloadFidelity").hidden=false;
  $("#downloadFidelity").href=`/api/generations/${id}/fidelity?download=true`;
  $("#analyzeFidelity").hidden=report.status==="complete";
  $("#analyzeFidelity").textContent="Retomar trechos indisponíveis";
  const container=$("#fidelitySegments");container.replaceChildren();
  const listen=(label,interval)=>{const button=fidelityNode("button",label);button.type="button";button.onclick=()=>fidelityListen($("#fidelityPlayer"),url,interval.start_seconds,interval.end_seconds);return button;};
  report.segments.forEach(segment=>{
    const card=fidelityNode("article","");card.className="fidelity-segment";
    card.append(fidelityNode("h3",`Trecho ${segment.segment_index+1} · ${segment.start_seconds.toFixed(2)}–${segment.end_seconds.toFixed(2)} s`));
    card.append(listen("Ouvir trecho gerado",segment));
    card.append(fidelityNode("p",`Roteiro: ${segment.expected_text}`));
    card.append(fidelityNode("p",`ASR: ${segment.recognized_text??"Não disponível"}`));
    if(segment.status==="asr_empty")card.append(fidelityNode("p","O ASR não reconheceu fala. Isso não demonstra que o WAV esteja sem palavras; confira o áudio."));
    if(segment.metrics){
      const m=segment.metrics;
      card.append(fidelityNode("p",`WER ${(m.wer*100).toFixed(1)}% · CER ${(m.cer*100).toFixed(1)}% · ${m.substitutions} substituições, ${m.deletions} omissões, ${m.insertions} inserções na comparação com ASR.`));
      if(!segment.differences.length)card.append(fidelityNode("p","Nenhuma divergência textual detectada pelo ASR. Pronúncia permanece não resolvida."));
    }else card.append(fidelityNode("p","Sem comparação disponível. Não significa ausência de erro."));
    const operations={substitution:"Possível substituição",deletion:"Possível omissão",insertion:"Possível inserção"};
    const localization={asr_word_estimate:"Tempo estimado pelo ASR",asr_neighbor_window:"Janela entre palavras vizinhas; omissão sem tempo exato",segment_only:"Localização limitada ao trecho completo"};
    const differences=fidelityNode("details","");
    differences.className="fidelity-differences";
    differences.append(fidelityNode("summary",`Ver ${segment.differences?.length||0} divergências e ouvir intervalos`));
    (segment.differences||[]).forEach(diff=>{
      const row=fidelityNode("div","");row.className="fidelity-difference";
      row.append(fidelityNode("span",`${operations[diff.operation]}: ${diff.expected||"∅"} → ${diff.recognized||"∅"} `));
      row.append(listen("Ouvir intervalo",diff.interval));
      row.append(fidelityNode("small",localization[diff.localization_basis]));differences.append(row);
    });
    if(segment.differences?.length)card.append(differences);
    const details=fidelityNode("details","");details.append(fidelityNode("summary","Ouvir palavras, inclusive as reconhecidas sem divergência"));
    const words=fidelityNode("div","");words.className="fidelity-words";
    (segment.alignment||[]).forEach(word=>{
      const button=listen(word.expected||word.recognized,word.interval);
      button.title=localization[word.localization_basis];words.append(button);
    });details.append(words);card.append(details);
    const review=segment.human_review||{status:"pending",notes:""};
    const label=fidelityNode("label","Revisão humana: ");
    const select=fidelityNode("select","");
    Object.entries({pending:"Pendente",speech_error:"Ouvi erro na fala",asr_error:"Ouvi fala correta; ASR divergiu",no_issue_heard:"Não percebi erro",uncertain:"Não consegui concluir"}).forEach(([value,text])=>select.append(new Option(text,value)));
    select.value=review.status;label.append(select);card.append(label);
    const notes=fidelityNode("textarea","");notes.maxLength=2000;notes.value=review.notes;notes.setAttribute("aria-label",`Observações do trecho ${segment.segment_index+1}`);card.append(notes);
    const saved=fidelityNode("span","");saved.setAttribute("role","status");
    const save=fidelityNode("button","Salvar revisão");save.type="button";
    save.onclick=async()=>{
      save.disabled=true;
      try{
        const response=await fetch(`/api/generations/${id}/fidelity/review`,{method:"POST",headers:{"Content-Type":"application/json"},body:JSON.stringify({segment_index:segment.segment_index,status:select.value,notes:notes.value})});
        if(!response.ok)throw new Error(await errorMessage(response));
        const updated=await response.json();
        report.human_approval=updated.human_approval;
        report.segments=updated.segments;
        updateFidelityApproval(report);
        saved.textContent="Revisão salva. Evidência ASR preservada.";
      }catch(error){saved.textContent=error.message;}finally{save.disabled=false;}
    };
    card.append(save,saved);container.append(card);
  });
}

async function showFidelity(id){
  openVoiceStudio();
  $("#fidelityPlayer").pause();
  $("#approveFidelity").disabled=true;
  $("#fidelityApprovalStatus").textContent="Aprovação por escuta pendente.";
  $("#fidelitySection").hidden=false;$("#fidelitySection").scrollIntoView({behavior:"smooth",block:"start"});
  $("#fidelityStatus").textContent="Consultando análise do WAV…";
  $("#fidelitySegments").replaceChildren();$("#downloadFidelity").hidden=true;
  const analyze=$("#analyzeFidelity");analyze.hidden=true;analyze.disabled=false;
  analyze.onclick=async()=>{
    analyze.disabled=true;$("#fidelityStatus").textContent="Analisando o WAV existente. Pode levar alguns minutos. O áudio será preservado.";
    try{
      const response=await fetch(`/api/generations/${id}/fidelity`,{method:"POST"});
      if(!response.ok)throw new Error(await errorMessage(response));
      renderFidelity(await response.json());
    }catch(error){$("#fidelityStatus").textContent=error.message;}finally{analyze.disabled=false;}
  };
  try{
    const response=await fetch(`/api/generations/${id}/fidelity`);
    if(response.status===404){$("#fidelityStatus").textContent="Este WAV ainda não foi analisado.";analyze.textContent="Analisar WAV existente";analyze.hidden=false;return;}
    if(!response.ok)throw new Error(await errorMessage(response));
    renderFidelity(await response.json());
  }catch(error){$("#fidelityStatus").textContent=error.message;}
}
if(typeof document!=="undefined")$("#closeFidelity").onclick=()=>{$("#fidelityPlayer").pause();$("#fidelitySection").hidden=true;};
