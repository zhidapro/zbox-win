const {test} = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const root = path.join(__dirname, '../resources/web/prompt-library');
const lib = new Function(fs.readFileSync(path.join(root, 'library.js'), 'utf8') + '\nreturn PromptLibrary;')();
const blank = () => ({version:1, groups:[], prompts:[]});
const group = () => ({id:lib.uuid(), name:'工作'});
const prompt = (props = {}) => ({id:lib.uuid(), title:'标题', text:'替换 {{变量}}', tags:[], source:'',
  starred:false, edited:1, copyCount:0, ...props});

function fixture(raw = null) {
  const storage = {
    raw, writes:0,
    async readText(file) { assert.equal(file, 'prompts/library.json'); return this.raw; },
    async writeText(file, text) {
      assert.equal(file, 'prompts/library.json');
      if (this.fail) throw Error('blocked');
      this.raw = text;
      this.writes++;
    }
  };
  return {storage, store:new lib.Store(storage)};
}

test('replace ordered variables literally, skip malformed names and reject huge results', () => {
  const text = '🌱{{ 主题 }} → {{读者}}\n{{主题}} - {{未填}}';
  const values = new Map([['主题', '$1 {{读者}}'], ['读者', '同学\n家长'], ['未填', ' ']]);
  assert.deepEqual(lib.variables(text), ['主题', '读者', '未填']);
  assert.equal(lib.rendered(text, values), '🌱$1 {{读者}} → 同学\n家长\n$1 {{读者}} - {{未填}}');
  const malformed = '{{}} {{ }} {{跨\n行}} {{' + '名'.repeat(41) + '}} {x} ';
  assert.deepEqual(lib.variables(malformed + '{{x}}{{x}}'), ['x']);
  assert.equal(lib.rendered(malformed + '{{x}}{{x}}', new Map([['x','A']])), malformed + 'AA');
  assert.equal(lib.rendered('{{__proto__}}', new Map([['__proto__','safe']])), 'safe');
  assert.throws(() => lib.rendered('{{x}}'.repeat(500), new Map([['x','字'.repeat(10000)]])), /clipboard_limit/);
});

test('optional source must be a valid HTTP(S) link without credentials', () => {
  for (const url of ['', 'http://example.org/q?q=A%20B', 'HTTPS://例子.测试/写作', 'https://example.org:8443/item', 'http://[::1]:8080'])
    assert.equal(lib.validSource(url), true, url);
  for (const url of ['file:///tmp/example', 'javascript:alert(1)', '/local', 'example.org', 'http://', 'https://u:p@example.org',
    'https://example.org\\@host', 'https://host:65536', 'https://host:0', 'https://host:999999999999999999999', 'https://example%2fother.org',
    'https://host/\ntext', 'https:///example.com', 'https://host..com']) assert.equal(lib.validSource(url), false, url);
});

test('simultaneous search terms, tags, group, starred, and ordering match the Mac library', () => {
  const work = group();
  const a = prompt({title:'AI 2', text:'周报', groupID:work.id, tags:['工作','总结'], starred:true, edited:100, copyCount:2, lastCopied:200});
  const b = prompt({title:'AI 10', text:'周报', tags:['工作'], edited:200, copyCount:3, lastCopied:100});
  const c = prompt({title:'Review', text:'周末', tags:['工作','总结'], edited:200});
  const all = [c,b,a];
  assert.deepEqual(lib.filter(all, {query:' ai \n周报 ', tags:['工作','总结']}), [a]);
  assert.deepEqual(lib.filter(all, {query:'周 总结'}), [c,a]);
  assert.deepEqual(lib.filter(all, {scope:'ungrouped', tags:['总结']}), [c]);
  assert.deepEqual(lib.filter(all, {scope:work.id}), [a]);
  assert.deepEqual(lib.filter(all, {scope:'star'}), [a]);
  assert.deepEqual(lib.filter(all, {scope:'recent', sort:'recent'}), [a,b]);
  assert.deepEqual(lib.filter(all, {sort:'uses'}), [b,a,c]);
  assert.deepEqual(lib.filter(all, {sort:'title'}), [a,b,c]);
  assert.deepEqual(all, [c,b,a]);
});

