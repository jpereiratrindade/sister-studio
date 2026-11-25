const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const {test} = require('node:test');
const source = fs.readFileSync(path.join(__dirname,'../static/speakers.js'),'utf8');

function page() {
  class Node {
    constructor(){this.children=[];this.listeners=new Map();this.currentTime=0;this.value='';}
    append(...items){this.children.push(...items);}
    replaceChildren(...items){this.children=items;}
    addEventListener(name,callback){this.listeners.set(name,callback);}
    removeAttribute(name){delete this[name];}
    get selectedOptions(){return this.children.filter(item=>item.selected);}
    pause(){this.paused=true;}
    play(){this.paused=false;return Promise.resolve();}
    load(){}
    click(){this.clicked=true;}
  }
  const nodes=new Map(), get=id=>{if(!nodes.has(id))nodes.set(id,new Node());return nodes.get(id);};
  const blobs=[], revoked=[];
  const context=vm.createContext({window:{},document:{getElementById:get,createElement:()=>new Node(),querySelectorAll:()=>[get('transcriptSpeakerPlayer')]},
    Option:function(text,value){this.textContent=text;this.value=value;},Date,JSON,Number,Set,
    URL:{createObjectURL:blob=>{blobs.push(blob);return `blob:${blobs.length}`;},revokeObjectURL:url=>revoked.push(url)},
    Blob:class {constructor(parts){this.parts=parts;}},setTimeout:callback=>callback(),notify:()=>{}});
  vm.runInContext(source,context);
  return {api:context.window.SpeakerTranscript,get,blobs,revoked};
}

test('profile matching requires explicit selection and excludes profiles without references',()=>{
  const screen=page();
  screen.api.profiles([{value:'profile:maria',label:'Maria',speaker_reference_available:true},
    {value:'profile:missing',label:'Missing',speaker_reference_available:false}]);
  assert.equal(screen.api.selection(),null);
  screen.get('identifyTranscriptSpeakers').checked=true;
  assert.match(screen.api.selection().error,/Selecione/);
  const options=screen.get('transcriptSpeakerProfiles').children;
  assert.equal(options.length,1);
  options[0].selected=true;
  assert.deepEqual(Array.from(screen.api.selection().ids),['maria']);
});

test('human correction updates SRT and JSON without overwriting suggested identity',()=>{
  const screen=page();let srt='';
  const data={text:'Olá',speaker_analysis:{available:true,segments:[{text:'Olá',start_seconds:59.9996,end_seconds:62,
    speaker:{status:'suggested',profile_id:'maria',label:'Maria'},human_review:{status:'pending',profile_id:null,label:null}}]}};
  screen.api.render(data,{},[{profile_id:'maria',label:'Maria'},{profile_id:'joao',label:'João'}],value=>srt=value);
  assert.match(srt,/00:01:00,000/);
  assert.match(srt,/Possível: Maria/);
  const card=screen.get('transcriptSpeakerSegments').children[0];
  card.children[3].onclick();
  assert.equal(screen.get('transcriptSpeakerPlayer').currentTime,59.9996);
  const select=card.children[4].children[0];
  select.value='joao';select.onchange();
  assert.match(srt,/João: Olá/);
  assert.doesNotMatch(srt,/Possível/);
  assert.equal(data.speaker_analysis.segments[0].speaker.profile_id,'maria');
  assert.equal(data.speaker_analysis.segments[0].human_review.status,'corrected');
  screen.get('downloadTranscriptJsonBtn').listeners.get('click')();
  const exported=JSON.parse(screen.blobs.at(-1).parts[0]);
  assert.equal(exported.speaker_analysis.segments[0].human_review.profile_id,'joao');
  assert.match(exported.srt,/João/);
  screen.api.clear();
  assert.equal(screen.get('transcriptSpeakersResult').hidden,true);
  assert.ok(screen.revoked.includes('blob:1'));
});

test('missing times do not invent playback positions or subtitle intervals',()=>{
  const screen=page();let srt='unexpected';
  screen.api.render({speaker_analysis:{available:false,segments:[{text:'Sem tempo',start_seconds:null,end_seconds:null,
    speaker:{status:'unidentified',profile_id:null,label:'Voz não identificada'},human_review:{status:'pending'}}]}},{},[],value=>srt=value);
  assert.equal(srt,'');
  assert.equal(screen.get('transcriptSpeakerSegments').children[0].children[3].disabled,true);
  assert.match(screen.get('transcriptSpeakersStatus').textContent,/indisponível/);
});
