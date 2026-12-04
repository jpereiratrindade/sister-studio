// CPU/filesystem-only regression checks. Run after building sister_gpu_observe.
const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const {spawnSync} = require('node:child_process');

const root = path.resolve(__dirname, '../../..');
const binary = process.env.SISTER_GPU_OBSERVE || path.join(root, 'var/diagnostics/gpu/sister_gpu_observe');
const scratch = path.join(root, 'var/tests');
fs.mkdirSync(scratch, {recursive:true});

function fixture(run) {
  const directory = fs.mkdtempSync(path.join(scratch, 'gpu-observe-'));
  try { run(directory); } finally { fs.rmSync(directory, {recursive:true, force:true}); }
}
function observe(directory) {
  const result = spawnSync(binary, ['--sysfs-root', directory, '--samples', '2', '--interval-ms', '100'], {encoding:'utf8'});
  assert.equal(result.status, 0, result.stderr);
  return JSON.parse(result.stdout);
}
function write(directory, card, values) {
  const device = path.join(directory, card, 'device');
  fs.mkdirSync(device, {recursive:true});
  for (const [name, value] of Object.entries(values)) fs.writeFileSync(path.join(device, name), value);
}

test('reports occupied and idle devices separately; ignores connector entries', () => fixture(directory => {
  write(directory, 'card1', {gpu_busy_percent:'100\n', mem_info_vram_total:'1000', mem_info_vram_used:'400'});
  write(directory, 'card0', {gpu_busy_percent:'0'});
  write(directory, 'card1-DP-1', {gpu_busy_percent:'50'});
  const report = observe(directory);
  assert.equal(report.mode, 'observe_only');
  assert.equal(report.scope, 'whole_device_not_studio_attribution');
  assert.ok(report.started_unix_ms > 0);
  assert.ok(report.devices[0].samples[1].elapsed_ms >= 100);
  assert.deepEqual(report.devices.map(d => d.card), ['card0', 'card1']);
  assert.equal(report.devices[0].mean_busy_percent, 0);
  assert.equal(report.devices[0].samples[0].vram_total_bytes, null);
  assert.equal(report.devices[1].mean_busy_percent, 100);
  assert.equal(report.devices[1].valid_busy_samples, 2);
  assert.equal(report.devices[1].samples[0].vram_used_bytes, 400);
}));

test('missing, malformed and inconsistent metrics never imply idle', () => fixture(directory => {
  write(directory, 'card0', {gpu_busy_percent:'101', mem_info_vram_total:'100', mem_info_vram_used:'101'});
  write(directory, 'card2', {gpu_busy_percent:'broken', mem_info_vram_total:'-1'});
  write(directory, 'card3', {gpu_busy_percent:'0 extra', mem_info_vram_used:'18446744073709551616'});
  for (const device of observe(directory).devices) {
    assert.equal(device.mean_busy_percent, null);
    assert.equal(device.peak_busy_percent, null);
    assert.equal(device.valid_busy_samples, 0);
    assert.equal(device.samples[0].vram_used_bytes, null);
  }
  assert.deepEqual(observe(path.join(directory, 'missing')).devices, []);
}));

test('rejects unsafe sampling arguments', () => {
  for (const args of [['--samples','0'], ['--samples','61'], ['--samples','1bad'],
    ['--interval-ms','0'], ['--interval-ms','5001'], ['--samples'], ['--unknown','1']]) {
    assert.equal(spawnSync(binary, args).status, 1, args.join(' '));
  }
});