test('save prompt and new group together, rename, ungroup and remove without losing prompts', async () => {
  const {store, storage} = fixture();
  await store.load();
  assert.deepEqual(store.data, blank());
  assert.equal(storage.writes, 0);
  const topic = group(), entry = prompt({title:' 英文邮件 ', text:' 改写\n正文 ', source:' https://www.aishort.top/ ',
    tags:['#写作', ' 工作，写作、英文\n英文', ' C# ']});
  await store.save(entry, topic);
  assert.equal(storage.writes, 1);
  assert.deepEqual(store.data.prompts[0], {...entry, title:'英文邮件', text:'改写\n正文', source:'https://www.aishort.top/',
    edited:store.data.prompts[0].edited, groupID:topic.id, tags:['写作','工作','英文','C#']});
  await store.save(null, {...topic, name:' Editing '});
  for (const name of ['', '\n ', 'editing', '未分组', ' Ungrouped ']) await assert.rejects(store.save(null, {...group(), name}));
  assert.deepEqual(store.data.groups, [{id:topic.id, name:'Editing'}]);
  await store.star(entry.id);
  await store.removeGroup(topic.id);
  assert.equal(store.data.prompts.length, 1);
  assert.equal(store.data.prompts[0].groupID, undefined);
  assert.equal(store.data.prompts[0].starred, true);
  await store.remove(entry.id);
  assert.deepEqual(lib.decode(storage.raw), blank());
});

test('missing fields and clipboard failures preserve clipboard and counters; only templates reach storage', async () => {
  const {store, storage} = fixture();
  await store.load();
  const p = prompt({text:'{{food}} for {{people}}, more {{food}}'});
  await store.save(p);
  const before = store.data.prompts[0];
  const clipboard = {text:'unchanged', async writeText(value) { this.text = value; }};
  const fields = new Map([['food','rice']]);
  assert.deepEqual(await store.copy(p, fields, false, clipboard), {missing:'people'});
  assert.equal(clipboard.text, 'unchanged');
  await assert.rejects(store.copy(p, fields, true, {writeText:async () => {throw Error('busy');}}));
  assert.equal(store.data.prompts[0].copyCount, 0);
  await store.copy(p, fields, true, clipboard);
  assert.equal(clipboard.text, p.text);
  fields.set('people', 'three');
  await store.copy(p, fields, false, clipboard);
  assert.equal(clipboard.text, 'rice for three, more rice');
  assert.equal(storage.raw.includes('rice'), false);
  assert.equal(store.data.prompts[0].copyCount, 2);
  assert.equal(store.data.prompts[0].edited, before.edited);
  assert.ok(store.data.prompts[0].lastCopied > 0);
  storage.fail = true;
  assert.deepEqual(await store.copy(p, fields, true, clipboard), {recorded:false});
  assert.equal(clipboard.text, p.text);
  assert.equal(store.data.prompts[0].copyCount, 2);
  const other = new lib.Store(storage);
  await other.load();
  assert.deepEqual(other.data, store.data);
});

test('invalid, corrupt or externally replaced snapshots are never overwritten', async () => {
  const item = prompt();
  for (const raw of ['{','{}','', 'null', JSON.stringify({...blank(),version:2}),
    ...[[item,item], [prompt({groupID:lib.uuid()})], [prompt({tags:['重复','重复']})], [prompt({copyCount:-1})],
      [prompt({source:'file:///tmp/example'})]].map(prompts => JSON.stringify({...blank(), prompts}))]) {
    const {store,storage} = fixture(raw);
    await assert.rejects(store.load());
    await assert.rejects(store.save(item));
    assert.equal(storage.raw, raw);
    assert.equal(storage.writes, 0);
  }
  const {store,storage} = fixture();
  await store.load();
  storage.raw = '{"version":2,"groups":[],"prompts":[]}';
  await assert.rejects(store.save(item), /changed/);
  assert.equal(storage.writes, 0);
  assert.deepEqual(store.data, blank());
});

