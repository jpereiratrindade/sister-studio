/* Summaries reflect real records already fetched by the existing workflows. */
document.addEventListener('studio:files', event => {
  document.getElementById('homeVoiceProfiles').textContent = event.detail.uploaded.length;
  document.getElementById('homeVoiceNarrations').textContent = event.detail.generated.length;
});
document.addEventListener('studio:transcriptions', event => {
  document.getElementById('homeVoiceTranscripts').textContent = event.detail.length;
});
