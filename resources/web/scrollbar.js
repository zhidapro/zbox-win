(() => {
  const idleTimers = new WeakMap();
  window.addEventListener('scroll', event => {
    const viewport = event.target === document ? document.scrollingElement : event.target;
    if (!(viewport instanceof Element)) return;

    viewport.classList.add('zbox-scrolling');
    clearTimeout(idleTimers.get(viewport));
    idleTimers.set(viewport, setTimeout(() => {
      viewport.classList.remove('zbox-scrolling');
      idleTimers.delete(viewport);
    }, 900));
  }, { capture: true, passive: true });
})();
