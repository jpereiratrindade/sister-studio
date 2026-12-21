const { test } = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const web = path.join(__dirname, '../web');
const script = fs.readFileSync(path.join(web, 'sound-lab.js'), 'utf8');
const start = script.indexOf('const themePicker =');
const end = script.indexOf("$('master-gain').oninput", start);
assert.ok(start >= 0 && end > start, 'theme handler must exist');
const themeCode = script.slice(start, end);
function init(storage, selected = 'bunny') {
  const picker = { value: selected };
  const classes = new Set(['sound-lab-page', 'stage-theme']);
  const workspace = new Set(['bunny-theme']);
  vm.runInNewContext(themeCode, {
    $: () => picker,
    document: { body: { classList: { toggle(name, on) { on ? classes.add(name) : classes.delete(name); } } },
      querySelector: () => ({ classList: { remove: name => workspace.delete(name) } }) },
    localStorage: storage
  });
  return { picker, classes, workspace, select(value) { picker.value = value; picker.onchange(); } };
}
function memory() {
  const values = new Map();
  return { getItem: key => values.get(key), setItem: (key, value) => values.set(key, value) };
}
test('three themes switch and persist without stale stage classes', () => {
  const storage = memory();
  const app = init(storage);
  assert.equal(app.picker.value, 'bunny');
  assert.equal(app.workspace.has('bunny-theme'), false);
  app.select('bunny-duo');
  assert.ok(app.classes.has('stage-theme') && app.classes.has('stage-theme-duo'));
  assert.equal(init(storage).picker.value, 'bunny-duo');
  app.select('institutional');
  assert.ok(!app.classes.has('stage-theme') && !app.classes.has('stage-theme-duo'));
  assert.equal(init(storage).picker.value, 'institutional');
  app.select('bunny');
  assert.ok(app.classes.has('stage-theme') && !app.classes.has('stage-theme-duo'));
});
test('invalid or unavailable preference falls back to existing default', () => {
  assert.equal(init({ getItem: () => 'invalid' }).picker.value, 'bunny');
  const blocked = { getItem() { throw Error('blocked'); }, setItem() { throw Error('blocked'); } };
  const app = init(blocked);
  app.select('bunny-duo');
  assert.ok(app.classes.has('stage-theme-duo'));
});
test('all options and both image references are available', () => {
  const html = fs.readFileSync(path.join(web, 'sound-lab.html'), 'utf8');
  const css = fs.readFileSync(path.join(web, 'sound-lab.css'), 'utf8');
  for (const value of ['institutional', 'bunny', 'bunny-duo']) assert.match(html, new RegExp(`<option[^>]*value="${value}"`));
  assert.ok(css.includes('dark-rabbit-stage.png'));
  assert.ok(css.includes('dark-rabbit-guinea-pig-stage.webp'));
  const bytes = fs.readFileSync(path.join(web, 'assets/sound-lab/dark-rabbit-guinea-pig-stage.webp'));
  assert.equal(bytes.subarray(0, 4).toString(), 'RIFF');
  assert.equal(bytes.subarray(8, 12).toString(), 'WEBP');
});

test('theme picker is in the title bar and the band keeps its internal id', () => {
  const html = fs.readFileSync(path.join(web, 'sound-lab.html'), 'utf8');
  const topbar = html.match(/<header class="app-topbar">[\s\S]*?<\/header>/);
  assert.ok(topbar, 'title bar must exist');
  assert.match(topbar[0], /<select id="lab-theme">/);
  assert.match(topbar[0], /<option value="bunny-duo">The Killer Bunny Band<\/option>/);
  assert.equal((html.match(/id="lab-theme"/g) || []).length, 1);
});

test('every Studio shell preserves all seven module destinations', () => {
  const pages = [
    ...['index.html', 'composition.html', 'podcast.html', 'settings.html', 'sound-lab.html', 'sound-lab-layers.html'].map(name => path.join(web, name)),
    path.join(web, '../../../services/voice/static/index.html'),
    path.join(web, '../../../services/video/templates/index.html'),
    path.join(web, '../../../services/video/templates/animation.html'),
  ];
  const required = ['podcast', 'voice', 'composition', 'video', 'sound-lab', 'animation', 'learning'];
  for (const page of pages) {
    const html = fs.readFileSync(page, 'utf8');
    for (const module of required) {
      const links = html.match(new RegExp(`<a [^>]*data-studio="${module}"[^>]*>`, 'g')) || [];
      assert.equal(links.length, 1, `${page}: ${module} must appear once`);
    }
    assert.match(html, /src="[^\"]*studio-navigation\.js/);
  }
  const home = fs.readFileSync(path.join(web, 'index.html'), 'utf8');
  for (const module of required) assert.ok(home.includes(`data-platform="${module}"`), `Home card: ${module}`);
});

test('module navigation uses the active LAN host while Learning stays loopback', () => {
  const links = ['composition', 'sound-lab', 'animation', 'learning']
    .map(studio => ({dataset: {studio}}));

  const group = {
    children: links,
    querySelector(selector) {
      const match = selector.match(/data-studio="([^"]+)"/);
      return match
        ? this.children.find(link => link.dataset.studio === match[1]) || null
        : null;
    },
    appendChild(link) {
      this.children.push(link);
    }
  };

  const document = {
    querySelectorAll(selector) {
      if (selector === '.studio-destinations') return [group];
      if (selector === '[data-studio], [data-platform]')
        return group.children;
      return [];
    },
    createElement(tag) {
      assert.equal(tag, 'a');
      return {dataset: {}, className: '', href: '', innerHTML: ''};
    }
  };

  const navigation = fs.readFileSync(
    path.join(web, '../../../packages/ui/studio-navigation.js'),
    'utf8'
  );

  const context = {
    location: {hostname: 'studio.local'},
    document
  };

  vm.runInNewContext(navigation, context);

  const destinations = Object.fromEntries(
    group.children.map(link => [link.dataset.studio, link.href])
  );

  assert.equal(
    destinations.composition,
    'http://studio.local:18013/composition.html'
  );
  assert.equal(
    destinations['sound-lab'],
    'http://studio.local:18013/sound-lab.html'
  );
  assert.equal(
    destinations.animation,
    'http://studio.local:18014/animation'
  );
  assert.equal(
    destinations.learning,
    'http://127.0.0.1:18015/'
  );
  assert.equal(
    destinations.intelligence,
    'http://studio.local:18013/audio-intelligence.html'
  );

  assert.equal(
    group.children.filter(link =>
      link.dataset.studio === 'intelligence'
    ).length,
    1
  );

  vm.runInNewContext(navigation, context);

  assert.equal(
    group.children.filter(link =>
      link.dataset.studio === 'intelligence'
    ).length,
    1,
    'Intelligence must not be duplicated'
  );
});
