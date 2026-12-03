// Optional full-browser smoke: SISTER_AUDIO_URL, SISTER_PLAYWRIGHT_MODULE and CHROMIUM_EXECUTABLE.
// Uses only synthetic audio and removes its own jobs and imports afterwards.
const {test} = require('node:test');
const assert = require('node:assert/strict');
const {chromium} = require(process.env.SISTER_PLAYWRIGHT_MODULE || 'playwright-core');
const base = process.env.SISTER_AUDIO_URL || 'http://127.0.0.1:18013';
function wave(seconds, amplitude) {
  const rate = 16000, count = rate * seconds, data = Buffer.alloc(44 + count * 2);
  data.write('RIFF'); data.writeUInt32LE(data.length - 8, 4); data.write('WAVEfmt ', 8);
  data.writeUInt32LE(16,16); data.writeUInt16LE(1,20); data.writeUInt16LE(1,22);
  data.writeUInt32LE(rate,24); data.writeUInt32LE(rate*2,28); data.writeUInt16LE(2,32); data.writeUInt16LE(16,34);
  data.write('data',36); data.writeUInt32LE(count*2,40);
  for (let i=0;i<count;i++) data.writeInt16LE(Math.round(amplitude*Math.sin(2*Math.PI*440*i/rate)),44+i*2);
  return data;
}
async function json(response) { assert.ok(response.ok(), await response.text()); return response.json(); }
async function untilTerminal(request, id) {
  for (let i=0;i<300;i++) {
    const state = await json(await request.get(`${base}/api/podcast/jobs/${id}`));
    if (!['queued','running','cancelling'].includes(state.status)) return state;
    await new Promise(resolve => setTimeout(resolve,100));
  }
  throw new Error('Podcast did not finish');
}
test('podcast: upload, edit, refresh, render, range, session scope and cancellation', {timeout:90000}, async () => {
  const browser = await chromium.launch({headless:true, executablePath:process.env.CHROMIUM_EXECUTABLE});
  const context = await browser.newContext({viewport:{width:1400,height:1100}});
  const page = await context.newPage(), errors = [];
  page.on('pageerror', error => errors.push(error.message));
  try {
    await page.goto(`${base}/podcast.html`);
    await page.waitForFunction(() => !document.querySelector('#render').disabled);
    await page.locator('#upload').setInputFiles([
      {name:'Contribuição Ana.wav',mimeType:'audio/wav',buffer:wave(40,1500)},
      {name:'Contribuição Bruno.ogg',mimeType:'audio/ogg',buffer:require('node:child_process').execFileSync('ffmpeg',['-v','error','-f','wav','-i','pipe:0','-c:a','libopus','-f','ogg','pipe:1'],{input:wave(3,15000)})}
    ]);
    await page.waitForFunction(() => document.querySelectorAll('.asset').length === 2);
    await page.getByRole('button',{name:'Adicionar à sequência'}).nth(0).click();
    await page.getByRole('button',{name:'Adicionar à sequência'}).nth(1).click();
    await page.getByLabel('Participante',{exact:true}).nth(0).fill('Ana');
    await page.getByLabel('Participante',{exact:true}).nth(1).fill('Bruno');
    await page.getByLabel('Início (s)',{exact:true}).nth(0).fill('0.5');
    await page.getByLabel('Fim (s)',{exact:true}).nth(0).fill('2.5');
    await page.getByLabel('Fim (s)',{exact:true}).nth(1).fill('3');
    await page.locator('.clip select').selectOption('crossfade');
    await page.getByLabel('Sobreposição (ms)',{exact:true}).fill('100');
    await page.getByRole('button',{name:'Mover contribuição para baixo',exact:true}).nth(0).click();
    await page.getByRole('button',{name:'Mover contribuição para cima',exact:true}).nth(1).click();
    // Adding/restoring clips must load the waveform without a timeline click.
    await page.waitForFunction(() => editor.wave?.buffer.length > 0);
    // Waveform cursor, split continuity and full-recipe undo/redo.
    await page.locator('.timeline-segment').nth(1).click();
    await page.waitForFunction(() => editor.wave?.id === clips[1].asset_id);
    await page.locator('.timeline-segment').first().click();
    await page.waitForFunction(() => editor.wave?.buffer.length > 0);
    const canvas = page.locator('#waveform');
    await canvas.click({position:{x:120,y:60}});
    await page.locator('#wave-zoom').fill('4');
    await page.locator('#split-clip').click();
    assert.equal(await page.locator('.clip').count(),3);
    assert.equal(Number(await page.locator('#sequence-seek').getAttribute('max')),4.9);
    await page.locator('#undo-edit').click();
    assert.equal(await page.locator('.clip').count(),2);
    await page.locator('#redo-edit').click();
    assert.equal(await page.locator('.clip').count(),3);
    await page.locator('#undo-edit').click();
    assert.equal(await page.locator('.clip').count(),2);
    await page.locator('#sequence-play').click();
    await page.waitForFunction(() => Number(document.querySelector('#sequence-seek').value) > .1);
    await page.locator('#sequence-stop').click();
    const paused = Number(await page.locator('#sequence-seek').inputValue());
    await page.waitForTimeout(150);
    assert.equal(Number(await page.locator('#sequence-seek').inputValue()),paused);
    await page.locator('#sequence-seek').fill('1.5');
    await page.locator('#sequence-play').click();
    await page.waitForFunction(() => Number(document.querySelector('#sequence-seek').value) > 1.6);
    await page.locator('#sequence-stop').click();
    await page.locator('#title').fill('Podcast de teste sintético');
    await page.getByRole('button',{name:'Montar e ouvir',exact:true}).click();
    await page.waitForFunction(() => !!sessionStorage.getItem('podcast.job'));
    const id = await page.evaluate(() => sessionStorage.getItem('podcast.job'));
    await page.reload();
    assert.equal(await page.evaluate(() => sessionStorage.getItem('podcast.job')),id);
    await page.waitForFunction(() => editor.wave?.buffer.length > 0);
    await page.locator('#result').waitFor({state:'visible',timeout:35000}).catch(async error => { console.log(await page.locator('#notice').textContent(), await page.locator('#phase').textContent(), await json(await context.request.get(`${base}/api/podcast/jobs/${id}`))); throw error; });
    assert.equal(await page.locator('#cancel').isVisible(),false);
    const report = await json(await context.request.get(`${base}/api/podcast/jobs/${id}/report`));
    assert.ok(Math.abs(report.duration_seconds - 4.9) < .02);
    assert.equal(report.loudness_target_met,true); assert.equal(report.true_peak_target_met,true);
    assert.deepEqual(report.exports,['wav','mp3','ogg']);
    assert.equal(report.contributions[0].participant,'Ana');
    assert.equal((await json(await context.request.get(`${base}/api/podcast/jobs`))).length,1);
    const full = await context.request.get(`${base}/api/podcast/jobs/${id}/wav`);
    const part = await context.request.get(`${base}/api/podcast/jobs/${id}/wav`,{headers:{Range:'bytes=0-1023'}});
    assert.equal(part.status(),206); assert.equal((await part.body()).length,1024);
    assert.deepEqual((await full.body()).subarray(0,1024),await part.body());
    const head = await context.request.head(`${base}/api/podcast/jobs/${id}/wav`);
    assert.equal(Number(head.headers()['content-length']),(await full.body()).length);
    assert.equal((await head.body()).length,0);
    const tail = await context.request.get(`${base}/api/podcast/jobs/${id}/wav`,{headers:{Range:'bytes=-128'}});
    assert.equal(tail.status(),206); assert.deepEqual(await tail.body(),(await full.body()).subarray(-128));
    assert.equal((await context.request.get(`${base}/api/podcast/jobs/${id}/wav`,{headers:{Range:'bytes=9999999999-'}})).status(),416);
    const other = await browser.newContext();
    await json(await other.request.get(`${base}/api/podcast/session`));
    assert.deepEqual(await json(await other.request.get(`${base}/api/podcast/assets`)),[]);
    assert.equal((await other.request.get(`${base}/api/podcast/jobs/${id}`)).status(),404); await other.close();
    assert.equal((await context.request.post(`${base}/api/podcast/jobs`,{headers:{Origin:'http://untrusted.invalid'},data:{}})).status(),403);
    if (process.env.PODCAST_SCREENSHOT) await page.screenshot({path:process.env.PODCAST_SCREENSHOT,fullPage:true});
    await page.setViewportSize({width:390,height:844});
    assert.equal(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth),true);
    await page.locator('#title').fill('Teste de interrupção');
    await page.locator('#render').click();
    await page.waitForFunction(old => sessionStorage.getItem('podcast.job') !== old,id);
    const cancelledId = await page.evaluate(() => sessionStorage.getItem('podcast.job'));
    await page.locator('#cancel').click();
    assert.equal((await untilTerminal(context.request,cancelledId)).status,'cancelled');
    await page.waitForFunction(() => !document.querySelector('#render').disabled);
    // Retrying a cancelled recipe must create a fresh job instead of returning the cancelled one.
    await page.locator('#render').click();
    await page.waitForFunction(old => sessionStorage.getItem('podcast.job') !== old,cancelledId);
    const retriedId = await page.evaluate(() => sessionStorage.getItem('podcast.job'));
    assert.notEqual(retriedId,cancelledId);
    await page.locator('#cancel').click();
    assert.equal((await untilTerminal(context.request,retriedId)).status,'cancelled');
    assert.deepEqual(errors,[]);
    console.log(`Verified: ${report.duration_seconds}s, ${report.after.integrated_lufs} LUFS, ${report.after.true_peak_dbfs} dBTP; exports ${report.exports.join('/')}`);
  } finally {
    const jobs = await json(await context.request.get(`${base}/api/podcast/jobs`));
    for (const job of jobs) {
      if (['queued','running','cancelling'].includes(job.status)) { await context.request.post(`${base}/api/podcast/jobs/${job.id}/cancel`,{data:{}}); await untilTerminal(context.request,job.id); }
      await context.request.delete(`${base}/api/podcast/jobs/${job.id}`);
    }
    for (const asset of await json(await context.request.get(`${base}/api/podcast/assets`))) await context.request.delete(`${base}/api/podcast/assets/${asset.id}`);
    await browser.close();
  }
});
