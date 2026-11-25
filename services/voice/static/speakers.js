/* Speaker suggestions and human corrections stay in memory until explicit export. */
(() => {
  const get = id => document.getElementById(id);
  let report = null, profiles = [], audioUrl = null, updateSrt = () => {}, stopAt = null;
  const player = get("transcriptSpeakerPlayer");
  const format = seconds => {
    const ms = Math.round(seconds * 1000);
    return `${String(Math.floor(ms / 3600000)).padStart(2,"0")}:${String(Math.floor(ms / 60000) % 60).padStart(2,"0")}:${String(Math.floor(ms / 1000) % 60).padStart(2,"0")},${String(ms % 1000).padStart(3,"0")}`;
  };
  const timed = segment => Number.isFinite(segment.start_seconds) && Number.isFinite(segment.end_seconds)
    && segment.start_seconds >= 0 && segment.end_seconds > segment.start_seconds;
  function label(segment) {
    if (segment.human_review.status !== "pending") return segment.human_review.label;
    return segment.speaker.status === "suggested" ? `Possível: ${segment.speaker.label}` : "Voz não identificada";
  }
  function srt() {
    return (report?.speaker_analysis.segments || []).filter(timed).map((segment,index) =>
      `${index+1}\n${format(segment.start_seconds)} --> ${format(segment.end_seconds)}\n${label(segment).replace(/[\r\n]/g," ")}: ${segment.text.trim()}\n`).join("\n");
  }
  function refreshSrt() { report.srt = srt(); updateSrt(report.srt); }
  function clear() {
    player.pause(); player.removeAttribute("src"); player.load(); stopAt = null;
    if (audioUrl) URL.revokeObjectURL(audioUrl);
    audioUrl = null; report = null;
    get("transcriptSpeakersResult").hidden = true;
    get("transcriptSpeakerSegments").replaceChildren();
  }
  function render(data, file, selected, onSrt) {
    clear(); report = data; profiles = selected; updateSrt = onSrt;
    audioUrl = URL.createObjectURL(file); player.src = audioUrl;
    const analysis = report.speaker_analysis;
    get("transcriptSpeakersResult").hidden = false;
    get("transcriptSpeakersStatus").textContent = analysis.available
      ? "Sugestões experimentais por intervalo. Ouça e confirme ou corrija cada falante. Falas simultâneas não são separadas."
      : "Comparação vocal indisponível. A transcrição foi preservada; você pode indicar os falantes manualmente.";
    if (!analysis.segments.length) {
      get("transcriptSpeakersStatus").textContent = "O reconhecimento não forneceu intervalos utilizáveis. O texto completo foi preservado.";
    }
    analysis.segments.forEach((segment,index) => {
      const card = document.createElement("article"); card.className = "transcript-speaker-segment";
      const heading = document.createElement("strong");
      heading.textContent = timed(segment) ? `${format(segment.start_seconds)} → ${format(segment.end_seconds)}` : "Tempo indisponível";
      const suggestion = document.createElement("p");
      suggestion.textContent = segment.speaker.status === "suggested" ? `Sugestão automática: ${segment.speaker.label}` : "Voz não identificada automaticamente";
      const text = document.createElement("p"); text.textContent = segment.text;
      const listen = document.createElement("button"); listen.type = "button"; listen.className = "chip-button";
      listen.textContent = "Ouvir trecho"; listen.disabled = !timed(segment);
      listen.onclick = () => {
        document.querySelectorAll("audio").forEach(other => { if (other !== player) other.pause(); });
        stopAt = segment.end_seconds; player.currentTime = segment.start_seconds;
        player.play().catch(() => notify("Use o controle de áudio para iniciar a reprodução.", "error"));
      };
      const reviewLabel = document.createElement("label"); reviewLabel.textContent = `Conferência do falante no trecho ${index+1}: `;
      const review = document.createElement("select");
      review.append(new Option("Pendente de conferência", "pending"), new Option("Voz não identificada / mistura de vozes", "unknown"));
      profiles.forEach(profile => review.append(new Option(profile.label, profile.profile_id)));
      review.value = "pending";
      review.onchange = () => {
        const selectedProfile = profiles.find(profile => profile.profile_id === review.value);
        segment.human_review = review.value === "pending" ? {status:"pending",profile_id:null,label:null}
          : {status: selectedProfile ? (selectedProfile.profile_id === segment.speaker.profile_id ? "confirmed" : "corrected") : "unidentified",
             profile_id: selectedProfile?.profile_id || null, label: selectedProfile?.label || "Voz não identificada",
             reviewed_at: new Date().toISOString()};
        refreshSrt();
      };
      reviewLabel.append(review); card.append(heading, suggestion, text, listen, reviewLabel);
      get("transcriptSpeakerSegments").append(card);
    });
    refreshSrt();
  }
  player.addEventListener("timeupdate", () => {
    if (stopAt !== null && player.currentTime >= stopAt) { player.pause(); stopAt = null; }
  });
  get("identifyTranscriptSpeakers").addEventListener("change", event => {
    get("transcriptSpeakerOptions").hidden = !event.target.checked;
  });
  get("downloadTranscriptJsonBtn").addEventListener("click", () => {
    if (!report) return;
    const content = {...report, selected_profiles: profiles};
    const url = URL.createObjectURL(new Blob([JSON.stringify(content,null,2)], {type:"application/json"}));
    const link = document.createElement("a"); link.href = url; link.download = "transcricao-com-falantes.json";
    link.click(); setTimeout(() => URL.revokeObjectURL(url), 1000);
  });
  window.SpeakerTranscript = {
    clear, render,
    profiles(items) {
      const select = get("transcriptSpeakerProfiles");
      const selected = new Set([...select.selectedOptions].map(option => option.value));
      select.replaceChildren();
      items.filter(item => item.speaker_reference_available).forEach(item => {
        const option = new Option(item.label, item.value.slice(8)); option.selected = selected.has(option.value);
        select.append(option);
      });
    },
    selection() {
      if (!get("identifyTranscriptSpeakers").checked) return null;
      const selected = [...get("transcriptSpeakerProfiles").selectedOptions];
      if (!selected.length || selected.length > 12) return {error:"Selecione de 1 a 12 referências vocais para comparar."};
      return {ids:selected.map(option => option.value), profiles:selected.map(option => ({profile_id:option.value,label:option.textContent}))};
    }
  };
})();
