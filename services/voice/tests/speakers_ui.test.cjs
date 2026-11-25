const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const vm=require('node:vm');
const {test}=require('node:test');
const source=fs.readFileSync(path.join(__dirname,'../static/speakers.js'),'utf8');

function page(){
  class Node{
    constructor(tag='div'){this.tag=tag;this.children=[];this.listeners=new Map();this.currentTime=0;this.readyState=1;this.value='';this.dataset={};this.className='';this.classList={toggle:(key,value)=>{this[key]=value;}};}
    append(...items){items.forEach(item=>{item.parent=this;this.children.push(item);});}
    replaceChildren(...items){this.children=[];this.append(...items);}
    addEventListener(name,callback){this.listeners.set(name,callback);}
    removeEventListener(name){this.listeners.delete(name);}
    removeAttribute(name){delete this[name];}
    setAttribute(name,value){this[name]=value;}
    get selectedOptions(){return this.children.filter(item=>item.selected);}
    closest(tag){return this.tag===tag?this:this.parent?.closest(tag);}
    querySelector(selector){for(const child of this.children){if(child.className?.split(' ').includes(selector.slice(1)))return child;const found=child.querySelector?.(selector);if(found)return found;}return null;}
    pause(){this.paused=true;}play(){this.paused=false;return Promise.resolve();}load(){}click(){this.clicked=true;}scrollIntoView(){}
  }
  const nodes=new Map(),get=id=>{if(!nodes.has(id))nodes.set(id,new Node());return nodes.get(id);};
  const blobs=[],revoked=[],notifications=[],events=[];
  const context=vm.createContext({window:{},document:{getElementById:get,createElement:tag=>new Node(tag),createTextNode:text=>Object.assign(new Node('#text'),{textContent:text}),querySelectorAll:()=>[get('transcriptSpeakerPlayer')],dispatchEvent:event=>events.push(event)},
    Option:function(text,value){this.textContent=text;this.value=value;},Date,JSON,Number,Set,Map,
    CustomEvent:class{constructor(name,options){this.type=name;this.detail=options.detail;}},
    URL:{createObjectURL:blob=>{blobs.push(blob);return `blob:${blobs.length}`;},revokeObjectURL:url=>revoked.push(url)},
    Blob:class{constructor(parts){this.parts=parts;}},setTimeout:callback=>callback(),notify:message=>notifications.push(message)});
  vm.runInContext(source,context);
  return {api:context.window.SpeakerTranscript,get,blobs,revoked,notifications,events};
}
const segment=(i,overrides={})=>({text:`Frase ${i}`,start_seconds:i*4,end_seconds:i*4+3,
  speaker:{status:'unidentified',profile_id:null,label:'Voz não identificada',cosine_similarity:.91,margin:.01},
  human_review:{status:'pending',profile_id:null,label:null},...overrides});
const report=segments=>({text:segments.map(s=>s.text).join(' '),speaker_analysis:{available:true,policy:{minimum_cosine:.86,minimum_margin:.08},segments}});
const select=(screen,id,value,event='change')=>{const target=screen.get(id);target.value=value;target.listeners.get(event)();};
const exported=screen=>{screen.get('downloadTranscriptJsonBtn').listeners.get('click')();return JSON.parse(screen.blobs.at(-1).parts[0]);};
const details=screen=>{const card=screen.get('transcriptSpeakerSegments').children[0],detail=card.children[2];detail.open=true;detail.listeners.get('toggle')();return {card,detail};};