test('validation, failed writes, and concurrent changes leave the original snapshot usable for retry', async () => {
  const {store,storage} = fixture();
  await store.load();
  const entry = prompt(), topic = group();
  for (const props of [{title:' '},{text:'\n'}, {groupID:topic.id}, {source:'file:///example'}])
    await assert.rejects(store.save({...entry,...props}));
  storage.fail = true;
  await assert.rejects(store.save(entry, topic), /blocked/);
  assert.deepEqual(store.data, blank());
  storage.fail = false;
  const first = store.save(entry, topic);
  await assert.rejects(store.save(prompt()), /unavailable/);
  await first;
  assert.equal(storage.writes, 1);
  assert.equal(store.data.prompts[0].groupID, topic.id);
});

test('production bridge retries a failed large UTF-8 snapshot without committing partial chunks', async () => {
  const sdk = fs.readFileSync(path.join(__dirname, '../src/web_bridge.hpp'), 'utf8').split('LR"JS(')[1].split(')JS"')[0];
  const window = {addEventListener() {}}, messages = [], transfers = new Map();
  let raw = null, interrupt = true;
  const chrome = {webview:{postMessage(message) {
    messages.push(message);
    queueMicrotask(() => {
      const {id, method, value} = message;
      let result = true;
      if (method === 'transfer.begin') { result = String(id); transfers.set(result, []); }
      if (method === 'transfer.append') {
        if (interrupt && value.offset) return window.__zboxDataReply(id, {ok:false, code:'transfer_failed'});
        transfers.get(value.id).push(Buffer.from(value.data, 'base64'));
      }
      if (method === 'transfer.discard') transfers.delete(value.id);
      if (method === 'storage.readText') result = raw;
      if (method === 'storage.writeText')
        raw = value.transfer ? Buffer.concat(transfers.get(value.transfer)).toString('utf8') : value.text;
      window.__zboxDataReply(id, {ok:true, value:result});
    });
  }}};
  require('node:vm').runInNewContext(sdk, {window, top:window, chrome, TextEncoder, setTimeout, clearTimeout, queueMicrotask, btoa});
  const store = new lib.Store(window.toolbox.storage);
  const item = prompt({text:'写作🌱{{主题}}'.repeat(70000)});
  await store.load();
  await assert.rejects(store.save(item), /transfer_failed/);
  assert.equal(transfers.size, 0);
  assert.equal(raw, null);
  assert.deepEqual(store.data, blank());
  interrupt = false;
  await store.save(item);
  await store.load();
  assert.equal(store.data.prompts[0].text, item.text);
  assert.equal(transfers.size, 0);
  assert.ok(messages.every(message => Buffer.byteLength(JSON.stringify(message)) <= 65536));
});

test('large prompt filters combine scope, tags, and terms without changing stable ties', () => {
  const items = Array.from({length: 503}, (_, i) => prompt({
    title: 'Work ' + i, text: i % 3 === 0 ? '周报' : '月报', tags: i % 5 === 0 ? ['文案', 'AI'] : ['AI'],
    starred: i % 2 === 0
  }));
  const picks = every => items.filter((_, i) => i % every === 0);
  assert.deepEqual(lib.filter(items, {scope:'star', tags:['文案'], query:'work 周报 ai'}), picks(30));
  assert.deepEqual(lib.filter(items, {query:'文案'}), picks(5));
  assert.deepEqual(lib.filter(items, {query:'work'}), items);
  assert.deepEqual(lib.filter(items, {query:'无结果'}), []);
  assert.deepEqual(lib.filter(items, {query:'ai 文案'}), picks(5));
  items[0].tags = ['AI'];
  assert.deepEqual(lib.filter(items, {query:'文案'}), picks(5).slice(1));
});

test('external edits of identical length must still abort and preserve the new file', async () => {
  const original = prompt({title:'before'});
  const {store,storage} = fixture(JSON.stringify({...blank(),prompts:[original]}));
  await store.load();
  const replaced = storage.raw.replace('before', 'edited');
  assert.equal(replaced.length, storage.raw.length);
  storage.raw = replaced;
  await assert.rejects(store.star(original.id), /changed/);
  assert.equal(storage.raw, replaced);
  assert.equal(storage.writes, 0);
  assert.deepEqual(store.data.prompts, [original]);
});
