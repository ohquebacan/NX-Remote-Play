// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
'use strict';
const el = (id) => document.getElementById(id);
// Log kept in memory for "Export logs". It never holds a ticket, password, Session ID, token or network address.
const nxLogStart = Date.now(),
  nxLogLines = [];
function nxLog(text) {
  nxLogLines.push(`[${((Date.now() - nxLogStart) / 1000).toFixed(1).padStart(8)}s] ${text}`);
  if (nxLogLines.length > 2000) nxLogLines.splice(0, nxLogLines.length - 2000);
}
function nxLogEnvironment() {
  const c = navigator.connection || {},
    standalone = matchMedia('(display-mode: standalone)').matches || navigator.standalone === true;
  let h264 = 'unknown';
  try {
    h264 = RTCRtpReceiver.getCapabilities('video').codecs.some((x) => /h264/i.test(x.mimeType)) ? 'yes' : 'no';
  } catch {}
  return [
    `Page: ${location.protocol}//(server)${location.pathname}`,
    `Browser: ${navigator.userAgent}`,
    `Language: ${navigator.language}; online ${navigator.onLine}; connection ${c.effectiveType || '?'} ${c.downlink || '?'} Mbps`,
    `Screen: ${screen.width}x${screen.height} at ${window.devicePixelRatio}x; window ${innerWidth}x${innerHeight}`,
    `Secure context: ${window.isSecureContext}; installed app: ${standalone}; H.264 receive: ${h264}`,
  ];
}
nxLog('page opened');
for (const line of nxLogEnvironment()) nxLog(line);
window.addEventListener('error', (event) => nxLog(`error: ${event.message} (${event.filename}:${event.lineno})`));
window.addEventListener('unhandledrejection', (event) =>
  nxLog(`error: unhandled rejection: ${event.reason && event.reason.message ? event.reason.message : event.reason}`),
);
// Saves the log as a text file: the share sheet where the browser offers one for files (phones), else a download.
async function exportLogs() {
  const stamp = new Date().toISOString().replace(/[-:]/g, '').replace(/\..*/, '').replace('T', '-'),
    name = `NX-Remote-Play-web-log-${stamp}.txt`,
    text =
      `== NX-Remote-Play web player log ==\n` +
      `Created: ${new Date().toString()}\n` +
      `Send this file with a description of what went wrong. It holds no passwords, Session IDs, tickets or addresses.\n\n` +
      nxLogLines.join('\n') +
      '\n';
  const file = new File([text], name, { type: 'text/plain' });
  try {
    if (navigator.canShare && navigator.canShare({ files: [file] })) {
      await navigator.share({ files: [file], title: 'OQB Remote Play log' });
      nxLog('log shared');
      return;
    }
  } catch (error) {
    if (error && error.name === 'AbortError') return;
  }
  const link = document.createElement('a');
  link.href = URL.createObjectURL(file);
  link.download = name;
  document.body.append(link);
  link.click();
  link.remove();
  setTimeout(() => URL.revokeObjectURL(link.href), 10000);
  nxLog('log downloaded');
}
// Update check: asks GitHub for the newest published release and compares its tag with this page's version.
// The desktop app, the Android app and the Switch app make the same check (COMPATIBILITY.md "Update check").
const NX_WEB_VERSION = '1.0.0-beta.2+oqb.9'; // "+oqb.N": edition of the OH! QUE BACAN fork; raise it with every release
const NX_RELEASES_API = 'https://api.github.com/repos/ohquebacan/NX-Remote-Play/releases?per_page=10';
let updateRunning = false,
  updateAnnounced = false;
function parseVersion(text) {
  let s = String(text).trim().replace(/^[vV]/, '').split('+')[0];
  let pre = [];
  const dash = s.indexOf('-');
  if (dash >= 0) {
    pre = s.slice(dash + 1).split('.');
    s = s.slice(0, dash);
  }
  const core = s.split('.');
  if (core.length !== 3 || !core.every((p) => /^\d+$/.test(p)) || pre.some((p) => p === '')) return null;
  return { core: core.map(Number), pre };
}
// Semantic version order: 1 newer, -1 older, 0 equal, null when either side is not a version.
function compareVersions(a, b) {
  const x = parseVersion(a),
    y = parseVersion(b);
  if (!x || !y) return null;
  for (let i = 0; i < 3; i++) if (x.core[i] !== y.core[i]) return x.core[i] > y.core[i] ? 1 : -1;
  if (!x.pre.length || !y.pre.length) return x.pre.length === y.pre.length ? 0 : x.pre.length ? -1 : 1;
  for (let i = 0; i < Math.min(x.pre.length, y.pre.length); i++) {
    const p = x.pre[i],
      q = y.pre[i],
      np = /^\d+$/.test(p),
      nq = /^\d+$/.test(q);
    if (p === q) continue;
    if (np && nq) return Number(p) > Number(q) ? 1 : -1;
    if (np || nq) return np ? -1 : 1;
    return p > q ? 1 : -1;
  }
  return Math.sign(x.pre.length - y.pre.length);
}
// Version order first; with the same version, the higher edition of this fork is the newer one.
function isNewer(a, b) {
  const order = compareVersions(a, b),
    edition = (tag) => Number((/\+oqb\.(\d+)$/.exec(tag) || [])[1] || 0);
  return order > 0 || (order === 0 && edition(a) > edition(b));
}
function showUpdateState(text) {
  for (const node of document.querySelectorAll('[data-update-status]')) node.textContent = T(text);
}
async function checkForUpdates() {
  if (updateRunning) return;
  updateRunning = true;
  showUpdateState('Checking...');
  try {
    const response = await fetch(NX_RELEASES_API, { headers: { Accept: 'application/vnd.github+json' }, cache: 'no-store' });
    if (!response.ok) throw new Error(`HTTP ${response.status}`);
    let newest = '';
    for (const release of await response.json()) {
      const tag = release && !release.draft ? String(release.tag_name || '') : '';
      if (compareVersions(tag, '0.0.0') !== null && (!newest || isNewer(tag, newest))) newest = tag;
    }
    if (newest && isNewer(newest, NX_WEB_VERSION)) {
      const version = newest.replace(/^[vV]/, '');
      showUpdateState(`Update available: ${version}`);
      nxLog(`update check: ${version} is available`);
      if (!updateAnnounced && el('player').hidden) {
        updateAnnounced = true;
        el('updateText').textContent = T(`Version ${version} is out. This page is ${NX_WEB_VERSION}.`);
        el('updateDialog').hidden = false;
        el('updateOpen').focus();
      }
    } else {
      showUpdateState('Up to date');
      nxLog('update check: up to date');
    }
  } catch (error) {
    showUpdateState('Could not check');
    nxLog(`update check failed: ${error && error.message ? error.message : error}`);
  } finally {
    updateRunning = false;
  }
}
// A shared link fills the session ID only. Passwords stay out of URLs/history.
const linkSession = new URLSearchParams(location.search).get('session');
if (linkSession && /^[A-Za-z0-9]{5}$/.test(linkSession))
  el('sessionId').value = linkSession.toUpperCase();
