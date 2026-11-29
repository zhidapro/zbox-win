fetch('http://127.0.0.1:18765/worker-fetch').then(()=>{}).catch(()=>{});
try { const socket = new WebSocket('ws://127.0.0.1:18765/worker-socket');socket.onopen=()=>socket.close(); } catch (_) {}
setTimeout(()=>self.postMessage('probe sent; check listener'),3000);
