const {test}=require('node:test');
const assert=require('node:assert/strict');
const {spawnSync}=require('node:child_process');
const path=require('node:path');
const binary=path.resolve(__dirname,'../../../apps/audio/build/sister_media');
function call(command,args=[],env=process.env){const r=spawnSync(binary,[command,...args],{encoding:'utf8',env,timeout:180000});assert.ifError(r.error);return {code:r.status,data:JSON.parse(r.stdout)};}
const inventory=call('inventory');
test('identifies absolute binaries, build and every inventory category',()=>{
 assert.equal(inventory.code,0);assert.ok(path.isAbsolute(inventory.data.ffmpeg.path));assert.match(inventory.data.ffmpeg.version,/ffmpeg version/);
 assert.match(inventory.data.ffmpeg.build_configuration,/configuration:/);
 for(const name of ['encoders','decoders','filters','formats','hwaccels'])assert.ok(inventory.data[name].length>0,name);
});
test('explicit executable configuration never silently uses PATH on invalid config',()=>{
 const result=call('resolve',[],{...process.env,SISTER_MEDIA_FFMPEG:'/nonexistent/sister-ffmpeg'});assert.equal(result.code,1);
});
test('rejects codec/container mismatch instead of changing requested format',()=>{
 assert.equal(call('select',[JSON.stringify({container:'webm',codec:'h264',acceleration:'cpu'})]).code,1);
});
test('libx264-specific real encoding and decode validation',(t)=>{
 if(!inventory.data.encoders.includes('libx264')){t.skip('ENVIRONMENT: libx264 is not compiled into selected FFmpeg');return;}
 const result=call('select',[JSON.stringify({container:'mp4',codec:'h264',encoder:'libx264',acceleration:'cpu'})]);
 assert.equal(result.code,0,JSON.stringify(result.data));assert.equal(result.data.encoder,'libx264');assert.equal(result.data.sample.validation.valid,true);
});
test('CPU AV1 real encoding, requested codec preserved',(t)=>{
 const result=call('select',[JSON.stringify({container:'mp4',codec:'av1',acceleration:'cpu'})]);
 if(result.code===77){t.skip('ENVIRONMENT: no validated CPU AV1 encoder');return;}
 assert.equal(result.code,0,JSON.stringify(result.data));assert.equal(result.data.codec,'av1');assert.equal(result.data.device,'');assert.equal(result.data.sample.validation.valid,true);
});
for(const device of inventory.data.devices){test(`VA-API ${device.vendor} ${device.path}: encode and decode actual AV1 file`,t=>{
 const result=call('select',[JSON.stringify({container:'mp4',codec:'av1',acceleration:'gpu',device:device.path})]);
 if(result.code===77){t.skip('ENVIRONMENT: device/driver does not provide validated AV1 encoding');return;}
 assert.equal(result.code,0,JSON.stringify(result.data));assert.equal(result.data.device,device.path);assert.equal(result.data.sample.validation.valid,true);
});}
test('explicit libx264 request cannot be satisfied by a different codec/encoder',()=>{
 const result=call('select',[JSON.stringify({container:'mp4',codec:'h264',encoder:'libx264',acceleration:'cpu'})]);
 if(!inventory.data.encoders.includes('libx264'))assert.equal(result.code,77);else {assert.equal(result.code,0);assert.equal(result.data.encoder,'libx264');}
});
test('audio formats use the same real probe and output validation',t=>{
 for(const [codec,container] of [['vorbis','ogg'],['mp3','mp3'],['aac','mp4'],['pcm_s24le','wav']]){
  const result=call('select',[JSON.stringify({media_type:'audio',container,codec,acceleration:'cpu'})]);
  if(result.code===77){t.diagnostic(`ENVIRONMENT: ${codec} unavailable`);continue;}
  assert.equal(result.code,0,JSON.stringify(result.data));assert.equal(result.data.codec,codec);assert.equal(result.data.sample.validation.valid,true);
 }
});
test('GPU-only mode cannot silently fall back to CPU',()=>{
 const result=call('select',[JSON.stringify({container:'mp4',codec:'av1',acceleration:'gpu',device:'/dev/dri/nonexistent'})]);assert.equal(result.code,77);
});
