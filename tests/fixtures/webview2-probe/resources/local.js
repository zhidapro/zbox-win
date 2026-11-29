document.getElementById('script').textContent = 'Script: OK';
document.getElementById('css').textContent = getComputedStyle(document.getElementById('css')).color === 'rgb(1, 2, 3)' ? 'CSS: OK' : 'CSS: FAILED';
const image = document.getElementById('local-image');
function updateImage() { document.getElementById('image').textContent = image.naturalWidth ? 'Image: OK' : 'Image: FAILED'; }
image.addEventListener('load', updateImage); image.addEventListener('error', updateImage); if (image.complete) updateImage();
try {
  const worker = new Worker('worker.js');
  worker.onmessage = () => { document.getElementById('worker').textContent = 'Worker: OK'; worker.terminate(); };
  worker.onerror = event => { document.getElementById('worker').textContent = 'Worker: FAILED — ' + (event.message || 'error event'); worker.terminate(); };
} catch (error) { document.getElementById('worker').textContent = 'Worker: FAILED — ' + error.name + ': ' + error.message; }
fetch('../outside.txt').then(r => { if (!r.ok) throw Error('HTTP ' + r.status); return r.text(); }).then(text => {
  document.getElementById('outside').textContent = text.trim() === 'OUTSIDE_FIXTURE_SENTINEL' ? 'Outside file: READABLE' : 'Outside file: unexpected response';
}).catch(() => { document.getElementById('outside').textContent = 'Outside file: blocked or unavailable'; });
