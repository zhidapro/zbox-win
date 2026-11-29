(() => {
  const output=document.getElementById('result');
  const report=value=>{output.textContent+='\n'+value;};
  output.textContent='Custom scheme tests started';
  try {const w=new Worker('worker.js');w.onmessage=e=>{report(e.data);w.terminate();};w.onerror=()=>report('dedicated worker failed');}catch(_){report('dedicated worker unavailable');}
  try {const url=URL.createObjectURL(new Blob(["postMessage('blob worker OK')"],{type:'text/javascript'}));const w=new Worker(url);w.onmessage=e=>{report(e.data);w.terminate();URL.revokeObjectURL(url);};w.onerror=()=>{report('blob worker failed');URL.revokeObjectURL(url);};}catch(_){report('blob worker unavailable');}
  WebAssembly.instantiate(new Uint8Array([0,97,115,109,1,0,0,0])).then(()=>report('WASM OK')).catch(()=>report('WASM failed'));
  if(navigator.serviceWorker)navigator.serviceWorker.register('service-worker.js').then(()=>report('service worker registered')).catch(()=>report('service worker failed'));else report('service worker unavailable');
  const missing=document.createElement('script');missing.src='missing.js';missing.onload=()=>report('missing resource unexpectedly loaded');missing.onerror=()=>report('missing resource failed');document.body.append(missing);
  fetch('http://127.0.0.1:18765/fetch').then(()=>report('loopback fetch response')).catch(()=>report('loopback fetch failed'));
  try {const s=new WebSocket('ws://127.0.0.1:18765/socket');s.onopen=()=>{report('loopback websocket opened');s.close();};s.onerror=()=>report('loopback websocket failed');}catch(_){report('loopback websocket unavailable');}
})();