// A session link from the desktop app carries the session's token in the URL fragment (never sent to a server in a request line, not in
// Referer, removed from the address bar at once). It replaces the password for this join; it stays valid until the host's USB session ends.
let linkToken = (/^#t=([0-9A-Fa-f]{64})$/.exec(location.hash) || [])[1] || null;
// The published copy of the page gets the ID and password there instead (it has no computer to ask).
const linkCodes = typeof Directo !== 'undefined' && /^#s=([A-Z0-9]{5})([A-Z0-9]{5})$/i.exec(location.hash);
if (location.hash) {
  try {
    history.replaceState(null, '', location.pathname + location.search);
  } catch {}
}
if (linkToken) el('password').required = false;
if (linkCodes) {
  el('sessionId').value = linkCodes[1].toUpperCase();
  el('password').value = linkCodes[2].toUpperCase();
}
let pc = null,
  ws = null,
  epoch = 0,
  frame = null,
  frameSequence = 0,
  frameOffset = 0,
  homeUrl = null,
  gamePending = false;
let candidateBacklog = [],
  pendingHomeUrl = null;
// What the connection attempt found, shown when it ends: tells a blocked network path from other failures.
function pathNote(note) {
  return note
    ? ` Network path: ICE ${note.state || 'never started'}; this browser offered ${[...note.local].join(', ') || 'no candidates'}; the host offered ${[...note.remote].join(', ') || 'no candidates'}.`
    : '';
}
// Measurement readout drawn over the video. One button/H key hides or shows ALL of it; the button is never hidden.
let statsTimer = null,
  statsPrev = null,
  statsMode,
  lastSeq = null;
const homeStats = {
  received: 0,
  shown: 0,
  hostSkipped: 0,
  busyDropped: 0,
  broken: 0,
  lastShownAt: 0,
};
// Stats drawn over the picture: 0 off, 1 frame rate, 2 frame rate and details.
statsMode = 0;
try {
  statsMode = Math.min(2, Math.max(0, Number(localStorage.getItem('nxStatsMode')) || 0));
} catch {}
function applyStatsVisibility() {
  el('stats').hidden = statsMode < 2;
  document.body.classList.toggle('show-fps', statsMode >= 1);
  el('statsToggle').querySelector('em').textContent = T(['Off', 'FPS', 'Details'][statsMode]);
  try {
    localStorage.setItem('nxStatsMode', String(statsMode));
  } catch {}
}
function toggleStats() {
  statsMode = (statsMode + 1) % 3;
  applyStatsVisibility();
}
el('statsToggle').addEventListener('click', toggleStats);
el('statsToggle').addEventListener('pointerdown', (event) => event.stopPropagation());
applyStatsVisibility();
function stopStats() {
  if (statsTimer) {
    clearInterval(statsTimer);
    statsTimer = null;
  }
  statsPrev = null;
  el('stats').textContent = '';
  publishStats(NaN, 0, 0, NaN);
}
function publishStats(fps, width, height, rtt) {
  const text = Number.isFinite(fps) ? `${Math.round(fps)} FPS` : '– FPS';
  el('fpsPill').textContent = text;
  el('statFps').textContent = text;
  const size = width && height ? `${width}×${height}` : '';
  el('statRes').textContent = size;
  el('statRes').hidden = !size;
  const lag = Number.isFinite(rtt) ? `${Math.round(rtt)} ms` : '';
  el('statRtt').textContent = lag;
  el('statRtt').hidden = !lag;
}
async function sampleStats(connection) {
  if (connection !== pc) return;
  let video = null,
    pair = null,
    audio = null;
  (await connection.getStats()).forEach((report) => {
    if (report.type === 'inbound-rtp' && report.kind === 'video') video = report;
    if (report.type === 'inbound-rtp' && report.kind === 'audio') audio = report;
    if (report.type === 'candidate-pair' && report.state === 'succeeded' && report.nominated)
      pair = report;
  });
  const now = performance.now(),
    lines = [],
    home = { ...homeStats };
  if (video) {
    if (statsPrev?.video) {
      const dt = (now - statsPrev.at) / 1000,
        p = statsPrev.video,
        fps = (video.framesDecoded - p.framesDecoded) / dt;
      const emitted = video.jitterBufferEmittedCount - p.jitterBufferEmittedCount,
        jb = emitted > 0 ? ((video.jitterBufferDelay - p.jitterBufferDelay) / emitted) * 1000 : NaN;
      const decoded = video.framesDecoded - p.framesDecoded,
        decode = decoded > 0 ? ((video.totalDecodeTime - p.totalDecodeTime) / decoded) * 1000 : NaN;
      const received =
        Number.isFinite(video.framesReceived) && Number.isFinite(p.framesReceived)
          ? (video.framesReceived - p.framesReceived) / dt
          : fps;
      publishStats(
        received,
        video.frameWidth,
        video.frameHeight,
        pair && pair.currentRoundTripTime != null ? pair.currentRoundTripTime * 1000 : NaN,
      );
      lines.push(
        `Video ${fps.toFixed(1)} fps ${video.frameWidth || '?'}x${video.frameHeight || '?'}  dropped ${(video.framesDropped || 0) - (p.framesDropped || 0)}/s (${video.framesDropped || 0} total)  lost ${(video.packetsLost || 0) - (p.packetsLost || 0)}/s`,
      );
      lines.push(
        `Jitter buffer ${Number.isFinite(jb) ? jb.toFixed(0) : '–'} ms (target 0)  decode ${Number.isFinite(decode) ? decode.toFixed(1) : '–'} ms  freezes ${video.freezeCount || 0}  RTT ${pair && pair.currentRoundTripTime != null ? (pair.currentRoundTripTime * 1000).toFixed(0) : '–'} ms`,
      );
      reportWebStats(
        now,
        dt,
        video,
        p,
        audio,
        statsPrev.audio,
        pair,
        fps,
        received,
        jb,
        decode,
        decoded,
        emitted,
      );
    } else lines.push('Video: measuring…');
  } else lines.push('Video: no stream yet');
  if (statsPrev?.home && (home.received || home.shown || now - homeStats.lastShownAt < 5000)) {
    const dt = (now - statsPrev.at) / 1000,
      p = statsPrev.home;
    lines.push(
      `HOME ${((home.shown - p.shown) / dt).toFixed(1)} shown/s  received ${((home.received - p.received) / dt).toFixed(1)}/s  skipped by host ${home.hostSkipped - p.hostSkipped}  busy-dropped ${home.busyDropped - p.busyDropped}  broken ${home.broken - p.broken}`,
    );
  }
  el('stats').textContent = lines.join('\n');
  statsPrev = { at: now, video, audio, home };
}
// Measurement only: the numbers the readout above is built from, sent to the host once a second over the "home" data channel as
// "w1,<27 numbers>" (empty = this browser does not provide it). The host writes them to web-browser-*.csv next to its own delivery
// numbers so a latency build-up can be read from both ends. Nothing else is sent; an older host ignores the message.
let homeChannel = null,
  webStatsTick = 0;
function reportWebStats(
  now,
  dt,
  video,
  p,
  audio,
  pa,
  pair,
  fps,
  received,
  jb,
  decode,
  decoded,
  emitted,
) {
  if (++webStatsTick % 5 === 0)
    nxLog(
      `stream: ${Math.round(fps || 0)} fps, ${video.frameWidth}x${video.frameHeight}, dropped ${video.framesDropped}, lost ${video.packetsLost}, freezes ${video.freezeCount}, rtt ${pair && pair.currentRoundTripTime != null ? Math.round(pair.currentRoundTripTime * 1000) : '?'} ms, decode ${Number.isFinite(decode) ? Math.round(decode * 10) / 10 : '?'} ms`,
    );
  const channel = homeChannel;
  if (!channel || channel.readyState !== 'open' || channel.bufferedAmount > 2048) return;
  const d = (a, b, k) =>
    a && b && Number.isFinite(a[k]) && Number.isFinite(b[k]) ? a[k] - b[k] : NaN;
  const ifdSum = d(video, p, 'totalInterFrameDelay'),
    ifdSq = d(video, p, 'totalSquaredInterFrameDelay');
  const ifdMean = decoded > 0 && Number.isFinite(ifdSum) ? (ifdSum / decoded) * 1000 : NaN;
  const ifdStd =
    decoded > 0 && Number.isFinite(ifdSq) && Number.isFinite(ifdMean)
      ? Math.sqrt(Math.max(0, (ifdSq / decoded) * 1e6 - ifdMean * ifdMean))
      : NaN;
  const target = emitted > 0 ? (d(video, p, 'jitterBufferTargetDelay') / emitted) * 1000 : NaN;
  const aEmit = d(audio, pa, 'jitterBufferEmittedCount'),
    aJitter = aEmit > 0 ? (d(audio, pa, 'jitterBufferDelay') / aEmit) * 1000 : NaN;
  const rxPackets = d(video, p, 'packetsReceived'),
    rxKbps = (d(video, p, 'bytesReceived') * 8) / dt / 1000;
  const fields = [
    now,
    fps,
    received,
    video.frameWidth,
    video.frameHeight,
    jb,
    target,
    decode,
    ifdMean,
    ifdStd,
    video.framesDropped,
    video.packetsLost,
    rxPackets,
    rxKbps,
    video.nackCount,
    video.pliCount,
    video.freezeCount,
    Number.isFinite(video.totalFreezesDuration) ? video.totalFreezesDuration * 1000 : NaN,
    pair && pair.currentRoundTripTime != null ? pair.currentRoundTripTime * 1000 : NaN,
    aJitter,
    d(audio, pa, 'concealedSamples'),
    d(audio, pa, 'removedSamplesForAcceleration'),
    d(audio, pa, 'insertedSamplesForDeceleration'),
    audio ? audio.packetsLost : NaN,
    document.hidden ? 1 : 0,
    emitted > 0 ? (d(video, p, 'jitterBufferMinimumDelay') / emitted) * 1000 : NaN,
    aEmit > 0 ? (d(audio, pa, 'jitterBufferTargetDelay') / aEmit) * 1000 : NaN,
  ];
  try {
    channel.send(
      'w1,' +
        fields.map((v) => (Number.isFinite(v) ? String(Math.round(v * 100) / 100) : '')).join(','),
    );
  } catch {}
}
function startStats(connection) {
  stopStats();
  statsTimer = setInterval(() => {
    sampleStats(connection).catch(() => {});
  }, 1000);
}
let input = null,
  grant = 0n,
  inputSequence = 0,
  touchEnabled = false,
  touchPointer = null;
const pressed = new Map();
// On-screen sticks: { pointer, x, y } with x/y in -1..1 (y up), or null when not held.
const touchSticks = [null, null];
let screenTouch = null;
// Per-client "disconnect controller": off = this page sends no pad state, keys or HOME, so it takes no player place; touch still works.
let padEnabled = true;
try {
  padEnabled = localStorage.getItem('nxPadEnabled') !== '0';
} catch {}
function renderPadToggle() {
  const b = el('padToggle');
  if (!b) return;
  b.setAttribute('aria-pressed', padEnabled ? 'true' : 'false');
  b.querySelector('em').textContent = T(padEnabled ? 'On' : 'Off');
}
el('padToggle')?.addEventListener('click', () => {
  padEnabled = !padEnabled;
  try {
    localStorage.setItem('nxPadEnabled', padEnabled ? '1' : '0');
  } catch {}
  releaseControls();
  sendControls(true);
  renderPadToggle();
  applyUi();
});
renderPadToggle();
function releaseControls() {
  pressed.clear();
  touchSticks.fill(null);
  document.querySelectorAll('#controls .knob').forEach((knob) => (knob.style.transform = ''));
  screenTouch = null;
  touchPointer = null;
  document.querySelectorAll('.pressed').forEach((button) => button.classList.remove('pressed'));
}
function inputFrame(owner, sequence, state) {
  const bytes = new ArrayBuffer(48),
    view = new DataView(bytes);
  view.setUint32(0, 0x3149584e, true);
  view.setUint16(4, 1, true);
  view.setUint16(6, 48, true);
  view.setBigUint64(8, owner, true);
  view.setUint32(16, sequence, true);
  view.setBigUint64(20, BigInt(state.keys & 65535), true);
  state.axes.forEach((axis, index) =>
    view.setInt16(28 + index * 2, Math.max(-32768, Math.min(32767, axis)), true),
  );
  view.setUint8(36, state.home ? 1 : 0);
  view.setUint8(37, state.touch ? 1 : 0);
  view.setUint16(38, state.touch?.x || 0, true);
  view.setUint16(40, state.touch?.y || 0, true);
  return bytes;
}
function sendControls(neutral = false) {
  const pad = neutral || !padEnabled ? null : controllerInput.poll();
  if (!grant || input?.readyState !== 'open' || input.bufferedAmount > 4096) return;
  const state = { keys: 0, axes: [0, 0, 0, 0], home: false, touch: neutral ? null : screenTouch };
  if (!neutral) {
    if (padEnabled) {
      for (const value of pressed.values()) {
        if (value === 'home') state.home = true;
        else state.keys |= 1 << value;
      }
      if (pad) controllerInput.apply(pad, state);
      // A held on-screen stick wins over the same physical stick.
      touchSticks.forEach((stick, index) => {
        if (!stick) return;
        state.axes[index * 2] = Math.round(stick.x * 32767);
        state.axes[index * 2 + 1] = Math.round(stick.y * 32767);
      });
    }
  }
  try {
    input.send(inputFrame(grant, inputSequence++ >>> 0, state));
  } catch {
    grant = 0n;
    releaseControls();
  }
}
setInterval(() => {
  if (!document.hidden) sendControls();
}, 50);
controllerInput.init(() => {
  releaseControls();
  sendControls(true);
});
// A connected gamepad takes the on-screen buttons away, so only the game is left; they come back when it goes.
let gamepadOn = false;
for (const name of ['gamepadconnected', 'gamepaddisconnected'])
  window.addEventListener(name, () => {
    try {
      gamepadOn = Array.from(navigator.getGamepads?.() || []).some((pad) => pad?.connected);
    } catch {
      gamepadOn = false;
    }
    ui.padsAnyway = false;
    sendControls();
    applyUi();
  });
document.querySelectorAll('#controls [data-key],#controls [data-home]').forEach((button) => {
  button.addEventListener('pointerdown', (event) => {
    if (!grant) return;
    event.preventDefault();
    button.setPointerCapture(event.pointerId);
    pressed.set(event.pointerId, button.dataset.home ? 'home' : Number(button.dataset.key));
    button.classList.add('pressed');
    sendControls();
  });
  const up = (event) => {
    pressed.delete(event.pointerId);
    button.classList.remove('pressed');
    sendControls();
  };
  button.addEventListener('pointerup', up);
  button.addEventListener('pointercancel', up);
  button.addEventListener('lostpointercapture', up);
});
document.querySelectorAll('#controls .stick').forEach((base) => {
  const index = Number(base.dataset.stick),
    knob = base.querySelector('.knob');
  const move = (event) => {
    const rect = base.getBoundingClientRect(),
      radius = rect.width / 2;
    let x = (event.clientX - rect.left - radius) / radius,
      y = (event.clientY - rect.top - radius) / radius;
    const length = Math.hypot(x, y);
    if (length > 1) {
      x /= length;
      y /= length;
    }
    // offsetWidth: a stick made bigger or smaller scales its knob's travel too.
    knob.style.transform = `translate(${x * base.offsetWidth * 0.3}px, ${y * base.offsetWidth * 0.3}px)`;
    // Small dead zone so resting a thumb on the centre sends neutral.
    const live = Math.hypot(x, y) < 0.12 ? 0 : 1;
    touchSticks[index] = { pointer: event.pointerId, x: x * live, y: -y * live };
    sendControls();
  };
  base.addEventListener('pointerdown', (event) => {
    if (!grant || touchSticks[index]) return;
    event.preventDefault();
    base.setPointerCapture(event.pointerId);
    base.classList.add('pressed');
    move(event);
  });
  base.addEventListener('pointermove', (event) => {
    if (touchSticks[index]?.pointer === event.pointerId) move(event);
  });
  const up = (event) => {
    if (touchSticks[index]?.pointer !== event.pointerId) return;
    touchSticks[index] = null;
    knob.style.transform = '';
    base.classList.remove('pressed');
    sendControls();
  };
  base.addEventListener('pointerup', up);
  base.addEventListener('pointercancel', up);
  base.addEventListener('lostpointercapture', up);
});
function touchPoint(event) {
  const rect = el('viewport').getBoundingClientRect(),
    width = (fillingScreen() ? Math.max : Math.min)(rect.width, (rect.height * 16) / 9),
    height = (width * 9) / 16;
  const x = event.clientX - rect.left - (rect.width - width) / 2,
    y = event.clientY - rect.top - (rect.height - height) / 2;
  if (x < 0 || y < 0 || x >= width || y >= height) return null;
  return {
    x: Math.min(1279, Math.floor((x / width) * 1280)),
    y: Math.min(719, Math.floor((y / height) * 720)),
  };
}
el('viewport').addEventListener('pointerdown', (event) => {
  if (!grant || !touchEnabled || touchPointer !== null) return;
  const point = touchPoint(event);
  if (!point) return;
  event.preventDefault();
  touchPointer = event.pointerId;
  screenTouch = point;
  el('viewport').setPointerCapture(event.pointerId);
  sendControls();
});
el('viewport').addEventListener('pointermove', (event) => {
  if (event.pointerId !== touchPointer) return;
  screenTouch = touchPoint(event);
  sendControls();
});
for (const name of ['pointerup', 'pointercancel', 'lostpointercapture'])
  el('viewport').addEventListener(name, (event) => {
    if (event.pointerId !== touchPointer) return;
    screenTouch = null;
    touchPointer = null;
    sendControls();
  });
el('touch').addEventListener('click', () => {
  touchEnabled = !touchEnabled;
  el('viewport').classList.toggle('touch-enabled', touchEnabled);
  el('touch').setAttribute('aria-pressed', touchEnabled);
  el('touch').querySelector('em').textContent = T(touchEnabled ? 'On' : 'Off');
  screenTouch = null;
  sendControls();
  refreshMenu();
});
window.addEventListener('blur', () => {
  releaseControls();
  sendControls(true);
});
document.addEventListener('visibilitychange', () => {
  if (document.hidden) {
    releaseControls();
    sendControls(true);
  }
});
// detail (event codes, what the network path offered) goes to the log only.
let toastTimer = 0,
  lastStatus = '';
function status(text, detail = '') {
  const usual = text.startsWith('Connected');
  if (usual && text === lastStatus) return; // reported again with every picture
  lastStatus = text;
  el('status').textContent = T(text);
  // In the stream the usual state is on the top bar; anything else shows for a moment at the bottom.
  el('status').classList.toggle('show', !usual);
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => el('status').classList.remove('show'), 3500);
  nxLog('status: ' + text + detail);
  joinStatus(text);
}
// The join page shows a failure under the codes, and "Connecting…" on the button itself.
const codeErrors = new Set([
  'Enter the five-character ID and password.',
  'No active bridge is available with that ID and password. Check the host and Switch connection.',
  'No room answered. Check the ID and password, and that OQB Remote Play is open on the Switch or the computer.',
]);
function joinStatus(text) {
  const busy = text === 'Connecting…',
    failed = !busy && text !== 'Ready' && !el('join').hidden;
  el('joinStatus').textContent = failed ? T(text) : '';
  el('joinStatus').hidden = !failed;
  el('joinForm').classList.toggle('bad-codes', failed && codeErrors.has(text));
  el('connect').textContent = T(busy ? 'Connecting…' : 'Join');
}
// ---- the two five-character codes: one input each, drawn as five boxes ----
const codeInputs = ['sessionId', 'password'].map(el);
const cleanCode = (text) => String(text).toUpperCase().replace(/[^A-Z0-9]/g, '');
function paintCodes() {
  for (const field of codeInputs) {
    const active = document.activeElement === field;
    [...field.parentNode.querySelectorAll('.boxes i')].forEach((box, index) => {
      const letter = field.value[index] || '';
      box.textContent = letter && ui.streamer ? '•' : letter;
      box.classList.toggle('full', !!letter);
      box.classList.toggle('next', active && index === Math.min(field.value.length, 4));
    });
  }
  el('joinForm').classList.toggle(
    'complete',
    codeInputs.every((field) => field.value.length === 5),
  );
}
codeInputs.forEach((field, index) => {
  const other = codeInputs[1 - index],
    toEnd = () => field.setSelectionRange(field.value.length, field.value.length);
  field.addEventListener('input', () => {
    // Both codes pasted together fill both fields.
    const text = cleanCode(field.value);
    field.value = text.slice(0, 5);
    if (index === 0 && text.length > 5) other.value = text.slice(5, 10);
    if (index === 0 && text.length >= 5) other.focus();
    if (!el('joinStatus').hidden) joinStatus('Ready');
    paintCodes();
  });
  field.addEventListener('keydown', (event) => {
    if (event.key === 'Backspace' && index === 1 && !field.value) {
      event.preventDefault();
      other.focus();
    }
    if (event.key === 'Enter' && index === 0 && other.value.length < 5) {
      event.preventDefault();
      other.focus();
    }
  });
  for (const name of ['focus', 'click', 'keyup']) field.addEventListener(name, toEnd);
  for (const name of ['focus', 'blur']) field.addEventListener(name, paintCodes);
});
function showNetwork() {
  el('net').textContent = T(navigator.onLine ? 'Online' : 'No internet');
  el('net').classList.toggle('off', !navigator.onLine);
}
for (const name of ['online', 'offline']) window.addEventListener(name, showNetwork);
showNetwork();
function connectedStatus() {
  status(grant ? 'Connected • You have control' : 'Connected • View only');
  setState(grant ? 'Connected' : 'View only', true);
}
function setState(text, ok) {
  if (el('state').dataset.text === text) return;
  el('state').dataset.text = text;
  nxLog('state: ' + text);
  el('state').textContent = T(text);
  el('topBar').classList.toggle('ok', !!ok);
}
function receiveControlNotification(text) {
  if (typeof text !== 'string' || !/^control:[0-9]{1,20}$/.test(text)) return;
  const next = BigInt(text.slice(8));
  if (next > 0xffffffffffffffffn || next === grant || (next !== 0n && next < grant)) return;
  releaseControls();
  grant = next;
  inputSequence = 0;
  el('controls').hidden = !grant;
  if (grant) connectedStatus();
  else status('Restoring controls automatically...');
  sendControls(true);
}
function clear() {
  sendControls(true);
  grant = 0n;
  input = null;
  releaseControls();
  el('controls').hidden = true;
  stopStats();
  homeChannel = null;
  lastSeq = null;
  epoch++;
  if (ws) {
    ws.onclose = null;
    ws.close();
    ws = null;
  }
  if (pc) {
    pc.close();
    pc = null;
  }
  candidateBacklog = [];
  frame = null;
  frameOffset = 0;
  gamePending = false;
  el('video').srcObject = null;
  el('home').hidden = true;
  el('home').onload = null;
  el('home').onerror = null;
  el('home').removeAttribute('src');
  el('waiting').hidden = false;
  if (homeUrl) {
    URL.revokeObjectURL(homeUrl);
    homeUrl = null;
  }
  if (pendingHomeUrl) {
    URL.revokeObjectURL(pendingHomeUrl);
    pendingHomeUrl = null;
  }
  el('join').hidden = false;
  el('player').hidden = true;
  el('connect').disabled = false;
  el('video').muted = true;
  soundLabel();
}
// Joined with the code: no server tells the computer that this page left.
function sayBye() {
  if (typeof Directo !== 'undefined' && homeChannel?.readyState === 'open') homeChannel.send('bye');
}
function signal(type, payload) {
  if (ws?.readyState === WebSocket.OPEN) ws.send(JSON.stringify({ session: '', type, payload }));
}
// ---- name and device key for the host (Desktop Sources/DeviceKey.cs) ----
// A desktop host that keeps names and trusted devices offers "k1,<challenge hex>" on the home channel. The page answers with its
// nickname ("n1,<name>") and, where the browser allows it (a secure page), "k1,<public key hex>,<signature hex>": an ECDSA P-256
// key made once per browser, kept in IndexedDB and never readable by the page, signing SHA-256("NXRP-DEVKEY-1" || challenge).
const nicknameMax = 24;
function cleanNickname(text) {
  return Array.from(String(text || '').replace(/[ -]/g, '').trim())
    .slice(0, nicknameMax)
    .join('')
    .trim();
}
function deviceKeyStore(mode, use) {
  return new Promise((resolve, reject) => {
    const open = indexedDB.open('nx-remote-play', 1);
    open.onupgradeneeded = () => open.result.createObjectStore('keys');
    open.onerror = () => reject(open.error);
    open.onsuccess = () => {
      const db = open.result,
        request = use(db.transaction('keys', mode).objectStore('keys'));
      request.onsuccess = () => {
        resolve(request.result);
        db.close();
      };
      request.onerror = () => {
        reject(request.error);
        db.close();
      };
    };
  });
}
async function deviceKeyPair() {
  const saved = await deviceKeyStore('readonly', (store) => store.get('device'));
  if (saved) return saved;
  const pair = await crypto.subtle.generateKey({ name: 'ECDSA', namedCurve: 'P-256' }, false, ['sign', 'verify']);
  await deviceKeyStore('readwrite', (store) => store.put(pair, 'device'));
  return pair;
}
const toHex = (bytes) => Array.from(new Uint8Array(bytes), (b) => b.toString(16).padStart(2, '0')).join('');
// Without a nickname the host lists the kind of device. An iPad's Safari says it is a Mac, but only the iPad has a touch screen.
function deviceKind() {
  const agent = navigator.userAgent;
  if (/iPhone|iPod/.test(agent)) return 'iPhone';
  if (/iPad/.test(agent) || (/Macintosh/.test(agent) && navigator.maxTouchPoints > 1)) return 'iPad';
  return (/Android|Windows|Macintosh|Linux/.exec(agent) || [''])[0].replace('Macintosh', 'Mac').replace('Windows', 'PC');
}
async function answerKeyOffer(channel, challengeHex) {
  const name = cleanNickname(el('nickname').value) || deviceKind();
  if (name && channel.readyState === 'open') channel.send('n1,' + name);
  if (!window.isSecureContext || !crypto.subtle || !window.indexedDB || !/^[0-9a-f]{32}$/.test(challengeHex)) return;
  try {
    const pair = await deviceKeyPair(),
      challenge = new Uint8Array(challengeHex.match(/../g).map((h) => parseInt(h, 16))),
      message = new Uint8Array([...new TextEncoder().encode('NXRP-DEVKEY-1'), ...challenge]),
      publicKey = await crypto.subtle.exportKey('raw', pair.publicKey),
      signature = await crypto.subtle.sign({ name: 'ECDSA', hash: 'SHA-256' }, pair.privateKey, message);
    if (channel.readyState === 'open') channel.send('k1,' + toHex(publicKey) + ',' + toHex(signature));
  } catch (error) {
    nxLog('device key unavailable: ' + (error && error.message));
  }
}
function receiveHome(event) {
  if (typeof event.data === 'string') {
    if (event.data === 'bye' && event.target === homeChannel) {
      clear();
      status('Connection ended.');
      return;
    }
    if (event.data.startsWith('k1,')) {
      void answerKeyOffer(event.target, event.data.slice(3));
      return;
    }
    if (event.data === 'game') {
      // An image load can finish after the game notification and cover live video.
      // Keep the displayed HOME image until a decoded game frame, but retire pending loads.
      frame = null;
      frameOffset = 0;
      if (pendingHomeUrl) {
        URL.revokeObjectURL(pendingHomeUrl);
        pendingHomeUrl = null;
      }
      gamePending = true;
    }
    return;
  }
  const data = event.data;
  if (!(data instanceof ArrayBuffer) || data.byteLength < 13) return;
  const header = new DataView(data),
    sequence = header.getUint32(0, true),
    total = header.getUint32(4, true),
    offset = header.getUint32(8, true);
  if (total < 1 || total > 0x54000 || offset > total || data.byteLength - 12 > total - offset) {
    frame = null;
    homeStats.broken++;
    return;
  }
  if (offset === 0) {
    if (lastSeq !== null && sequence > lastSeq + 1) homeStats.hostSkipped += sequence - lastSeq - 1;
    lastSeq = sequence;
    frameSequence = sequence;
    frame = new Uint8Array(total);
    frameOffset = 0;
  }
  if (!frame || sequence !== frameSequence || total !== frame.length || offset !== frameOffset) {
    if (frame) homeStats.broken++;
    frame = null;
    return;
  }
  frame.set(new Uint8Array(data, 12), offset);
  frameOffset += data.byteLength - 12;
  if (frameOffset === total) {
    const complete = frame;
    frame = null;
    homeStats.received++;
    if (pendingHomeUrl) {
      homeStats.busyDropped++;
      return;
    }
    const current = epoch,
      url = URL.createObjectURL(new Blob([complete], { type: 'image/jpeg' }));
    pendingHomeUrl = url;
    el('home').onload = () => {
      if (current !== epoch || pendingHomeUrl !== url) return;
      homeStats.shown++;
      homeStats.lastShownAt = performance.now();
      if (homeUrl) URL.revokeObjectURL(homeUrl);
      homeUrl = url;
      pendingHomeUrl = null;
      el('home').hidden = false;
      el('waiting').hidden = true;
      gamePending = false;
      connectedStatus();
    };
    el('home').onerror = () => {
      if (pendingHomeUrl === url) {
        URL.revokeObjectURL(url);
        pendingHomeUrl = null;
      }
    };
    el('home').src = url;
  }
}
function videoFrame() {
  if (gamePending || el('home').hidden) {
    el('home').hidden = true;
    el('waiting').hidden = true;
    gamePending = false;
    connectedStatus();
  }
  if (el('video').requestVideoFrameCallback) el('video').requestVideoFrameCallback(videoFrame);
}
if (el('video').requestVideoFrameCallback) el('video').requestVideoFrameCallback(videoFrame);
el('video').addEventListener('playing', () => {
  if (gamePending || el('home').hidden) {
    el('home').hidden = true;
    el('waiting').hidden = true;
    gamePending = false;
    connectedStatus();
  }
});
// One WebRTC connection as the stream needs it: picture, sound, HOME pictures and input. Joining with the code makes several and
// uses the first that gets through, so nothing here touches the page until useConnection().
function newConnection(config, current, note) {
  const connection = new RTCPeerConnection(config),
    unit = { connection, tracks: [] };
  connection.oniceconnectionstatechange = () => {
    if (current === epoch && (!pc || connection === pc)) {
      note.state = connection.iceConnectionState;
      nxLog('ice: ' + note.state);
    }
  };
  const video = connection.addTransceiver('video', { direction: 'recvonly' }),
    audio = connection.addTransceiver('audio', { direction: 'recvonly' });
  if (video.setCodecPreferences) {
    const formats = RTCRtpReceiver.getCapabilities('video').codecs.filter(
      (codec) => codec.mimeType.toLowerCase() === 'video/h264',
    );
    if (formats.length) video.setCodecPreferences(formats);
  }
  if (audio.setCodecPreferences) {
    const formats = RTCRtpReceiver.getCapabilities('audio').codecs.filter(
      (codec) => codec.mimeType.toLowerCase() === 'audio/opus',
    );
    if (formats.length) audio.setCodecPreferences(formats);
  }
  const home = connection.createDataChannel('home', { ordered: true, maxRetransmits: 0 });
  home.binaryType = 'arraybuffer';
  home.onmessage = receiveHome;
  const input = connection.createDataChannel('input', { ordered: false, maxRetransmits: 0 });
  input.binaryType = 'arraybuffer';
  input.onmessage = (event) => {
    if (current === epoch && connection === pc) receiveControlNotification(event.data);
  };
  input.onclose = () => {
    if (current === epoch && connection === pc) {
      grant = 0n;
      releaseControls();
      el('controls').hidden = true;
    }
  };
  connection.ontrack = (event) => {
    if (current !== epoch) return;
    // Ask the browser for the smallest video receive buffer; the readout shows what it actually uses.
    if (event.track.kind === 'video' && event.receiver) {
      try {
        event.receiver.jitterBufferTarget = 0;
      } catch {
        try {
          event.receiver.playoutDelayHint = 0;
        } catch {}
      }
    }
    unit.tracks.push(event.track);
    if (connection === pc) showTrack(event.track);
  };
  unit.home = home;
  unit.input = input;
  return unit;
}
function showTrack(track) {
  const stream = el('video').srcObject || new MediaStream();
  stream.addTrack(track);
  el('video').srcObject = stream;
  el('video')
    .play()
    .catch(() => {});
}
function useConnection(unit, current = epoch, note = null) {
  const connection = unit.connection;
  pc = connection;
  homeChannel = unit.home;
  input = unit.input;
  unit.tracks.forEach(showTrack);
  const changed = () => {
    if (current !== epoch || connection !== pc) return;
    nxLog('connection: ' + connection.connectionState);
    if (connection.connectionState === 'connected') {
      startStats(connection);
      el('join').hidden = true;
      el('player').hidden = false;
      el('password').value = '';
      setState('Connecting', false);
      status('Connected • Waiting for video');
    }
    if (['failed', 'closed'].includes(connection.connectionState)) {
      clear();
      status('Connection ended. You can reconnect.', pathNote(note));
    }
  };
  connection.onconnectionstatechange = changed;
  if (connection.connectionState === 'connected') changed();
}
// Without a server: the published copy of the page (directo.js) finds the computer with the code alone.
async function joinDirect(id, password, current) {
  const note = { state: '', local: new Set(), remote: new Set() };
  try {
    await Directo.conecta({
      id,
      clave: password,
      crea: (config) => newConnection(config, current, note),
      gana: (unit) => {
        if (current === epoch) useConnection(unit, current, note);
        else unit.connection.close();
      },
      sigue: () => current === epoch,
      anota: nxLog,
    });
  } catch (error) {
    if (current !== epoch) return;
    clear();
    status(error.message || 'Connection failed.', pathNote(note));
  }
}
el('joinForm').addEventListener('submit', async (event) => {
  event.preventDefault();
  clear();
  const current = epoch;
  el('connect').disabled = true;
  status('Connecting…');
  const id = el('sessionId').value.trim().toUpperCase(),
    password = el('password').value.trim().toUpperCase();
  const token = linkToken;
  linkToken = null;
  el('password').required = true; // one automatic attempt per page load, never a retry loop
  try {
    if (!/^[A-Z0-9]{5}$/.test(id) || (!token && !/^[A-Z0-9]{5}$/.test(password)))
      throw new Error('Enter the five-character ID and password.');
    if (typeof Directo !== 'undefined') return await joinDirect(id, password, current);
    const response = await fetch('/v1/rtc/session', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(token ? { id, token } : { id, password }),
      cache: 'no-store',
      signal: AbortSignal.timeout(7000),
    });
    if (current !== epoch) return;
    if (!response.ok)
      throw new Error(
        token && response.status === 404
          ? 'This link is no longer valid: the host session it belonged to has ended. Ask for the current link, or enter the ID and password.'
          : response.status === 409
            ? 'The bridge is offline or already has a viewer.'
            : 'No active bridge is available with that ID and password. Check the host and Switch connection.',
      );
    const ticket = await response.json();
    if (!/^[0-9A-F]{64}$/.test(ticket.ticket)) throw new Error('Invalid connection response.');
    if (ticket.iceServers && (!Array.isArray(ticket.iceServers) || ticket.iceServers.length > 8))
      throw new Error('Invalid connection servers.');
    if (ticket.relayOnly) throw new Error('Relay connections are unsupported.');
    for (const server of ticket.iceServers || []) {
      if (
        !Array.isArray(server.urls) ||
        server.urls.length < 1 ||
        server.urls.length > 8 ||
        server.urls.some(
          (url) => typeof url !== 'string' || url.length > 256 || !url.startsWith('stun:'),
        ) ||
        server.username ||
        server.credential
      )
        throw new Error('Only direct connection discovery is supported.');
    }
    const note = { state: '', local: new Set(), remote: new Set() };
    const unit = newConnection({ iceServers: ticket.iceServers || [], iceTransportPolicy: 'all' }, current, note);
    const connection = unit.connection;
    useConnection(unit, current, note);
    let offerSent = false,
      outgoingCandidates = [];
    connection.onicecandidate = (event) => {
      if (event.candidate && current === epoch) {
        note.local.add(event.candidate.type || '?');
        const candidate = JSON.stringify(event.candidate.toJSON());
        if (offerSent) signal('candidate', candidate);
        else if (outgoingCandidates.length < 64) outgoingCandidates.push(candidate);
      }
    };
    ws = new WebSocket(
      `${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/v1/rtc/socket?ticket=${ticket.ticket}`,
    );
    let signalingOpened = false;
    ws.onopen = () => {
      signalingOpened = true;
      nxLog('signaling opened');
    };
    ws.onclose = (event) => {
      nxLog(`signaling closed (code ${event.code})`);
      if (current === epoch) {
        clear();
        status(
          signalingOpened
            ? 'The browser connection closed during setup or playback. You can reconnect.'
            : 'The browser could not open the connection. Check the certificate warning and network.',
          ` (code ${event.code})` + pathNote(note),
        );
      }
    };
    ws.onmessage = async (event) => {
      if (current !== epoch) return;
      try {
        const message = JSON.parse(event.data);
        if (message.type === 'ready') {
          const offer = await connection.createOffer();
          await connection.setLocalDescription(offer);
          signal('offer', connection.localDescription.sdp);
          offerSent = true;
          for (const candidate of outgoingCandidates) signal('candidate', candidate);
          outgoingCandidates = [];
        }
        if (message.type === 'answer') {
          await connection.setRemoteDescription({ type: 'answer', sdp: message.payload });
          for (const candidate of candidateBacklog) await connection.addIceCandidate(candidate);
          candidateBacklog = [];
        }
        if (message.type === 'candidate') {
          const candidate = JSON.parse(message.payload);
          note.remote.add((/ typ (\w+)/.exec(candidate.candidate || '') || [])[1] || '?');
          if (connection.remoteDescription) await connection.addIceCandidate(candidate);
          else {
            if (candidateBacklog.length >= 64) throw new Error('Too many connection candidates.');
            candidateBacklog.push(candidate);
          }
        }
        if (message.type === 'close') {
          clear();
          status('Connection ended.');
        }
      } catch {
        clear();
        status('Could not establish the video connection.');
      }
    };
  } catch (error) {
    if (current === epoch) {
      clear();
      // fetch reports a dead network as TypeError and the 7 s limit as TimeoutError, in the browser's own words.
      if (error.name === 'TimeoutError')
        status('The computer did not answer. Check that OQB Remote Play is open there.');
      else if (error.name === 'TypeError')
        status('Could not reach the computer. Check your network.', ` (${error.message})`);
      else status(error.message || 'Connection failed.');
    }
  }
});
el('exportLogs').addEventListener('click', exportLogs);
el('updateJoin').addEventListener('click', checkForUpdates);
el('updateCheck').addEventListener('click', checkForUpdates);
for (const id of ['updateOpen', 'updateLater']) el(id).addEventListener('click', () => (el('updateDialog').hidden = true));
el('updateDialog').addEventListener('keydown', (event) => {
  if (event.key === 'Escape') el('updateDialog').hidden = true;
});
checkForUpdates();
el('exportLogsJoin').addEventListener('click', exportLogs);
el('disconnect').addEventListener('click', () => {
  signal('close', '');
  sayBye();
  clear();
  status('Ready');
});
for (const id of ['sound', 'soundBar'])
  el(id).addEventListener('click', () => {
    el('video').muted = !el('video').muted;
    soundLabel();
    refreshMenu();
    void el('video')
      .play()
      .catch(() => {});
  });
