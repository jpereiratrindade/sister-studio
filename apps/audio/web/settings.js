'use strict';
const byId=id=>document.getElementById(id);
byId('settings-voice').href=`https://${location.hostname}:18043/`;
byId('settings-video').href=`http://${location.hostname}:18014/`;
if(byId('settings-animation'))byId('settings-animation').href=`http://${location.hostname}:18014/animation`;
let report;
function node(tag,text){const n=document.createElement(tag);n.textContent=text;return n;}
function render(data){
 report=data;byId('media-identity').replaceChildren();
 for(const [label,value] of Object.entries(data.ffmpeg)){byId('media-identity').append(node('dt',label),node('dd',value));}
 byId('media-devices').replaceChildren();
 for(const device of data.devices)byId('media-devices').append(node('p',`${device.vendor} · ${device.path} · ${device.accessible?'acesso permitido':'sem permissão'}`));
 if(!data.devices.length)byId('media-devices').append(node('p','Nenhum dispositivo VA-API detectado.'));
 byId('media-results').replaceChildren();
 for(const test of data.tests){const row=node('details',''),title=node('summary',`${test.encoder} · ${test.device||'CPU'} · ${test.status==='available'?'VALIDADO':test.status==='validation_failed'?'FALHA FUNCIONAL':'INDISPONÍVEL'}`);row.append(title,node('pre',JSON.stringify(test,null,2)));byId('media-results').append(row);}
 if(!data.tests.length)byId('media-results').append(node('p','Execute os testes para validar as capacidades anunciadas.'));
 byId('media-inventory').replaceChildren();
 for(const key of ['encoders','decoders','filters','formats','hwaccels']){const detail=node('details','');detail.append(node('summary',`${key} · ${data[key].length}`),node('pre',data[key].join('\n')));byId('media-inventory').append(detail);}
 byId('media-download').disabled=false;
}
async function load(test=false){byId('media-test').disabled=true;byId('media-status').textContent=test?'Codificando amostras locais e verificando arquivos. Isso pode levar alguns minutos…':'Lendo FFmpeg…';try{const response=await fetch(test?'/api/media/diagnose':'/api/media/capabilities',{method:test?'POST':'GET'});const data=await response.json();if(!response.ok)throw Error(data.message||data.error||'Diagnóstico indisponível');render(data);byId('media-status').textContent=test?'Testes concluídos. Consulte resultados por codificador e dispositivo.':'Inventário carregado; testes reais ainda não executados.';}catch(error){byId('media-status').textContent=error.message;}finally{byId('media-test').disabled=false;}}
byId('media-test').onclick=()=>load(true);
byId('media-download').onclick=()=>{const url=URL.createObjectURL(new Blob([JSON.stringify(report,null,2)],{type:'application/json'})),link=node('a','');link.href=url;link.download='sister-media-diagnostic.json';link.click();setTimeout(()=>URL.revokeObjectURL(url),1000);};
load();
