/* Local presentation and review. Original recognition evidence is never rewritten. */
(() => {
  const get = id => document.getElementById(id), player = get("transcriptSpeakerPlayer"), pageSize = 12;
  let report = null, profiles = [], catalog = [], url = null, stopAt = null, seek = null, pendingListen = null;
  let updateSrt = () => {}, page = 0, groups = [], visible = new Map(), epoch = 0;
  let contextReviewSignature = null;
  let saveInFlight = false, editVersion = 0, referencePage = 0, referenceExcerpts = [];
  const speakerNames = new Map();
  const suggestion = s => s.reference_identity ? identityActive() ? s.reference_identity : {status:"unidentified"} : s.speaker;
  const speakerId = s => s.reference_identity ? identityActive() && s.reference_identity.status === "suggested" ? `reference:${s.reference_identity.label}` : null : s.speaker.speaker_id || s.speaker.profile_id;
  const segments = () => report?.speaker_analysis.segments || [];
  const reviewed = s => s.human_review.status !== "pending";
  const identityActive = () => report?.speaker_analysis.reference_identification?.stale !== true;
  const identityConflict = s => identityActive() && s.reference_identity?.status === "suggested" && s.human_review.group_id && normalize(s.human_review.label || "") !== normalize(s.reference_identity.label);
  const needsReview = s => Boolean(identityConflict(s)) || (!reviewed(s) && (s.reference_identity ? !identityActive() || s.reference_identity.status !== "suggested" : s.diarization?.review_recommended === true));
  const timed = s => Number.isFinite(s.start_seconds) && Number.isFinite(s.end_seconds) && s.start_seconds >= 0 && s.end_seconds > s.start_seconds;
  const normalize = text => text.normalize("NFD").replace(/[\u0300-\u036f]/g,"").toLocaleLowerCase();
  function format(seconds, precise = false) {
    const ms = Math.round(seconds*1000);
    const clock = `${String(Math.floor(ms/3600000)).padStart(2,"0")}:${String(Math.floor(ms/60000)%60).padStart(2,"0")}:${String(Math.floor(ms/1000)%60).padStart(2,"0")}`;
    return precise ? `${clock},${String(ms%1000).padStart(3,"0")}` : clock;
  }
  function label(s) {
    if (reviewed(s)) return s.human_review.label || "Voz não identificada";
    if(suggestion(s).status === "suggested")return `Possível: ${suggestion(s).label}`;
    if(s.context_suggestion)return `Possível: ${s.context_suggestion.label} (continuidade; conferir)`;
    if(s.diarization?.cluster_id && report.speaker_analysis.group_reviews?.[s.diarization.cluster_id]?.label && s.diarization.review_recommended)return `Possível: ${report.speaker_analysis.group_reviews[s.diarization.cluster_id].label} (conferir)`;
    return s.imported_label || (s.diarization?.cluster_id ? `${s.diarization.label} (não identificada)` : "Voz não identificada");
  }
  function node(tag,text,className) {
    const element = document.createElement(tag);
    if (text !== undefined) element.textContent = text;
    if (className) element.className = className;
    return element;
  }
  function download(content,extension,type) {
    const objectUrl = URL.createObjectURL(new Blob([content],{type})), link = node("a");
    link.href = objectUrl; link.download = `transcricao-revisada.${extension}`; link.click();
    setTimeout(() => URL.revokeObjectURL(objectUrl),1000);
  }
  function reviewedText(s) {
    return s.human_review.parts ? s.human_review.parts.map(p => `${p.label}: ${p.text.trim()}`).join(" ") : s.text.trim();
  }
  function refreshSrt() {
    const signature=JSON.stringify(segments().map(s=>s.human_review));
    if(contextReviewSignature!==null && contextReviewSignature!==signature) {
      segments().forEach(s=>{delete s.context_suggestion;});delete report.speaker_analysis.contextual_attribution;
    }
    contextReviewSignature=signature;
    editVersion++;
    get("transcriptReviewSaveStatus").textContent = report.saved_job_id ? "Alterações nesta página. Use Salvar nomes e revisão antes de sair." : "Resultado sem vínculo salvo. Exporte JSON para guardar revisão.";
    report.srt = segments().filter(timed).map((s,i) => `${i+1}\n${format(s.start_seconds,true)} --> ${format(s.end_seconds,true)}\n${s.human_review.parts ? reviewedText(s) : `${label(s).replace(/[\r\n]/g," ")}: ${s.text.trim()}`}\n`).join("\n");
    updateSrt(report.srt);
  }
  function cancelSeek() { if (seek) player.removeEventListener("loadedmetadata",seek); seek = null; }
  function attach(file) {
    player.pause(); cancelSeek(); stopAt = null;
    if (url?.startsWith("blob:")) URL.revokeObjectURL(url);
    url = file?.savedUrl || (file ? URL.createObjectURL(file) : null);
    if (url) player.src = url; else player.removeAttribute("src");
    player.hidden = !file; player.load(); get("transcriptFollowAudio").disabled = !file;
    get("transcriptAudioHint").textContent = file ? `Áudio: ${file.name}` : "Selecione o áudio original para ouvir os trechos.";
  }
  function clear() {
    epoch++; contextReviewSignature=null;pendingListen = null; attach(null); report = null; profiles = []; visible.clear(); groups = []; page = 0; referencePage = 0; referenceExcerpts = [];
    get("transcriptSpeakersResult").hidden = true; get("transcriptSpeakerSegments").replaceChildren();
  }
  function listen(s) {
    if (!timed(s)) { notify("Este trecho não tem tempos válidos para escuta.","error"); return; }
    if (!url) {
      pendingListen = s;
      get("transcriptAudioHint").textContent = "Selecione o áudio original. Depois da seleção, a fala escolhida será reproduzida.";
      notify("Selecione o áudio original para ouvir esta fala. O arquivo fica somente no navegador.");
      get("attachTranscriptAudio").click();
      return;
    }
    pendingListen = null;
    document.querySelectorAll("audio").forEach(other => { if (other !== player) other.pause(); });
    cancelSeek(); stopAt = s.end_seconds;
    const start = () => { cancelSeek(); player.currentTime = s.start_seconds; player.play().catch(() => notify("Use o controle de áudio para iniciar a reprodução.","error")); };
    if (player.readyState >= 1) start(); else { seek = start; player.addEventListener("loadedmetadata",start); }
  }
  function reason(s) {
    if (s.comparison?.reason) return s.comparison.reason;
    const policy = report.speaker_analysis.policy || {};
    if (!timed(s)) return "missing_time";
    if (s.end_seconds-s.start_seconds < 1.5) return "too_short";
    if (Number.isFinite(s.speaker.cosine_similarity) && Number.isFinite(policy.minimum_cosine)) {
      if (s.speaker.cosine_similarity < policy.minimum_cosine) return "low_similarity";
      if (Number.isFinite(s.speaker.margin) && Number.isFinite(policy.minimum_margin) && s.speaker.margin < policy.minimum_margin) return "ambiguous";
    }
    return "not_recorded";
  }
  const reasons = {low_similarity:"abaixo do limiar de similaridade",ambiguous:"sem diferença suficiente entre as referências",
    too_short:"fala curta para comparar",missing_time:"tempo indisponível",reference_unavailable:"referência indisponível",
    features_unavailable:"características vocais indisponíveis",invalid_features:"características vocais inválidas",not_recorded:"motivo não registrado",not_requested:"comparação com vozes cadastradas não solicitada"};
  const turnReasons = {low_activity_confidence:"ativação vocal ou diferença entre canais insuficiente",consistent:"fala mais próxima do próprio grupo",low_turn_consistency:"sem preferência acústica pelo próprio grupo",speaker_change_or_overlap:"troca de falante ou sobreposição",outside_speech_turn:"palavra fora de turno vocal confiável",missing_time:"tempo indisponível",short_turn:"turno curto para nomeação em lote"};
  function summary() {
    const all = segments(), suggestions = all.filter(s => suggestion(s).status === "suggested"), voices = new Map();
    suggestions.forEach(s => { const id = speakerId(s); if (!voices.has(id)) voices.set(id,{label:suggestion(s).label,count:0}); voices.get(id).count++; });
    const clusters = report.speaker_analysis.diarization?.clusters || [];
    get("transcriptSpeakersStatus").textContent = report.source === "imported_srt" ? "SRT aberto: identificação automática não verificável neste arquivo."
      : clusters.length && !suggestions.length ? `${clusters.length} ${clusters.length === 1 ? "grupo de voz estimado" : "grupos de voz estimados"} · os nomes precisam de conferência.`
      : !all.length ? "Nenhum trecho disponível para revisão."
      : !report.speaker_analysis.available ? "A comparação vocal ficou indisponível."
      : !suggestions.length ? "Nenhuma voz recebeu sugestão automática."
      : `${voices.size} ${voices.size === 1 ? "voz com sugestão automática" : "vozes com sugestão automática"} · confira por escuta.`;
    if (!report.speaker_analysis.diarization && !suggestions.length && report.source !== "imported_srt") {
      get("transcriptSpeakersStatus").textContent = "Nenhuma voz identificada. Sem separação de falantes neste resultado; a quantidade de pessoas não foi determinada.";
    }
    if (report.speaker_analysis.diarization?.expected_speakers) {
      get("transcriptSpeakersStatus").textContent = `${clusters.length} grupos estimados com quantidade informada de ${report.speaker_analysis.diarization.expected_speakers} pessoas. Confira por escuta; a quantidade não foi detectada automaticamente.`;
    }
    const authors = new Map();
    all.filter(reviewed).forEach(s => {
      const labels = s.human_review.parts ? s.human_review.parts.map(p => p.label) : [s.human_review.label];
      labels.filter(Boolean).forEach(name => { const clean = name.trim().replace(/\s+/g," "); if (clean) authors.set(normalize(clean),clean); });
    });
    const byTurns = report.speaker_analysis.diarization?.speaker_turn_boundaries === true;
    if (byTurns) get("transcriptSpeakersStatus").textContent = `${clusters.length} grupos acústicos; ${authors.size} autores distintos indicados por você${report.speaker_analysis.diarization.expected_speakers ? ` de ${report.speaker_analysis.diarization.expected_speakers} participantes informados` : ""}. Grupos podem repetir a mesma pessoa ou misturar pessoas; as amostras não comprovam que todos os participantes foram separados. ${all.filter(needsReview).length} trechos pendentes de conferência.`;
    const neural=report.speaker_analysis.diarization?.consistency_measure === "speaker_activity_posterior";
    if(neural)get("transcriptSpeakersStatus").textContent=`${clusters.length} vozes separadas automaticamente pelo modelo · ${authors.size} nomes informados por você. Ouça exemplos e nomeie cada voz. ${all.filter(needsReview).length} trechos pendentes de conferência.${report.speaker_analysis.diarization.count_matches_expected === false ? " A quantidade detectada difere da quantidade informada; confira possíveis vozes ausentes ou repetidas." : ""}`;
    const referenceResult=report.speaker_analysis.reference_identification;
    if(referenceResult && !referenceResult.stale)get("transcriptSpeakersStatus").textContent=`${referenceResult.people.length} participantes com referências informadas · ${referenceResult.suggested_segments} sugestões por semelhança vocal · ${all.filter(needsReview).length} trechos pendentes ou em conflito. Confira amostras antes de confirmar os nomes.`;
    if(report.speaker_analysis.contextual_attribution?.suggested_segments)get("transcriptSpeakersStatus").textContent+=` ${report.speaker_analysis.contextual_attribution.suggested_segments} sugestões por continuidade, ainda pendentes.`;
    const stats = [[all.length,"trechos"],[byTurns ? clusters.length : suggestions.length,byTurns ? neural ? "vozes separadas (estimativa)" : "grupos acústicos (não pessoas)" : "com sugestão automática"],[byTurns ? all.filter(needsReview).length : all.length-suggestions.length,byTurns ? "exceções pendentes" : "sem identificação automática"],[all.filter(reviewed).length,"revisados por você"]];
    get("transcriptSpeakerStats").replaceChildren(...stats.map(([count,title]) => { const tile = node("div"); tile.append(node("strong",String(count)),node("span",title)); return tile; }));
    const compared = report.speaker_analysis.compared_profiles || report.selected_profiles || profiles;
    get("transcriptComparedProfiles").textContent = compared.length ? `Referências comparadas: ${compared.map(p => `${p.speaker_name ? `${p.speaker_name} (${p.label})` : p.label}${p.available === false ? " (indisponível)" : ""}`).join(" · ")}` : "Nenhuma referência cadastrada informada. Você pode escrever o nome do autor em cada trecho, sem clonar uma voz.";
    if(byTurns)get("transcriptComparedProfiles").textContent="Separação automática não exige referências cadastradas. Ouça exemplos de cada voz e informe os nomes. Referências manuais são opcionais para dúvidas.";
    get("transcriptSpeakerVoices").replaceChildren(...[...voices].map(([id,voice]) => {
      const button = node("button",`${voice.label} · ${voice.count} trechos`,"transcript-voice-pill"); button.type = "button";
      button.onclick = () => { get("transcriptVoiceFilter").value = id; get("transcriptStatusFilter").value = "all"; page = 0; draw(); }; return button;
    }));
    const counts = new Map(); all.filter(s => s.speaker.status !== "suggested").forEach(s => { const title = reasons[reason(s)] || "motivo não registrado"; counts.set(title,(counts.get(title)||0)+1); });
    get("transcriptSpeakerDiagnostics").textContent = report.source === "imported_srt"
      ? "O SRT guarda texto, tempos e rótulos, mas não guarda escores, modelos ou referências. Um nome no SRT não comprova reconhecimento. Importe o JSON para consultar a evidência original."
      : `${[...counts].map(([title,count]) => `${count}: ${title}`).join(". ") || "Todos os trechos receberam sugestão."} Similaridade não é probabilidade de identidade. Os limiares são experimentais. Corrigir o falante preserva a comparação original.`;
    const pairs = report.speaker_analysis.reference_comparisons || [];
    if (pairs.length) get("transcriptSpeakerDiagnostics").textContent += ` Comparação entre referências: ${pairs.map(p => `${p.first_label} ↔ ${p.second_label}: ${p.cosine_similarity.toFixed(3)}`).join("; ")}. Vetores próximos podem dificultar a distinção; confira se cada amostra contém apenas o falante pretendido.`;
    if (clusters.length) get("transcriptSpeakerDiagnostics").textContent += " Os grupos Voz 1, Voz 2… são estimativas por semelhança vocal, não identidades confirmadas nem separação de fala simultânea. Um falante pode ser dividido ou misturado com outro.";
    if (byTurns) {
      const counts = new Map();all.filter(needsReview).forEach(s => { const title=turnReasons[s.diarization.review_reason] || "evidência insuficiente";counts.set(title,(counts.get(title)||0)+1); });
      get("transcriptSpeakerDiagnostics").textContent = `Exceções pendentes: ${[...counts].map(([title,count])=>`${count}: ${title}`).join("; ") || "nenhuma"}. ${report.speaker_analysis.diarization.consistency_measure === "speaker_activity_posterior" ? "Escore mede ativação do canal vocal pelo modelo neural" : "A consistência mede preferência acústica pelo grupo"} e não é probabilidade de identidade. Sobreposição não é separada em faixas. Nomeação em lote preserva exceções e correções individuais.`;
    }
    renderReferences(); renderGroups();
  }
  function invalidateIdentity() {
    if(report.speaker_analysis.reference_identification)report.speaker_analysis.reference_identification.stale=true;
  }
  function referenceRange() {
    const seconds = text => { const parts=text.trim().split(":"); if (parts.length>3 || parts.some(p=>!/^\d+(?:\.\d+)?$/.test(p))) return NaN; return parts.reduce((sum,p)=>sum*60+Number(p),0); };
    const start=seconds(get("transcriptReferenceStart").value),end=seconds(get("transcriptReferenceEnd").value);
    if (!Number.isFinite(start)||!Number.isFinite(end)||start<0||end-start<2||end-start>30||(Number.isFinite(report?.audio_seconds)&&end>report.audio_seconds)) throw new Error("Escolha intervalo de 2 a 30 segundos dentro do áudio.");
    return {start_seconds:start,end_seconds:end};
  }
  function chooseReference(s) {
    get("transcriptReferencePanel").open=true;
    if(!timed(s) || s.end_seconds-s.start_seconds<2 || s.end_seconds-s.start_seconds>30) {
      notify("Esta fala é curta ou longa demais. Escolha uma amostra da lista ou ajuste o intervalo após ouvir.","error");return;
    }
    get("transcriptReferenceStart").value=String(s.start_seconds);
    get("transcriptReferenceEnd").value=String(s.end_seconds);
    get("transcriptReferenceConfirmed").checked=false;
    if(!get("transcriptReferenceName").value.trim() && reviewed(s) && !s.human_review.parts && !s.human_review.group_id)get("transcriptReferenceName").value=s.human_review.label || "";
    get("transcriptReferenceSelection").textContent=`Amostra escolhida: ${format(s.start_seconds)}–${format(s.end_seconds)} · ${s.text.trim()}`;
    get("transcriptReferenceName").scrollIntoView({block:"center"});listen(s);
  }
  function prepareReferenceExcerpts() {
    referenceExcerpts=[];
    // Listening contexts only: grouping text does not assert a speaker boundary or identity.
    segments().filter(timed).slice().sort((a,b)=>a.start_seconds-b.start_seconds).forEach(s=>{
      const previous=referenceExcerpts.at(-1);
      if(previous && s.start_seconds-previous.end_seconds<=1.5 && Math.max(previous.end_seconds,s.end_seconds)-previous.start_seconds<=12) {
        previous.end_seconds=Math.max(previous.end_seconds,s.end_seconds);previous.text+=(/\s$/.test(previous.text)||/^\s/.test(s.text) ? "" : " ")+s.text;
      } else referenceExcerpts.push({start_seconds:s.start_seconds,end_seconds:s.end_seconds,text:s.text,human_review:{status:"pending",label:null}});
    });
    referenceExcerpts=referenceExcerpts.filter(s=>s.end_seconds-s.start_seconds>=2&&s.end_seconds-s.start_seconds<=30);
    const duration=report.audio_seconds || referenceExcerpts.at(-1)?.end_seconds || 0;
    get("transcriptReferencePeriod").replaceChildren(new Option("Toda a reunião","all"),...Array.from({length:Math.ceil(duration/300)},(_,i)=>new Option(`${i*5}–${Math.min((i+1)*5,Math.ceil(duration/60))} min`,String(i*300))));
    get("transcriptReferencePeriod").value="all";
  }
  function renderReferenceCandidates() {
    const text=normalize(get("transcriptReferenceSearch").value.trim().replace(/\s+/g," "));
    const refs=report.speaker_analysis.confirmed_references || [],period=get("transcriptReferencePeriod").value;
    const choices=referenceExcerpts.filter(s=>(!text||normalize(s.text.replace(/\s+/g," ")).includes(text))
      && (period==="all" || (s.end_seconds>Number(period)&&s.start_seconds<Number(period)+300))
      && !refs.some(r=>Math.min(r.end_seconds,s.end_seconds)>Math.max(r.start_seconds,s.start_seconds)))
      .sort((a,b)=>a.start_seconds-b.start_seconds);
    const pages=Math.max(1,Math.ceil(choices.length/6));referencePage=Math.min(referencePage,pages-1);
    get("transcriptReferenceCandidates").replaceChildren(...choices.slice(referencePage*6,referencePage*6+6).map(s=>{
      const row=node("div",undefined,"transcript-reference-candidate"),play=node("button",`Ouvir e escolher ${format(s.start_seconds)}`,"chip-button");play.type="button";play.onclick=()=>chooseReference(s);
      row.append(play,node("span",s.text.trim()));return row;
    }));
    if(!choices.length)get("transcriptReferenceCandidates").append(node("p","Nenhuma fala disponível com esse texto e duração. Altere a busca ou ajuste um intervalo no reprodutor."));
    get("transcriptReferencePage").textContent=`${choices.length} falas disponíveis · página ${referencePage+1} de ${pages}`;
    get("transcriptReferencePrev").disabled=referencePage===0;get("transcriptReferenceNext").disabled=referencePage>=pages-1;
  }
  function renderReferences() {
    renderReferenceCandidates();
    const refs=report.speaker_analysis.confirmed_references || [];
    get("transcriptReferenceList").replaceChildren(...refs.map((ref,index)=>{
      const row=node("div",undefined,"transcript-reference-item"),play=node("button",`${ref.label} · ${format(ref.start_seconds)}–${format(ref.end_seconds)}`,"chip-button");play.type="button";play.onclick=()=>listen(ref);
      const remove=node("button","Remover amostra","chip-button");remove.type="button";remove.onclick=()=>{refs.splice(index,1);invalidateIdentity();refreshSrt();summary();draw();};row.append(play,remove);return row;
    }));
    const expected=report.speaker_analysis.diarization?.expected_speakers || 0;
    const identification=report.speaker_analysis.reference_identification;
    const counts=new Map();refs.forEach(r=>counts.set(r.label,(counts.get(r.label)||0)+1));
    let text=counts.size ? [...counts].map(([name,count])=>`${name}: ${count} amostra(s)${count<2 ? " — falta outra amostra" : ""}`).join(" · ") : "Nenhuma referência confirmada. Nomes de grupos não são referências de voz.";
    if(expected && counts.size<expected)text+=` Faltam referências de ${expected-counts.size} participante(s) para os ${expected} informados.`;
    if(identification?.stale)text+=" Referências alteradas: recalcule identificação antes de usar sugestões anteriores.";
    else if(identification) {
      const problems={need_two_samples:"precisa de duas amostras separadas",inconsistent_samples:"amostras incompatíveis; confira a pessoa",confusable_people:"referências confundíveis com outra pessoa",ready:"referências utilizáveis"};
      text+=` Resultado salvo: ${identification.suggested_segments} sugestões; ${identification.pending_segments} trechos sem atribuição. `+identification.people.map(p=>`${p.label}: ${problems[p.reason] || p.reason}`).join(" · ");
    }
    const matches=get("transcriptIdentityGroups");matches.replaceChildren();
    if(identification && !identification.stale)identification.people.forEach(person=>{
      const eligible=segments().filter(s=>s.reference_identity?.status==="suggested"&&s.reference_identity.label===person.label);
      const card=node("div",undefined,"transcript-group-card");card.append(node("strong",`${person.label} · ${eligible.length} sugestões`));
      const samples=eligible.filter(timed).filter((s,i,list)=>!i || s.start_seconds-list[i-1].start_seconds>10).slice(0,3);
      samples.forEach(s=>{const play=node("button",`Ouvir ${format(s.start_seconds)}`,"chip-button");play.type="button";play.onclick=()=>listen(s);card.append(play);});
      const apply=node("button","Confirmar sugestões desta pessoa","chip-button");apply.type="button";apply.disabled=!eligible.length;
      apply.onclick=()=>{let count=0;eligible.forEach(s=>{if(reviewed(s)&&!s.human_review.group_id)return;s.human_review={status:"corrected",profile_id:null,label:person.label,reviewed_at:new Date().toISOString()};count++;});refreshSrt();summary();draw();notify(`${count} sugestões confirmadas. Correções individuais preservadas. Salve revisão antes de sair.`);};
      card.append(apply,node("small","Confira amostras antes de confirmar. Nomeações antigas de grupos podem ser substituídas; correções individuais ficam preservadas."));matches.append(card);
    });
    get("transcriptReferenceMatches").textContent=text;
    get("saveTranscriptReview").disabled=!report.saved_job_id || saveInFlight;
    get("identifyTranscriptReferences").disabled=!report.saved_job_id || counts.size<Math.max(2,report.speaker_analysis.diarization?.expected_speakers || 0) || [...counts.values()].some(n=>n<2);
  }
  async function saveReview() {
    if(!report?.saved_job_id) throw new Error("Abra uma transcrição salva com áudio para guardar referências no servidor.");
    if(saveInFlight) throw new Error("Aguarde o salvamento atual.");
    const current=report,version=editVersion;
    const body={version:current.review_version || 0,segments:segments().map(s=>s.human_review),group_reviews:current.speaker_analysis.group_reviews || {},references:current.speaker_analysis.confirmed_references || []};
    saveInFlight=true;renderReferences();
    try {
      const response=await fetch(`/api/transcription-jobs/${current.saved_job_id}/review`,{method:"PUT",headers:{"Content-Type":"application/json"},body:JSON.stringify(body)});
      const data=await response.json();if(!response.ok)throw new Error(data.detail || "Não foi possível salvar revisão.");
      if(current!==report)return false;
      current.review_version=data.version;
      get("transcriptReviewSaveStatus").textContent=version===editVersion ? "Revisão e referências salvas. Você pode reabrir esta transcrição pela lista." : "Versão anterior salva; há alterações novas. Salve novamente.";
      return version===editVersion;
    } finally {saveInFlight=false;if(report)renderReferences();}
  }
  function renderGroups() {
    const clusters = report.speaker_analysis.diarization?.clusters || [];
    get("transcriptAnonymousGroups").replaceChildren(...clusters.map(cluster => {
      const card = node("div",undefined,"transcript-group-card"), members = segments().filter(s => s.diarization?.cluster_id === cluster.cluster_id);
      const byTurns = report.speaker_analysis.diarization?.speaker_turn_boundaries === true;
      const consistent = members.filter(s => s.diarization?.review_recommended !== true);
      const representative = (cluster.sample_segment_indices || []).map(i => segments()[i]).filter(s => s && s.diarization?.cluster_id === cluster.cluster_id && timed(s));
      const named = report.speaker_analysis.group_reviews?.[cluster.cluster_id]?.label;
      const title = node("button",`${cluster.label}${named ? ` · ${named}` : ""} · ${members.length} falas`,"transcript-voice-pill"); title.type = "button";
      title.onclick = () => { get("transcriptGroupFilter").value = cluster.cluster_id; page = 0; draw(); };
      const firstTimed = representative[0] || consistent.find(timed) || members.find(timed);
      const play = node("button",byTurns ? "Ouvir amostra do grupo" : "Ouvir primeira fala","chip-button"); play.type = "button"; play.disabled = !firstTimed;
      play.onclick = () => { if (firstTimed) listen(firstTimed); };
      const input = node("input"); input.type = "text"; input.maxLength = 160; input.placeholder = "De quem é esta voz?"; input.value = named || ""; input.setAttribute("aria-label",`Nome de ${cluster.label}`);
      const apply = node("button",byTurns ? "Aplicar nome às falas consistentes" : "Aplicar nome às falas do grupo","chip-button"); apply.type = "button"; apply.disabled = byTurns && !consistent.length;
      apply.onclick = () => {
        const name = input.value.trim().normalize("NFC").replace(/\s+/g," ");
        if (!name || [...name].length > 160) { notify("Informe um nome de até 160 caracteres.","error"); return; }
        let updated = 0;
        consistent.forEach(s => {
          if (reviewed(s) && s.human_review.group_id !== cluster.cluster_id) return;
          s.human_review = {status:"corrected",profile_id:null,label:name,group_id:cluster.cluster_id,reviewed_at:new Date().toISOString()}; updated++;
        });
        if (!updated) { notify("As falas deste grupo já têm revisões individuais, que foram preservadas."); return; }
        report.speaker_analysis.group_reviews ||= {};
        report.speaker_analysis.group_reviews[cluster.cluster_id] = {label:name,reviewed_at:new Date().toISOString()};
        refreshSrt(); summary(); draw(); notify(`Nome aplicado a ${updated} falas; revisões individuais preservadas.${byTurns ? ` ${members.length-consistent.length} exceções não receberam nome em lote.` : ""}`);
      };
      const sampleList = node("details",undefined,"transcript-group-samples");
      const sampleTitle = byTurns ? "Conferir amostras deste grupo acústico" : "Ouvir outros trechos desta voz";
      sampleList.append(node("summary",sampleTitle));
      const playable = representative.length ? representative : (byTurns && consistent.some(timed) ? consistent.filter(timed) : members.filter(timed));
      let samplePage = 0;
      const showSamples = () => {
        sampleList.replaceChildren(node("summary",sampleTitle));
        playable.slice(samplePage*5,samplePage*5+5).forEach(s => {
          const row = node("div",undefined,"transcript-group-sample"), listenButton = node("button",`Ouvir ${format(s.start_seconds)}`,"chip-button");
          listenButton.type = "button"; listenButton.onclick = () => listen(s);
          const correct = node("button","Corrigir autores","chip-button"); correct.type = "button";
          correct.onclick = () => {
            if (!row.querySelector(".transcript-review-row")) row.append(reviewRow({segment:s,index:segments().indexOf(s)}));
          };
          row.append(listenButton,node("span",reviewedText(s)),correct); sampleList.append(row);
        });
        if (playable.length > 5) {
          const next = node("button","Próximos trechos","chip-button"); next.type = "button";
          next.onclick = () => { samplePage = (samplePage+1)%Math.ceil(playable.length/5); showSamples(); }; sampleList.append(next);
        }
      };
      sampleList.addEventListener("toggle",() => { if (sampleList.open && sampleList.children.length === 1) showSamples(); });
      card.append(title,play,input,apply,node("small",byTurns ? `${consistent.length} falas consistentes · ${members.length-consistent.length} exceções neste grupo. Confira as amostras antes de aplicar o nome. Falas ambíguas e correções individuais serão preservadas.` : url ? "Ouça um ou mais trechos e depois aplique o nome do autor. Correções individuais serão preservadas." : "Áudio não vinculado a este resultado. Selecione o arquivo original uma vez no reprodutor abaixo; depois ouça os trechos aqui."),sampleList); return card;
    }));
  }
  function filterEntries() {
    const search = normalize(get("transcriptSearch").value.trim()), status = get("transcriptStatusFilter").value, voice = get("transcriptVoiceFilter").value, group = get("transcriptGroupFilter").value;
    return segments().map((segment,index) => ({segment,index})).filter(({segment:s}) =>
      (!search || normalize(s.text).includes(search)) && (voice === "all" || speakerId(s) === voice)
      && (group === "all" || s.diarization?.cluster_id === group)
      && (status !== "suggested" || suggestion(s).status === "suggested") && (status !== "unidentified" || suggestion(s).status !== "suggested")
      && (status !== "pending" || !reviewed(s)) && (status !== "reviewed" || reviewed(s))
      && (status !== "needs_review" || needsReview(s)));
  }
  function groupEntries(entries) {
    const result = [];
    entries.forEach(entry => {
      const previous = result.at(-1), last = previous?.at(-1), first = previous?.[0];
      const key = s => JSON.stringify([label(s),s.speaker.status,s.human_review.status]);
      const anchors = previous?.filter(({segment}) => timed(segment)) || [], firstTimed = anchors[0]?.segment, lastTimed = anchors.at(-1)?.segment;
      const continuous = !timed(entry.segment) || !lastTimed || (entry.segment.start_seconds >= lastTimed.end_seconds
        && entry.segment.start_seconds-lastTimed.end_seconds <= 1.5 && entry.segment.end_seconds-firstTimed.start_seconds <= 30);
      if (get("transcriptViewMode").value === "reading" && last && last.index+1 === entry.index && key(last.segment) === key(entry.segment)
          && previous.length < 20 && previous.reduce((sum,item) => sum+item.segment.text.length,0)+entry.segment.text.length < 700 && continuous
          && !(firstTimed && lastTimed && lastTimed.end_seconds-firstTimed.start_seconds >= 12 && /[.!?][”"']?\s*$/.test(last.segment.text))) previous.push(entry);
      else result.push([entry]);
    }); return result;
  }
  function reviewRow({segment:s,index}) {
    const row = node("div",undefined,"transcript-review-row"), play = node("button",timed(s) ? format(s.start_seconds) : "Sem tempo","chip-button");
    play.type = "button"; play.disabled = !timed(s); play.onclick = () => listen(s);
    const review = node("select"); review.setAttribute("aria-label",`Falante do trecho ${index+1}`);
    review.append(new Option("Pendente de conferência","pending"),new Option("Voz não identificada / mistura","unknown"));
    const choices = new Map([...profiles,...catalog].map(p => [p.profile_id,p]));
    if (s.human_review.profile_id && !choices.has(s.human_review.profile_id)) choices.set(s.human_review.profile_id,{profile_id:s.human_review.profile_id,label:s.human_review.label});
    choices.forEach(p => review.append(new Option(p.label,p.profile_id))); review.value = !reviewed(s) ? "pending" : s.human_review.profile_id || "unknown";
    review.onchange = () => {
      const selected = choices.get(review.value);
      s.human_review = review.value === "pending" ? {status:"pending",profile_id:null,label:null}
        : {status:selected ? (selected.profile_id === s.speaker.profile_id ? "confirmed" : "corrected") : "unidentified",profile_id:selected?.profile_id || null,
           label:selected?.label || "Voz não identificada",reviewed_at:new Date().toISOString()};
      refreshSrt(); summary();
      const phrase = visible.get(index); if (phrase) { phrase.dataset.reviewed = String(reviewed(s)); phrase.title = label(s); }
      const card = row.closest("article"); if (card) card.querySelector(".transcript-block-voice").textContent = "Revisão alterada · atualize a lista para reagrupar";
    };
    const details = node("details",undefined,"transcript-score-details"); details.append(node("summary","Comparação automática"));
    let explanation = `Resultado original: ${s.speaker.status === "suggested" ? `possível ${s.speaker.label}` : `voz não identificada (${reasons[reason(s)] || "motivo não registrado"})`}.`;
    const candidates = s.comparison?.candidates || [];
    if (candidates.length) explanation += ` Referências: ${candidates.map(c => `${c.label}: ${c.cosine_similarity.toFixed(3)}`).join("; ")}.`;
    else if (Number.isFinite(s.speaker.cosine_similarity)) explanation += ` Maior similaridade: ${s.speaker.cosine_similarity.toFixed(3)}.`;
    else explanation += " Escore não disponível.";
    if (Number.isFinite(s.speaker.margin)) explanation += ` Diferença entre referências: ${s.speaker.margin.toFixed(3)}.`;
    if(s.context_suggestion)details.append(node("p","Sugestão pelo contexto: mesma pessoa nos dois lados de uma lacuna curta, sem concorrente detectado. Não é identificação acústica deste trecho e continua pendente de conferência."));
    if(identityConflict(s)) details.append(node("p",`Conflito: grupo foi nomeado ${s.human_review.label}, mas referências sugerem ${s.reference_identity.label}. Confira por escuta.`));
    if(s.reference_identity) details.append(node("p",`Comparação com amostras confirmadas: ${s.reference_identity.status === "suggested" ? `possível ${s.reference_identity.label}` : "sem atribuição"}. Motivo: ${{insufficient_audio:"áudio curto, sem tempo ou sobreposto",need_competing_people:"adicione referências de pelo menos duas pessoas",missing_participant_references:"faltam referências de participantes informados",invalid_references:"confira as referências",low_similarity:"sem semelhança suficiente",ambiguous:"diferença insuficiente entre pessoas",matched_reference:"semelhança e margem atingidas"}[s.reference_identity.reason] || "evidência insuficiente"}. Similaridade não comprova identidade.`));
    details.append(node("p",`${explanation} Similaridade não é probabilidade de identidade.`));
    if (s.imported_label) details.append(node("p",`Rótulo do SRT: ${s.imported_label}. Origem não verificada.`));
    if (s.diarization?.review_reason) details.append(node("p",`Turno de fala: ${turnReasons[s.diarization.review_reason] || s.diarization.review_reason}. Consistência: ${Number.isFinite(s.diarization.confidence) ? s.diarization.confidence.toFixed(3) : "indisponível"}. ${s.diarization.review_recommended ? "Revisar como exceção; nome não será aplicado em lote." : "Elegível para nomeação do grupo após conferir amostras."}`));
    const author = node("input"); author.type = "text"; author.maxLength = 160;
    author.placeholder = "Nome do autor deste trecho"; author.value = reviewed(s) ? s.human_review.label || "" : "";
    author.setAttribute("aria-label",`Nome do autor do trecho ${index+1}`);
    author.className = "transcript-author-name";
    const applyAuthor = node("button","Aplicar autor ao trecho","chip-button transcript-apply-author"); applyAuthor.type = "button";
    applyAuthor.onclick = () => {
      const name = author.value.trim().normalize("NFC").replace(/\s+/g," ");
      if (!name || [...name].length > 160) { notify("Informe um nome de até 160 caracteres.","error"); return; }
      s.human_review = {status:"corrected",profile_id:null,label:name,reviewed_at:new Date().toISOString()};
      refreshSrt(); summary(); draw();
      notify("Autor atribuído. Salve revisão ou exporte JSON para guardar.");
    };
    const split = node("details",undefined,"transcript-split-author");
    split.append(node("summary","Duas pessoas falam neste trecho"),node("p","Informe as últimas palavras da primeira pessoa e os dois nomes. O áudio e o intervalo original serão mantidos; a mudança de voz não receberá um tempo inventado."));
    const ending = node("input"), firstName = node("input"), secondName = node("input");
    [[ending,"Últimas palavras da primeira pessoa (ex.: Embrapa?)"],[firstName,"Nome da primeira pessoa"],[secondName,"Nome da segunda pessoa"]].forEach(([input,title]) => {
      input.type = "text"; input.placeholder = title; input.setAttribute("aria-label",title); input.maxLength = input === ending ? 1000 : 160; split.append(input);
    });
    const applySplit = node("button","Aplicar divisão de autoria","chip-button"); applySplit.type = "button";
    applySplit.onclick = () => {
      const marker = ending.value.trim(), a = firstName.value.trim(), b = secondName.value.trim(), found = marker ? s.text.indexOf(marker) : -1;
      const boundary = found+marker.length;
      if (!marker || found < 0 || s.text.indexOf(marker,found+1) !== -1 || !s.text.slice(boundary).trim() || !a || !b || a.length > 160 || b.length > 160) {
        notify("Informe palavras que aparecem uma única vez antes da troca de voz e os nomes das duas pessoas.","error"); return;
      }
      s.human_review = {status:"corrected",profile_id:null,label:`${a} / ${b}`,reviewed_at:new Date().toISOString(),
        parts:[{label:a,text:s.text.slice(0,boundary)},{label:b,text:s.text.slice(boundary)}]};
      refreshSrt(); summary(); draw(); notify("Autoria dividida. Salve revisão ou exporte JSON para guardar.");
    };
    split.append(applySplit);
    const reference=node("button","Preparar referência deste trecho","chip-button");reference.type="button";reference.disabled=!timed(s);
    reference.onclick=()=>chooseReference(s);
    row.append(play,node("span",reviewedText(s)),review,details,author,applyAuthor,split,reference); return row;
  }
  function highlight() { visible.forEach((element,index) => { const s = segments()[index]; element.classList.toggle("active",Boolean(url) && timed(s) && player.currentTime >= s.start_seconds && player.currentTime < s.end_seconds); }); }
  function draw() {
    if (!report) return;
    const entries = filterEntries(); groups = groupEntries(entries); visible.clear();
    const pages = Math.max(1,Math.ceil(groups.length/pageSize)); page = Math.max(0,Math.min(page,pages-1));
    get("transcriptReviewResults").textContent = `${entries.length} de ${segments().length} trechos · ${groups.length} blocos. As exportações incluem todos os trechos.`;
    get("transcriptPageLabel").textContent = `Página ${page+1} de ${pages}`; get("transcriptPrevPage").disabled = page === 0; get("transcriptNextPage").disabled = page === pages-1;
    const list = get("transcriptSpeakerSegments"); list.replaceChildren();
    groups.slice(page*pageSize,(page+1)*pageSize).forEach(group => {
      const first = group[0].segment,last = group.at(-1).segment, card = node("article",undefined,"transcript-reading-block"), header = node("header");
      const anchors = group.filter(({segment}) => timed(segment)), missing = group.length-anchors.length;
      const interval = anchors.length ? `${format(anchors[0].segment.start_seconds)} – ${format(anchors.at(-1).segment.end_seconds)}${missing ? ` · ${missing} sem tempo` : ""}` : "Tempo indisponível";
      header.append(node("span",label(first),`transcript-block-voice ${first.speaker.status === "suggested" ? "suggested" : "unknown"}`),
        node("span",interval,"transcript-block-time"));
      const paragraph = node("p",undefined,"transcript-reading-text");
      group.forEach(({segment:s,index}) => {
        const phrase = node("button",reviewedText(s),"transcript-phrase"); phrase.type = "button"; phrase.disabled = !timed(s);
        phrase.title = timed(s) ? `Ouvir ${format(s.start_seconds)} · ${label(s)}` : "Tempo indisponível";
        phrase.setAttribute("aria-label",`${phrase.title}: ${s.text.trim()}`); phrase.onclick = () => listen(s); phrase.dataset.reviewed = String(reviewed(s));
        paragraph.append(phrase,document.createTextNode(" ")); visible.set(index,phrase);
      });
      const details = node("details",undefined,"transcript-block-review"); details.append(node("summary",`Conferir ${group.length === 1 ? "trecho" : `${group.length} trechos deste bloco`}`));
      details.addEventListener("toggle",() => { if (details.open && details.children.length === 1) group.forEach(entry => details.append(reviewRow(entry))); });
      const edit = node("button","Indicar / corrigir autor","chip-button"); edit.type = "button";
      edit.onclick = () => { details.open = true; if (details.children.length === 1) group.forEach(entry => details.append(reviewRow(entry))); details.scrollIntoView({block:"nearest"}); };
      header.append(edit);
      card.append(header,paragraph,details); list.append(card);
    });
    if (!entries.length) list.append(node("p","Nenhum trecho corresponde aos filtros. Altere a busca ou selecione todos os trechos.","transcript-empty"));
    highlight();
  }
  function render(data,file,selected,onSrt) {
    clear(); report = data; profiles = selected || []; updateSrt = onSrt || (() => {});
    const savedId = typeof data.saved_job_id === "string" && /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/.test(data.saved_job_id) ? data.saved_job_id : null;
    attach(file || (savedId ? {name:"Áudio salvo com a transcrição",savedUrl:`/api/transcription-jobs/${savedId}/audio`} : null));
    get("transcriptReferencePanel").hidden = !data.speaker_analysis.diarization?.turns;
    get("transcriptSpeakersResult").hidden = false; get("transcriptTextEditor").open = false;
    get("transcriptReferenceSearch").value="";get("transcriptReferenceSelection").textContent="Escolha uma fala para começar.";get("transcriptReferenceStart").value="";get("transcriptReferenceEnd").value="";get("transcriptReferenceName").value="";get("transcriptReferenceConfirmed").checked=false;
    get("transcriptSearch").value = ""; get("transcriptStatusFilter").value = "all"; get("transcriptViewMode").value = "reading";
    const voices = new Map(); segments().forEach(s => { if (suggestion(s).status === "suggested") voices.set(speakerId(s),suggestion(s).label); });
    get("transcriptVoiceFilter").replaceChildren(new Option("Todas as vozes","all"),...[...voices].map(([id,name]) => new Option(name,id)));
    get("transcriptVoiceFilter").value = "all"; get("transcriptVoiceFilter").disabled = !voices.size;
    const clusters = report.speaker_analysis.diarization?.clusters || [];
    get("transcriptGroupFilter").replaceChildren(new Option("Todos os grupos","all"),...clusters.map(c => new Option(c.label,c.cluster_id)));
    get("transcriptGroupFilter").value = "all"; get("transcriptGroupFilter").disabled = !clusters.length;
    prepareReferenceExcerpts();summary(); draw(); refreshSrt();
    if(data.review_version) get("transcriptReviewSaveStatus").textContent="Revisão salva recuperada. Novas alterações precisam ser salvas.";
  }
  function parseSrt(content) {
    const time = value => { const [h,m,s,ms] = value.split(/[:,.]/).map(Number); return h*3600+m*60+s+ms/1000; };
    const entries = content.replace(/^\uFEFF/,"").trim().split(/\r?\n\s*\r?\n/).map(block => {
      const lines = block.split(/\r?\n/), index = lines.findIndex(line => line.includes("-->"));
      const match = lines[index]?.match(/^(\d{2,}:\d{2}:\d{2}[,.]\d{3})\s*-->\s*(\d{2,}:\d{2}:\d{2}[,.]\d{3})\s*$/);
      if (!match) throw new Error("SRT inválido: confira os intervalos.");
      let text = lines.slice(index+1).join(" ").trim(), importedLabel = null;
      const prefixed = text.match(/^(Voz não identificada|Voz \d+ \(não identificada\)|Possível: [^:]{1,160}):\s+([\s\S]+)$/);
      if (prefixed) { importedLabel = prefixed[1]; text = prefixed[2]; }
      const start = time(match[1]), end = time(match[2]), valid = Number.isFinite(start) && Number.isFinite(end) && start >= 0 && end > start;
      return {text,start_seconds:valid ? start : null,end_seconds:valid ? end : null,imported_label:importedLabel,
        speaker:{status:"unidentified",profile_id:null,label:"Voz não identificada",cosine_similarity:null,margin:null},human_review:{status:"pending",profile_id:null,label:null}};
    }).filter(s => s.text.trim());
    return {source:"imported_srt",text:entries.map(s => s.text).join(" "),speaker_analysis:{schema:"sister.voice-speakers/1.0",available:false,segments:entries}};
  }
  function validate(data) {
    const all = data?.speaker_analysis?.segments;
    if (!Array.isArray(all) || !all.length || all.length > 12000) throw new Error("A transcrição deve conter de 1 a 12.000 trechos.");
    all.forEach(s => {
      if (typeof s.text !== "string" || !s.text.trim() || s.text.length > 20000 || !(timed(s) || (s.start_seconds === null && s.end_seconds === null))
          || !["suggested","unidentified"].includes(s.speaker?.status) || typeof s.speaker.label !== "string"
          || !["pending","confirmed","corrected","unidentified"].includes(s.human_review?.status)
          || (s.imported_label != null && typeof s.imported_label !== "string")
          || (reviewed(s) && typeof s.human_review.label !== "string")) throw new Error("A transcrição contém um trecho inválido.");
      if (s.speaker.status === "suggested" && typeof s.speaker.profile_id !== "string") throw new Error("Sugestão sem perfil.");
      const parts = s.human_review.parts;
      if (parts !== undefined && (!Array.isArray(parts) || parts.length < 2 || parts.length > 12 || s.human_review.status !== "corrected"
          || parts.some(p => typeof p?.text !== "string" || !p.text.trim() || typeof p.label !== "string" || !p.label.trim() || p.label.length > 160)
          || parts.map(p => p.text).join("") !== s.text)) throw new Error("Divisão de autoria inválida.");
      if (s.diarization?.review_recommended !== undefined && typeof s.diarization.review_recommended !== "boolean") throw new Error("Indicação de revisão inválida.");
      if(s.context_suggestion && (typeof s.context_suggestion.label!=="string"||!s.context_suggestion.label.trim()||s.context_suggestion.label.length>160||s.context_suggestion.review_required!==true||s.context_suggestion.acoustic_identification!==false))throw new Error("Sugestão contextual inválida.");
      const confidence=s.diarization?.confidence;
      if (confidence !== undefined && confidence !== null && (!Number.isFinite(confidence) || confidence < -1 || confidence > 1)) throw new Error("Consistência vocal inválida.");
      const identity=s.reference_identity;
      if(identity && (!["suggested","unidentified"].includes(identity.status)||(identity.status==="suggested"&&(typeof identity.label!=="string"||!identity.label.trim()||identity.label.length>160))||typeof identity.reason!=="string"||[identity.cosine_similarity,identity.margin].some(v=>v!==null&&(!Number.isFinite(v)||v < -1||v>2))))throw new Error("Identificação por referências inválida.");
      const c = s.comparison?.candidates;
      if (c && (!Array.isArray(c) || c.length > 12 || c.some(x => typeof x.label !== "string" || !Number.isFinite(x.cosine_similarity)))) throw new Error("Comparações inválidas.");
    });
    const selected = data.selected_profiles || data.speaker_analysis.compared_profiles || [];
    if (!Array.isArray(selected) || selected.length > 12 || selected.some(p => typeof p.profile_id !== "string" || typeof p.label !== "string")) throw new Error("Perfis inválidos.");
    const pairs = data.speaker_analysis.reference_comparisons;
    if (pairs && (!Array.isArray(pairs) || pairs.length > 66 || pairs.some(p => typeof p.first_label !== "string" || typeof p.second_label !== "string" || !Number.isFinite(p.cosine_similarity)))) throw new Error("Comparações entre referências inválidas.");
    const clusters = data.speaker_analysis.diarization?.clusters;
    if (clusters && (!Array.isArray(clusters) || clusters.length > 12 || clusters.some(c => !/^voice-([1-9]|1[0-2])$/.test(c.cluster_id) || typeof c.label !== "string") || new Set(clusters.map(c => c.cluster_id)).size !== clusters.length)) throw new Error("Grupos de voz inválidos.");
    const clusterIds = new Set((clusters || []).map(c => c.cluster_id));
    if (data.speaker_analysis.diarization?.speaker_turn_boundaries === true && all.some(s => typeof s.diarization?.review_recommended !== "boolean")) throw new Error("Revisão por turnos incompleta.");
    if ((clusters || []).some(c => c.sample_segment_indices !== undefined && (!Array.isArray(c.sample_segment_indices) || c.sample_segment_indices.length > 5 || c.sample_segment_indices.some(i => !Number.isInteger(i) || i < 0 || i >= all.length || all[i].diarization?.cluster_id !== c.cluster_id)))) throw new Error("Amostras representativas inválidas.");
    if (all.some(s => s.diarization && (typeof s.diarization.label !== "string" || (s.diarization.cluster_id !== null && !clusterIds.has(s.diarization.cluster_id))))) throw new Error("Vínculo de grupo inválido.");
    const identification=data.speaker_analysis.reference_identification;
    if(identification && (!Array.isArray(identification.people)||identification.people.length>12||identification.people.some(p=>typeof p.label!=="string"||!p.label.trim()||p.label.length>160||typeof p.reason!=="string"||typeof p.usable!=="boolean"||!Number.isInteger(p.sample_count)||p.sample_count<0||p.sample_count>60)||![identification.suggested_segments,identification.pending_segments].every(n=>Number.isInteger(n)&&n>=0&&n<=all.length)))throw new Error("Resumo de referências inválido.");
    if(data.review_version!==undefined && (!Number.isInteger(data.review_version)||data.review_version<0||data.review_version>4294967295))throw new Error("Versão de revisão inválida.");
    const refs=data.speaker_analysis.confirmed_references;
    if(refs && (!Array.isArray(refs)||refs.length>60||refs.some(r=>typeof r.label!=="string"||!r.label.trim()||r.label.length>160||r.confirmed!==true||!timed(r)||r.end_seconds-r.start_seconds<2||r.end_seconds-r.start_seconds>30)))throw new Error("Referências confirmadas inválidas.");
    const groupReviews = data.speaker_analysis.group_reviews;
    if (groupReviews && (typeof groupReviews !== "object" || Object.keys(groupReviews).length > 12 || Object.entries(groupReviews).some(([id,r]) => !clusterIds.has(id) || typeof r?.label !== "string"))) throw new Error("Nomes de grupos inválidos.");
    return data;
  }
  async function importFile(file) {
    if (!file) return; const request = epoch;
    try {
      if (file.size > 8*1024*1024) throw new Error("O arquivo deve ter até 8 MB.");
      const content = await file.text(), data = validate(file.name.toLowerCase().endsWith(".srt") ? parseSrt(content) : JSON.parse(content));
      if (request !== epoch) return;
      render(data,null,data.selected_profiles || data.speaker_analysis.compared_profiles || [],updateSrt);
      get("transcribeResultArea").hidden = false; get("transcribedFullText").value = data.text || segments().map(s => s.text).join(" ");
      get("transcribeStatusMeta").hidden = true;
      document.dispatchEvent(new CustomEvent("transcript-imported",{detail:{name:file.name,srt:report.srt}}));
      get("transcriptSpeakersResult").scrollIntoView({block:"start"});
    } catch (error) { notify(`Não foi possível abrir a transcrição: ${error.message}`,"error"); }
  }
  player.addEventListener("timeupdate",() => { if (stopAt !== null && player.currentTime >= stopAt) { player.pause(); stopAt = null; } highlight(); });
  get("identifyTranscriptSpeakers").addEventListener("change",event => { get("transcriptSpeakerOptions").hidden = !event.target.checked; });
  function refreshNames() {
    const selected = [...get("transcriptSpeakerProfiles").selectedOptions];
    get("transcriptSpeakerNames").replaceChildren(...selected.map(option => {
      const row = node("label",`${option.textContent} · nome do falante (opcional)`), input = node("input");
      input.type = "text"; input.maxLength = 160; input.placeholder = "Ex.: José Pedro ou Leandro"; input.value = speakerNames.get(option.value) ?? catalog.find(p => p.profile_id === option.value)?.speaker_name ?? "";
      input.addEventListener("input",() => speakerNames.set(option.value,input.value)); row.append(input); return row;
    }));
  }
  get("transcriptSpeakerProfiles").addEventListener("change",refreshNames);
  get("attachTranscriptAudio").addEventListener("change",event => {
    const file = event.target.files[0];
    if (!file) return;
    const selected = pendingListen;
    pendingListen = null;
    attach(file); if (report) summary(); draw();
    if (selected) listen(selected);
  });
  player.addEventListener("error",() => {
    if (!url) return;
    cancelSeek(); stopAt = null;
    notify("Não foi possível abrir o áudio selecionado. Confira o arquivo e tente WAV ou MP3 se o navegador não aceitar o MP4.","error");
  });
  get("importTranscriptFile").addEventListener("change",event => { importFile(event.target.files[0]); event.target.value = ""; });
  get("transcriptReferencePeriod").addEventListener("change",()=>{referencePage=0;if(report)renderReferenceCandidates();});
  get("transcriptReferenceSearch").addEventListener("input",()=>{referencePage=0;if(report)renderReferenceCandidates();});
  get("transcriptReferencePrev").addEventListener("click",()=>{referencePage=Math.max(0,referencePage-1);renderReferenceCandidates();});
  get("transcriptReferenceNext").addEventListener("click",()=>{referencePage++;renderReferenceCandidates();});
  get("transcriptReferenceMarkEnd").addEventListener("click",()=>{get("transcriptReferenceEnd").value=player.currentTime.toFixed(2);get("transcriptReferenceConfirmed").checked=false;});
  get("transcriptReferenceNow").addEventListener("click",()=>{get("transcriptReferenceStart").value=player.currentTime.toFixed(2);get("transcriptReferenceEnd").value=Math.min(player.currentTime+6,report?.audio_seconds || player.currentTime+6).toFixed(2);get("transcriptReferenceConfirmed").checked=false;});
  ["transcriptReferenceName","transcriptReferenceStart","transcriptReferenceEnd"].forEach(id=>get(id).addEventListener("input",()=>{get("transcriptReferenceConfirmed").checked=false;}));
  get("transcriptReferenceListen").addEventListener("click",()=>{try{listen(referenceRange());}catch(error){notify(error.message,"error");}});
  get("transcriptReferenceAdd").addEventListener("click",()=>{
    try {
      if(!report)throw new Error("Abra uma transcrição primeiro.");
      const range=referenceRange(),name=get("transcriptReferenceName").value.trim().normalize("NFC").replace(/\s+/g," ");
      if(!name||[...name].length>160||!get("transcriptReferenceConfirmed").checked)throw new Error("Informe o nome e confirme a escuta de somente essa pessoa.");
      const refs=report.speaker_analysis.confirmed_references ||= [];
      const existing=refs.find(r=>normalize(r.label)===normalize(name)),label=existing?.label || name;
      if(refs.length>=60||(!existing&&new Set(refs.map(r=>r.label)).size>=12))throw new Error("Limite: 12 pessoas e 60 amostras.");
      if(refs.some(r=>Math.min(r.end_seconds,range.end_seconds)>Math.max(r.start_seconds,range.start_seconds)))throw new Error("Escolha outra fala, sem sobrepor uma amostra já cadastrada.");
      refs.push({...range,label,confirmed:true});invalidateIdentity();get("transcriptReferenceConfirmed").checked=false;refreshSrt();summary();draw();
    }catch(error){notify(error.message,"error");}
  });
  get("saveTranscriptReview").addEventListener("click",async()=>{try{await saveReview();}catch(error){notify(error.message,"error");}});
  get("identifyTranscriptReferences").addEventListener("click",async()=>{try{if(await saveReview())document.dispatchEvent(new CustomEvent("transcript-identify",{detail:{job_id:report.saved_job_id}}));}catch(error){notify(error.message,"error");}});
  get("downloadTranscriptJsonBtn").addEventListener("click",() => { if (report) download(JSON.stringify({...report,selected_profiles:profiles},null,2),"json","application/json"); });
  get("downloadTranscriptReviewBtn").addEventListener("click",() => {
    if (!report) return;
    const body = groupEntries(segments().map((segment,index) => ({segment,index}))).map(group => {
      const first = group[0].segment,last = group.at(-1).segment;
      return `${timed(first) && timed(last) ? `[${format(first.start_seconds)} – ${format(last.end_seconds)}] ` : ""}${label(first)}\n${group.map(({segment}) => reviewedText(segment)).join(" ")}`;
    }).join("\n\n"); download(body,"txt","text/plain;charset=utf-8");
  });
  ["transcriptStatusFilter","transcriptVoiceFilter","transcriptGroupFilter","transcriptViewMode"].forEach(id => get(id).addEventListener("change",() => { page = 0; draw(); }));
  get("reviewTranscriptExceptions").addEventListener("click",() => {
    get("transcriptStatusFilter").value = "needs_review"; get("transcriptGroupFilter").value = "all";get("transcriptVoiceFilter").value = "all";
    page = 0;draw();get("transcriptSpeakerSegments").scrollIntoView({block:"start"});
  });
  get("transcriptSearch").addEventListener("input",() => { page = 0; draw(); });
  get("transcriptPrevPage").addEventListener("click",() => { page--; draw(); }); get("transcriptNextPage").addEventListener("click",() => { page++; draw(); });
  get("transcriptRefreshView").addEventListener("click",draw);
  get("transcriptFollowAudio").addEventListener("click",() => {
    get("transcriptSearch").value = ""; get("transcriptStatusFilter").value = "all"; get("transcriptVoiceFilter").value = "all"; get("transcriptGroupFilter").value = "all";
    groups = groupEntries(filterEntries()); const index = groups.findIndex(group => group.some(({segment:s}) => timed(s) && player.currentTime >= s.start_seconds && player.currentTime < s.end_seconds));
    if (index >= 0) { page = Math.floor(index/pageSize); draw(); get("transcriptSpeakerSegments").querySelector(".active")?.scrollIntoView({block:"center"}); }
  });
  window.SpeakerTranscript = {clear,render,parseSrt,validate,importFile,
    profiles(items) {
      catalog = items.filter(item => item.speaker_reference_available).map(item => ({profile_id:item.value.slice(8),label:item.speaker_name ? `${item.speaker_name} · ${item.label}` : item.label,speaker_name:item.speaker_name || ""}));
      const select = get("transcriptSpeakerProfiles"), selected = new Set([...select.selectedOptions].map(option => option.value));
      select.replaceChildren(...items.map(item => {
        const option = new Option(`${item.label}${item.speaker_reference_available ? "" : " · sem amostra original"}`,item.value.slice(8));
        option.disabled = !item.speaker_reference_available; option.selected = !option.disabled && selected.has(option.value); return option;
      }));
      const missing = items.filter(item => !item.speaker_reference_available);
      get("transcriptMissingReferences").textContent = missing.length ? `${missing.length} perfis sem amostra original: ${missing.map(item => item.label).join(", ")}. Para comparar essas vozes, crie um perfil com uma amostra limpa da pessoa no Laboratório de Voz.` : "";
      refreshNames();
    },
    selection() {
      const diarize = Boolean(get("separateTranscriptSpeakers").checked);
      const rawCount = get("expectedTranscriptSpeakers").value.trim();
      const expected_speakers = rawCount ? Number(rawCount) : 0;
      if (rawCount && (!Number.isInteger(expected_speakers) || expected_speakers < 1 || expected_speakers > 8 || !diarize)) return {error:"Informe de 1 a 8 pessoas esperadas com separação de falantes ativada."};
      if (!get("identifyTranscriptSpeakers").checked) return diarize ? {ids:[],names:{},profiles:[],diarize:true,expected_speakers} : null;
      const selected = [...get("transcriptSpeakerProfiles").selectedOptions];
      if (!selected.length || selected.length > 12) return {error:"Selecione de 1 a 12 referências vocais para comparar."};
      const names = Object.fromEntries(selected.map(option => [option.value,(speakerNames.get(option.value) ?? catalog.find(p => p.profile_id === option.value)?.speaker_name ?? "").trim().normalize("NFC").replace(/\s+/g," ")]).filter(([,name]) => name));
      return {ids:selected.map(option => option.value),names,diarize,expected_speakers,profiles:selected.map(option => ({profile_id:option.value,label:names[option.value] || option.textContent}))};
    }
  };
})();
