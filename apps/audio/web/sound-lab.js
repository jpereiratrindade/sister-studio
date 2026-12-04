'use strict';
(() => {
const $ = id => document.getElementById(id);
const names = {kick:'Bumbo',snare:'Caixa',hat_closed:'Chimbal fechado',hat_open:'Chimbal aberto',tom:'Tom',floor_tom:'Surdo',crash:'Crash',rim:'Aro'};
let score = null, record = null, bar = 0, dirty = false, busy = false, records = [], audioUrl = '', sounding = null;
const copy = value => JSON.parse(JSON.stringify(value));
let statusTimer;
const status = (message, persistent=false) => { clearTimeout(statusTimer);$('lab-status').textContent = message;if(!persistent)statusTimer=setTimeout(()=>{$('lab-status').textContent='';},8000); };
async function api(path, method='GET', data) {
 const response = await fetch('/api/sound-lab/'+path,{method,headers:{'Content-Type':'application/json'},body:data===undefined?undefined:JSON.stringify(data)});
 if (!response.ok) { let message='Falha ao acessar o Sound Lab.'; try { const error=await response.json(); message=error.error||message; } catch {} throw Error(message); }
 return path==='render' ? response.blob() : response.json();
}
async function run(action) {
 if (busy) return;
 busy=true; $('lab-home').inert=true;$('lab-editor').inert=true; document.body.setAttribute('aria-busy','true');
 try { await action(); } catch(error) { status(error.message,true); }
 finally { busy=false;$('lab-home').inert=false;$('lab-editor').inert=false;document.body.removeAttribute('aria-busy'); }
}
function blank() { return {format:'SIS-SOUND-SCORE',version:'0.1.0',engine:'procedural-0.1.0',title:'Novo projeto sonoro',seed:1,timing:{bpm:76,beats_per_bar:4,beat_unit:4,steps_per_bar:16},bars:[{bar:1,label:'Primeira pulsação',tracks:{}}]}; }
function demo() {
 const result=blank();result.title='Pulso azul · demonstração';result.seed=2026;
 const labels=['Despertar','Aproximação','Revelação','Virada','Silêncio absoluto','Desfecho'];
 result.bars=labels.map((label,i)=>({bar:i+1,label,tracks:{}}));
 result.bars[0].tracks={kick:[[0,90],[2,60],[8,87],[10,58]],hat_closed:[[0,32],[4,30],[7,22]],floor_tom:[[8,49]]};
 result.bars[1].tracks={kick:[[0,95],[6,72],[8,95]],snare:[[4,65],[12,75]],hat_closed:[[0,45],[2,30],[4,45],[6,30],[8,45],[10,30],[12,45],[14,30]]};
 result.bars[2].tracks={crash:[[0,100]],kick:[[0,110],[7,80],[8,100]],snare:[[4,95],[12,105]],hat_open:[[2,65],[10,65]]};
 result.bars[3].tracks={kick:[[0,100],[8,100]],snare:[[4,100],[10,85],[11,90]],tom:[[12,90],[13,100]],floor_tom:[[14,100],[15,110]]};
 result.bars[4].silence=true;result.bars[5].tracks={rim:[[4,95]]};return result;
}
function stop() { $('score-audio').pause(); $('score-audio').currentTime=0; sounding=null; if(audioUrl){URL.revokeObjectURL(audioUrl);audioUrl='';} $('score-audio').removeAttribute('src');$('score-audio').hidden=true; }
function changed() {dirty=true;stop();$('save-state').textContent='Alterações não salvas';$('editor-heading').textContent=score.title;metrics();}
function metrics() { const t=score.timing;$('score-meter').textContent=t.beats_per_bar+'/'+t.beat_unit;$('score-duration').textContent=(score.bars.length*t.beats_per_bar*60/t.bpm).toFixed(2)+' s'; }
function draw() {
 const t=score.timing, current=score.bars[bar];
 $('bar-heading').textContent='Compasso '+(bar+1)+' / '+score.bars.length;
 $('bar-label').value=current.label||'';$('bar-silence').checked=!!current.silence;
 $('prev-bar').disabled=bar===0;$('next-bar').disabled=bar===score.bars.length-1;
 $('remove-bar').disabled=score.bars.length===1;$('add-bar').disabled=score.bars.length===32;
 $('bar-select').replaceChildren(...score.bars.map((item,i)=>{const option=document.createElement('option');option.value=i;option.textContent=(i+1)+' · '+(item.label||'Sem nome');return option;}));$('bar-select').value=bar;
 const grid=document.createElement('div');grid.className='sequence-grid';grid.style.gridTemplateColumns=`140px repeat(${t.steps_per_bar},minmax(30px,1fr))`;
 const corner=document.createElement('span');grid.append(corner);
 for(let step=0;step<t.steps_per_bar;step++){const cell=document.createElement('span');cell.className='sequence-number';cell.textContent=step%(t.steps_per_bar/t.beats_per_bar)===0 ? String(1+step/(t.steps_per_bar/t.beats_per_bar)): '·';grid.append(cell);}
 for(const [instrument,name] of Object.entries(names)) {
  const label=document.createElement('button');label.className='sequence-label';label.textContent=name;label.title='Ouvir '+name;label.onclick=()=>run(async()=>{const preview=blank();preview.title=name;preview.bars[0].tracks[instrument]=[[0,100]];await listen(preview,false);});grid.append(label);
  for(let step=0;step<t.steps_per_bar;step++) {
   const note=(current.tracks[instrument]||[]).find(event=>event[0]===step);
   const cell=document.createElement('button');cell.className='sequence-step'+(step%(t.steps_per_bar/t.beats_per_bar)===0?' beat':'')+(note?' on':'');cell.dataset.step=step;cell.disabled=!!current.silence;cell.setAttribute('aria-pressed',String(!!note));cell.setAttribute('aria-label',`${name}, passo ${step+1}, ${note?'intensidade '+note[1]:'vazio'}`);cell.textContent=note?note[1]:'';
   cell.onclick=()=>{if(busy)return;const velocity=Number($('note-velocity').value);if(!Number.isInteger(velocity)||velocity<1||velocity>127){status('Intensidade deve ser um inteiro entre 1 e 127.');return;}const notes=current.tracks[instrument]||[];current.tracks[instrument]=note?notes.filter(event=>event[0]!==step):[...notes,[step,velocity]].sort((a,b)=>a[0]-b[0]);changed();draw();};grid.append(cell);
  }
 }
 $('sequencer').replaceChildren(grid);metrics();
}
function editor(value, saved=null) {stop();score=copy(value);record=saved;bar=0;dirty=!saved;$('lab-home').hidden=true;$('lab-editor').hidden=false;$('score-title').value=score.title;$('score-bpm').value=score.timing.bpm;$('score-seed').value=score.seed;$('editor-heading').textContent=score.title;$('save-state').textContent=saved?'Projeto salvo · versão '+saved.version:'Rascunho não salvo';draw();location.hash='editor';window.scrollTo(0,0);}
async function leave() { if(!dirty)return true;return window.confirm('Há alterações não salvas. Deseja descartá-las?'); }
async function home(){if(!(await leave()))return;dirty=false;stop();$('lab-home').hidden=false;$('lab-editor').hidden=true;location.hash='home';await list();window.scrollTo(0,0);}
function projectCards() {
 const search=$('project-search').value.toLocaleLowerCase();const ordered=records.filter(item=>item.title.toLocaleLowerCase().includes(search)).sort((a,b)=>$('project-sort').value==='duration'?b.duration_seconds-a.duration_seconds:a.title.localeCompare(b.title,'pt-BR'));
 $('project-count').textContent='· '+records.length;$('projects').replaceChildren();
 if(!ordered.length){const empty=document.createElement('p');empty.className='lab-empty';empty.textContent=records.length?'Nenhum projeto encontrado.':'Sua coleção começa com uma ideia. Crie um projeto ou explore a demonstração.';$('projects').append(empty);}
 for(const item of ordered){const card=document.createElement('article');card.className='platform-card';const title=document.createElement('h2');title.textContent=item.title;const detail=document.createElement('p');detail.textContent=item.duration_seconds.toFixed(2)+' s · versão '+item.version;const actions=document.createElement('div');actions.className='lab-actions';for(const [label,action] of [['Abrir',async()=>{const saved=await api('projects/'+item.id);editor(saved.score,saved);}],['Duplicar',async()=>{const source=await api('projects/'+item.id);const duplicate=copy(source.score);duplicate.title=('Cópia · '+duplicate.title).slice(0,120);await api('projects','POST',duplicate);await list();status('Cópia criada.');}],['Excluir',async()=>{if(!window.confirm('Excluir “'+item.title+'”? Esta ação remove a partitura salva.'))return;await api('projects/'+item.id,'DELETE',{version:item.version});await list();status('Projeto excluído.');}]]){const button=document.createElement('button');button.className='studio-button';button.textContent=label;button.onclick=()=>run(action);actions.append(button);}card.append(title,detail,actions);$('projects').append(card);}
}
async function list(){records=await api('projects');projectCards();}
function download(blob,extension){const url=URL.createObjectURL(blob);const link=document.createElement('a');link.href=url;link.download=(score.title.replace(/[^\p{L}\p{N} _-]/gu,'').slice(0,80)||'sound-lab')+'.'+extension;link.click();setTimeout(()=>URL.revokeObjectURL(url),30000);}
async function listen(value,track=true){status('Preparando áudio procedural…');const snapshot=copy(value);const blob=await api('render','POST',snapshot);stop();audioUrl=URL.createObjectURL(blob);$('score-audio').src=audioUrl;$('score-audio').hidden=false;sounding=track?snapshot:null;try{await $('score-audio').play();status('Áudio pronto. Use o player para pausar ou navegar.');}catch{status('Áudio pronto. Pressione reproduzir no player.');}}
$('new-project').onclick=$('nav-lab-new').onclick=()=>run(async()=>{if(await leave())editor(blank());});
$('demo-project').onclick=()=>run(async()=>{if(await leave()){editor(demo());status('Demonstração nova do Studio: Pulso azul. Não é o arquivo original do EXP01.');}});
$('back-home').onclick=$('nav-lab-home').onclick=()=>run(home);
$('save-project').onclick=()=>run(async()=>{const snapshot=copy(score);const saved=record?await api('projects/'+record.id,'PUT',{version:record.version,score:snapshot}):await api('projects','POST',snapshot);record=saved;dirty=JSON.stringify(score)!==JSON.stringify(snapshot);$('save-state').textContent=dirty?'Alterações não salvas':'Projeto salvo · versão '+saved.version;status('Projeto salvo neste Studio.');});
$('score-title').oninput=()=>{score.title=$('score-title').value;changed();};
$('score-bpm').onchange=()=>{const value=Number($('score-bpm').value);if(!Number.isInteger(value)||value<40||value>240||score.bars.length*score.timing.beats_per_bar*60/value>120){$('score-bpm').value=score.timing.bpm;status('Use BPM de 40 a 240 e duração de até 120 segundos.');return;}score.timing.bpm=value;changed();};
$('score-seed').onchange=()=>{const value=Number($('score-seed').value);if(!Number.isInteger(value)||value<0||value>2147483647){$('score-seed').value=score.seed;status('Semente deve ser um inteiro de 0 a 2147483647.');return;}score.seed=value;changed();};
$('bar-label').oninput=()=>{const value=$('bar-label').value;if(value)score.bars[bar].label=value;else delete score.bars[bar].label;changed();};
$('bar-silence').onchange=()=>{const current=score.bars[bar];if($('bar-silence').checked&&Object.values(current.tracks).some(notes=>notes.length)&&!window.confirm('Marcar silêncio absoluto remove as notas deste compasso. Continuar?')){$('bar-silence').checked=false;return;}current.silence=$('bar-silence').checked;if(current.silence)current.tracks={};changed();draw();};
$('bar-select').onchange=()=>{bar=Number($('bar-select').value);draw();};$('prev-bar').onclick=()=>{if(bar>0){bar--;draw();}};$('next-bar').onclick=()=>{if(bar<score.bars.length-1){bar++;draw();}};
$('add-bar').onclick=()=>{if(score.bars.length>=32||(score.bars.length+1)*score.timing.beats_per_bar*60/score.timing.bpm>120){status('Limite: 32 compassos e 120 segundos.');return;}score.bars.push({bar:score.bars.length+1,tracks:{}});bar=score.bars.length-1;changed();draw();};
$('remove-bar').onclick=()=>{if(score.bars.length===1||!window.confirm('Remover este compasso e suas notas?'))return;score.bars.splice(bar,1);score.bars.forEach((item,index)=>item.bar=index+1);bar=Math.min(bar,score.bars.length-1);changed();draw();};
$('play-score').onclick=()=>run(async()=>listen(score));$('export-wav').onclick=()=>run(async()=>{status('Renderizando WAV…');download(await api('render','POST',copy(score)),'wav');status('WAV exportado.');});$('export-json').onclick=()=>run(async()=>{const result=await api('validate','POST',score);download(new Blob([JSON.stringify(result.score,null,2)],{type:'application/json'}),'json');status('Partitura JSON exportada.');});
$('import-home').onclick=$('import-editor').onclick=()=>{if(!busy){$('score-import').value='';$('score-import').click();}};
$('score-import').onchange=()=>run(async()=>{const file=$('score-import').files[0];if(!file)return;if(file.size>262144)throw Error('JSON deve ter até 256 KiB.');let value;try{value=JSON.parse(await file.text());}catch{throw Error('Arquivo JSON inválido.');}const result=await api('validate','POST',value);if(await leave()){editor(result.score);status('Partitura importada. Salve para adicioná-la à coleção.');}});
$('project-search').oninput=$('project-sort').onchange=projectCards;
window.addEventListener('beforeunload',event=>{if(dirty){event.preventDefault();event.returnValue='';}});
window.addEventListener('hashchange',()=>{if(location.hash==='#home'&&!$('lab-editor').hidden)run(async()=>{if(await leave()){dirty=false;stop();$('lab-home').hidden=false;$('lab-editor').hidden=true;await list();}else location.hash='editor';});});
function cursor(){if(sounding&&!$('score-audio').paused){const t=sounding.timing;const steps=$('score-audio').currentTime/(60/t.bpm*t.beats_per_bar/t.steps_per_bar);const activeBar=Math.floor(steps/t.steps_per_bar);for(const cell of document.querySelectorAll('.sequence-step'))cell.classList.toggle('playing',activeBar===bar&&Number(cell.dataset.step)===Math.floor(steps)%t.steps_per_bar);}else document.querySelectorAll('.playing').forEach(cell=>cell.classList.remove('playing'));requestAnimationFrame(cursor);}requestAnimationFrame(cursor);
location.hash='home';run(list);
})();
