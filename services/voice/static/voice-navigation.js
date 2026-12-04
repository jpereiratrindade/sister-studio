/* Keep each voice workflow mounted so changing views preserves drafts and jobs. */
function renderVoiceView(){
  const requested=window.location.hash.slice(1)||"home";
  const views=Array.from(document.querySelectorAll("[data-voice-view]"));
  const selected=views.some(view=>view.dataset.voiceView===requested)?requested:"home";
  const navigation=selected==='voiceLab'?'profiles':selected==='transcription'?'transcriptions':selected;
  const previous=views.find(view=>!view.hidden)?.dataset.voiceView;
  views.forEach(view=>{view.hidden=view.dataset.voiceView!==selected;});
  if(previous!==selected)window.scrollTo?.({top:0,behavior:'instant'});
  document.querySelectorAll(".context-link").forEach(link=>{
    const active=link.getAttribute("href")===`#${navigation}`;
    link.classList.toggle("active",active);
    if(active)link.setAttribute("aria-current","page");else link.removeAttribute("aria-current");
  });
}
function openVoiceStudio(){
  if(window.location.hash!=="#studio")window.location.hash="studio";
  renderVoiceView();
}
window.addEventListener("hashchange",()=>{
  document.querySelectorAll("audio").forEach(audio=>audio.pause());
  renderVoiceView();
});
renderVoiceView();
