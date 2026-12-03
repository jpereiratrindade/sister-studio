const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const {test} = require('node:test');

const source = fs.readFileSync(path.join(__dirname, '../static/app.js'), 'utf8');
const lifecycle = source.slice(source.indexOf('let currentVoiceJob=null;'), source.indexOf('async function generateAudio'));
const loading = source.slice(source.indexOf('function setLoading('), source.indexOf('async function errorMessage('));
const flush = () => new Promise(resolve => setImmediate(resolve));

function page(server, storage = new Map()) {
  const nodes = new Map();
  const timers = new Map();
  const rendered = [];
  let sequence = 0;
  const get = selector => {
    if (!nodes.has(selector)) nodes.set(selector, {hidden: true, disabled: false, textContent: '', removeAttribute(name) { delete this[name]; }});
    return nodes.get(selector);
  };
  const context = vm.createContext({
    $: get, Date, clearTimeout: id => timers.delete(id),
    setTimeout: fn => {timers.set(++sequence, fn); return sequence;},
    sessionStorage: {getItem: key => storage.get(key) || null, setItem: (key, value) => storage.set(key, value), removeItem: key => storage.delete(key)},
    fetch: async (url, options = {}) => {
      server.calls.push({url, method: options.method || 'GET'});
      if (url.endsWith('/cancel')) server.job.status = 'cancelling';
      return {ok: true, json: async () => server.job};
    },
    notify: () => {}, loadFiles: () => {}, errorMessage: async () => 'Request failed',
    showGeneration: result => rendered.push(result),
  });
  const api = vm.runInContext(loading + lifecycle + ';({restoreVoiceJob,monitorVoiceJob,interruptVoiceJob})', context);
  return {api, get, rendered, async tick() {const [id, fn] = timers.entries().next().value; timers.delete(id); await fn(); await flush();}};
}

function running() {
  return {calls: [], job: {id: 'job-1', status: 'running', started_at: Date.now()/1000 - 10,
    progress: {phase: 'synthesizing', percent: 25, completed_tokens: 8, item: 1, total_items: 4}}};
}

test('refresh restores the same execution without posting another synthesis and can interrupt it', async () => {
  const server = running();
  const storage = new Map();
  const first = page(server, storage);
  await first.api.restoreVoiceJob(); await flush();
  assert.equal(first.get('#loading').hidden, false);
  assert.match(first.get('#voiceProgressLabel').textContent, /25% dos trechos/);
  const refreshed = page(server, storage);
  await refreshed.api.restoreVoiceJob(); await flush();
  assert.equal(refreshed.get('#cancelGeneration').hidden, false);
  assert.equal(server.calls.filter(call => call.method === 'POST').length, 0);
  await refreshed.api.interruptVoiceJob(); await flush();
  assert.equal(refreshed.get('#loadingTitle').textContent, 'Interrompendo locução');
  assert.equal(refreshed.get('#cancelGeneration').disabled, true);
  server.job.status = 'cancelled';
  await refreshed.tick();
  assert.equal(refreshed.get('#loading').hidden, true);
  assert.equal(storage.has('sisterVoiceJob'), false);
});

test('single sentence shows activity without an invented percentage and restores the completed result', async () => {
  const server = running();
  server.job.progress = {phase: 'synthesizing', percent: null, completed_tokens: 17, item: 0, total_items: 1};
  const screen = page(server, new Map([['sisterVoiceJob', 'job-1']]));
  await screen.api.restoreVoiceJob(); await flush();
  assert.match(screen.get('#voiceProgressLabel').textContent, /17 chamadas de inferência/);
  assert.equal(screen.get('#voiceProgress').value, undefined);
  server.job.status = 'completed'; server.job.result = {id: 'audio-1'};
  await screen.tick();
  assert.equal(screen.rendered[0].id, 'audio-1');
  assert.equal(screen.get('#generate').disabled, false);
});

const comparisonCode = source.slice(source.indexOf('let currentComparisonId=null;'), source.indexOf('text.addEventListener'));
test('quality view presents raw speaker cosine and uncapped WER as separate dimensions', async () => {
  const nodes = new Map();
  const get = selector => {
    if (!nodes.has(selector)) nodes.set(selector, {style: {}, textContent: '', scrollIntoView() {}});
    return nodes.get(selector);
  };
  const report = {
    available: true, voice_name: 'Voz', engine: 'qwen3-tts-0.6b-base',
    reference_audio_url: '/reference', cloned_audio_url: '/candidate',
    quality: {
      reference: {duration_seconds: 4, rms_dbfs: -20, silence_percent: 10},
      candidate: {duration_seconds: 3, rms_dbfs: -18, silence_percent: 5, clipping_percent: 0, peak_dbfs: -3},
      speaker: {available: true, cosine_similarity: 0.82},
      pronunciation: {available: true, wer: 1.2, cer: 0.5, substitutions: 1, deletions: 0, insertions: 5},
    },
  };
  const context = vm.createContext({$: get, fetch: async () => ({ok: true, json: async () => report}),
    openVoiceStudio() {}, setLoading() {}, notify() {}, errorMessage: async () => 'error'});
  const show = vm.runInContext(comparisonCode + ';showComparison', context);
  await show('generation-1', true);
  assert.equal(get('#similarityValue').textContent, '0.820');
  assert.equal(get('#pauseValue').textContent, '120.0% WER');
  assert.match(get('#similarityBadge').textContent, /sem calibração/);
  assert.equal(get('#comparisonSection').hidden, false);
});
