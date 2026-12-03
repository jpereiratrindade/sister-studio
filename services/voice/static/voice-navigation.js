/* Keep each voice workflow mounted so changing views preserves drafts and jobs. */
function renderVoiceView(){
  const requested=window.location.hash.slice(1)||"studio";
  const views=Array.from(document.querySelectorAll("[data-voice-view]"));
  const selected=views.some(view=>view.dataset.voiceView===requested)?requested:"studio";
  views.forEach(view=>{view.hidden=view.dataset.voiceView!==selected;});
  document.querySelectorAll(".context-link").forEach(link=>{
    const active=link.getAttribute("href")===`#${selected}`;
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
