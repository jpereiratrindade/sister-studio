'use strict';
(() => {
  const host = location.hostname;
  const destinations = {
    podcast: `http://${host}:18013/podcast.html`,
    voice: `https://${host}:18043/#home`,
    composition: `http://${host}:18013/composition.html`,
    video: `http://${host}:18014/`,
    animation: `http://${host}:18014/animation`,
    'sound-lab': `http://${host}:18013/sound-lab.html`,
    learning: 'http://127.0.0.1:18015/',
  };
  for (const link of document.querySelectorAll('[data-studio], [data-platform]')) {
    const destination = destinations[link.dataset.studio || link.dataset.platform];
    if (destination) link.href = destination;
  }
})();
