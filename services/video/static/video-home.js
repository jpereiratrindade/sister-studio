'use strict';
let videoRecords=[];
window.videoProjectDirty=false;
document.getElementById('video-editor').addEventListener('input',()=>{window.videoProjectDirty=true;});
window.addEventListener('beforeunload',event=>{if(window.videoProjectDirty||window.videoImagesUploading||window.videoProductionBusy){event.preventDefault();event.returnValue='';}});
function videoView(){
  const route=location.hash.slice(1)||'home';
  const editor=['studio','scenes','production','media'].includes(route);
  document.getElementById('video-home').hidden=editor;
  document.getElementById('video-editor').hidden=!editor;
  document.querySelectorAll('.context-nav .subitem').forEach(link=>{
    const active=link.getAttribute('href')===`#${editor?route:'home'}`;
    link.classList.toggle('selected',active);
    if(active)link.setAttribute('aria-current','page');else link.removeAttribute('aria-current');
  });
  if(!editor)document.querySelectorAll('#video-editor audio,#video-editor video').forEach(player=>player.pause());
  if(editor&&route!=='studio')requestAnimationFrame(()=>document.getElementById(route)?.scrollIntoView({block:'start'}));
  if(route==='new-project')createVideoProject();
}
async function prepareVideoSwitch(){
  if(window.videoProductionBusy){toast("Aguarde a produção guiada terminar a operação.");return false;}
  if(window.videoImagesUploading){toast('Aguarde o envio das imagens terminar.');return false;}
  if(window.videoProjectDirty){
    if(!window.confirm('Há alterações no editor. Salvar antes de trocar de projeto?'))return false;
    await save();
  }
  return true;
}
async function activateVideoRecord(record){
  sessionStorage.setItem('studio.video.project',record.id);project=null;await loadProject();window.videoProjectDirty=false;
  document.getElementById('video-current-name').textContent=record.title;
  location.hash='studio';videoView();await poll();
  await loadVideoRecords();
}
async function createVideoProject(){
  location.hash='home';
  try{
    if(!await prepareVideoSwitch())return;
    const title=await window.StudioDialog.name('Novo projeto de vídeo','Novo projeto');if(title===null)return;
    const record=await json('/api/projects',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({title})});
    await activateVideoRecord(record);
  }catch(error){toast(error.message);}
}
async function loadVideoRecords(){
  const status=document.getElementById('video-catalog-status');
  try{
    const data=await json('/api/projects');videoRecords=data.records;
    const list=document.getElementById('video-projects');list.replaceChildren();
    document.getElementById('video-total').textContent=videoRecords.length;
    document.getElementById('video-scenes').textContent=videoRecords.reduce((sum,r)=>sum+r.scenes,0);
    document.getElementById('video-ready').textContent=videoRecords.filter(r=>r.video_ready).length;
    for(const record of videoRecords){
      const row=document.createElement('article');row.className='history-item record-card';row.dataset.recordTitle=record.title;row.dataset.recordTime=record.updated_at;
      const body=document.createElement('div'),title=document.createElement('strong'),meta=document.createElement('p');title.textContent=record.title;
      meta.textContent=`${record.scenes} cenas · ${record.video_ready?'Vídeo disponível':'Em criação'}${record.id==='legacy'?' · Projeto original':''}`;
      body.append(title,meta);const actions=document.createElement('div');actions.className='history-actions';
      function action(label,fn,danger=false){const b=document.createElement('button');b.type='button';b.textContent=label;if(danger)b.className='danger';b.onclick=async()=>{b.disabled=true;try{await fn();}catch(error){toast(error.message);}finally{b.disabled=false;}};actions.append(b);return b;}
      action('Abrir',async()=>{if(!await prepareVideoSwitch())return;const result=await json(`/api/projects/${record.id}/open`,{method:'POST'});await activateVideoRecord(result);});
      action('Renomear',async()=>{const title=await window.StudioDialog.name('Renomear projeto',record.title);if(title===null)return;await json(`/api/projects/${record.id}`,{method:'PATCH',headers:{'Content-Type':'application/json'},body:JSON.stringify({title,version:record.version})});await loadVideoRecords();});
      action('Duplicar',async()=>{if(!await prepareVideoSwitch())return;const title=await window.StudioDialog.name('Duplicar projeto',`${record.title.slice(0,150)} (cópia)`);if(title===null)return;const result=await json(`/api/projects/${record.id}/duplicate`,{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({title})});await activateVideoRecord(result);});
      if(record.id!=='legacy')action('Excluir',async()=>{if(!confirm(`Excluir o projeto “${record.title}”, suas mídias e resultados? Esta ação é permanente.`))return;await json(`/api/projects/${record.id}`,{method:'DELETE',headers:{'Content-Type':'application/json'},body:JSON.stringify({version:record.version})});if(project?._studio_project_id===record.id){sessionStorage.removeItem('studio.video.project');project=null;await loadProject();window.videoProjectDirty=false;}await loadVideoRecords();},true);
      row.append(body,actions);list.append(row);
    }
    const current=videoRecords.find(r=>r.id===project?._studio_project_id);if(current)document.getElementById('video-current-name').textContent=current.title;
    status.textContent='';
  }catch(error){status.textContent=`Não foi possível carregar os projetos: ${error.message}`;}
}
document.getElementById('refresh-video-projects').onclick=loadVideoRecords;
document.getElementById('video-save-home').onclick=async()=>{try{await save();location.hash='home';await loadVideoRecords();}catch(error){toast(error.message);}};
document.addEventListener('studio:video-loaded',loadVideoRecords);
document.addEventListener('studio:video-saved',loadVideoRecords);
window.addEventListener('hashchange',videoView);
videoView();loadVideoRecords();
