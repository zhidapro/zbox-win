self.addEventListener('install', event => event.waitUntil(self.skipWaiting()));
self.addEventListener('activate', event => event.waitUntil(self.clients.claim()));
self.addEventListener('message', event => {if(event.data==='probe')event.waitUntil(fetch('http://127.0.0.1:18765/service-worker-fetch').catch(()=>{}));});
