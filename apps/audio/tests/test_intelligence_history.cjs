const {chromium} = require(process.env.PLAYWRIGHT_MODULE || require('node:path').resolve('var/tests/browser-review/node_modules/playwright'));
const assert = require('node:assert/strict');

(async () => {
  const browser = await chromium.launch({headless:true, executablePath:process.env.CHROMIUM_EXECUTABLE});
  const page = await browser.newPage({viewport:{width:1440,height:900}});
  const errors=[]; page.on('pageerror', error => errors.push(error.message));
  const root=process.env.INTELLIGENCE_URL || 'http://127.0.0.1:18013/audio-intelligence.html';
  let mode='dsp';
  await page.route('**/api/sound-lab/intelligence/**', async route => {
    const url=new URL(route.request().url());
    if(url.pathname.endsWith('/status')) return route.fulfill({json:{available:true,busy:false,resident_process:false}});
    if(url.pathname.endsWith('/analyze')) {mode=route.request().headers()['x-sis-mode'];return route.fulfill({status:202,json:{state:'running'}});}
    if(url.pathname.endsWith('/result')) {
      return route.fulfill({json:{schema:'sis.audio-ir/1.0',source_sha256:'a'.repeat(64),uncertainties:[],extensions:{},
        evidence:{duration_s:1,dominant_hz:1000,centroid_hz:1000,rms_linear:.1,peak_linear:.5,sample_rate_hz:48000,fft_bin_hz:48,waveform_peak:[.5],energy_bands:{bass:0},diagnostics:{clipping_ratio:0,silence_ratio:0,transient_count:1,dynamic_range_db:14}},
        semantic:mode==='semantic'?{state:'complete',text:'Tom de teste',elapsed_s:.5,peak_allocated_gib:0}:{state:'not_requested'}}});
    }
    return route.fulfill({status:404,json:{error:'NOT_FOUND'}});
  });
  await page.goto(root);
  const samples=48000, wav=Buffer.alloc(44+samples*2);
  wav.write('RIFF');wav.writeUInt32LE(wav.length-8,4);wav.write('WAVEfmt ',8);wav.writeUInt32LE(16,16);wav.writeUInt16LE(1,20);wav.writeUInt16LE(1,22);wav.writeUInt32LE(48000,24);wav.writeUInt32LE(96000,28);wav.writeUInt16LE(2,32);wav.writeUInt16LE(16,34);wav.write('data',36);wav.writeUInt32LE(samples*2,40);
  for(let i=0;i<samples;i++)wav.writeInt16LE(Math.round(8000*Math.sin(2*Math.PI*1000*i/48000)),44+i*2);
  await page.locator('#audio-file').setInputFiles({name:'resume.wav',mimeType:'audio/wav',buffer:wav});
  await page.waitForFunction(()=>document.getElementById('history-status').textContent.includes('salvo'));
  await page.locator('[data-window=audio-editing]').click();await page.locator('#gain-control').fill('6');await page.locator('#gain-control').dispatchEvent('change');
  await page.locator('#window-audio-editing .window-titlebar button').click();
  await page.locator('[data-window=audio-analysis]').click();await page.locator('#dsp').click();
  await page.waitForFunction(()=>document.getElementById('studio-status').textContent.includes('concluída'));
  await page.locator('#prompt').fill('Que som é este?');await page.locator('#semantic').click();
  await page.waitForFunction(()=>document.getElementById('studio-status').textContent.includes('concluída'));
  await page.reload();await page.locator('[data-window=audio-history]').click();
  await page.waitForFunction(()=>document.querySelectorAll('.history-entry').length===1);
  assert(await page.locator('.sidebar').isVisible());
  assert.match(await page.locator('.history-entry').textContent(),/resume.wav.*2 análise/s);
  await page.locator('.history-entry button', {hasText:'Abrir e continuar'}).click();
  await page.waitForFunction(()=>document.getElementById('file-info').textContent.includes('resume.wav'));
  assert.equal(await page.locator('#gain-control').inputValue(),'6');
  assert.match(await page.locator('#metrics').textContent(),/1000/);
  assert(await page.locator('#realtime-play').isEnabled());
  await page.locator('#window-audio-history .window-titlebar button').click();
  await page.locator('[data-window=audio-analysis]').click();
  assert(await page.locator('#dsp').isEnabled());
  await page.locator('#window-audio-analysis .window-titlebar button').click();
  page.once('dialog', dialog=>dialog.accept('Projeto retomado'));
  await page.locator('[data-window=audio-history]').click();
  await page.locator('.history-entry button', {hasText:'Renomear'}).click();
  await page.waitForFunction(()=>document.querySelector('.history-entry')?.textContent.includes('Projeto retomado'));
  assert.match(await page.locator('.history-entry').textContent(),/Projeto retomado/);
  await page.locator('.history-entry summary').click();
  const semanticTurn=page.locator('.history-turn').filter({hasText:'Que som é este?'});
  await semanticTurn.locator('button', {hasText:'Continuar pergunta'}).click();
  await page.waitForFunction(()=>document.getElementById('prompt').value==='Que som é este?');
  assert.equal(await page.locator('#prompt').inputValue(),'Que som é este?');
  await page.locator('#window-audio-analysis .window-titlebar button').click();
  await page.locator('.history-entry summary').click();
  page.once('dialog', dialog=>dialog.accept('Pergunta corrigida'));
  await page.locator('.history-turn').last().locator('button', {hasText:'Editar pergunta'}).click();
  await page.waitForFunction(()=>[...document.querySelectorAll('.history-turn')].some(el=>el.textContent.includes('Pergunta corrigida')));
  assert.match(await page.locator('.history-turn').last().textContent(),/Pergunta corrigida/);
  await page.locator('.history-entry summary').click();
  page.once('dialog', dialog=>dialog.accept());
  await page.locator('.history-turn').last().locator('button', {hasText:'Excluir análise'}).click();
  await page.waitForFunction(()=>document.querySelector('.history-entry')?.textContent.includes('1 análise'));
  assert.match(await page.locator('.history-entry').textContent(),/1 análise/);
  page.once('dialog', dialog=>dialog.accept());
  await page.getByRole('button', {name:'Excluir',exact:true}).click();
  await page.waitForFunction(()=>document.querySelectorAll('.history-entry').length===0);
  assert.deepEqual(errors,[]);
  await browser.close();
  console.log('PASS: create WAV project, persist edit and DSP, reload/reopen/continue, rename project, edit/delete analysis, delete project, visible sidebar.');
})().catch(error=>{console.error(error);process.exit(1)});
