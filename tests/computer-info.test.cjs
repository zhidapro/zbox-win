const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const script = new vm.Script(fs.readFileSync(path.join(__dirname, '../resources/web/computer-info/app.js'), 'utf8'));
const hardware = {
  computerName:'<em>Desk</em>', hostName:'private-host', model:'Test PC', serialNumber:'private-serial',
  osVersion:'Windows 11 Pro 24H2', osBuild:'26100.1', architecture:'x64', kernelVersion:'10.0.26100',
  cpu:'Test CPU', physicalCores:8, memoryBytes:16 * 1024 ** 3, gpus:[{name:'Test GPU', unified:true}],
  displays:[{name:'private-display', width:2560, height:1440, refreshHz:120, main:true}]
};
const volume = {name:'private-volume', mountPath:'C:\\', isStartup:true, totalBytes:1e12, availableBytes:3e11};
const wifi = {
  kind:'wifi', name:'private-adapter', ipv4:'192.0.2.5', ipv6:'2001:db8::5', mask:'255.255.255.0',
  gateway:'192.0.2.1', mac:'02:00:00:00:00:01', dns:['192.0.2.3']
};
const sample = {hardware, storage:{volumes:[volume]}, network:{interfaces:[wifi]}};
const sensitive = [hardware.computerName, hardware.hostName, hardware.serialNumber, hardware.displays[0].name,
  volume.name, volume.mountPath, wifi.name, wifi.ipv4, wifi.ipv6, wifi.mask, wifi.gateway, wifi.mac, ...wifi.dns];
function assertPrivate(text) {
  for (const field of sensitive) assert.ok(!text.includes(field), 'Private field exposed: ' + field);
}

// Keep child text, titles, accessibility labels and copy payloads observable without a real clipboard.
class Element {
  dataset = {};
  children = [];
  classList = {add() {}};
  isConnected = true;
  setAttribute(key, value) { this[key] = value; }
  append(...children) { this.children.push(...children); }
  replaceChildren(...children) { this.children = children; }
  get textContent() { return this.children.map(c => c.textContent ?? c).join(''); }
  set textContent(text) { this.replaceChildren(text); }
  button(act, value) {
    if (this.dataset.act === act && (!value || this.dataset.value === value)) return this;
    for (const child of this.children) {
      const found = child.button?.(act, value);
      if (found) return found;
    }
  }
}
const tick = () => new Promise(resolve => setImmediate(resolve));
async function ui(settings = {}, read = async () => sample) {
  const app = new Element(), copied = [], messages = [], handlers = {};
  const dialog = {showModal() { this.open = true; }, close() { this.open = false; }};
  const elements = {'#app':app, dialog, '#device':{content:{firstElementChild:{cloneNode:() => new Element()}}}};
  const document = {
    documentElement:new Element(), querySelector:key => elements[key] ??= new Element(),
    addEventListener:(name, handler) => { handlers[name] = handler; },
    createElement:() => new Element(), createElementNS:() => new Element(), createDocumentFragment:() => new Element()
  };
  const toolbox = {
    settings:{get:async () => settings}, computer:{snapshot:read},
    getContext:async () => ({language:'zh', theme:'light', skin:'classic'}),
    onContextChanged:fn => { handlers.appearance = fn; }, clipboard:{writeText:async text => copied.push(text)}
  };
  await script.runInNewContext({document, window:{toolbox, showFeedback:(...args) => messages.push(args)}});
  const click = (act, value) => {
    const button = app.button(act, value);
    assert.ok(button, 'Missing button: ' + act);
    handlers.click({target:{closest:() => button}, detail:1});
  };
  const ctrlR = () => handlers.keydown({ctrlKey:true, key:'r', preventDefault() {}});
  return {app, click, ctrlR, appearance:handlers.appearance, document, toolbox, copied, messages, dialog, elements};
}

test('summary is an allowlist, even after revealing serial and copying private fields', async () => {
  const view = await ui();
  const {app, click, copied} = view;
  assert.ok(app.textContent.includes(hardware.computerName));
  click('copy', wifi.ipv4);
  click('tab:network');
  click('copy', wifi.ipv6);
  click('tab:system');
  assert.ok(!JSON.stringify(app).includes(hardware.serialNumber));
  click('serial');
  click('copy', hardware.serialNumber);
  click('preview');
  assert.ok(view.dialog.open);
  assert.deepEqual(copied, [wifi.ipv4, wifi.ipv6, hardware.serialNumber]);
  const preview = view.elements['dialog pre'].textContent;
  assertPrivate(preview);
  for (const field of ['Windows 11 Pro 24H2', 'Test CPU', '16 GB', 'Test GPU', '2560 × 1440', '1 TB', 'Wi-Fi'])
    assert.ok(preview.includes(field));
  click('summary');
  assert.equal(copied.at(-1), preview);
  click('mask');
  for (const page of ['overview','system','hardware','storage','network']) {
    click('tab:' + page);
    assertPrivate(JSON.stringify(app));
  }
  click('summary');
  assert.equal(copied.at(-1), preview);
});

test('a new window uses the saved mask, context and refresh preserve the current mask', async () => {
  const prefs = {hideSensitive:'true'};
  const view = await ui(prefs);
  assertPrivate(JSON.stringify(view.app));
  prefs.hideSensitive = 'false';
  view.appearance({language:'en', theme:'dark', skin:'minimal'});
  assert.equal(view.document.title, 'Computer Info');
  assert.equal(view.document.documentElement.dataset.theme, 'dark');
  assert.equal(view.document.documentElement.dataset.skin, 'minimal');
  view.ctrlR();
  await tick();
  assertPrivate(JSON.stringify(view.app));
  view.click('mask');
  view.click('tab:system');
  assert.equal(view.app.button('copy', hardware.serialNumber), undefined);
  assert.match(view.app.textContent, /Windows NT 10\.0\.26100/);
  view.toolbox.clipboard.writeText = async () => { throw Error('busy'); };
  view.click('copy', hardware.computerName);
  await tick();
  assert.deepEqual(view.messages.at(-1), ['Copy failed. Try again.', true]);
});

test('refresh is single-flight, discards stale data and recovers after partial or total failure', async () => {
  let reads = 0, finish;
  const view = await ui({}, async () => {
    if (++reads === 2) return new Promise(resolve => { finish = resolve; });
    if (reads === 3) throw Error('unavailable');
    return sample;
  });
  view.ctrlR();
  view.ctrlR();
  assert.equal(reads, 2);
  assert.ok(view.app.button('summary').disabled);
  assertPrivate(JSON.stringify(view.app));
  finish({hardware:{...hardware, displays:[], gpus:[], graphicsFailed:true}, network:{interfaces:[]}});
  await tick();
  assert.match(view.app.textContent, /Test CPU/);
  assert.match(view.app.textContent, /未找到本机 IP/);
  assert.ok(!view.app.textContent.includes(wifi.ipv4));
  view.click('refresh');
  await tick();
  assert.ok(view.app.button('preview').disabled);
  assert.ok(view.app.button('summary').disabled);
  assert.equal(view.app.button('copy'), undefined);
  view.click('refresh');
  await tick();
  assert.equal(reads, 4);
  assert.ok(view.app.textContent.includes(wifi.ipv4));
});