function soundLabel() {
  const on = !el('video').muted;
  el('sound').querySelector('em').textContent = T(on ? 'On' : 'Off');
  for (const id of ['sound', 'soundBar']) {
    el(id).setAttribute('aria-pressed', on);
    el(id).querySelector('use').setAttribute('href', on ? '#i-sound' : '#i-mute');
  }
}
el('homeTile').addEventListener('click', tapHome);
el('fullscreen').addEventListener('click', () => enterFullscreen());
window.addEventListener('pagehide', () => {
  sayBye();
  clear();
});

// ---- full screen, install as an app, screen wake ----
const standalone = () =>
  navigator.standalone === true ||
  matchMedia('(display-mode: standalone)').matches ||
  matchMedia('(display-mode: fullscreen)').matches;
const iosDevice = () =>
  /iPhone|iPad|iPod/.test(navigator.userAgent) ||
  (navigator.platform === 'MacIntel' && navigator.maxTouchPoints > 1);
const fullscreenElement = () => document.fullscreenElement || document.webkitFullscreenElement;
const canFullscreen = () => !!(document.documentElement.requestFullscreen || document.documentElement.webkitRequestFullscreen);
let enteredFullscreen = false, // the page is in browser full screen because we asked
  restoreUiOnExit = false, // the Fullscreen button hid a visible interface: bring it back when full screen ends
  fullscreenDeclined = false; // the user left full screen in landscape: do not start it again until the phone is turned