test('profile comparisons require explicit selection and a usable reference',()=>{
  const p=page();p.api.profiles([{value:'profile:maria',label:'Maria',speaker_reference_available:true},{value:'profile:missing',label:'Missing'}]);
  assert.equal(p.api.selection(),null);p.get('identifyTranscriptSpeakers').checked=true;
  assert.match(p.api.selection().error,/Selecione/);const options=p.get('transcriptSpeakerProfiles').children;
  assert.equal(options.length,2);assert.equal(options[1].disabled,true);assert.match(p.get('transcriptMissingReferences').textContent,/Missing/);
  options[0].selected=true;assert.deepEqual(Array.from(p.api.selection().ids),['maria']);
});
test('operator can declare several selected profiles as references of one named speaker',()=>{
  const p=page();p.api.profiles([{value:'profile:one',label:'Perfil 1',speaker_reference_available:true},{value:'profile:two',label:'Perfil 2',speaker_reference_available:true}]);
  p.get('identifyTranscriptSpeakers').checked=true;p.get('transcriptSpeakerProfiles').children.forEach(o=>o.selected=true);
  p.get('transcriptSpeakerProfiles').listeners.get('change')();
  p.get('transcriptSpeakerNames').children.forEach(row=>{const input=row.children[0];input.value=' José  Pedro ';input.listeners.get('input')();});
  assert.equal(p.api.selection().names.one,'José Pedro');assert.equal(p.api.selection().names.two,'José Pedro');
});
test('anonymous separation can be requested without enrolling reference profiles',()=>{
  const p=page();p.get('separateTranscriptSpeakers').checked=true;
  assert.equal(p.api.selection().diarize,true);assert.equal(p.api.selection().ids.length,0);
});
test('naming an anonymous group updates its pending speech and preserves individual corrections',()=>{
  const p=page(),data=report([segment(0),segment(1),segment(2)]);
  data.speaker_analysis.diarization={available:true,clusters:[{cluster_id:'voice-1',label:'Voz 1',segment_count:3}]};
  data.speaker_analysis.segments.forEach(s=>s.diarization={cluster_id:'voice-1',label:'Voz 1',status:'estimated'});
  data.speaker_analysis.segments[1].human_review={status:'corrected',profile_id:null,label:'Outra pessoa'};
  p.api.render(data,null,[]);
  assert.match(p.get('transcriptSpeakersStatus').textContent,/1 grupo de voz/);
  const group=p.get('transcriptAnonymousGroups').children[0];group.children[2].value='Leandro';group.children[3].onclick();
  assert.equal(data.speaker_analysis.segments[0].human_review.label,'Leandro');
  assert.equal(data.speaker_analysis.segments[1].human_review.label,'Outra pessoa');
  assert.equal(data.speaker_analysis.segments[2].human_review.group_id,'voice-1');
  assert.equal(data.speaker_analysis.segments[0].speaker.status,'unidentified');
  assert.match(exported(p).srt,/Leandro/);
});
test('zero suggestions and ambiguous matches are explicit even with a high cosine',()=>{
  const p=page();p.api.render(report([segment(0),segment(1)]),null,[{profile_id:'a',label:'Referência A'},{profile_id:'b',label:'Referência B'}]);
  assert.match(p.get('transcriptSpeakersStatus').textContent,/Nenhuma voz/);
  assert.equal(p.get('transcriptSpeakerStats').children[1].children[0].textContent,'0');
  assert.match(p.get('transcriptSpeakerDiagnostics').textContent,/2: sem diferença suficiente/);
  assert.match(p.get('transcriptComparedProfiles').textContent,/Referência A · Referência B/);
  assert.equal(p.get('transcriptVoiceFilter').disabled,true);
});
test('reading groups reduce fragmentation and pagination bounds long meeting DOM',()=>{
  const p=page(),data=report(Array.from({length:1000},(_,i)=>segment(i)));p.api.render(data,null,[]);
  const blocks=p.get('transcriptSpeakerSegments').children;assert.equal(blocks.length,12);
  assert.ok(blocks[0].children[1].children.length>1);
  assert.equal(blocks[0].children[2].children.length,1,'detailed controls should be lazy');
  p.get('transcriptNextPage').listeners.get('click')();assert.match(p.get('transcriptPageLabel').textContent,/Página 2/);
  select(p,'transcriptSearch','Frase 999','input');assert.match(p.get('transcriptReviewResults').textContent,/1 de 1000/);
  assert.equal(exported(p).speaker_analysis.segments.length,1000,'filters must not truncate exports');
});
test('speaker changes remain separate and voice/status filters find automatic suggestions',()=>{
  const p=page();p.api.render(report([segment(0,{speaker:{status:'suggested',profile_id:'maria',label:'Maria'}}),segment(1)]),null,[]);
  assert.equal(p.get('transcriptSpeakerSegments').children.length,2);
  assert.match(p.get('transcriptSpeakersStatus').textContent,/1 voz/);
  select(p,'transcriptStatusFilter','suggested');assert.match(p.get('transcriptReviewResults').textContent,/1 de 2/);
  p.get('transcriptSpeakerVoices').children[0].onclick();assert.equal(p.get('transcriptVoiceFilter').value,'maria');
});
test('human correction updates exports without overwriting automatic evidence',()=>{
  const p=page();let srt='';const original=segment(0,{start_seconds:59.9996,end_seconds:62,speaker:{status:'suggested',profile_id:'maria',label:'Maria'}}),data=report([original]);
  p.api.render(data,{name:'audio.mp4'},[{profile_id:'maria',label:'Maria'},{profile_id:'joao',label:'João'}],value=>srt=value);
  assert.match(srt,/00:01:00,000/);assert.match(srt,/Possível: Maria/);
  const {card,detail}=details(p);card.children[1].children[0].onclick();assert.equal(p.get('transcriptSpeakerPlayer').currentTime,59.9996);
  const review=detail.children[1].children[2];review.value='joao';review.onchange();
  assert.match(srt,/João: Frase/);assert.equal(original.speaker.profile_id,'maria');assert.equal(original.human_review.status,'corrected');
  assert.equal(p.get('transcriptSpeakerStats').children[3].children[0].textContent,'1');
  assert.equal(exported(p).speaker_analysis.segments[0].human_review.profile_id,'joao');
  p.api.clear();assert.equal(p.get('transcriptSpeakersResult').hidden,true);assert.ok(p.revoked.includes('blob:1'));
});
test('imported SRT is reviewable but names are not promoted to recognition evidence',async()=>{
  const p=page();await p.api.importFile({name:'meeting.srt',size:120,text:async()=> '1\n00:00:01,000 --> 00:00:03,000\nPossível: Maria: Olá.\n\n2\n00:00:03,000 --> 00:00:05,000\nVoz não identificada: Outra frase.'});
  assert.equal(p.notifications.length,0);assert.match(p.get('transcriptSpeakersStatus').textContent,/não verificável/);
  assert.equal(exported(p).speaker_analysis.segments[0].speaker.status,'unidentified');
  assert.match(exported(p).srt,/Possível: Maria: Olá/);assert.equal(p.events[0].type,'transcript-imported');
});
test('invalid imported files leave the current review intact',async()=>{
  const p=page();p.api.render(report([segment(0)]),null,[]);
  await p.api.importFile({name:'broken.json',size:3,text:async()=> '{}'});
  assert.equal(p.notifications.length,1);assert.equal(exported(p).speaker_analysis.segments.length,1);
});
test('missing times never invent playback positions or subtitle intervals',()=>{
  const p=page();let srt='unexpected';p.api.render(report([segment(0,{start_seconds:null,end_seconds:null})]),{name:'audio'},[],value=>srt=value);
  assert.equal(srt,'');assert.equal(p.get('transcriptSpeakerSegments').children[0].children[1].children[0].disabled,true);
});
test('replacing a pending seek cannot play an earlier selection',()=>{
  const p=page(),data=report([segment(0),segment(1)]);p.api.render(data,{name:'audio'},[]);
  const player=p.get('transcriptSpeakerPlayer');player.readyState=0;
  const phrases=p.get('transcriptSpeakerSegments').children[0].children[1].children.filter(child=>child.tag==='button');
  phrases[0].onclick();phrases[1].onclick();player.listeners.get('loadedmetadata')();assert.equal(player.currentTime,4);
});
