const assert=require('node:assert/strict');
const fs=require('node:fs');
const path=require('node:path');
const vm=require('node:vm');
const {test}=require('node:test');
const source=fs.readFileSync(path.join(__dirname,'../static/fidelity.js'),'utf8');

function page(){
  class Node{
    constructor(){this.children=[];this.hidden=true;this.value='';this.listeners=new Map();this.src='';this.readyState=1;this.currentTime=0;}
    append(...children){this.children.push(...children);}
    replaceChildren(...children){this.children=children;}
    setAttribute(name,value){this[name]=value;}
    getAttribute(name){return this[name];}
    addEventListener(name,callback){this.listeners.set(name,callback);}
    removeEventListener(name,callback){if(this.listeners.get(name)===callback)this.listeners.delete(name);}
    pause(){this.paused=true;}
    play(){this.paused=false;return Promise.resolve();}
    scrollIntoView(){}
  }
  const nodes=new Map();const get=key=>{if(!nodes.has(key))nodes.set(key,new Node());return nodes.get(key);};
  const context=vm.createContext({$:get,document:{createElement:()=>new Node(),querySelectorAll:()=>[get('#other'),get('#fidelityPlayer')]},
    Option:function(text,value){this.textContent=text;this.value=value;},notify:()=>{},errorMessage:async()=> 'error'});
  vm.runInContext(source,context);
  return {context,get};
}

test('zero WER still offers word listening and unresolved pronunciation language',()=>{
  const screen=page();
  const report={generation_id:'generation',status:'complete',segments:[{segment_index:0,start_seconds:0,end_seconds:2,
    expected_text:'Controle',recognized_text:'controle',metrics:{wer:0,cer:0,substitutions:0,deletions:0,insertions:0},differences:[],
    alignment:[{expected:'controle',recognized:'controle',localization_basis:'asr_word_estimate',interval:{start_seconds:.2,end_seconds:1}}],human_review:{status:'pending',notes:''}}]};
  screen.context.renderFidelity(report);
  const card=screen.get('#fidelitySegments').children[0];
  assert.ok(card.children.some(node=>node.textContent?.includes('Pronúncia permanece não resolvida')));
  const detail=card.children.find(node=>node.children[0]?.textContent?.includes('reconhecidas sem divergência'));
  const word=detail.children[1].children[0];
  word.onclick();
  assert.equal(screen.get('#fidelityPlayer').currentTime,.2);
  assert.equal(screen.get('#other').paused,true);
  screen.get('#fidelityPlayer').currentTime=1.1;
  screen.get('#fidelityPlayer').listeners.get('timeupdate')();
  assert.equal(screen.get('#fidelityPlayer').paused,true);
});

test('switching intervals cancels pending seeks from previous selections',()=>{
  const screen=page();const player=screen.get('#fidelityPlayer');player.readyState=0;
  screen.context.fidelityListen(player,'/audio.wav',1,2);
  screen.context.fidelityListen(player,'/audio.wav',4,5);
  player.listeners.get('loadedmetadata')();
  assert.equal(player.currentTime,4);
});

test('zero WER does not enable approval before saved human listening reviews',()=>{
  const screen=page();
  const report={generation_id:'g',status:'complete',segments:[{human_review:{status:'pending'}}]};
  screen.context.updateFidelityApproval(report);
  assert.equal(screen.get('#approveFidelity').disabled,true);
  report.segments[0].human_review.status='no_issue_heard';
  screen.context.updateFidelityApproval(report);
  assert.equal(screen.get('#approveFidelity').disabled,false);
  report.human_approval={status:'approved_by_operator'};
  screen.context.updateFidelityApproval(report);
  assert.equal(screen.get('#approveFidelity').disabled,true);
  assert.match(screen.get('#fidelityApprovalStatus').textContent,/pelo operador/);
});


test('divergences get a visible summary and word details stay collapsed',()=>{
  const screen=page();
  screen.context.renderFidelity({generation_id:'g',status:'complete',segments:[{
    segment_index:0,start_seconds:0,end_seconds:3.84,expected_text:'Olá',recognized_text:'manejo',
    metrics:{wer:1,cer:1,substitutions:1,deletions:0,insertions:0},
    differences:[{operation:'substitution',expected:'Olá',recognized:'manejo',
      interval:{start_seconds:0,end_seconds:1},localization_basis:'asr_word_estimate'}],
    human_review:{status:'pending',notes:''}
  }]});
  assert.match(screen.get('#fidelityStatus').textContent,/divergências em 1 de 1 trechos/);
  assert.match(screen.get('#fidelityStatus').className,/needs-review/);
  const card=screen.get('#fidelitySegments').children[0];
  const details=card.children.find(node=>node.className==='fidelity-differences');
  assert.ok(details);
  assert.equal(details.open,undefined);
  assert.equal(screen.get('#approveFidelity').disabled,true);
});
