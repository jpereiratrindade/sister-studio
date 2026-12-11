// Run from the workspace root; fixtures and the HTTP server use an isolated var/ directory.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {spawn} = require('node:child_process');
const {once} = require('node:events');
const {createInterface} = require('node:readline');
const {chromium} = require(process.env.PLAYWRIGHT_MODULE || path.resolve('var/tests/browser-review/node_modules/playwright'));

(async () => {
  const root = path.resolve(__dirname, '../../..');
  fs.mkdirSync(path.join(root, 'var/tests'), {recursive: true});
  const data = fs.mkdtempSync(path.join(root, 'var/tests/production-review-'));
  const server = spawn(process.env.SISTER_VIDEO_PYTHON || path.join(root, 'var/venvs/video/bin/python'), ['-u', '-c', `
import os, sys
from pathlib import Path
sys.path[:0] = ['services/video', 'services/video/tests']
from test_production import package, wav
from werkzeug.serving import make_server
import app
root = Path(os.environ['SISTER_VIDEO_DATA_DIR'])
(root / 'package.zip').write_bytes(package())
(root / 'narration.wav').write_bytes(wav())
server = make_server('127.0.0.1', 0, app.app, threaded=True)
print(server.server_port, flush=True)
server.serve_forever()
`], {cwd: root, env: {...process.env, SISTER_VIDEO_DATA_DIR: data, SISTER_STUDIO_LOCAL_USER_ID: '00000000-0000-4000-8000-000000000001'}, stdio: ['ignore', 'pipe', 'pipe']});
  let log = '';
  server.stderr.on('data', chunk => { log = (log + chunk).slice(-8000); });
  const lines = createInterface({input: server.stdout});
  let browser;
  try {
    const port = await Promise.race([
      once(lines, 'line').then(([line]) => Number(line)),
      once(server, 'exit').then(() => { throw new Error(`Test server exited: ${log}`); })
    ]);
    assert.ok(port > 0);
    browser = await chromium.launch({headless: true, ...(process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE ? {executablePath: process.env.PLAYWRIGHT_CHROMIUM_EXECUTABLE} : {})});
    const page = await browser.newPage({viewport: {width: 1440, height: 1000}});
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    const idle = () => page.waitForFunction(() => !window.videoProductionBusy);
    const open = async () => { await page.evaluate(() => { location.hash = 'studio'; }); await page.click('#guidedExisting'); await idle(); };
    await page.goto(`http://127.0.0.1:${port}`);
    await page.waitForFunction(() => typeof project !== 'undefined' && project);
    await page.click('#guidedStart');
    await page.locator('#guidedZip').setInputFiles(path.join(data, 'package.zip'));
    await page.click('#guidedInspect'); await idle();
    assert.match(await page.locator('#guidedStatus').textContent(), /Pacote validado/);
    await page.click('#guidedCommit'); await idle();
    const original = await page.evaluate(() => project._studio_project_id);
    await page.locator('.guided-steps [data-step="review"]').click();
    await page.waitForFunction(() => document.getElementById('guidedAudioInfo').textContent.includes('Nenhuma narração'));
    assert.equal(await page.locator('#guidedTrim').isDisabled(), true);
    await page.getByText('Usar uma narração WAV pronta', {exact: true}).click();
    await page.locator('#guidedNarrationFile').setInputFiles(path.join(data, 'narration.wav'));
    await page.click('#guidedUploadNarration'); await idle();
    assert.match(await page.locator('#guidedStatus').textContent(), /Narração associada/);
    assert.equal(await page.locator('#guidedTrim').isEnabled(), true);
    await page.locator('#guidedProjectAudio').evaluate(async audio => { await audio.play(); });
    await page.waitForFunction(() => document.getElementById('guidedProjectAudio').currentTime > .1);
    await page.fill('#guidedCutStart', '1'); await page.fill('#guidedCutEnd', '2');
    await page.click('#guidedTrim'); await idle();
    assert.match(await page.locator('#guidedAudioInfo').textContent(), /9.00 s/);
    assert.equal(await page.locator('#guidedTrim').isEnabled(), true);
    await page.locator('.guided-steps [data-step="presentation"]').click();
    await page.click('#guidedPreview'); await idle();
    assert.equal(await page.locator('#guidedCreate').isEnabled(), true);
    await page.setViewportSize({width: 390, height: 844});
    assert.ok(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth));
    await page.screenshot({path: path.join(root, 'var/tests/video-review-mobile.png')});
    await page.click('#guidedCreate'); await idle();
    assert.equal(await page.locator('.scene').count(), 4);
    assert.notEqual(await page.evaluate(() => project._studio_project_id), original);
    await page.locator('.guided-steps [data-step="review"]').click();
    await page.waitForFunction(() => document.getElementById('guidedAudioInfo').textContent.includes('9.00 s'));
    assert.equal(await page.locator('#guidedTrim').isDisabled(), true); // Edit the preserved base before making cards.
    await page.click('#guidedClose');

    // A pending poll may finish after closing and opening another workflow.
    const job = '00000000-0000-4000-8000-000000000123';
    await page.evaluate(job => sessionStorage.setItem('studio.production.voice', JSON.stringify({project: project._studio_project_id, job})), job);
    let requests = 0, release;
    const late = new Promise(resolve => { release = resolve; });
    await page.route(`**/api/production/voice/jobs/${job}`, async route => {
      requests++;
      if (requests === 1) await route.fulfill({json: {status: 'running'}});
      else { await late; await route.fulfill({json: {status: 'completed', result: {id: job, duration: 10}}}); }
    });
    await open();
    await page.waitForRequest(`**/api/production/voice/jobs/${job}`);
    await page.click('#guidedClose');
    await page.evaluate(() => { location.hash = 'home'; });
    await page.click('#guidedStart');
    release();
    await page.waitForResponse(`**/api/production/voice/jobs/${job}`);
    await page.waitForTimeout(100);
    assert.equal(await page.locator('[data-panel="import"]').isVisible(), true);
    assert.equal(await page.locator('#guidedGeneratedAudio').isVisible(), false);
    assert.equal(await page.locator('#guidedCancelVoice').isVisible(), false);
    await page.click('#guidedClose');
    await page.evaluate(() => sessionStorage.setItem('studio.production.voice', '{invalid'));
    await open(); // Damaged recovery state must not prevent normal editing.
    assert.equal(await page.locator('[data-panel="voice"]').isVisible(), true);
    await page.locator('.guided-steps [data-step="finish"]').click();
    await page.click('#guidedRender');
    await page.waitForFunction(() => ['Concluído', 'Falha no render'].includes(document.getElementById('statusTime').textContent), null, {timeout: 120000});
    assert.equal(await page.locator('#statusTime').textContent(), 'Concluído');
    await page.locator('#video').evaluate(async video => { video.muted = true; await video.play(); });
    await page.waitForFunction(() => document.getElementById('video').currentTime > .1);
    const result = await page.evaluate(async () => {
      const response = await fetch(document.getElementById('downloadSrt').href);
      return {status: response.status, text: await response.text()};
    });
    assert.equal(result.status, 200); assert.match(result.text, /-->/);
    await page.setViewportSize({width: 1440, height: 1000});
    await page.reload(); await page.waitForFunction(() => typeof project !== 'undefined' && project?.scenes?.length === 4);
    assert.deepEqual(errors, []);
    console.log('PASS: ZIP → WAV playback → cut → independent title cards; mobile; MP4 playback/SRT/reload; stale vocal poll; malformed recovery. No neural synthesis.');
  } catch (error) {
    console.error(log);
    throw error;
  } finally {
    if (browser) await browser.close();
    if (server.exitCode === null && server.signalCode === null) {
      const ended = once(server, 'exit'); server.kill(); await ended;
    }
    lines.close();
    fs.rmSync(data, {recursive: true, force: true});
  }
})().catch(error => { console.error(error); process.exitCode = 1; });
