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
    await page.locator('#home-new-episode').click();
    await page.locator('#upload').setInputFiles([
      {name:'Contribuição Ana.wav',mimeType:'audio/wav',buffer:wave(40,1500)},
      {name:'Contribuição Bruno.ogg',mimeType:'audio/ogg',buffer:require('node:child_process').execFileSync('ffmpeg',['-v','error','-f','wav','-i','pipe:0','-c:a','libopus','-f','ogg','pipe:1'],{input:wave(3,15000)})}
    ]);
    await page.waitForFunction(() => document.querySelectorAll('.asset').length === 2);
    await page.getByRole('button',{name:'Adicionar à sequência'}).nth(0).click();
    await page.getByRole('button',{name:'Adicionar à sequência'}).nth(1).click();
    assert.equal(await page.locator('#clip-dialog').isVisible(),false);
    await page.locator('.timeline-segment').first().click();
    assert.equal(await page.locator('.clip:visible').count(),1);
    await page.setViewportSize({width:390,height:844});
    assert.equal(await page.locator('#clip-dialog').evaluate(node => node.scrollWidth <= node.clientWidth),true);
    await page.setViewportSize({width:1400,height:1100});
    await page.getByLabel('Participante',{exact:true}).nth(0).fill('Ana');
    await page.getByLabel('Início (s)',{exact:true}).nth(0).fill('0.5');
    await page.getByLabel('Fim (s)',{exact:true}).nth(0).fill('2.5');
    await page.locator('.clip-advanced summary').first().click();
    await page.locator('.clip select').selectOption('crossfade');
    await page.getByLabel('Sobreposição (ms)',{exact:true}).fill('100');
    await page.locator('#close-clip-dialog').click();
    assert.equal(await page.locator('#clip-dialog').isVisible(),false);
    await page.locator('.timeline-segment').nth(1).click();
    await page.getByLabel('Participante',{exact:true}).nth(1).fill('Bruno');
    await page.getByLabel('Fim (s)',{exact:true}).nth(1).fill('3');
    await page.waitForFunction(() => editor.wave?.id === clips[1].asset_id);
    await page.keyboard.press('Escape');
    assert.equal(await page.locator('#clip-dialog').isVisible(),false);
    await page.locator('.timeline-segment').first().click();
    await page.waitForFunction(() => editor.wave?.id === clips[0].asset_id);
    const canvas = page.locator('#waveform');
    await canvas.click({position:{x:120,y:60}});
    await page.locator('#wave-zoom').fill('4');
    await page.locator('#split-clip').click();
    assert.equal(await page.locator('.clip').count(),3);
    assert.equal(Number(await page.locator('#sequence-seek').getAttribute('max')),4.9);
    await page.locator('#dialog-undo').click();
    assert.equal(await page.locator('.clip').count(),2);
    await page.locator('#dialog-redo').click();
    assert.equal(await page.locator('.clip').count(),3);
    await page.locator('#dialog-undo').click();
    assert.equal(await page.locator('.clip').count(),2);
    if (await page.locator('#clip-dialog').isVisible()) await page.locator('#done-clip-dialog').click();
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
    await page.waitForFunction(()=>window.podcastReady);
    if(await page.locator('#episodes-home').isVisible()) { await page.locator('.episode-record').first().getByRole('button',{name:/^Abrir episódio:/}).click(); await page.getByRole('button',{name:'Acompanhar / ouvir',exact:true}).first().click(); }
    assert.equal(await page.locator('#clip-dialog').isVisible(),false);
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
    // Full video workflow through the same editor and render queue.
    const videoBytes = require('node:child_process').execFileSync('ffmpeg',[
      '-v','error','-f','lavfi','-i','testsrc2=s=320x180:r=30:d=2',
      '-f','lavfi','-i','sine=frequency=440:duration=2','-c:v','mpeg4','-threads','1','-c:a','aac',
      '-shortest','-movflags','frag_keyframe+empty_moov','-f','mp4','pipe:1'
    ]);
    await page.route('**/api/podcast/assets/*/audio', async route => { if(route.request().resourceType()==='media') await route.fulfill({status:200,contentType:'video/mp4',body:'unsupported native video'}); else await route.continue(); });
    await page.locator('#upload').setInputFiles({name:'Vídeo sintético.mp4',mimeType:'video/mp4',buffer:videoBytes});
    await page.waitForFunction(() => document.querySelectorAll('.asset').length === 3);
    await page.getByRole('button',{name:'Adicionar à sequência'}).nth(2).click();
    await page.locator('.timeline-segment').nth(2).click();
    await page.locator('#clip-video').waitFor({state:'visible'});
    await page.waitForFunction(() => document.querySelector('#clip-video').src.endsWith('/preview') && document.querySelector('#clip-video').readyState > 0);
    await page.locator('#clip-video').evaluate(async video=>{video.muted=true;await video.play();});
    await page.waitForFunction(()=>document.querySelector('#clip-video').getVideoPlaybackQuality().totalVideoFrames>0);
    await page.locator('#done-clip-dialog').click();
    await page.locator('#output').selectOption('video');
    await page.locator('#sequence-play').click();
    await page.locator('#sequence-monitor').waitFor({state:'visible'});
    await page.locator('#sequence-stop').click();
    await page.route('**/api/podcast/jobs/*/mp4', route => route.request().resourceType() === 'media' ? route.fulfill({status:200,contentType:'video/mp4',body:'unsupported native result'}) : route.continue());
    await page.locator('#render').click();
    await page.waitForFunction(old => sessionStorage.getItem('podcast.job') !== old,retriedId);
    await page.locator('#video-player').waitFor({state:'visible',timeout:60000});
    await page.waitForFunction(() => document.querySelector('#video-player').src.endsWith('/preview') && document.querySelector('#video-player').readyState > 0);
    await page.locator('#video-player').evaluate(async video => {video.muted=true; await video.play();});
    await page.waitForFunction(() => document.querySelector('#video-player').getVideoPlaybackQuality().totalVideoFrames > 0);
    const resultId = await page.evaluate(() => sessionStorage.getItem('podcast.job'));
    const resultRange = await context.request.get(`${base}/api/podcast/jobs/${resultId}/preview`,{headers:{Range:'bytes=0-1023'}});
    assert.equal(resultRange.status(),206);
    assert.equal(resultRange.headers()['content-type'],'video/webm');
    const outsider = await browser.newContext();
    await json(await outsider.request.get(`${base}/api/podcast/session`));
    assert.equal((await outsider.request.get(`${base}/api/podcast/jobs/${resultId}/preview`)).status(),404);
    await outsider.close();
    assert.ok(await page.getByRole('link',{name:'Baixar MP4',exact:true}).isVisible());
    assert.ok((await page.locator('#video-player').evaluate(video=>video.duration)) > 6.8);
    // Episode lifecycle: a blank new edit, saved reopening and duplicate preserve originals.
    await page.locator('#save-episode').click();
    await page.waitForFunction(() => !episodes.dirty && !episodes.saving);
    const savedEpisode = await page.evaluate(()=>episodes.current.id);
    const savedTitle = await page.locator('#title').inputValue();
    assert.equal(await page.locator('#episodes-home').isVisible(),true);
    await page.locator('#home-new-episode').click();
    await page.waitForFunction(() => clips.length === 0 && episodes.current?.id);
    assert.equal(await page.locator('#output').inputValue(),'audio');
    assert.equal(await page.locator('.asset').count(),0);
    await page.locator('#title').fill('Outro episódio');
    await page.locator('#save-episode').click();
    await page.waitForFunction(() => !episodes.dirty && !episodes.saving);
    if (!(await page.locator('#episodes-home').isVisible())) await page.locator('#open-episode').click();
    await page.locator('#episode-search').fill(savedTitle);
    await page.locator('.episode-record:visible').getByRole('button',{name:/^Abrir episódio:/}).click();
    await page.waitForFunction(id => episodes.current?.id === id,savedEpisode);
    assert.equal(await page.locator('.clip').count(),3);
    await page.reload();
    await page.waitForFunction(id => episodes.ready && episodes.current?.id === id,savedEpisode);
    assert.equal(await page.locator('.clip').count(),3);
    await page.locator('#episode-search').fill(savedTitle);
    await page.locator('.episode-record:visible').getByRole('button',{name:/^Abrir episódio:/}).click();
    // A remote update must surface a conflict, never overwrite silently.
    const record = await json(await context.request.get(`${base}/api/podcast/episodes/${savedEpisode}`));
    await json(await context.request.put(`${base}/api/podcast/episodes/${savedEpisode}`,{data:{version:record.version,recipe:{...record.recipe,title:'Título em outra aba'}}}));
    await page.locator('#title').fill('Minha revisão local');
    await page.locator('#save-episode').click();
    await page.waitForFunction(()=>episodes.conflict);
    assert.equal(await page.locator('#title').inputValue(),'Minha revisão local');
    await page.locator('.episode-more summary').click();
    await page.locator('#save-as-episode').click();
    await page.waitForFunction(old=>episodes.current?.id!==old&&!episodes.dirty,savedEpisode);
    assert.equal(await page.locator('.clip').count(),3);
    if (!(await page.locator('#episodes-home').isVisible())) await page.locator('#open-episode').click();
    await page.locator('#episode-search').fill('Outro episódio');
    await page.locator('.episode-record:visible summary').click();
    await page.locator('.episode-record:visible').getByRole('button',{name:'Excluir',exact:true}).click();
    await page.locator('#confirm-delete-episode').click();
    await page.waitForFunction(()=>!document.querySelector('#episode-delete-dialog').open);
    assert.equal(await page.locator('.episode-record:visible').count(),0);
    assert.equal(await page.locator('#episodes-home').isVisible(),true);
    assert.deepEqual(errors,[]);
    console.log(`Verified: ${report.duration_seconds}s, ${report.after.integrated_lufs} LUFS, ${report.after.true_peak_dbfs} dBTP; exports ${report.exports.join('/')}`);
  } finally {
    const jobs = await json(await context.request.get(`${base}/api/podcast/jobs`));
    for (const job of jobs) {
      if (['queued','running','cancelling'].includes(job.status)) { await context.request.post(`${base}/api/podcast/jobs/${job.id}/cancel`,{data:{}}); await untilTerminal(context.request,job.id); }
      await context.request.delete(`${base}/api/podcast/jobs/${job.id}`);
    }
    for (const episode of await json(await context.request.get(`${base}/api/podcast/episodes`))) await context.request.delete(`${base}/api/podcast/episodes/${episode.id}`,{data:{version:episode.version}});
    for (const asset of await json(await context.request.get(`${base}/api/podcast/assets`))) await context.request.delete(`${base}/api/podcast/assets/${asset.id}`);
    await browser.close();
  }
});