// Full screen = the picture fills the page (Hide UI: pads and the circle menu stay on it) plus the browser's own full screen where it
// exists (Android, desktop). The page itself goes full screen, not only the picture: an element in full screen hides everything
// outside it, so the pads and the circle menu would vanish. iPhone Safari has no element full screen and the video's own player
// replaces the page, so it only gets the first part; its bars go away when the page is opened from the Home Screen.
function exitFullscreen() {
  (document.exitFullscreen || document.webkitExitFullscreen)?.call(document);
}
// Must run inside a tap or click. lockLandscape turns a phone held upright sideways; after a rotation it stays free to turn back.
function requestPageFullscreen(lockLandscape) {
  const page = document.documentElement,
    request = page.requestFullscreen || page.webkitRequestFullscreen;
  if (!request) return;
  Promise.resolve(request.call(page))
    .then(() => {
      enteredFullscreen = true;
      try {
        if (lockLandscape) screen.orientation?.lock?.('landscape')?.catch(() => {});
      } catch {}
    })
    .catch(() => (restoreUiOnExit = false));
}
function enterFullscreen() {
  if (fullscreenElement() && ui.hidden) {
    exitFullscreen();
    return;
  }
  restoreUiOnExit = !ui.hidden && canFullscreen();
  ui.hidden = true;
  applyUi();
  if (!fullscreenElement()) requestPageFullscreen(true);
  if (canFullscreen() || standalone()) return;
  if (iosDevice() && prefs.get('fsHelp', '0') !== '1') {
    el('fsHelp').hidden = false;
    el('fsHelpOk').focus();
  } else if (portraitMq.matches) hint('Turn the phone sideways to see it bigger');
}
el('fsHelpOk').addEventListener('click', () => {
  prefs.set('fsHelp', 1);
  el('fsHelp').hidden = true;
  if (portraitMq.matches) hint('Turn the phone sideways to see it bigger');
});
// Browsers only allow full screen from a tap or while one is still fresh (about 5 s), so turning the phone cannot start it on its own:
// the first tap after turning does (a pad button, the circle, the picture), and a hint says so. An installed app is already full screen.
function wantsFullscreen() {
  return (
    ui.hidden &&
    inPlayer() &&
    rotateMq.matches &&
    !fullscreenDeclined &&
    !fullscreenElement() &&
    !standalone() &&
    canFullscreen()
  );
}
let hintTimer = 0;
function hint(text) {
  clearTimeout(hintTimer);
  el('fsHint').textContent = T(text);
  el('fsHint').hidden = false;
  hintTimer = setTimeout(() => (el('fsHint').hidden = true), 4000);
}
function hintFullscreen() {
  if (wantsFullscreen()) hint('Tap anywhere for full screen');
}
document.addEventListener(
  'pointerup',
  () => {
    if (!wantsFullscreen()) return;
    el('fsHint').hidden = true;
    requestPageFullscreen(false);
  },
  true,
);
function fullscreenChanged() {
  if (fullscreenElement()) {
    if (!touchDevice()) hint('Press Esc to leave full screen');
    return;
  }
  el('fsHint').hidden = true;
  try {
    screen.orientation?.unlock?.();
  } catch {}
  if (!enteredFullscreen) return;
  enteredFullscreen = false;
  fullscreenDeclined = rotateMq.matches;
  if (!restoreUiOnExit) return;
  restoreUiOnExit = false;
  ui.hidden = false;
  applyUi();
}
document.addEventListener('fullscreenchange', fullscreenChanged);
document.addEventListener('webkitfullscreenchange', fullscreenChanged);
let installPrompt = null;
function showInstall() {
  const can = (!!installPrompt || iosDevice()) && !standalone(); // iOS never offers an install prompt: the button explains the Share menu steps
  for (const id of ['install', 'installGroup']) el(id).hidden = !can;
  if (!matchMedia('(pointer:coarse)').matches)
    el('installJoin').querySelector('.option-text').replaceChildren(
      T('Install as an app'),
      Object.assign(document.createElement('small'), { textContent: T('It opens in its own window') }),
    );
}
window.addEventListener('beforeinstallprompt', (event) => {
  event.preventDefault();
  installPrompt = event;
  showInstall();
});
window.addEventListener('appinstalled', () => {
  installPrompt = null;
  showInstall();
});
for (const id of ['install', 'installJoin'])
  el(id).addEventListener('click', async () => {
    const prompt = installPrompt;
    if (!prompt) {
      if (iosDevice()) {
        el('iosHint').hidden = !el('iosHint').hidden;
      }
      return;
    }
    installPrompt = null;
    showInstall();
    try {
      await prompt.prompt();
    } catch {}
  });
