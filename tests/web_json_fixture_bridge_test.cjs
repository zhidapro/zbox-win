'use strict';
const fs = require('node:fs');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const source = fs.readFileSync(require('node:path').join(__dirname, 'web_json_fixture_bridge.hpp'), 'utf8');
const match = source.match(/LR"JS\(([\s\S]*?)\)JS"/);
assert.ok(match, 'bridge literal');
let onReady, indicator;
const document = {
  addEventListener: (event, cb) => {assert.equal(event, 'DOMContentLoaded'); onReady = cb;},
  createElement: () => ({style:{},setAttribute(){},textContent:''}),
  body:{appendChild: node => {indicator=node;}}
};
const window = {};
vm.runInNewContext(match[1], {window, document, Promise, Error, Object});
(async () => {
  assert.equal((await window.toolbox.getContext()).language, 'zh');
  assert.equal(typeof window.toolbox.onContextChanged(()=>{}), 'function');
  onReady(); assert.equal(indicator.textContent, 'Fixture dirty: false');
  await window.toolbox.lifecycle.setDirty(true); assert.equal(indicator.textContent, 'Fixture dirty: true');
  await window.toolbox.lifecycle.setDirty(false); assert.equal(indicator.textContent, 'Fixture dirty: false');
  await assert.rejects(window.toolbox.clipboard.writeText('synthetic'), /fixture_clipboard_disabled/);
  assert.deepEqual(Object.keys(window.toolbox).sort(), ['clipboard','getContext','lifecycle','onContextChanged']);
  console.log('PASS isolated bridge context, dirty, clipboard rejection');
})().catch(error => {console.error(error);process.exitCode=1;});
