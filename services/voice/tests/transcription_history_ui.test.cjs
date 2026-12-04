const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const {test} = require('node:test');
const source = fs.readFileSync(require('node:path').join(__dirname,'../static/app.js'),'utf8');
const code = source.slice(source.indexOf('function displayTranscription('),source.indexOf('async function monitorTranscription('));
const flush = () => new Promise(resolve => setImmediate(resolve));

test('completed rendering errors are reported as display failures rather than lost connections', async () => {
  const nodes=new Map(),get=id=>{if(!nodes.has(id))nodes.set(id,{files:[],textContent:''});return nodes.get(id);};
  const monitor=source.slice(source.indexOf('async function monitorTranscription('),source.indexOf('$("#cancelTranscription")?.addEventListener'));
  const context=vm.createContext({$:get,refreshTranscriptions:()=>{},sessionStorage:{removeItem:()=>{}},
    displayTranscription:()=>{throw new Error('Rendering fixture');},
    fetch:async()=>({ok:true,json:async()=>({status:'completed',result:{text:'Saved'}})}),
    setTimeout:()=>{throw new Error('Completed execution must not keep polling');}});
  vm.runInContext('let transcriptionJobId="job",transcriptionFile=null,transcriptionSelection=null,transcriptionKeepCurrentResult=false;'+monitor,context);
  await context.monitorTranscription('job');
  assert.match(get('#transcriptionProgressLabel').textContent,/concluída e salva.*Falha ao exibir/);
  assert.doesNotMatch(get('#transcriptionProgressLabel').textContent,/Aguardando conexão/);
  assert.equal(get('#cancelTranscription').disabled,true);
});

test('saved results reopen after refresh without starting inference, and can be deleted', async () => {
  class Node {
    constructor(){this.children=[];this.hidden=true;this.listeners={};this.dataset={};}
    append(...items){this.children.push(...items);}
    replaceChildren(){this.children=[];}
    addEventListener(event,fn){this.listeners[event]=fn;}
    scrollIntoView(){}
  }
  const nodes=new Map(), get=id=>{if(!nodes.has(id))nodes.set(id,new Node());return nodes.get(id);};
  const jobs=[{id:'saved-job',status:'completed',started_at:100}];
  const calls=[];let cleared=0;
  const context=vm.createContext({$:get,Date,confirm:()=>true,renderVoiceView:()=>{},CustomEvent:class{},
    document:{createElement:()=>new Node(),addEventListener:()=>{},dispatchEvent:()=>{}},window:{location:{hash:''},SpeakerTranscript:{clear:()=>cleared++,
      parseSrt:()=>({speaker_analysis:{available:false,segments:[]}}),render:()=>{}}},
    errorMessage:async()=> 'failure',
    fetch:async(url,options={})=>{
      calls.push([url,options.method||'GET']);
      return {ok:true,json:async()=>url==='/api/transcription-jobs'?jobs:{result:{text:'Recovered',srt:'Subtitle',audio_seconds:12}}};
    }});
  vm.runInContext('let currentTranscribedSrt="",currentTranscribeFileName="";'+code,context);
  await flush();
  const row=get('#transcriptionHistory').children[0];
  await row.children.find(child=>child.textContent==='Abrir resultado').listeners.click();
  assert.equal(get('#transcribedFullText').value,'Recovered');
  assert.equal(get('#transcribeResultArea').hidden,false);
  assert.match(get('#transcribeStatusMeta').textContent,/Transcrição concluída/);
  assert.equal(cleared,1);
  await row.children.find(child=>child.textContent==='Excluir').listeners.click();
  assert.ok(calls.some(([,method])=>method==='DELETE'));
  assert.ok(calls.every(([,method])=>method!=='POST'));
});