showInstall();
// Chrome on Android wants a registered worker before it offers the install prompt; sw.js caches nothing. Needs a trusted HTTPS page.
if ('serviceWorker' in navigator && window.isSecureContext)
  navigator.serviceWorker.register('sw.js').catch(() => {});
// The screen stays on while the stream is open (Screen Wake Lock: iOS 16.4+, Chrome).
let wakeLock = null;
async function keepAwake() {
  if (wakeLock || document.hidden || !navigator.wakeLock || el('player').hidden) return;
  try {
    const lock = await navigator.wakeLock.request('screen');
    wakeLock = lock;
    lock.addEventListener('release', () => {
      if (wakeLock === lock) wakeLock = null;
    });
  } catch {
    wakeLock = null;
  }
}
function releaseAwake() {
  const lock = wakeLock;
  wakeLock = null;
  try {
    lock?.release();
  } catch {}
}
document.addEventListener('visibilitychange', () => {
  if (!document.hidden) void keepAwake();
});

// ---- interface: hide/show with a movable button, streamer mode, FPS overlay, menu ----
const prefs = {
  get(key, fallback) {
    try {
      const value = localStorage.getItem('nx.' + key);
      return value === null ? fallback : value;
    } catch {
      return fallback;
    }
  },
  set(key, value) {
    try {
      localStorage.setItem('nx.' + key, String(value));
    } catch {}
  },
};
// The nickname a desktop host shows for this browser (see answerKeyOffer), remembered like every other setting.
el('nickname').value = cleanNickname(prefs.get('nickname', ''));
el('nickname').addEventListener('change', () => {
  el('nickname').value = cleanNickname(el('nickname').value);
  prefs.set('nickname', el('nickname').value);
});
const phoneLandscape = () => matchMedia('(max-height:520px) and (orientation:landscape)').matches,
  touchDevice = () => matchMedia('(pointer:coarse)').matches;
