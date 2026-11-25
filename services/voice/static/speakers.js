/* Local presentation and review. Original recognition evidence is never rewritten. */
(() => {
  const get = id => document.getElementById(id), player = get("transcriptSpeakerPlayer"), pageSize = 12;
  let report = null, profiles = [], catalog = [], url = null, stopAt = null, seek = null;
  let updateSrt = () => {}, page = 0, groups = [], visible = new Map(), epoch = 0;
  const speakerNames = new Map();
  const speakerId = s => s.speaker.speaker_id || s.speaker.profile_id;
  const segments = () => report?.speaker_analysis.segments || [];
  const reviewed = s => s.human_review.status !== "pending";
  const timed = s => Number.isFinite(s.start_seconds) && Number.isFinite(s.end_seconds) && s.start_seconds >= 0 && s.end_seconds > s.start_seconds;
  const normalize = text => text.normalize("NFD").replace(/[\u0300-\u036f]/g,"").toLocaleLowerCase();
  function format(seconds, precise = false) {
    const ms = Math.round(seconds*1000);
    const clock = `${String(Math.floor(ms/3600000)).padStart(2,"0")}:${String(Math.floor(ms/60000)%60).padStart(2,"0")}:${String(Math.floor(ms/1000)%60).padStart(2,"0")}`;
    return precise ? `${clock},${String(ms%1000).padStart(3,"0")}` : clock;
  }
  function label(s) {
    if (reviewed(s)) return s.human_review.label || "Voz não identificada";
    return s.speaker.status === "suggested" ? `Possível: ${s.speaker.label}` : s.imported_label || (s.diarization?.cluster_id ? `${s.diarization.label} (não identificada)` : "Voz não identificada");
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
  function refreshSrt() {
    report.srt = segments().filter(timed).map((s,i) => `${i+1}\n${format(s.start_seconds,true)} --> ${format(s.end_seconds,true)}\n${label(s).replace(/[\r\n]/g," ")}: ${s.text.trim()}\n`).join("\n");
    updateSrt(report.srt);
  }
  function cancelSeek() { if (seek) player.removeEventListener("loadedmetadata",seek); seek = null; }
  function attach(file) {
    player.pause(); cancelSeek(); stopAt = null;
    if (url) URL.revokeObjectURL(url);
    url = file ? URL.createObjectURL(file) : null;
    if (url) player.src = url; else player.removeAttribute("src");
    player.hidden = !file; player.load(); get("transcriptFollowAudio").disabled = !file;
    get("transcriptAudioHint").textContent = file ? `Áudio: ${file.name}` : "Selecione o áudio original para ouvir os trechos.";
  }
  function clear() {
    epoch++; attach(null); report = null; profiles = []; visible.clear(); groups = []; page = 0;
    get("transcriptSpeakersResult").hidden = true; get("transcriptSpeakerSegments").replaceChildren();
  }
  function listen(s) {
    if (!url || !timed(s)) return;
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
  function summary() {
    const all = segments(), suggestions = all.filter(s => s.speaker.status === "suggested"), voices = new Map();
    suggestions.forEach(s => { const id = speakerId(s); if (!voices.has(id)) voices.set(id,{label:s.speaker.label,count:0}); voices.get(id).count++; });
    const clusters = report.speaker_analysis.diarization?.clusters || [];
    get("transcriptSpeakersStatus").textContent = report.source === "imported_srt" ? "SRT aberto: identificação automática não verificável neste arquivo."
      : clusters.length && !suggestions.length ? `${clusters.length} ${clusters.length === 1 ? "grupo de voz estimado" : "grupos de voz estimados"} · os nomes precisam de conferência.`
      : !all.length ? "Nenhum trecho disponível para revisão."
      : !report.speaker_analysis.available ? "A comparação vocal ficou indisponível."
      : !suggestions.length ? "Nenhuma voz recebeu sugestão automática."
      : `${voices.size} ${voices.size === 1 ? "voz com sugestão automática" : "vozes com sugestão automática"} · confira por escuta.`;
    const stats = [[all.length,"trechos"],[suggestions.length,"com sugestão automática"],[all.length-suggestions.length,"sem identificação automática"],[all.filter(reviewed).length,"revisados por você"]];
    get("transcriptSpeakerStats").replaceChildren(...stats.map(([count,title]) => { const tile = node("div"); tile.append(node("strong",String(count)),node("span",title)); return tile; }));
    const compared = report.speaker_analysis.compared_profiles || report.selected_profiles || profiles;
    get("transcriptComparedProfiles").textContent = compared.length ? `Referências comparadas: ${compared.map(p => `${p.speaker_name ? `${p.speaker_name} (${p.label})` : p.label}${p.available === false ? " (indisponível)" : ""}`).join(" · ")}` : "O arquivo não informa quais referências foram comparadas.";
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
    renderGroups();
  }
  function renderGroups() {
    const clusters = report.speaker_analysis.diarization?.clusters || [];
    get("transcriptAnonymousGroups").replaceChildren(...clusters.map(cluster => {
      const card = node("div",undefined,"transcript-group-card"), members = segments().filter(s => s.diarization?.cluster_id === cluster.cluster_id);
      const named = report.speaker_analysis.group_reviews?.[cluster.cluster_id]?.label;
      const title = node("button",`${cluster.label}${named ? ` · ${named}` : ""} · ${members.length} falas`,"transcript-voice-pill"); title.type = "button";
      title.onclick = () => { get("transcriptGroupFilter").value = cluster.cluster_id; page = 0; draw(); };
      const play = node("button","Ouvir primeira fala","chip-button"); play.type = "button"; play.disabled = !url;
      play.onclick = () => { if (members.length) listen(members[0]); };
      const input = node("input"); input.type = "text"; input.maxLength = 160; input.placeholder = "De quem é esta voz?"; input.value = named || ""; input.setAttribute("aria-label",`Nome de ${cluster.label}`);
      const apply = node("button","Aplicar nome às falas do grupo","chip-button"); apply.type = "button";
      apply.onclick = () => {
        const name = input.value.trim().normalize("NFC").replace(/\s+/g," ");
        if (!name || [...name].length > 160) { notify("Informe um nome de até 160 caracteres.","error"); return; }
        let updated = 0;
        members.forEach(s => {
          if (reviewed(s) && s.human_review.group_id !== cluster.cluster_id) return;
          s.human_review = {status:"corrected",profile_id:null,label:name,group_id:cluster.cluster_id,reviewed_at:new Date().toISOString()}; updated++;
        });
        if (!updated) { notify("As falas deste grupo já têm revisões individuais, que foram preservadas."); return; }
        report.speaker_analysis.group_reviews ||= {};
        report.speaker_analysis.group_reviews[cluster.cluster_id] = {label:name,reviewed_at:new Date().toISOString()};
        refreshSrt(); summary(); draw(); notify(`Nome aplicado a ${updated} falas; revisões individuais preservadas.`);
      };
      card.append(title,play,input,apply,node("small","Nomear o grupo altera apenas suas falas pendentes ou já nomeadas por este grupo. Confira antes por escuta.")); return card;
    }));
  }
  function filterEntries() {
    const search = normalize(get("transcriptSearch").value.trim()), status = get("transcriptStatusFilter").value, voice = get("transcriptVoiceFilter").value, group = get("transcriptGroupFilter").value;
    return segments().map((segment,index) => ({segment,index})).filter(({segment:s}) =>
      (!search || normalize(s.text).includes(search)) && (voice === "all" || speakerId(s) === voice)
      && (group === "all" || s.diarization?.cluster_id === group)
      && (status !== "suggested" || s.speaker.status === "suggested") && (status !== "unidentified" || s.speaker.status !== "suggested")
      && (status !== "pending" || !reviewed(s)) && (status !== "reviewed" || reviewed(s)));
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
    play.type = "button"; play.disabled = !url || !timed(s); play.onclick = () => listen(s);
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
    details.append(node("p",`${explanation} Similaridade não é probabilidade de identidade.`));
    if (s.imported_label) details.append(node("p",`Rótulo do SRT: ${s.imported_label}. Origem não verificada.`));
    row.append(play,node("span",s.text.trim()),review,details); return row;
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
        const phrase = node("button",s.text.trim(),"transcript-phrase"); phrase.type = "button"; phrase.disabled = !url || !timed(s);
        phrase.title = timed(s) ? `Ouvir ${format(s.start_seconds)} · ${label(s)}` : "Tempo indisponível";
        phrase.setAttribute("aria-label",`${phrase.title}: ${s.text.trim()}`); phrase.onclick = () => listen(s); phrase.dataset.reviewed = String(reviewed(s));
        paragraph.append(phrase,document.createTextNode(" ")); visible.set(index,phrase);
      });
      const details = node("details",undefined,"transcript-block-review"); details.append(node("summary",`Conferir ${group.length === 1 ? "trecho" : `${group.length} trechos deste bloco`}`));
      details.addEventListener("toggle",() => { if (details.open && details.children.length === 1) group.forEach(entry => details.append(reviewRow(entry))); });
      card.append(header,paragraph,details); list.append(card);
    });
    if (!entries.length) list.append(node("p","Nenhum trecho corresponde aos filtros. Altere a busca ou selecione todos os trechos.","transcript-empty"));
    highlight();
  }
  function render(data,file,selected,onSrt) {
    clear(); report = data; profiles = selected || []; updateSrt = onSrt || (() => {}); attach(file);
    get("transcriptSpeakersResult").hidden = false; get("transcriptTextEditor").open = false;
    get("transcriptSearch").value = ""; get("transcriptStatusFilter").value = "all"; get("transcriptViewMode").value = "reading";
    const voices = new Map(); segments().forEach(s => { if (s.speaker.status === "suggested") voices.set(speakerId(s),s.speaker.label); });
    get("transcriptVoiceFilter").replaceChildren(new Option("Todas as vozes","all"),...[...voices].map(([id,name]) => new Option(name,id)));
    get("transcriptVoiceFilter").value = "all"; get("transcriptVoiceFilter").disabled = !voices.size;
    const clusters = report.speaker_analysis.diarization?.clusters || [];
    get("transcriptGroupFilter").replaceChildren(new Option("Todos os grupos","all"),...clusters.map(c => new Option(c.label,c.cluster_id)));
    get("transcriptGroupFilter").value = "all"; get("transcriptGroupFilter").disabled = !clusters.length;
    summary(); draw(); refreshSrt();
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
      return {text,start_seconds:time(match[1]),end_seconds:time(match[2]),imported_label:importedLabel,
        speaker:{status:"unidentified",profile_id:null,label:"Voz não identificada",cosine_similarity:null,margin:null},human_review:{status:"pending",profile_id:null,label:null}};
    });
    return {source:"imported_srt",text:entries.map(s => s.text).join(" "),speaker_analysis:{schema:"sister.voice-speakers/1.0",available:false,segments:entries}};
  }
  function validate(data) {
    const all = data?.speaker_analysis?.segments;
    if (!Array.isArray(all) || !all.length || all.length > 4000) throw new Error("A transcrição deve conter de 1 a 4.000 trechos.");
    all.forEach(s => {
      if (typeof s.text !== "string" || !s.text.trim() || s.text.length > 20000 || !(timed(s) || (s.start_seconds === null && s.end_seconds === null))
          || !["suggested","unidentified"].includes(s.speaker?.status) || typeof s.speaker.label !== "string"
          || !["pending","confirmed","corrected","unidentified"].includes(s.human_review?.status)
          || (s.imported_label != null && typeof s.imported_label !== "string")
          || (reviewed(s) && typeof s.human_review.label !== "string")) throw new Error("A transcrição contém um trecho inválido.");
      if (s.speaker.status === "suggested" && typeof s.speaker.profile_id !== "string") throw new Error("Sugestão sem perfil.");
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
    if (all.some(s => s.diarization && (typeof s.diarization.label !== "string" || (s.diarization.cluster_id !== null && !clusterIds.has(s.diarization.cluster_id))))) throw new Error("Vínculo de grupo inválido.");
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
  get("attachTranscriptAudio").addEventListener("change",event => { attach(event.target.files[0] || null); if (report) summary(); draw(); });
  get("importTranscriptFile").addEventListener("change",event => { importFile(event.target.files[0]); event.target.value = ""; });
  get("downloadTranscriptJsonBtn").addEventListener("click",() => { if (report) download(JSON.stringify({...report,selected_profiles:profiles},null,2),"json","application/json"); });
  get("downloadTranscriptReviewBtn").addEventListener("click",() => {
    if (!report) return;
    const body = groupEntries(segments().map((segment,index) => ({segment,index}))).map(group => {
      const first = group[0].segment,last = group.at(-1).segment;
      return `${timed(first) && timed(last) ? `[${format(first.start_seconds)} – ${format(last.end_seconds)}] ` : ""}${label(first)}\n${group.map(({segment}) => segment.text.trim()).join(" ")}`;
    }).join("\n\n"); download(body,"txt","text/plain;charset=utf-8");
  });
  ["transcriptStatusFilter","transcriptVoiceFilter","transcriptGroupFilter","transcriptViewMode"].forEach(id => get(id).addEventListener("change",() => { page = 0; draw(); }));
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
      if (!get("identifyTranscriptSpeakers").checked) return diarize ? {ids:[],names:{},profiles:[],diarize:true} : null;
      const selected = [...get("transcriptSpeakerProfiles").selectedOptions];
      if (!selected.length || selected.length > 12) return {error:"Selecione de 1 a 12 referências vocais para comparar."};
      const names = Object.fromEntries(selected.map(option => [option.value,(speakerNames.get(option.value) ?? catalog.find(p => p.profile_id === option.value)?.speaker_name ?? "").trim().normalize("NFC").replace(/\s+/g," ")]).filter(([,name]) => name));
      return {ids:selected.map(option => option.value),names,diarize,profiles:selected.map(option => ({profile_id:option.value,label:names[option.value] || option.textContent}))};
    }
  };
})();
