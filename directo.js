// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
'use strict';
// Joins a room with only its code, without any server of this project (OH! QUE BACAN fork). The browser's counterpart of
// Source/Desktop/Directo: both sides derive a mailbox name and a key from the code, pass a few sealed letters through public
// networks (Nostr relays and MQTT brokers), and then talk to each other directly. Only the copy of the page published on its own
// address loads this file; the page the computer serves at home asks that computer.
const Directo = (() => {
  // The networks, and the servers that tell each side its own address. redes.txt, next to this file, can change them without touching
  // the page; its rules are in Source/Host/source/net/network_list.h and ListaRedes.cs does the same. Those here stay as a reserve.
  const DE_FABRICA = `OQB-REDES 1
mqtt broker.emqx.io 1883 8084 /mqtt
mqtt broker.hivemq.com 1883 8884 /mqtt
mqtt test.mosquitto.org 1883 8081 /mqtt
nostr nos.lol 443 /
nostr relay.primal.net 443 /
nostr offchain.pub 443 /
nostr nostr.mom 443 /
nostr relay.damus.io 443 /
stun stun.cloudflare.com 3478
stun stun.l.google.com 19302
stun stun.nextcloud.com 3478
stun stun.sipgate.net 3478
fin`;
  function leeLista(escrita) {
    const lineas = (s) =>
      s
        .split('\n')
        .map((l) => l.split('#')[0].split(/[ \t\r]+/).filter(Boolean))
        .filter((p) => p.length);
    const servidor = (s) => /^[a-z0-9.-]{1,63}$/.test(s),
      ruta = (s) => /^\/[A-Za-z0-9/_.-]{0,30}$/.test(s),
      puerto = (s) => /^\d{1,5}$/.test(s) && +s < 65536;
    const junta = (todas, fuera) => {
      const v = { mqtt: new Set(), nostr: new Set(), stun: new Set(), consola: false };
      const pon = (tipo, x) => {
        const quien = x.replace(/(\w)\/.*/, '$1'); // the same server and port with another path is the same one
        if (v[tipo].size >= 8) return false;
        if (!ya.has(quien)) v[tipo].add(x);
        ya.add(quien);
        return true;
      };
      const ya = new Set();
      for (const p of todas) {
        if (p.length < 3 || !servidor(p[1]) || fuera.has(p[1]) || !puerto(p[2])) continue;
        if (p[0] === 'mqtt' && p.length === 5 && puerto(p[3]) && +p[3] && ruta(p[4])) {
          if (pon('mqtt', `mqtt+wss://${p[1]}:${+p[3]}${p[4]}`) && +p[2]) v.consola = true;
        } else if (p[0] === 'nostr' && p.length === 4 && +p[2] && ruta(p[3])) pon('nostr', `nostr+wss://${p[1]}:${+p[2]}${p[3]}`);
        else if (p[0] === 'stun' && p.length === 3 && +p[2]) pon('stun', `stun:${p[1]}:${+p[2]}`);
      }
      return v;
    };
    const suyas = escrita && escrita.length <= 4096 ? lineas(escrita) : [],
      entera = suyas.length > 1 && suyas[0].join(' ') === 'OQB-REDES 1' && suyas.at(-1).join(' ') === 'fin';
    const fuera = new Set(suyas.filter((p) => p[0] === 'fuera' && p.length === 2).map((p) => p[1]));
    let v = entera && junta([...suyas, ...lineas(DE_FABRICA)], fuera);
    const suya = !!v && v.consola && v.stun.size > 0;
    if (!suya) v = junta(lineas(DE_FABRICA), new Set());
    return { suya, redes: [...v.nostr, ...v.mqtt], espejos: [{ urls: [...v.stun].slice(0, 2) }] };
  }
  let lista = leeLista('');
  try {
    lista = leeLista(localStorage.getItem('oqb-redes'));
  } catch {}
  fetch('redes.txt', { cache: 'no-cache' })
    .then((r) => (r.ok ? r.text() : ''))
    .then((t) => {
      const nueva = leeLista(t);
      if (!nueva.suya) return;
      lista = nueva;
      localStorage.setItem('oqb-redes', t);
    })
    .catch(() => {});
  const MUCHAS = 48; // connections opened at once on a mobile network, see PuertaWeb.cs
  const texto = new TextEncoder(),
    lee = new TextDecoder();
  const hex = (b) => Array.from(b, (x) => x.toString(16).padStart(2, '0')).join('');
  const azar = (n) => crypto.getRandomValues(new Uint8Array(n));
  const junta = (...partes) => {
    const r = new Uint8Array(partes.reduce((n, p) => n + p.length, 0));
    let at = 0;
    for (const p of partes) {
      r.set(p, at);
      at += p.length;
    }
    return r;
  };
  const base64 = (b) => {
    let s = '';
    for (let i = 0; i < b.length; i += 8192) s += String.fromCharCode(...b.subarray(i, i + 8192));
    return btoa(s);
  };
  const deBase64 = (s) => Uint8Array.from(atob(s), (c) => c.charCodeAt(0));
  const espera = (ms) => new Promise((r) => setTimeout(r, ms));
  const sha = async (b) => new Uint8Array(await crypto.subtle.digest('SHA-256', b));

  // ---- the code: mailbox name and key (CodigoDirecto in Buzon.cs) ----
  async function codigoDe(id, clave) {
    const base = await crypto.subtle.importKey('raw', texto.encode(id + clave), 'PBKDF2', false, ['deriveBits']);
    const k = new Uint8Array(
      await crypto.subtle.deriveBits(
        { name: 'PBKDF2', hash: 'SHA-256', salt: texto.encode('OQB Remote Play directo 1'), iterations: 600000 },
        base,
        512,
      ),
    );
    const buzon = hex(k.subarray(0, 16)),
      llave = await crypto.subtle.importKey('raw', k.subarray(32), 'AES-GCM', false, ['encrypt', 'decrypt']),
      modo = (iv) => ({ name: 'AES-GCM', iv, additionalData: texto.encode(buzon), tagLength: 128 });
    return {
      buzon,
      // letter on the wire: 12 nonce, 16 tag, ciphertext
      async sella(carta) {
        const iv = azar(12),
          c = new Uint8Array(await crypto.subtle.encrypt(modo(iv), llave, texto.encode(JSON.stringify(carta))));
        return junta(iv, c.subarray(-16), c.subarray(0, -16));
      },
      async abre(b) {
        if (b.length < 29 || b.length > 49152) return null;
        try {
          const claro = await crypto.subtle.decrypt(modo(b.slice(0, 12)), llave, junta(b.subarray(28), b.subarray(12, 28)));
          return JSON.parse(lee.decode(claro));
        } catch {
          return null;
        }
      },
    };
  }

  // ---- Nostr's signature (BIP-340 over secp256k1), which browsers do not have. The key is made for this visit and protects
  // nothing: the letters are sealed on their own, so its timing does not matter. ----
  const P = 0xfffffffffffffffffffffffffffffffffffffffffffffffffffffffefffffc2fn,
    N = 0xfffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364141n,
    G = [
      0x79be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798n,
      0x483ada7726a3c4655da4fbfc0e1108a8fd17b448a68554199c47d08ffb10d4b8n,
      1n,
    ];
  const mod = (a, m = P) => ((a %= m) < 0n ? a + m : a);
  function inverso(a) {
    let [r, s, t, u] = [P, mod(a), 0n, 1n];
    while (s) {
      const q = r / s;
      [r, s, t, u] = [s, r - q * s, u, t - q * u];
    }
    return mod(t);
  }
  function dobla([x, y, z]) {
    const a = mod(y * y),
      s = mod(4n * x * a),
      m = mod(3n * x * x),
      x3 = mod(m * m - 2n * s);
    return [x3, mod(m * (s - x3) - 8n * a * a), mod(2n * y * z)];
  }
  function suma(p, q) {
    if (!p[2]) return q;
    if (!q[2]) return p;
    const z1 = mod(p[2] * p[2]),
      z2 = mod(q[2] * q[2]),
      u1 = mod(p[0] * z2),
      u2 = mod(q[0] * z1),
      s1 = mod(p[1] * z2 * q[2]),
      s2 = mod(q[1] * z1 * p[2]);
    if (u1 === u2) return s1 === s2 ? dobla(p) : [1n, 1n, 0n];
    const h = mod(u2 - u1),
      r = mod(s2 - s1),
      h2 = mod(h * h),
      h3 = mod(h * h2),
      v = mod(u1 * h2),
      x = mod(r * r - h3 - 2n * v);
    return [x, mod(r * (v - x) - s1 * h3), mod(h * p[2] * q[2])];
  }
  function por(k) {
    let r = [1n, 1n, 0n],
      q = G;
    for (; k; k >>= 1n) {
      if (k & 1n) r = suma(r, q);
      q = dobla(q);
    }
    const z = inverso(r[2]),
      z2 = mod(z * z);
    return [mod(r[0] * z2), mod(r[1] * z2 * z)];
  }
  const numero = (b) => BigInt('0x' + hex(b)),
    bytes = (n) => Uint8Array.from(n.toString(16).padStart(64, '0').match(/../g), (x) => parseInt(x, 16));
  function secreto() {
    for (;;) {
      const k = numero(azar(32));
      if (k && k < N) return k;
    }
  }
  function firmante() {
    let d = secreto();
    const [x, y] = por(d);
    if (y & 1n) d = N - d;
    const publica = bytes(x);
    return {
      publica: hex(publica),
      async firma(mensaje) {
        let k = secreto();
        const [rx, ry] = por(k);
        if (ry & 1n) k = N - k;
        const marca = await sha(texto.encode('BIP0340/challenge')),
          e = mod(numero(await sha(junta(marca, marca, bytes(rx), publica, mensaje))), N);
        return hex(bytes(rx)) + hex(bytes(mod(k + e * d, N)));
      },
    };
  }

  // ---- the public networks ----
  function nostr(url, buzon, quien, llega, lista) {
    const s = new WebSocket(url);
    s.onopen = () => s.send(JSON.stringify(['REQ', 's', { kinds: [21877], '#x': [buzon], limit: 0 }]));
    s.onmessage = (e) => {
      let m;
      try {
        m = JSON.parse(e.data);
      } catch {
        return;
      }
      if (m[0] === 'EOSE') lista();
      else if (m[0] === 'EVENT' && typeof m[2]?.content === 'string')
        try {
          llega(deBase64(m[2].content));
        } catch {}
    };
    return {
      s,
      async publica(carta) {
        const e = {
          pubkey: quien().publica,
          created_at: Math.floor(Date.now() / 1000),
          kind: 21877,
          tags: [['x', buzon]],
          content: base64(carta),
        };
        const id = await sha(texto.encode(JSON.stringify([0, e.pubkey, e.created_at, e.kind, e.tags, e.content])));
        s.send(JSON.stringify(['EVENT', { ...e, id: hex(id), sig: await quien().firma(id) }]));
      },
    };
  }
  function mqtt(url, buzon, llega, lista) {
    const s = new WebSocket(url, 'mqtt'),
      cadena = (t) => {
        const b = texto.encode(t);
        return junta([b.length >> 8, b.length & 255], b);
      },
      paquete = (tipo, cuerpo) => {
        const largo = [];
        let n = cuerpo.length;
        do {
          const d = n % 128;
          n = Math.floor(n / 128);
          largo.push(n ? d | 128 : d);
        } while (n);
        return junta([tipo], largo, cuerpo);
      },
      tema = 'oqbdirecto/' + buzon;
    let resto = new Uint8Array(0);
    s.binaryType = 'arraybuffer';
    s.onopen = () => s.send(paquete(0x10, junta(cadena('MQTT'), [4, 2, 0, 60], cadena('oqb' + hex(azar(8))))));
    s.onmessage = (e) => {
      resto = junta(resto, new Uint8Array(e.data));
      for (;;) {
        let largo = 0,
          at = 1,
          peso = 1;
        for (;;) {
          if (at >= resto.length) return;
          const d = resto[at++];
          largo += (d & 127) * peso;
          peso *= 128;
          if (!(d & 128)) break;
          if (at > 4) return s.close();
        }
        if (resto.length < at + largo) return;
        const tipo = resto[0] >> 4,
          c = resto.slice(at, at + largo);
        const qos = (resto[0] >> 1) & 3;
        resto = resto.slice(at + largo);
        if (tipo === 2) {
          if (c[1]) return s.close();
          s.send(paquete(0x82, junta([0, 1], cadena(tema), [0])));
        } else if (tipo === 9) lista();
        else if (tipo === 3) llega(c.slice(2 + ((c[0] << 8) | c[1]) + (qos ? 2 : 0)));
      }
    };
    return { s, publica: async (carta) => s.send(paquete(0x30, junta(cadena(tema), carta))) };
  }

  // The same mailbox in every network at once; a letter that arrives twice is the caller's business.
  function abreBuzon(codigo, llega, alAbrir) {
    const abiertas = new Set(),
      todas = [];
    let quien = null;
    const firma = () => (quien ??= firmante());
    for (const direccion of window.OQB_REDES || lista.redes) {
      try {
        const entra = async (b) => {
            const c = await codigo.abre(b);
            if (c && c.v === 1 && Math.abs(Date.now() / 1000 - c.hora) < 900) llega(c);
          },
          lista = () => {
            if (abiertas.has(red)) return;
            abiertas.add(red);
            alAbrir(red);
          };
        const red = direccion.startsWith('nostr+')
          ? nostr(direccion.slice(6), codigo.buzon, firma, entra, lista)
          : mqtt(direccion.slice(5), codigo.buzon, entra, lista);
        red.consola = !direccion.startsWith('nostr+'); // the console only speaks MQTT
        red.s.onclose = () => abiertas.delete(red);
        todas.push(red);
      } catch {}
    }
    return {
      abiertas,
      publica: (cartas) => abiertas.forEach((r) => cartas.manda(r)),
      cierra: () => todas.forEach((r) => r.s.close()),
    };
  }

  // Resolves when the browser knows its own addresses, or after a moment with what it has.
  function direcciones(conexion, limite) {
    return new Promise((listo) => {
      if (conexion.iceGatheringState === 'complete') return listo();
      const fin = setTimeout(listo, limite);
      conexion.addEventListener('icegatheringstatechange', () => {
        if (conexion.iceGatheringState === 'complete') {
          clearTimeout(fin);
          listo();
        }
      });
    });
  }
  const dato = (sdp, nombre) => (new RegExp(`^a=${nombre}:(\\S+)`, 'm').exec(sdp) || [])[1];

  // ---- the console itself, with no computer (Source/Host/source/modes/DirectoWeb.c) ----
  // It has no room for a browser's whole description, so each side's letter says only what the other cannot know, and the console's
  // description is written here.
  const partes = (sdp) => sdp.trimEnd().split(/\r?\n(?=m=)/);
  const parte = (sdp, tipo) => partes(sdp).find((p) => p.startsWith('m=' + tipo)) || '';
  const TIEMPO = /^a=extmap:(\d+)(?:\/\S+)? http:\/\/www\.webrtc\.org\/experiments\/rtp-hdrext\/abs-send-time$/m;
  // The console sends H.264 High without B frames; the closest profile this browser takes comes first.
  const PERFILES = ['640c', '64', '4d', '42e0', '42'];
  function formatos(oferta) {
    const video = parte(oferta, 'video'),
      gusto = (f) => PERFILES.findIndex((p) => (/profile-level-id=(\w+)/i.exec(f)?.[1] || '42').toLowerCase().startsWith(p));
    const h264 = [...video.matchAll(/^a=fmtp:(\d+) (.*packetization-mode=1.*)$/gm)]
      .filter(([, n, f]) => new RegExp(`^a=rtpmap:${n} H264/90000`, 'mi').test(video) && gusto(f) >= 0)
      .sort((a, b) => gusto(a[2]) - gusto(b[2]))[0];
    const opus = /^a=rtpmap:(\d+) opus\/48000\/2/im.exec(parte(oferta, 'audio'));
    return h264 && opus && { video: +h264[1], ajustes: h264[2], sonido: +opus[1], tiempo: +(TIEMPO.exec(video)?.[1] || 0) };
  }
  const publicas = (sdp) =>
    [...sdp.matchAll(/^a=candidate:\S+ 1 udp \d+ (\d+\.\d+\.\d+\.\d+) (\d+) typ srflx/gim)].slice(0, 4).map((m) => ['publica', m[1], +m[2]]);
  // `c`: the console's letter, with its addresses, its credentials (u, p) and its certificate's fingerprint (f).
  function descripcion(oferta, c) {
    const f = formatos(oferta);
    if (!f || !/^[\w+/]{4,32}$/.test(c.u) || !/^[\w+/]{22,64}$/.test(c.p) || !/^[0-9a-f]{64}$/.test(c.f) || !Array.isArray(c.dir)) return null;
    const comun = [
      'c=IN IP4 0.0.0.0',
      `a=ice-ufrag:${c.u}`,
      `a=ice-pwd:${c.p}`,
      `a=fingerprint:sha-256 ${c.f.toUpperCase().match(/../g).join(':')}`,
      'a=setup:passive',
    ];
    c.dir.slice(0, 8).forEach(([via, ip, puerto], i) => {
      if (!/^\d+\.\d+\.\d+\.\d+$/.test(ip) || !(puerto > 0 && puerto < 65536)) return;
      const casa = via === 'casa';
      comun.push(
        `a=candidate:${i + 1} 1 udp ${(casa ? 2130706431 : 1694498815) - i} ${ip} ${+puerto} typ ${casa ? 'host' : 'srflx raddr 0.0.0.0 rport 0'}`,
      );
    });
    comun.push('a=end-of-candidates');
    const lineas = ['v=0', 'o=- 1 1 IN IP4 0.0.0.0', 's=-', 't=0 0', 'a=ice-lite', 'a=msid-semantic: WMS *'];
    const grupo = /^a=group:BUNDLE.*$/m.exec(oferta);
    if (grupo) lineas.push(grupo[0]);
    for (const p of partes(oferta).slice(1)) {
      const propia = [...comun, `a=mid:${dato(p, 'mid')}`];
      if (p.startsWith('m=application')) {
        lineas.push('m=application 9 UDP/DTLS/SCTP webrtc-datachannel', ...propia, 'a=sctp-port:5000', 'a=max-message-size:1024');
        continue;
      }
      const video = p.startsWith('m=video'),
        n = video ? f.video : f.sonido,
        tiempo = TIEMPO.exec(p);
      lineas.push(`m=${video ? 'video' : 'audio'} 9 UDP/TLS/RTP/SAVPF ${n}`, ...propia, 'a=sendonly', 'a=rtcp-mux');
      if (f.tiempo && tiempo && +tiempo[1] === f.tiempo) lineas.push(tiempo[0]);
      if (video)
        lineas.push(
          `a=rtpmap:${n} H264/90000`,
          `a=fmtp:${n} ${f.ajustes}`,
          `a=rtcp-fb:${n} nack`,
          `a=rtcp-fb:${n} nack pli`,
          `a=rtcp-fb:${n} goog-remb`,
          'a=msid:nxvideo nxvideo0',
        );
      else lineas.push(`a=rtpmap:${n} opus/48000/2`, `a=fmtp:${n} stereo=1;sprop-stereo=1`, 'a=msid:nxaudio nxaudio0');
    }
    return lineas.join('\r\n') + '\r\n';
  }

  // crea(config) makes a connection as the page needs it, not yet in use; gana(una) is called once, with the one that got through.
  // `sigue()` false = the user gave up. Throws an Error with a text for the page.
  async function conecta({ id, clave, crea, gana, sigue, anota }) {
    if (!window.isSecureContext || !crypto.subtle) throw new Error('This browser cannot join with the code.');
    const pendientes = new Map();
    let buzon = null,
      ganadora = null,
      vivas = [];
    const certificado = await RTCPeerConnection.generateCertificate({ name: 'ECDSA', namedCurve: 'P-256' });
    const nueva = (iceServers) => {
      const una = crea({ iceServers, certificates: [certificado], bundlePolicy: 'max-bundle' });
      const dentro = () => {
        if (ganadora || una.connection.connectionState !== 'connected') return;
        ganadora = una;
        for (const otra of vivas) if (otra !== una) otra.connection.close();
        gana(una);
        avisa();
      };
      una.connection.addEventListener('connectionstatechange', dentro);
      vivas.push(una);
      return una;
    };
    let avisa;
    const dentro = new Promise((r) => (avisa = r));
    const cierra = () => {
      buzon?.cierra();
      for (const una of vivas) if (una !== ganadora) una.connection.close();
    };
    // Sends a letter until its answer comes back (public networks may lose one). `corta`: the same for the console, which only reads
    // that one; whoever has the room answers. Either may be null.
    async function pregunta(codigo, larga, corta, limite) {
      const paraTodos = larga && (await codigo.sella(larga)),
        paraConsola = corta && (await codigo.sella(corta)),
        { yo } = larga || corta;
      const sellada = {
        manda(red) {
          if (paraConsola && red.consola) red.publica(paraConsola).catch(() => {});
          if (paraTodos) red.publica(paraTodos).catch(() => {});
        },
      };
      return new Promise((listo, falla) => {
        const manda = () => buzon.publica(sellada);
        const cada = setInterval(() => {
            if (!sigue()) termina(null, new Error('cancelled'));
            else if (Date.now() - desde > limite) termina(null, new Error(buzon.abiertas.size
              ? 'No room answered. Check the ID and password, and that OQB Remote Play is open on the Switch or the computer.'
              : 'Could not reach the public networks. Check your internet.'));
            else if (Date.now() - ultima > 3000) {
              ultima = Date.now();
              manda();
            }
          }, 200),
          desde = Date.now();
        let ultima = desde;
        const termina = (r, error) => {
          clearInterval(cada);
          pendientes.delete(yo);
          if (error) falla(error);
          else listo(r);
        };
        pendientes.set(yo, { termina, sellada });
        manda();
      });
    }
    const carta = (sdp, claves, para) => ({
      v: 1,
      t: 'web',
      yo: hex(azar(12)),
      para,
      hora: Math.floor(Date.now() / 1000),
      cambia: false,
      pub: '',
      dir: [],
      sdp,
      claves,
    });
    // The same letter for the console: under 1400 bytes.
    const cartaCorta = ({ yo, para, hora }, sdp, cambia, dir) => {
      const f = formatos(sdp),
        huella = /^a=fingerprint:sha-256 (\S+)/im.exec(sdp);
      if (!f || !huella) return null;
      const { video, sonido, tiempo } = f;
      return { v: 1, t: 'webtoca', yo, para, hora, cambia, pub: '', dir, huella: huella[1].replace(/:/g, '').toLowerCase(), video, sonido, tiempo };
    };
    const acepta = (una, c) =>
      una.connection.setRemoteDescription({ type: 'answer', sdp: c.sdp || descripcion(una.connection.localDescription.sdp, c) });
    try {
      const primera = nueva(lista.espejos);
      const oferta = primera.connection
        .createOffer()
        .then((o) => primera.connection.setLocalDescription(o))
        .then(() => direcciones(primera.connection, 1500));
      const codigo = await codigoDe(id, clave);
      buzon = abreBuzon(
        codigo,
        (c) => {
          const p = pendientes.get(c.para);
          if (!p) return;
          if (c.t === 'webaqui' && (c.sdp || c.u)) p.termina(c);
          else if (c.t === 'lleno') p.termina(null, new Error('The room is full. Try again when someone leaves.'));
        },
        (red) => pendientes.forEach((p) => p.sellada.manda(red)),
      );
      await oferta;
      const suyo = primera.connection.localDescription.sdp;
      const saluda = carta(suyo, [[dato(suyo, 'ice-ufrag'), dato(suyo, 'ice-pwd')]], '');
      const respuesta = await pregunta(codigo, saluda, cartaCorta(saluda, suyo, false, publicas(suyo)), 16000);
      const consola = !respuesta.sdp;
      anota(consola ? 'direct: the console answered' : 'direct: the room answered');
      await acepta(primera, respuesta);
      await Promise.race([dentro, espera(3500)]);
      // This device's internet (mobile data, usually) shows a different port to everybody: open many and let the other side look for one.
      let antes = saluda.yo;
      const vistas = [...new Set(suyo.split(/\r?\n/).filter((l) => / typ srflx/.test(l)))];
      for (let vez = 0; vez < 2 && !ganadora && sigue(); vez++) {
        anota(`direct: trying ${MUCHAS} connections at once`);
        const viejas = vivas;
        vivas = [];
        for (const una of viejas) una.connection.close();
        const varias = Array.from({ length: MUCHAS }, () => nueva([]));
        await Promise.all(
          varias.map(async (una) => {
            await una.connection.setLocalDescription(await una.connection.createOffer());
            await direcciones(una.connection, 1000);
          }),
        );
        const sdps = varias.map((una) => una.connection.localDescription.sdp);
        const otra = carta(
          sdps[0].trimEnd() + '\r\n' + vistas.join('\r\n') + '\r\n',
          sdps.map((s) => [dato(s, 'ice-ufrag'), dato(s, 'ice-pwd')]),
          antes,
        );
        antes = otra.yo;
        const c = consola
          ? await pregunta(codigo, null, cartaCorta(otra, sdps[0], true, publicas(suyo)), 20000)
          : await pregunta(codigo, otra, null, 20000);
        await Promise.all(varias.map((una) => acepta(una, c).catch(() => {})));
        await Promise.race([dentro, espera(15000)]);
      }
      if (!ganadora && sigue())
        throw new Error('The two connections could not reach each other directly. Try from another Wi-Fi or with mobile data.');
    } finally {
      cierra();
    }
  }
  return { conecta, codigoDe, firmante };
})();
