'use strict';
// Keeps the whole page on the phone, so it opens even when its address does not answer. A new version replaces it all at once.
const CACHE = 'oqbprueba-a88b32531254';
const FILES = [
  './',
  'app.css',
  'app.js',
  'assets/Baloo2-ExtraBold.ttf',
  'assets/BebasNeue-Regular.ttf',
  'assets/InstrumentSans-Medium.ttf',
  'assets/app_logo.png',
  'assets/apple-touch-icon.png',
  'assets/consola.png',
  'assets/icon-192.png',
  'assets/icon-512.png',
  'assets/icon-maskable-512.png',
  'assets/upheavtt.ttf',
  'controller.js',
  'directo.js',
  'fsr.js',
  'idioma.js',
  'index.html',
  'manifest.webmanifest',
  'pads.js',
  'upscale.js',
];
self.addEventListener('install', (event) =>
  event.waitUntil(
    caches
      .open(CACHE)
      .then((cache) => cache.addAll(FILES.map((file) => new Request(file, { cache: 'reload' }))))
      .then(() => self.skipWaiting()),
  ),
);
self.addEventListener('activate', (event) =>
  event.waitUntil(
    caches
      .keys()
      .then((names) => Promise.all(names.filter((name) => name.startsWith('oqbprueba-') && name !== CACHE).map((name) => caches.delete(name))))
      .then(() => self.clients.claim()),
  ),
);
self.addEventListener('fetch', (event) => {
  const url = new URL(event.request.url);
  if (event.request.method !== 'GET' || url.origin !== location.origin) return;
  event.respondWith(caches.open(CACHE).then((cache) => cache.match(event.request, { ignoreSearch: true })).then((kept) => kept || fetch(event.request)));
});
