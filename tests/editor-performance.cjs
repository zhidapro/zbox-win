// Opt in with node tests/editor-performance.cjs. Measures local engines only, excluding DOM and IPC.
const {performance} = require('node:perf_hooks');
const {readFileSync} = require('node:fs');
const {join} = require('node:path');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const {parseJSON, formatJSON, diffLines} = require('../resources/web/diff/editors.js');
const {groupChanges} = require('../resources/web/diff/model.js');
const T = require('../resources/web/timestamp/engine.js');

const scripts = ['vendor/sqlparser-bytes.js', 'vendor/sqlparser.js', 'engine.js'].map(filename =>
  new vm.Script(readFileSync(join(__dirname, '../resources/web/sql', filename), 'utf8'), {filename}));
function loadSQL() {
  const context = vm.createContext({TextDecoder, TextEncoder, atob, console});
  for (const script of scripts) script.runInContext(context);
  return vm.runInContext('SQL', context);
}

function measure(label, run, check, setup = () => {}) {
  check(run(setup()));
  const times = Array.from({length: 7}, () => {
    const input = setup();
    const start = performance.now();
    const result = run(input);
    const elapsed = performance.now() - start;
    check(result);
    return elapsed;
  }).sort((a, b) => a - b);
  console.log(label.padEnd(45), times[3].toFixed(3), 'ms');
}

console.log(process.version, process.platform, process.arch, 'median of 7 after 1 warmup');
const rows = (n, fn) => Array.from({length: n}, (_, i) => fn(i));
for (const n of [10, 10000]) {
  const source = JSON.stringify(rows(n, i => ({id: i, name: '样本' + i, active: i % 2 === 0})));
  const expected = JSON.stringify(JSON.parse(source), null, 2);
  measure('JSON parse + format ' + n + ' objects', () => formatJSON(parseJSON(source).tree),
    output => assert.equal(output, expected));
}
measure('SQL first format in fresh context', sql => sql.process('SELECT 1;', 'format'),
  output => assert.equal(output, 'SELECT\n  1;'), loadSQL);
const SQL = loadSQL();
for (const n of [1, 5000]) {
  const text = rows(n, i => "SELECT id, price FROM orders WHERE user_id = " + i + " AND status = 'paid';").join('\n');
  measure('SQL format ' + n + ' statements', () => SQL.process(text, 'format'),
    output => assert.equal(output.split(';').length - 1, n));
}
for (const n of [20, 2000]) {
  const left = rows(n, i => 'item ' + i + ' = ' + i);
  const right = left.map((s, i) => i % 2 ? s : s + '0').join('\n');
  const text = left.join('\n');
  for (const ignore of [false, true]) {
    measure('Diff ' + n + ' lines/side, ignore spaces ' + ignore,
      () => groupChanges(diffLines(text, right, ignore)), groups => assert.equal(groups.length, n / 2));
  }
}
for (const n of [10, 10000]) {
  const input = rows(n, i => String(1700000000 + i));
  measure('Timestamp ' + n + ' seconds to Asia/Shanghai',
    () => input.map(t => T.dateForInput(T.fromStamp(t), 'Asia/Shanghai')),
    output => assert.equal(T.fromDate(output.at(-1), 'Asia/Shanghai'), T.fromStamp(input.at(-1))));
}
const promptLibrary = new Function(readFileSync(join(__dirname, '../resources/web/prompt-library/library.js'), 'utf8') +
  '\nreturn PromptLibrary;')();
const prompts = rows(3000, i => ({
  title: 'Work ' + i, text: '测试文字AbCd'.repeat(60), tags: i % 5 ? ['AI'] : ['AI', '文案'], edited: 1
}));
for (const [query, expected] of [['work', 3000], ['文案', 600], ['work abcd 文案', 600]]) {
  measure('Prompt search 3,000 items: ' + query,
    () => promptLibrary.filter(prompts, {query}), found => assert.equal(found.length, expected));
}
