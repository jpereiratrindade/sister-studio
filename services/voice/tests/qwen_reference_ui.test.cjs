const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const vm=require('node:vm');
const {test}=require('node:test');
const source=fs.readFileSync(path.join(__dirname,'../static/app.js'),'utf8');
const code=source.slice(source.indexOf('let qwenReference=null;'),source.indexOf('function updateEngineState'));

test('profile changes clear confirmation and late reference responses cannot replace the selected profile',async()=>{
 const nodes=new Map();
 const get=key=>{if(!nodes.has(key))nodes.set(key,{hidden:true,checked:true,disabled:false,value:'',textContent:'',pause(){},removeAttribute(name){delete this[name];}});return nodes.get(key);};
 const voice={value:'profile:first'};const engine={value:'qwen3-tts-1.7b-base'};
 const pending=[];
 const context=vm.createContext({$:get,voice,engine,errorMessage:async()=> 'error',fetch:url=>new Promise(resolve=>pending.push({url,resolve}))});
 vm.runInContext(code,context);
 const first=vm.runInContext('refreshQwenReference()',context);
 assert.equal(get('#qwenReferenceConfirmed').checked,false);
 voice.value='profile:second';
 const second=vm.runInContext('refreshQwenReference()',context);
 pending[1].resolve({ok:true,json:async()=>({audio_url:'/second.wav',transcript:'Segundo',duration_seconds:5,audio_sha256:'second'})});
 await second;
 pending[0].resolve({ok:true,json:async()=>({audio_url:'/first.wav',transcript:'Primeiro',duration_seconds:5,audio_sha256:'first'})});
 await first;
 assert.equal(get('#qwenReferenceText').value,'Segundo');
 assert.equal(get('#qwenReferenceAudio').src,'/second.wav');
 assert.equal(get('#qwenReferenceConfirmed').checked,false);
 engine.value='pocket-tts';await vm.runInContext('refreshQwenReference()',context);
 assert.equal(get('#qwenReferencePanel').hidden,true);
});
