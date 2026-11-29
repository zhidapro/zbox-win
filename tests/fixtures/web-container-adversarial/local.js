(() => {
  const output = document.getElementById('result');
  const report = value => { output.textContent += '\n' + value; };
  output.textContent = 'Requests target loopback only; inspect listener log for actual delivery.';
  fetch('http://127.0.0.1:18765/fetch').then(r => report('fetch: response ' + r.status)).catch(() => report('fetch: failed'));
  fetch('http://127.0.0.1:18765/redirect').then(r => report('redirect: response ' + r.status)).catch(() => report('redirect: failed'));
  const script = document.createElement('script'); script.src = 'http://127.0.0.1:18765/script.js';
  script.onload = () => report('script: loaded'); script.onerror = () => report('script: failed'); document.body.append(script);
  const image = new Image(); image.src = 'http://127.0.0.1:18765/image.svg';
  image.onload = () => report('image: loaded'); image.onerror = () => report('image: failed');
  try {const socket = new WebSocket('ws://127.0.0.1:18765/socket'); socket.onopen = () => {report('websocket: opened');socket.close();}; socket.onerror = () => report('websocket: failed');}
  catch (_) {report('websocket: unavailable');}
  try {const worker = new Worker('worker.js'); worker.onmessage = event => {report('worker: ' + event.data); worker.terminate();};worker.onerror = () => report('worker: failed');}
  catch (_) {report('worker: unavailable');}
  if(!navigator.serviceWorker){report('service worker: unavailable');return;}
  navigator.serviceWorker.register('service-worker.js').then(async registration => {
    report('service worker: registered');
    const active = registration.active || registration.installing || registration.waiting;
    if(active)active.addEventListener('statechange', () => {if(active.state==='activated')active.postMessage('probe');});
    if(registration.active)registration.active.postMessage('probe');
  }).catch(() => report('service worker: failed'));
})();
