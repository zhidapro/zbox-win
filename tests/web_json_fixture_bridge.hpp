#pragma once
// Test-only stand-in. No host communication or operating-system access.
inline constexpr wchar_t kJsonFixtureBridge[] = LR"JS(
(() => {
  let dirty = false;
  let indicator = null;
  const display = () => { if (indicator) indicator.textContent = 'Fixture dirty: ' + dirty; };
  document.addEventListener('DOMContentLoaded', () => {
    indicator = document.createElement('div');
    indicator.setAttribute('role', 'status');
    indicator.style.cssText = 'position:fixed;right:4px;bottom:4px;z-index:9999;background:#fff;color:#000;border:1px solid #555;padding:4px;font:12px sans-serif';
    display(); document.body.appendChild(indicator);
  }, {once:true});
  const toolbox = Object.freeze({
    getContext: () => Promise.resolve({skin:'classic',theme:'light',language:'zh',jsonIndent:'2'}),
    onContextChanged: () => () => {},
    lifecycle: Object.freeze({setDirty: value => {dirty = !!value;display();return Promise.resolve();}}),
    clipboard: Object.freeze({writeText: () => Promise.reject(new Error('fixture_clipboard_disabled'))})
  });
  Object.defineProperty(window, 'toolbox', {value:toolbox, configurable:false, writable:false});
})();
)JS";
