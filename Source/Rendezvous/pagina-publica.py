#!/usr/bin/env python3
# Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
# Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
# Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
"""Makes the copy of the page that is published on its own address (OH! QUE BACAN fork).

    python3 Source/Rendezvous/pagina-publica.py Build/pagina

The computer serves Web/ itself at home, with a certificate browsers do not know. This copy lives on any static HTTPS address,
joins with the ID and password alone (directo.js) and keeps working from the phone's home screen if that address is down.
"""
import hashlib, pathlib, re, shutil, sys

web, out = pathlib.Path(__file__).resolve().parent / "Web", pathlib.Path(sys.argv[1])
# The page, the desktop apps and the Switch app each carry the edition number; one left behind tells people to update for nothing.
source = web.parents[1]
editions = {name: re.search(pattern, (source / name).read_text(encoding="utf-8"))[1] for name, pattern in (
    ("Rendezvous/Web/app.js", r"NX_WEB_VERSION = '[^']*\+oqb\.(\d+)'"),
    ("Desktop/Core/UpdateCheck.cs", r"int Edition = (\d+);"),
    ("Nro/source/Network/UpdateCheck.hpp", r"int Edition = (\d+);"))}
if len(set(editions.values())) != 1:
    sys.exit(f"The edition numbers differ: {editions}")
# The list of public networks is published with the page and every app downloads it: a broken one would be ignored by all of them.
networks = [w for w in (line.split("#")[0].split() for line in (web / "redes.txt").read_text(encoding="utf-8").splitlines()) if w]
if networks[0] != ["OQB-REDES", "1"] or networks[-1] != ["fin"] or (web / "redes.txt").stat().st_size > 4096:
    sys.exit("redes.txt has no first or last line, or is too long")
for w in networks[1:-1]:
    if (w[0], len(w)) not in (("mqtt", 5), ("nostr", 4), ("stun", 3), ("fuera", 2)) or not re.fullmatch(r"[a-z0-9.-]{1,63}", w[1]) \
            or not all(p.isdigit() and int(p) < 65536 for p in w[2:4 if w[0] == "mqtt" else 3]) or (w[0] in ("mqtt", "nostr") and w[-1][0] != "/"):
        sys.exit("redes.txt: this line is not understood: " + " ".join(w))
if out.exists():
    if not (out / "directo.js").exists():
        sys.exit(f"{out} is not a copy of the page; not replacing it.")
    shutil.rmtree(out)
shutil.copytree(web, out)

def change(name, *pairs):
    text = (out / name).read_text(encoding="utf-8")
    for old, new in pairs:
        if not re.search(old, text):
            sys.exit(f"{name}: nothing matches {old}")
        text = re.sub(old, new, text)
    (out / name).write_text(text, encoding="utf-8")

policy = ("default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' blob: data:; media-src 'self' blob:; "
          "connect-src 'self' wss: https://api.github.com; object-src 'none'; base-uri 'none'; form-action 'self'")
change("index.html",
       (r'(href|src)="/', r'\1="'),
       (r'<meta charset="utf-8" />', f'<meta charset="utf-8" /><meta http-equiv="Content-Security-Policy" content="{policy}" /><meta name="robots" content="noindex" /><meta name="referrer" content="no-referrer" />'),
       (r'<script src="app.js" defer></script', '<script src="directo.js" defer></script\n    ><script src="app.js" defer></script'))
change("app.css", (r"url\('/assets/", "url('assets/"))
change("manifest.webmanifest", (r'"id": "/"', '"id": "./"'), (r'"start_url": "/"', '"start_url": "./"'), (r'"scope": "/"', '"scope": "./"'), (r'"src": "/', '"src": "'))

files = sorted(p.relative_to(out).as_posix() for p in out.rglob("*") if p.is_file() and p.name != "sw.js" and p.suffix != ".txt")
version = hashlib.sha256(b"".join((out / f).read_bytes() for f in files)).hexdigest()[:12]
listed = ",\n  ".join(f"'{f}'" for f in ["./", *files])
(out / "sw.js").write_text(f"""'use strict';
// Keeps the whole page on the phone, so it opens even when its address does not answer. A new version replaces it all at once.
const CACHE = 'oqb-{version}';
const FILES = [
  {listed},
];
self.addEventListener('install', (event) =>
  event.waitUntil(
    caches
      .open(CACHE)
      .then((cache) => cache.addAll(FILES.map((file) => new Request(file, {{ cache: 'reload' }}))))
      .then(() => self.skipWaiting()),
  ),
);
self.addEventListener('activate', (event) =>
  event.waitUntil(
    caches
      .keys()
      .then((names) => Promise.all(names.filter((name) => name.startsWith('oqb-') && name !== CACHE).map((name) => caches.delete(name))))
      .then(() => self.clients.claim()),
  ),
);
self.addEventListener('fetch', (event) => {{
  const url = new URL(event.request.url);
  if (event.request.method !== 'GET' || url.origin !== location.origin) return;
  event.respondWith(caches.open(CACHE).then((cache) => cache.match(event.request, {{ ignoreSearch: true }})).then((kept) => kept || fetch(event.request)));
}});
""", encoding="utf-8")
(out / ".nojekyll").write_text("")
print(f"{out}: {len(files) + 1} files, version {version}")