const ui = {
  hidden: false,
  streamer: prefs.get('streamer', '0') === '1',
  menu: prefs.get('menu', '1') === '1',
  fill: prefs.get('fill', '0') === '1',
  padsAnyway: false, // on-screen buttons asked for while a gamepad is connected
  pads: prefs.get('pads', '') === '' ? touchDevice() : prefs.get('pads', '0') === '1',
  rotate: prefs.get('rotate', '1') === '1',
};
let wasPlayer = false;
// A phone turned to landscape goes full screen by itself (the interface is hidden); see portraitMq for the way back.
const rotateMq = matchMedia('(pointer:coarse) and (max-height:520px) and (orientation:landscape)');
const inPlayer = () => !el('player').hidden;
// Where the menu takes the place of the on-screen buttons or of the picture: it starts closed there.
const compactMq = matchMedia('(max-width:860px), (max-height:520px)');
const padsShown = () => ui.pads && padEnabled && (!gamepadOn || ui.padsAnyway);
function togglePads() {
  const show = !padsShown();
  if (!show && gamepadOn) ui.padsAnyway = false;
  else ui.pads = show;
  if (show) {
    ui.padsAnyway = gamepadOn;
    if (!padEnabled) el('padToggle').click(); // they send nothing while the controller is off
  }
  releaseControls();
  sendControls();
  applyUi();
}
// "Fill the screen" trims the picture instead of leaving black bars. Only without the interface, and only on screens of a shape near
// the Switch's: upright on a phone it would leave a thin slice of the game.
function canFill() {
  const shape = window.innerWidth / window.innerHeight / (16 / 9);
  return shape > 0.74 && shape < 1.4 && Math.abs(shape - 1) > 0.01;
}
const fillingScreen = () => document.body.classList.contains('fill');
function applyFill() {
  document.body.classList.toggle('fill', ui.fill && ui.hidden && inPlayer() && canFill());
  window.NxUpscale?.layout();
}
function toggleFill() {
  ui.fill = !ui.fill;
  applyUi();
}
function applyUi() {
  const body = document.body,
    player = inPlayer();
  if (!player) {
    // leaving the stream always brings the interface back
    ui.hidden = false;
    restoreUiOnExit = false;
    el('fsHint').hidden = true;
    if (wasPlayer && fullscreenElement()) exitFullscreen();
  }
  if (player && !wasPlayer && compactMq.matches) ui.menu = false;
  if (player && !wasPlayer && ui.rotate && rotateMq.matches) {
    ui.hidden = true;
    hintFullscreen();
  }
  wasPlayer = player;
  body.classList.toggle('in-player', player);
  body.classList.toggle('ui-hidden', player && ui.hidden);
  body.classList.toggle('streamer', ui.streamer);
  body.classList.toggle('menu-open', ui.menu);
  body.classList.toggle('show-pads', padsShown());
  applyFill();
  el('streamCircle').hidden = !(player && ui.hidden);
  if (el('streamCircle').hidden && !el('streamMenu').hidden) closeMenu();
  else if (!el('streamCircle').hidden) wakeCircle();
  // Streamer mode never shows what you type: the ID and password fields are masked and the field text is not kept.
  for (const id of ['sessionId', 'password'])
    el(id).type = ui.streamer ? 'password' : id === 'sessionId' ? 'text' : 'text';
  el('streamerJoin').setAttribute('aria-checked', ui.streamer);
  paintCodes();
  el('padsToggle').setAttribute('aria-pressed', padsShown());
  el('padsToggle').querySelector('em').textContent = T(padsShown() ? 'On' : 'Off');
  el('rotateToggle').setAttribute('aria-checked', ui.rotate);
  el('fillToggle').setAttribute('aria-checked', ui.fill);
  el('menu').setAttribute('aria-expanded', ui.menu);
  prefs.set('streamer', ui.streamer ? 1 : 0);
  if (!compactMq.matches) prefs.set('menu', ui.menu ? 1 : 0);
  prefs.set('fill', ui.fill ? 1 : 0);
  prefs.set('pads', ui.pads ? 1 : 0);
  prefs.set('rotate', ui.rotate ? 1 : 0);
  window.NxPads?.sync();
  placeShowButton();
  refreshMenu();
  if (player) void keepAwake();
  else releaseAwake();
}
new MutationObserver(applyUi).observe(el('player'), {
  attributes: true,
  attributeFilter: ['hidden'],
});
function hideInterface() {
  ui.hidden = true;
  applyUi();
  if (!touchDevice()) hint('Press H to bring the buttons back');
}
el('hideUi').addEventListener('click', hideInterface);
el('streamerJoin').addEventListener('click', () => {
  ui.streamer = !ui.streamer;
  applyUi();
});
el('padsToggle').addEventListener('click', togglePads);
el('fillToggle').addEventListener('click', toggleFill);
el('configureRow').addEventListener('click', configureController);
function configureController() {
  if (el('controller-configure').disabled) status('Press a controller button first.');
  else el('controller-configure').click();
}
el('menu').addEventListener('click', () => {
  ui.menu = !ui.menu;
  releaseControls(); // on phones the menu covers the on-screen buttons
  applyUi();
});
el('rotateToggle').addEventListener('click', () => {
  ui.rotate = !ui.rotate;
  applyUi();
});
rotateMq.addEventListener('change', () => {
  fullscreenDeclined = false;
  if (!inPlayer() || !ui.rotate || !rotateMq.matches) return;
  if (!ui.hidden) {
    ui.hidden = true;
    applyUi();
  }
  // A tap a moment before turning the phone still counts, so full screen can start at once.
  if (wantsFullscreen() && navigator.userActivation?.isActive) requestPageFullscreen(false);
  else hintFullscreen();
});
// Turning a phone back to portrait always brings the interface back, however it was hidden; it can be hidden again afterwards.
const portraitMq = matchMedia('(pointer:coarse) and (orientation:portrait)');
portraitMq.addEventListener('change', () => {
  // The window shape can flip for a moment while a browser enters or leaves full screen; only a real portrait orientation counts.
  if (!inPlayer() || !portraitMq.matches || screen.orientation?.type?.startsWith('landscape')) return;
  fullscreenDeclined = false;
  el('fsHint').hidden = true;
  restoreUiOnExit = false;
  if (fullscreenElement()) exitFullscreen();
  if (!ui.hidden) return;
  ui.hidden = false;
  applyUi();
});
document.addEventListener('keydown', (event) => {
  if (
    (event.key === 'h' || event.key === 'H') &&
    !event.ctrlKey &&
    !event.metaKey &&
    !event.altKey &&
    inPlayer() &&
    !/^(INPUT|SELECT|TEXTAREA)$/.test(document.activeElement?.tagName || '')
  ) {
    event.preventDefault();
    if (ui.hidden) showInterface();
    else hideInterface();
  }
});
// Stream menu: the round button (hidden-interface mode) is draggable anywhere (remembered), fades when idle, and a tap without
// movement opens the menu.
let showPos = null,
  fadeTimer = 0;
