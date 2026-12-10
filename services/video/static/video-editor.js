let project;
  const $ = id => document.getElementById(id);
  const motions = ['zoom_in','zoom_out','pan_left','pan_right','pan_up','pan_down'];
  function toast(message) { const t=$('toast'); t.textContent=message; t.classList.add('show'); setTimeout(()=>t.classList.remove('show'),2600); }
  async function json(url, options={}) { const selected=project?._studio_project_id||sessionStorage.getItem('studio.video.project');if(selected)options={...options,headers:{...options.headers,'X-Studio-Project':selected}}; const response=await fetch(url,options); const body=await response.json(); if(!response.ok){const error=new Error(body.error||'Algo deu errado.');error.status=response.status;throw error;} return body; }
  async function downloadVideo(event) { event.preventDefault(); toast('Preparando download…'); try { const response=await fetch('/video?download=true&project='+encodeURIComponent(project?._studio_project_id||'legacy'),{cache:'no-store'}); if(!response.ok) { const body=await response.json().catch(()=>({})); throw new Error(body.error||'O MP4 não pôde ser baixado.'); } const objectUrl=URL.createObjectURL(await response.blob()); const link=document.createElement('a'); link.href=objectUrl; link.download='sister-studio-video.mp4'; link.hidden=true; document.body.append(link); link.click(); link.remove(); setTimeout(()=>URL.revokeObjectURL(objectUrl),30000); toast('Download iniciado.'); } catch(error) { toast(error.message); } }
  async function loadProject() {
    try{project=await json('/api/project');}catch(error){if(error.status!==404)throw error;project=null;sessionStorage.removeItem('studio.video.project');project=await json('/api/project');}sessionStorage.setItem('studio.video.project',project._studio_project_id||'legacy'); $('width').value=project.format.width; $('height').value=project.format.height; $('fps').value=project.format.fps; $('transition').value=project.transition.duration||0.8; $('noTransition').checked=project.transition.type==='none'||project.transition.duration===0; $('transition').disabled=$('noTransition').checked;
    project.subtitles=project.subtitles||{}; $('subtitleFontSize').value=project.subtitles.font_size||32; $('subtitlePosition').value=String(project.subtitles.alignment||2);
    $('sceneCount').textContent=project.scenes.length;
    $('sceneGrid').innerHTML=project.scenes.map((s,i)=>`<article class="scene" data-index="${i}"><div class="scene-title"><h3>Cena ${i+1}</h3><div class="scene-tools"><button title="Mover para trás" onclick="moveScene(${i},-1)" ${i===0?'disabled':''}>←</button><button title="Mover para frente" onclick="moveScene(${i},1)" ${i===project.scenes.length-1?'disabled':''}>→</button><button class="danger" title="Remover cena" onclick="removeScene(${i})">×</button></div></div><div class="scene-image"><img src="/api/image/${i}?v=${Date.now()}&project=${encodeURIComponent(project._studio_project_id||"legacy")}" alt="Imagem da cena ${i+1}"><label>Trocar imagem<input class="image-input" type="file" accept="image/png,image/jpeg,image/webp"></label></div><div class="row"><div><label>Duração</label><input data-key="duration" type="number" min="1" step=".1" value="${Number(s.duration)}"></div><div><label>Movimento</label><select data-key="motion">${motions.map(m=>`<option ${m===s.motion?'selected':''}>${m}</option>`).join('')}</select></div></div></article>`).join('')+`<button class="scene-add-card" type="button" onclick="$('newSceneFile').click()"><span>+</span><strong>Adicionar imagens</strong><small>Selecione uma ou várias imagens. Cada imagem cria uma cena.</small></button>`;
    document.querySelectorAll('.image-input').forEach(input=>input.onchange=()=>uploadImage(+input.closest('.scene').dataset.index,input));
  }
  function collect() { project.format.width=+$('width').value; project.format.height=+$('height').value; project.format.fps=+$('fps').value; project.transition.type=$('noTransition').checked?'none':(project.transition.type==='none'?'fade':project.transition.type||'fade'); project.transition.duration=$('noTransition').checked?0:+$('transition').value; project.subtitles=project.subtitles||{}; project.subtitles.font_size=+$('subtitleFontSize').value; project.subtitles.alignment=+$('subtitlePosition').value; document.querySelectorAll('.scene').forEach(el=>{ const s=project.scenes[+el.dataset.index]; el.querySelectorAll('[data-key]').forEach(input=>s[input.dataset.key]=input.dataset.key==='duration'?+input.value:input.value); }); return project; }
  async function save() { await json('/api/project',{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify(collect())}); window.videoProjectDirty=false;document.dispatchEvent(new Event('studio:video-saved'));toast('Ajustes salvos.'); }
  $('save').onclick=()=>save().catch(e=>toast(e.message));
  $('render').onclick=async()=>{ try { await save(); await json('/api/render',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({preview:$('previewMode').checked,subtitles:$('subtitles').checked,enhanced:$('enhanced').checked})}); toast($('enhanced').checked?'Render aprimorado iniciado; ele leva mais tempo.':'Render iniciado.'); poll(); } catch(e) { toast(e.message); } };
  async function upload(kind,input) { if(!input.files[0]) return; const form=new FormData(); form.append('file',input.files[0]); const badge=$(kind+'Badge'); badge.textContent='processando'; try { const result=await json('/api/audio/'+kind,{method:'POST',body:form}); project.audio[kind]=result.path; project.audio[kind+'_name']=result.name; input.value=''; toast(`Áudio pronto: ${result.name}`); await poll(); } catch(e) { toast(e.message); await poll(); } }
  async function removeAudio(kind) { try { await json('/api/audio/'+kind,{method:'DELETE'}); project.audio[kind]=''; delete project.audio[kind+'_name']; const player=$(kind+'Player'); player.pause(); player.removeAttribute('src'); player.load(); toast('Áudio removido.'); poll(); } catch(e) { toast(e.message); } }
  async function uploadSubtitle(input) { if(!input.files[0]) return; const form=new FormData(); form.append('file',input.files[0]); try { const result=await json('/api/subtitles',{method:'POST',body:form}); project.subtitles.file=result.path; project.subtitles.original_name=result.name; project.subtitles.enabled=true; input.value=''; $('subtitles').checked=true; toast('SRT selecionado.'); poll(); } catch(e) { toast(e.message); } }
  async function removeSubtitle() { try { await json('/api/subtitles',{method:'DELETE'}); delete project.subtitles.file; delete project.subtitles.original_name; toast('SRT removido.'); poll(); } catch(e) { toast(e.message); } }
  async function clearVideo() { if(!confirm('Limpar o vídeo gerado? As cenas e configurações serão mantidas.')) return; try { await json('/video',{method:'DELETE'}); const player=$('video'); player.pause(); player.removeAttribute('src'); player.load(); toast('Vídeo gerado removido. O projeto foi mantido.'); await poll(); } catch(e) { toast(e.message); } }
  async function uploadImage(index,input) { if(!input.files[0]) return; const box=input.closest('.scene-image'); const form=new FormData(); form.append('file',input.files[0]); box.classList.add('busy'); try { const result=await json('/api/image/'+index,{method:'POST',body:form}); project.scenes[index].image=result.image; box.querySelector('img').src=result.url; input.value=''; toast(`Imagem da cena ${index+1} atualizada (${result.width}×${result.height}).`); } catch(e) { toast(e.message); } finally { box.classList.remove('busy'); } }
  window.videoImagesUploading=false;
  async function addScene(input) {
    const files=Array.from(input.files||[]);
    if(!files.length||window.videoImagesUploading)return;
    if(project.scenes.length+files.length>200){toast('O projeto aceita até 200 cenas. Selecione menos imagens.');input.value='';return;}
    const main=document.querySelector('main');
    const status=$('imageUploadStatus');
    const previousInert=main.inert;
    window.videoImagesUploading=true;
    main.inert=true;
    status.hidden=false;
    let added=0,saved=false;
    const failures=[];
    try {
      await json('/api/project',{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify(collect())});
      saved=true;
      window.videoProjectDirty=false;
      for(const [index,file] of files.entries()) {
        status.textContent=`Enviando imagem ${index+1} de ${files.length}: ${file.name}`;
        const form=new FormData();form.append('file',file);
        try {await json('/api/scenes',{method:'POST',body:form});added++;}
        catch(error){failures.push(`${file.name}: ${error.message}`);}
      }
    } catch(error) {failures.push(error.message);}
    finally {
      input.value='';
      try {if(saved){await loadProject();document.dispatchEvent(new Event('studio:video-saved'));}}
      catch(error){failures.push(`Atualize o editor para conferir as cenas: ${error.message}`);}
      main.inert=previousInert;
      window.videoImagesUploading=false;
      status.textContent=`${added} de ${files.length} imagens adicionadas.`+(failures.length?' Falhas: '+failures.join(' · '):'');
      toast(failures.length?'Upload concluído com falhas. Confira o aviso nas cenas.':`${added} ${added===1?'cena criada':'cenas criadas'}.`);
      if(!main.inert)input.focus();
    }
  }
  async function moveScene(index,direction) { const target=index+direction; if(target<0||target>=project.scenes.length) return; try { collect(); [project.scenes[index],project.scenes[target]]=[project.scenes[target],project.scenes[index]]; await json('/api/project',{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify(project)}); await loadProject(); toast('Ordem das cenas atualizada.'); } catch(e) { toast(e.message); } }
  async function removeScene(index) { if(!confirm(`Remover a cena ${index+1}?`)) return; try { await json('/api/project',{method:'PUT',headers:{'Content-Type':'application/json'},body:JSON.stringify(collect())}); await json('/api/scenes/'+index,{method:'DELETE'}); await loadProject(); toast('Cena removida.'); } catch(e) { toast(e.message); } }
  $('noTransition').onchange=()=>{$('transition').disabled=$('noTransition').checked;};
  $('newSceneFile').onchange=()=>addScene($('newSceneFile'));
  $('clearVideo').onclick=clearVideo;
  $('download').onclick=downloadVideo;
  $('narrationFile').onchange=()=>upload('narration',$('narrationFile')); $('musicFile').onchange=()=>upload('music',$('musicFile'));
  $('narrationRemove').onclick=()=>removeAudio('narration'); $('musicRemove').onclick=()=>removeAudio('music'); $('subtitleFile').onchange=()=>uploadSubtitle($('subtitleFile')); $('subtitleRemove').onclick=removeSubtitle;
  let lastStatus='';
  async function poll(continuous=false) { const selected=project?._studio_project_id; try { const s=await json('/api/status');if(selected!==project?._studio_project_id)return; $('statusTitle').textContent=s.message; $('pulse').className='pulse '+s.status; $('render').disabled=s.status==='running'||!project?.scenes?.length;$('render').title=project?.scenes?.length?'Gerar vídeo':'Adicione ao menos uma cena antes de gerar o vídeo.'; $('statusTime').textContent=s.status==='running'?'Renderização em andamento':s.status==='done'?'Concluído':s.status==='error'?'Falha no render':'Aguardando'; $('log').textContent=(s.log||[]).join('\n')||'Nenhum render iniciado.'; for(const key of ['narration','music']) { const info=s.audio[key]; const b=$(key+'Badge'); b.textContent=info.selected?'pronto':'ausente'; b.className='badge '+(info.selected?'ok':''); $(key+'Name').textContent=info.name||'Nenhum áudio selecionado'; $(key+'Remove').hidden=!info.selected; const player=$(key+'Player'); player.hidden=!info.selected; if(info.selected&&player.getAttribute('src')!==info.url) player.src=info.url; } const sub=s.subtitle; $('subtitleBadge').textContent=sub.selected?'selecionado':'ausente'; $('subtitleBadge').className='badge '+(sub.selected?'ok':''); $('subtitleName').textContent=sub.name||'Nenhum SRT selecionado'; $('subtitleRemove').hidden=!sub.selected; $('subtitleView').hidden=!sub.selected;$('subtitleView').href='/api/subtitles?project='+encodeURIComponent(project._studio_project_id||'legacy');$('downloadSrt').href='/subtitles?project='+encodeURIComponent(project._studio_project_id||'legacy'); const player=$('video'); if(s.video_ready){ const stamp=s.video_mtime; const source='/video?v='+stamp+'&project='+encodeURIComponent(project._studio_project_id||'legacy'); if(player.getAttribute('src')!==source) player.src=source; player.style.display='block'; $('empty').style.display='none'; $('download').hidden=false; $('downloadSrt').hidden=!s.output_subtitle_ready; $('clearVideo').hidden=false; } else { player.pause(); player.removeAttribute('src'); player.load(); player.style.display='none'; $('empty').style.display='block'; $('empty').innerHTML=s.status==='running'?'<strong>Renderizando a nova versão…</strong>Acompanhe a etapa no rodapé.':s.status==='error'?'<strong>O render encontrou um problema.</strong>Abra o log técnico abaixo para ver o diagnóstico.':'<strong>A história começa aqui.</strong>Gere uma versão para assistir.'; $('download').hidden=true; $('downloadSrt').hidden=true; $('clearVideo').hidden=true; } if(s.status==='error'&&lastStatus!=='error') toast('O render falhou. Abra o log técnico abaixo para ver o motivo.'); lastStatus=s.status; } catch(e) { console.error(e); } finally { if(continuous) window.setTimeout(()=>poll(true),1500); } }
  const studioHost=location.hostname; $('compositionHome').href=`http://${studioHost}:18013/`; $('compositionLink').href=`http://${studioHost}:18013/composition.html`; $('voiceLink').href=`https://${studioHost}:18043/`;
  loadProject().then(()=>{document.dispatchEvent(new Event('studio:video-loaded'));return poll(true);}).catch(e=>toast(e.message));
