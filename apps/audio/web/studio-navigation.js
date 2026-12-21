'use strict';
(() => {
  const host = location.hostname;
  const destinations = {
    intelligence: `http://${host}:18013/audio-intelligence.html`,
    podcast: `http://${host}:18013/podcast.html`,
    voice: `https://${host}:18043/#home`,
    composition: `http://${host}:18013/composition.html`,
    video: `http://${host}:18014/`,
    animation: `http://${host}:18014/animation`,
    'sound-lab': `http://${host}:18013/sound-lab.html`,
    learning: 'http://127.0.0.1:18015/',
  };

  // SIS AUDIO Intelligence: oitavo estúdio.
  for (const group of document.querySelectorAll(
      '.studio-destinations')) {
    if (group.querySelector('[data-studio="intelligence"]')) {
      continue;
    }
    const link = document.createElement('a');
    link.className = 'studio-destination nav-item app-item';
    link.dataset.studio = 'intelligence';
    link.href = destinations.intelligence;
    link.innerHTML = `<svg viewBox="0 0 24 24" aria-hidden="true">
    <path d="M3 12h3l3-7 4 14 4-10 2 3h2"/>
    <circle cx="12" cy="12" r="10"/>
  </svg>
  <span>Intelligence<small>Compreenda o som</small></span>`;
    group.appendChild(link);
  }
  for (const link of document.querySelectorAll('[data-studio], [data-platform]')) {
    const destination = destinations[link.dataset.studio || link.dataset.platform];
    if (destination) link.href = destination;
  }
})();