try {
  showPos = JSON.parse(prefs.get('showPos', 'null'));
} catch {}
function placeShowButton() {
  const button = el('streamCircle');
  if (button.hidden) return;
  const page = getComputedStyle(document.documentElement),
    inset = (side) => parseFloat(page.getPropertyValue('--inset-' + side)) || 0,
    beside = padsShown() && !el('controls').hidden, // next to HOME, or under the shoulder buttons on a phone held upright
    upright = compactMq.matches && !phoneLandscape(),
    w = button.offsetWidth || 48,
    x = showPos ? showPos.x : beside && !upright ? window.innerWidth / 2 + 6 : window.innerWidth - w - 18 - inset('r'),
    y = showPos ? showPos.y : inset('t') + (beside && upright ? 72 : 14);
  button.style.left = Math.max(4, Math.min(window.innerWidth - w - 4, x)) + 'px';
  button.style.top = Math.max(4, Math.min(window.innerHeight - w - 4, y)) + 'px';
  if (!el('streamMenu').hidden) placeMenu();
}
function wakeCircle() {
  const button = el('streamCircle');
  button.classList.remove('idle');
  clearTimeout(fadeTimer);
  fadeTimer = setTimeout(() => {
    if (el('streamMenu').hidden) button.classList.add('idle');
  }, 3000);
}
function tapHome() {
  if (!grant || !padEnabled) {
    status(padEnabled ? 'Controls are not available yet.' : 'Turn the controller on to send HOME.');
    return;
  }
  pressed.set(-1, 'home');
  sendControls();
  setTimeout(() => {
    pressed.delete(-1);
    sendControls();
  }, 150);
}
// Back from the round button. A phone in landscape opens the side panel too: the picture shrinks to fit beside it.
function showInterface() {
  restoreUiOnExit = false;
  if (fullscreenElement() && !touchDevice()) exitFullscreen();
  ui.hidden = false;
  el('fsHint').hidden = true;
  if (phoneLandscape()) ui.menu = true;
  applyUi();
}
// Rows with a switch (on: true or false) stay open so several can be changed at once.
function menuRows() {
  const rows = [],
    sharp = window.NxUpscale;
  if (!padsShown() || el('controls').hidden) rows.push({ text: 'HOME', icon: 'home', action: tapHome });
  if (canFill()) rows.push({ text: 'Fill the screen', on: ui.fill, action: toggleFill });
  if (sharp?.available) rows.push({ text: 'Sharper picture', on: sharp.mode > 0, action: () => el('upscaleToggle').click() });
  rows.push({ text: 'Sound', on: !el('video').muted, action: () => el('sound').click() });
  rows.push({ text: 'On-screen buttons', on: padsShown(), action: togglePads });
  if (padsShown() && !el('controls').hidden) rows.push({ text: 'Arrange buttons', icon: 'go', action: () => window.NxPads?.open() });
  rows.push({ text: 'Touch screen', on: touchEnabled, action: () => el('touch').click() });
  rows.push({ text: 'Show everything', icon: 'go', action: showInterface });
  rows.push({ text: 'Disconnect', out: true, action: () => el('disconnect').click() });
  return rows;
}
// The menu goes below the circle, else above it, else beside it (a phone in landscape is too short for either): never over the circle,
// because the click that follows the tap would then land on the menu row under the finger.
function placeMenu() {
  const circle = el('streamCircle'),
    menu = el('streamMenu'),
    gap = 8,
    w = menu.offsetWidth || 268,
    h = menu.offsetHeight,
    left = circle.offsetLeft,
    top = circle.offsetTop,
    size = circle.offsetWidth,
    fitX = (x) => Math.max(gap, Math.min(window.innerWidth - w - gap, x));
  let x = fitX(left + size / 2 - w / 2),
    y;
  if (top + size + gap + h <= window.innerHeight) y = top + size + gap;
  else if (top - gap - h >= gap) y = top - gap - h;
  else {
    x = left - gap - w >= gap ? left - gap - w : left + size + gap;
    y = Math.max(gap, Math.min(window.innerHeight - h - gap, top + size / 2 - h / 2));
  }
  menu.style.left = x + 'px';
  menu.style.top = y + 'px';
}
let menuOpenedAt = 0;
function icon(name) {
  const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg'),
    use = document.createElementNS('http://www.w3.org/2000/svg', 'use');
  svg.setAttribute('class', 'ic');
  svg.setAttribute('aria-hidden', 'true');
  use.setAttribute('href', '#i-' + name);
  svg.append(use);
  return svg;
}
function fillMenu() {
  const menu = el('streamMenu'),
    focused = document.activeElement?.closest?.('#streamMenu button')?.dataset.text;
  menu.replaceChildren();
  for (const { text, icon: picture, on, out, action } of menuRows()) {
    const row = document.createElement('button'),
      label = document.createElement('span'),
      isSwitch = on !== undefined;
    row.type = 'button';
    row.className = out ? 'opt out' : 'opt';
    row.dataset.text = text;
    row.setAttribute('role', isSwitch ? 'menuitemcheckbox' : 'menuitem');
    label.textContent = T(text);
    row.append(label);
    if (isSwitch) {
      row.setAttribute('aria-checked', on);
      row.append(Object.assign(document.createElement('i'), { className: 'tog' }));
    } else if (picture) row.append(icon(picture));
    row.addEventListener('click', () => {
      // The click that ends the tap opening the menu arrives right after it: not a choice.
      if (performance.now() - menuOpenedAt < 350) return;
      if (!isSwitch) closeMenu();
      action();
    });
    menu.append(row);
    if (text === focused) row.focus();
  }
}
function refreshMenu() {
  if (el('streamMenu').hidden) return;
  fillMenu();
  placeMenu();
}
function openMenu() {
  menuOpenedAt = performance.now();
  fillMenu();
  el('streamMenu').hidden = false;
  el('streamMenuCatcher').hidden = false;
  el('streamCircle').setAttribute('aria-expanded', 'true');
  document.body.classList.add('stream-menu');
  el('fsHint').hidden = true;
  placeMenu();
  wakeCircle();
}
function closeMenu() {
  el('streamMenu').hidden = true;
  document.body.classList.remove('stream-menu');
  el('streamMenuCatcher').hidden = true;
  el('streamCircle').setAttribute('aria-expanded', 'false');
  wakeCircle();
}
el('streamMenuCatcher').addEventListener('pointerdown', (event) => {
  event.preventDefault();
  closeMenu();
});
document.addEventListener('keydown', (event) => {
  if (event.key !== 'Escape') return;
  if (!el('controller-mapping').hidden) el('controller-cancel').click();
  else if (!el('fsHelp').hidden) el('fsHelpOk').click();
  else if (!el('streamMenu').hidden) closeMenu();
  else if (inPlayer() && ui.hidden && !fullscreenElement()) showInterface();
});
(() => {
  const button = el('streamCircle');
  let start = null,
    moved = false;
  button.addEventListener('pointerdown', (event) => {
    start = { x: event.clientX, y: event.clientY, left: button.offsetLeft, top: button.offsetTop };
    moved = false;
    button.setPointerCapture(event.pointerId);
    wakeCircle();
  });
  button.addEventListener('pointermove', (event) => {
    if (!start) return;
    const dx = event.clientX - start.x,
      dy = event.clientY - start.y;
    if (!moved && Math.hypot(dx, dy) > 8) moved = true;
    if (moved) {
      showPos = { x: start.left + dx, y: start.top + dy };
      placeShowButton();
    }
  });
  const end = (event) => {
    if (!start) return;
    const tap = !moved && event.type === 'pointerup';
    if (moved) prefs.set('showPos', JSON.stringify(showPos));
    start = null;
    if (tap) {
      if (el('streamMenu').hidden) openMenu();
      else closeMenu();
    } else wakeCircle();
  };
  button.addEventListener('pointerup', end);
  button.addEventListener('pointercancel', end);
  button.addEventListener('click', (event) => {
    if (event.detail === 0) openMenu(); // from the keyboard
  });
})();
window.addEventListener('resize', () => {
  applyFill();
  placeShowButton();
});
// Android long-presses open a context menu or select text; holding a pad button or the picture must not.
document.addEventListener('contextmenu', (event) => {
  if (event.target.closest?.('#controls, #streamCircle, #streamMenu, #viewport')) event.preventDefault();
});
// iOS Safari ignores user-scalable=no: block its pinch gestures and a second tap within 300 ms (double-tap zoom).
for (const type of ['gesturestart', 'gesturechange', 'gestureend'])
  document.addEventListener(type, (event) => event.preventDefault());
let lastTouchEnd = 0;
document.addEventListener(
  'touchend',
  (event) => {
    const now = Date.now();
    if (now - lastTouchEnd < 300) event.preventDefault();
    lastTouchEnd = now;
  },
  { passive: false }
);
applyUi();
// Opened from a session link: join at once, no password.
if ((linkToken || linkCodes) && el('sessionId').value)
  el('joinForm').dispatchEvent(new Event('submit', { cancelable: true }));
