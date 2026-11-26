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
  return {api:context.window.SpeakerTranscript,get,blobs,revoked,notifications,events,context};
}
const segment=(i,overrides={})=>({text:`Frase ${i}`,start_seconds:i*4,end_seconds:i*4+3,
  speaker:{status:'unidentified',profile_id:null,label:'Voz não identificada',cosine_similarity:.91,margin:.01},
  human_review:{status:'pending',profile_id:null,label:null},...overrides});
const report=segments=>({text:segments.map(s=>s.text).join(' '),speaker_analysis:{available:true,policy:{minimum_cosine:.86,minimum_margin:.08},segments}});
const select=(screen,id,value,event='change')=>{const target=screen.get(id);target.value=value;target.listeners.get(event)();};
const exported=screen=>{screen.get('downloadTranscriptJsonBtn').listeners.get('click')();return JSON.parse(screen.blobs.at(-1).parts[0]);};
test('author name can be assigned without enrolled voice profiles and survives JSON export',()=>{
  const p=page();p.api.render(report([segment(0)]),null,[],()=>{});
  const card=p.get('transcriptSpeakerSegments').children[0];
  card.children[0].children[2].onclick();
  const row=card.children[2].children[1];
  row.children[4].value='Pessoa seis';row.children[5].onclick();
  const saved=exported(p).speaker_analysis.segments[0];
  assert.equal(saved.human_review.label,'Pessoa seis');
  assert.equal(saved.human_review.status,'corrected');
  assert.equal(saved.speaker.status,'unidentified');
});
test('SRT with reversed times retains text without invented intervals and skips empty captions',()=>{
  const p=page();
  const data=p.api.validate(p.api.parseSrt('1\n00:00:05,000 --> 00:00:03,000\nPreservar texto\n\n2\n00:00:07,000 --> 00:00:08,000\n'));
  assert.equal(data.speaker_analysis.segments.length,1);
  assert.equal(data.speaker_analysis.segments[0].start_seconds,null);
  assert.equal(data.speaker_analysis.segments[0].text,'Preservar texto');
});
test('human review splits mixed speech between Marcos and Carla without changing text or times',()=>{
  const p=page(),original=segment(0,{text:'unidade da Embrapa? Gente, eu posso estar confundindo tudo, né?',start_seconds:332.58,end_seconds:336.14});
  p.api.render(report([original]),null,[]);
  const card=p.get('transcriptSpeakerSegments').children[0];card.children[0].children[2].onclick();
  const split=card.children[2].children[1].children[6];
  split.children[2].value='Embrapa?';split.children[3].value='Marcos Borba';split.children[4].value='Carla';split.children[5].onclick();
  const data=exported(p),saved=data.speaker_analysis.segments[0];
  assert.equal(saved.text,original.text);assert.equal(saved.start_seconds,332.58);assert.equal(saved.end_seconds,336.14);
  assert.equal(saved.human_review.parts[0].label,'Marcos Borba');assert.equal(saved.human_review.parts[1].label,'Carla');
  assert.match(data.srt,/Marcos Borba: unidade da Embrapa\? Carla: Gente/);
  assert.equal(saved.speaker.status,'unidentified');p.api.validate(data);
  saved.human_review.parts[0].text='changed original';assert.throws(()=>p.api.validate(data),/Divisão de autoria inválida/);
});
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
test('expected count is explicit and rejects invalid or disabled separation',()=>{
  const p=page();p.get('separateTranscriptSpeakers').checked=true;p.get('expectedTranscriptSpeakers').value='6';
  assert.equal(p.api.selection().expected_speakers,6);
  p.get('expectedTranscriptSpeakers').value='6.5';assert.ok(p.api.selection().error);
  p.get('expectedTranscriptSpeakers').value='6';p.get('separateTranscriptSpeakers').checked=false;assert.ok(p.api.selection().error);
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
test('turn-based groups use representative samples, name consistent speech only, and expose exceptions',()=>{
  const p=page(),data=report([segment(0),segment(1),segment(2),segment(3)]);
  data.speaker_analysis.diarization={available:true,speaker_turn_boundaries:true,clusters:[{cluster_id:'voice-1',label:'Voz 1',sample_segment_indices:[1]}]};
  data.speaker_analysis.segments.forEach((s,i)=>s.diarization={cluster_id:i===3?null:'voice-1',label:'Voz 1',status:'estimated',review_recommended:i>=2});
  p.api.render(data,{name:'audio'},[]);
  const card=p.get('transcriptAnonymousGroups').children[0];card.children[1].onclick();
  assert.equal(p.get('transcriptSpeakerPlayer').currentTime,4,'representative sample is preferred over first occurrence');
  card.children[2].value='Carla';card.children[3].onclick();
  const all=exported(p).speaker_analysis.segments;
  assert.equal(all[0].human_review.label,'Carla');assert.equal(all[1].human_review.label,'Carla');
  assert.equal(all[2].human_review.status,'pending');assert.equal(all[3].human_review.status,'pending');
  p.get('reviewTranscriptExceptions').listeners.get('click')();assert.match(p.get('transcriptReviewResults').textContent,/2 de 4/);
  assert.equal(p.get('transcriptGroupFilter').value,'all');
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
test('listening to a saved group asks for original audio and plays chosen speech after selection',()=>{
  const p=page(),data=report([segment(0,{start_seconds:12,end_seconds:15})]);
  data.speaker_analysis.diarization={available:true,clusters:[{cluster_id:'voice-1',label:'Voz 1'}]};
  data.speaker_analysis.segments[0].diarization={cluster_id:'voice-1',label:'Voz 1',status:'estimated'};
  p.api.render(data,null,[]);
  const button=p.get('transcriptAnonymousGroups').children[0].children[1];
  assert.equal(button.disabled,false);assert.match(button.textContent,/Ouvir primeira fala/);
  button.onclick();assert.equal(p.get('attachTranscriptAudio').clicked,true);
  const player=p.get('transcriptSpeakerPlayer');player.readyState=0;
  p.get('attachTranscriptAudio').listeners.get('change')({target:{files:[{name:'reunião.mp4'}]}});
  player.listeners.get('loadedmetadata')();
  assert.equal(player.currentTime,12);assert.equal(player.paused,false);
  player.currentTime=15;player.listeners.get('timeupdate')();assert.equal(player.paused,true);
});
test('replacing report clears pending listening and decode errors explain failure',()=>{
  const p=page();p.api.render(report([segment(0)]),null,[]);
  p.get('transcriptSpeakerSegments').children[0].children[1].children[0].onclick();
  p.api.render(report([segment(1)]),null,[]);
  p.get('attachTranscriptAudio').listeners.get('change')({target:{files:[{name:'other.mp4'}]}});
  const player=p.get('transcriptSpeakerPlayer');assert.equal(player.paused,true);
  player.listeners.get('error')();assert.match(p.notifications.at(-1),/Não foi possível abrir o áudio/);
});
test('saved audio opens directly and several group excerpts can be heard before naming',()=>{
  const p=page(),data=report([segment(0),segment(1),segment(2)]);
  data.saved_job_id='00000000-0000-4000-8000-000000000003';
  data.speaker_analysis.diarization={available:true,clusters:[{cluster_id:'voice-1',label:'Voz 1'}]};
  data.speaker_analysis.segments.forEach(s=>s.diarization={cluster_id:'voice-1',label:'Voz 1',status:'estimated'});
  p.api.render(data,null,[]);
  const player=p.get('transcriptSpeakerPlayer'),card=p.get('transcriptAnonymousGroups').children[0];
  assert.equal(player.src,'/api/transcription-jobs/'+data.saved_job_id+'/audio');
  card.children[1].onclick();assert.equal(player.paused,false);
  assert.notEqual(p.get('attachTranscriptAudio').clicked,true);
  const samples=card.children[5];samples.open=true;samples.listeners.get('toggle')();
  samples.children[2].children[0].onclick();assert.equal(player.currentTime,4);
  samples.children[3].children[0].onclick();assert.equal(player.currentTime,8);
  card.children[2].value='Carla';card.children[3].onclick();
  assert.equal(exported(p).speaker_analysis.segments[0].human_review.label,'Carla');
});

test('repeated author across acoustic groups does not count as different people',()=>{
  const p=page(),data=report([
    segment(0,{human_review:{status:'corrected',label:'Carla'}}),
    segment(1,{human_review:{status:'corrected',label:' CARLA '}}),
    segment(2,{human_review:{status:'corrected',label:'Marcos Borba'}}),
    segment(3)
  ]);
  data.speaker_analysis.diarization={speaker_turn_boundaries:true,expected_speakers:6,clusters:[]};
  p.api.render(data,null,[]);
  assert.match(p.get('transcriptSpeakersStatus').textContent,/2 autores distintos indicados por você de 6 participantes informados/);
  assert.match(p.get('transcriptSpeakersStatus').textContent,/não comprovam que todos os participantes foram separados/);
  assert.equal(p.get('transcriptSpeakerStats').children[1].children[1].textContent,'grupos acústicos (não pessoas)');
});

test('reference samples require explicit listening confirmation and do not infer names from a group',()=>{
  const p=page(),data=report([segment(0)]);data.saved_job_id='00000000-0000-4000-8000-000000000001';data.audio_seconds=100;
  p.api.render(data,null,[]);
  p.get('transcriptReferenceName').value='Carla';p.get('transcriptReferenceStart').value='00:10';p.get('transcriptReferenceEnd').value='00:16';
  p.get('transcriptReferenceAdd').listeners.get('click')();
  assert.equal(exported(p).speaker_analysis.confirmed_references,undefined);
  p.get('transcriptReferenceConfirmed').checked=true;p.get('transcriptReferenceAdd').listeners.get('click')();
  let refs=exported(p).speaker_analysis.confirmed_references;assert.equal(refs.length,1);assert.equal(refs[0].start_seconds,10);
  assert.equal(p.get('transcriptReferenceConfirmed').checked,false);
  p.get('transcriptReferenceConfirmed').checked=true;p.get('transcriptReferenceAdd').listeners.get('click')();
  assert.equal(exported(p).speaker_analysis.confirmed_references.length,1);
  assert.match(p.notifications.at(-1),/sem sobrepor/);
  p.get('transcriptReferenceStart').value='00:20';p.get('transcriptReferenceEnd').value='00:26';p.get('transcriptReferenceName').value=' CARLA ';
  p.get('transcriptReferenceConfirmed').checked=true;p.get('transcriptReferenceAdd').listeners.get('click')();
  refs=exported(p).speaker_analysis.confirmed_references;assert.equal(refs.length,2);assert.equal(refs[1].label,'Carla');
  assert.equal(p.get('identifyTranscriptReferences').disabled,true); // A competing participant is still missing.
});

test('reference bulk confirmation replaces old group labels but preserves individual corrections',()=>{
  const p=page(),suggestion={status:'suggested',label:'Hélio',reason:'matched_reference',cosine_similarity:.9,margin:.3};
  const data=report([
    segment(0,{reference_identity:suggestion,human_review:{status:'corrected',label:'Alberi',group_id:'voice-1'}}),
    segment(1,{reference_identity:suggestion,human_review:{status:'corrected',label:'Carla'}}),
    segment(2,{reference_identity:suggestion})
  ]);
  data.speaker_analysis.reference_identification={people:[{label:'Hélio',reason:'ready'}],suggested_segments:3,pending_segments:0};
  p.api.render(data,null,[]);
  const card=p.get('transcriptIdentityGroups').children[0];card.children.find(n=>n.textContent==='Confirmar sugestões desta pessoa').onclick();
  const saved=exported(p).speaker_analysis.segments;
  assert.equal(saved[0].human_review.label,'Hélio');assert.equal(saved[1].human_review.label,'Carla');assert.equal(saved[2].human_review.label,'Hélio');
  assert.equal(saved[0].reference_identity.status,'suggested');
});

test('saving review uses versioned local endpoint and identification waits for a successful save',async()=>{
  const p=page(),data=report([segment(0)]);data.saved_job_id='00000000-0000-4000-8000-000000000001';data.review_version=4;
  data.speaker_analysis.confirmed_references=[{label:'Ana',start_seconds:2,end_seconds:5,confirmed:true}];
  p.api.render(data,null,[]);let request;
  p.context.fetch=async(url,options)=>{request={url,...options};return {ok:true,json:async()=>({version:5})};};
  await p.get('saveTranscriptReview').listeners.get('click')();
  assert.equal(request.method,'PUT');assert.match(request.url,/\/review$/);
  const body=JSON.parse(request.body);assert.equal(body.version,4);assert.equal(body.references[0].label,'Ana');assert.equal(body.speaker_analysis,undefined);
  assert.equal(exported(p).review_version,5);assert.match(p.get('transcriptReviewSaveStatus').textContent,/salvas/);
  p.context.fetch=async()=>({ok:false,json:async()=>({detail:'Outra aba salvou revisão'})});
  await p.get('identifyTranscriptReferences').listeners.get('click')();
  assert.equal(p.events.filter(e=>e.type==='transcript-identify').length,0);assert.match(p.notifications.at(-1),/Outra aba/);
});

test('reference listening contexts find words split across acoustic groups without naming a voice',()=>{
  const p=page(),data=report([
    segment(0,{text:'carbono',start_seconds:1309.9,end_seconds:1310.6,diarization:{cluster_id:'voice-1',label:'Voz 1'}}),
    segment(1,{text:' nativo, né?',start_seconds:1311.1,end_seconds:1312.9,diarization:{cluster_id:'voice-2',label:'Voz 2'}}),
    segment(2,{text:'Outra fala',start_seconds:1600,end_seconds:1604})
  ]);data.audio_seconds=1700;data.saved_job_id='00000000-0000-4000-8000-000000000001';
  p.api.render(data,null,[]);
  select(p,'transcriptReferenceSearch','carbono nativo','input');
  const candidate=p.get('transcriptReferenceCandidates').children[0];assert.match(candidate.children[1].textContent,/carbono nativo/);
  candidate.children[0].onclick();
  assert.equal(p.get('transcriptSpeakerPlayer').currentTime,1309.9);
  assert.equal(p.get('transcriptReferenceStart').value,'1309.9');assert.equal(p.get('transcriptReferenceEnd').value,'1312.9');
  assert.equal(p.get('transcriptReferenceName').value,'');assert.equal(p.get('transcriptReferenceConfirmed').checked,false);
  const saved=exported(p);assert.equal(saved.speaker_analysis.confirmed_references,undefined);
  assert.equal(saved.speaker_analysis.segments[0].diarization.cluster_id,'voice-1');
  assert.equal(saved.speaker_analysis.segments[1].diarization.cluster_id,'voice-2');
  select(p,'transcriptReferencePeriod','1500');assert.match(p.get('transcriptReferenceCandidates').children[0].textContent,/Nenhuma/);
});

test('context suggestions remain tentative in TXT and never confirm an author',()=>{
  const p=page(),original=segment(0,{start_seconds:null,end_seconds:null,context_suggestion:{label:'Carla',cluster_id:'voice-1',review_required:true,acoustic_identification:false}});
  p.api.render(report([original]),null,[]);
  p.get('downloadTranscriptReviewBtn').listeners.get('click')();
  assert.match(p.blobs.at(-1).parts[0],/Possível: Carla \(continuidade; conferir\)/);
  const saved=exported(p).speaker_analysis.segments[0];assert.equal(saved.human_review.status,'pending');assert.equal(saved.start_seconds,null);
  const card=p.get('transcriptSpeakerSegments').children[0];card.children[0].children[2].onclick();
  const row=card.children[2].children[1];row.children[4].value='Marcos';row.children[5].onclick();
  assert.equal(exported(p).speaker_analysis.segments[0].context_suggestion,undefined);
});
