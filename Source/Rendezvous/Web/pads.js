// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
'use strict';
// Arranging the on-screen buttons (OH! QUE BACAN fork): ready-made layouts, and each group moved or resized by hand. One
// arrangement for the phone upright and another on its side, remembered in this browser. HOME and the round menu button never move.
// Loads after app.js and uses its helpers (el, T, prefs, ui...). app.js calls window.NxPads.sync() whenever the interface changes.
window.NxPads = (() => {
  const controls = el('controls'),
    editor = el('padEditor'),
    panel = el('padPanel'),
    sizeInput = el('padSize'),
    fadeInput = el('padFade'),
    chips = [...document.querySelectorAll('#padPresets [data-preset]')];
  // The same condition the style sheet uses to put the buttons over a wide picture.
  const wideMq = matchMedia('(max-height: 520px) and (orientation: landscape), (min-width: 861px) and (min-height: 521px)');
  const key = (value) => controls.querySelector(`[data-key="${value}"]`);
  // name: its elements, its spoken name, and whether it sits on the right (its resize corner goes on the inner side)
  const GROUPS = {
    zl: { nodes: [key(8), key(6), key(11)], label: 'ZL, L and minus' },
    zr: { nodes: [key(10), key(7), key(9)], label: 'ZR, R and plus', right: true },
    ls: { nodes: [controls.querySelector('.stick.l')], label: 'Left stick' },
    pad: { nodes: [controls.querySelector('.dpad')], label: 'Arrows' },
    abxy: { nodes: [controls.querySelector('.abxy')], label: 'A, B, X and Y', right: true },
    rs: { nodes: [controls.querySelector('.stick.r')], label: 'Right stick', right: true },
  };
  const NAMES = Object.keys(GROUPS);
  const FADES = { normal: 0, big: 0, small: 40, retro: 0 }; // transparency each ready-made layout starts with
  const MIN = 0.6,
    MAX = 1.8;
  const clamp = (low, value, high) => Math.max(low, Math.min(high, value));
  const number = (value, low, high, fallback) => (Number.isFinite(value) ? clamp(low, value, high) : fallback);

  // ---- what is remembered: { v: upright, h: on its side }, each { preset, fade, own } ----
  // own: { fade, groups: { name: { x, y, s, off } } }; x and y are the distance from the normal place, in widths of the buttons' area.
  function readOwn(raw) {
    if (!raw || typeof raw !== 'object' || !raw.groups || typeof raw.groups !== 'object') return null;
    const groups = {};
    for (const name of NAMES) {
      const group = raw.groups[name] || {};
      groups[name] = { x: number(group.x, -3, 3, 0), y: number(group.y, -3, 3, 0), s: number(group.s, MIN, MAX, 1), off: group.off === true };
    }
    return { fade: number(raw.fade, 0, 80, 0), groups };
  }
  function readSide(raw) {
    const own = readOwn(raw?.own),
      preset = Object.hasOwn(FADES, raw?.preset) || (raw?.preset === 'own' && own) ? raw.preset : 'normal';
    return { preset, fade: number(raw?.fade, 0, 80, preset === 'own' ? own.fade : FADES[preset]), own };
  }
  let saved = {};
  try {
    saved = JSON.parse(prefs.get('padLayout', '{}')) || {};
  } catch {}
  const sides = { v: readSide(saved.v), h: readSide(saved.h) };
  const side = () => sides[wideMq.matches ? 'h' : 'v'];
  const save = () => prefs.set('padLayout', JSON.stringify(sides));

  // ---- placing the buttons ----
  // Where a group is laid out, without the changes made by hand (offset* ignores transforms), from the corner of the buttons' area.
  function natural(name) {
    let left = Infinity,
      top = Infinity,
      right = -Infinity,
      bottom = -Infinity;
    for (const node of GROUPS[name].nodes) {
      let x = 0,
        y = 0;
      for (let at = node; at && at !== controls; at = at.offsetParent) {
        x += at.offsetLeft;
        y += at.offsetTop;
      }
      left = Math.min(left, x);
      top = Math.min(top, y);
      right = Math.max(right, x + node.offsetWidth);
      bottom = Math.max(bottom, y + node.offsetHeight);
    }
    return { x: left, y: top, w: right - left, h: bottom - top };
  }
  const visible = () => controls.getClientRects().length > 0;
  // As far as a group may go: a little past the buttons' area, never off the screen.
  function limits() {
    const area = controls.getBoundingClientRect(),
      past = 10;
    return {
      left: Math.max(4, area.left - past) - area.left,
      top: Math.max(4, area.top - past) - area.top,
      right: Math.min(window.innerWidth - 4, area.right + past) - area.left,
      bottom: Math.min(window.innerHeight - 4, area.bottom + past) - area.top,
    };
  }
  // A group's final box: size and wanted centre, pushed back inside when it does not fit there.
  function boxOf(base, group, room) {
    const s = Math.min(group.s, (room.right - room.left) / base.w, (room.bottom - room.top) / base.h),
      w = base.w * s,
      h = base.h * s,
      width = controls.offsetWidth;
    return {
      s,
      w,
      h,
      x: clamp(room.left, base.x + base.w / 2 + group.x * width - w / 2, room.right - w),
      y: clamp(room.top, base.y + base.h / 2 + group.y * width - h / 2, room.bottom - h),
    };
  }
  function clearMoves() {
    for (const name of NAMES)
      for (const node of GROUPS[name].nodes) {
        node.style.transform = node.style.transformOrigin = '';
        node.classList.remove('gone');
      }
  }
  let boxes = {}; // where each shown group is now, from the corner of the buttons' area
  function layout() {
    const now = side();
    controls.dataset.preset = now.preset;
    controls.style.setProperty('--pads-opacity', String(1 - now.fade / 100));
    if (!visible()) return;
    const own = now.preset === 'own' ? now.own.groups : null;
    if (!own) clearMoves();
    boxes = {};
    const room = own && limits();
    for (const name of NAMES) {
      const { nodes } = GROUPS[name];
      if (!own) {
        if (nodes[0].getClientRects().length) boxes[name] = { ...natural(name), s: 1 };
        continue;
      }
      const base = natural(name),
        box = boxOf(base, own[name], room);
      for (const node of nodes) node.classList.toggle('gone', own[name].off);
      if (!own[name].off) boxes[name] = box;
      // Every button of the group turns around the same point, the corner of the group.
      for (const node of nodes) {
        const at = nodes.length === 1 ? base : naturalOf(node);
        node.style.transformOrigin = `${base.x - at.x}px ${base.y - at.y}px`;
        node.style.transform = `translate(${box.x - base.x}px, ${box.y - base.y}px) scale(${box.s})`;
      }
    }
  }
  function naturalOf(node) {
    let x = 0,
      y = 0;
    for (let at = node; at && at !== controls; at = at.offsetParent) {
      x += at.offsetLeft;
      y += at.offsetTop;
    }
    return { x, y };
  }
  // Sizes and places of the normal layout, measured without showing it.
  function normalBoxes() {
    const shown = controls.dataset.preset;
    controls.dataset.preset = 'normal';
    const all = Object.fromEntries(NAMES.map((name) => [name, natural(name)]));
    controls.dataset.preset = shown;
    return all;
  }
  // The first change by hand starts from what is on screen, whatever ready-made layout that was.
  function startOwn() {
    const now = side();
    if (now.preset === 'own') return now.own;
    const base = normalBoxes(),
      width = controls.offsetWidth || 1,
      groups = {};
    for (const name of NAMES) {
      const box = boxes[name],
        from = base[name];
      groups[name] = box
        ? {
            x: (box.x + box.w / 2 - from.x - from.w / 2) / width,
            y: (box.y + box.h / 2 - from.y - from.h / 2) / width,
            s: clamp(MIN, box.w / from.w, MAX),
            off: false,
          }
        : { x: 0, y: 0, s: 1, off: true };
    }
    now.own = { fade: now.fade, groups };
    now.preset = 'own';
    return now.own;
  }

  // ---- the editor ----
  let editing = false,
    chosen = 'abxy',
    drag = null,
    panelAt = null; // where the panel was dragged to
  const frames = {};
  for (const name of NAMES) {
    const frame = document.createElement('button');
    frame.type = 'button';
    frame.className = 'pad-frame' + (GROUPS[name].right ? ' right' : '');
    frame.dataset.group = name;
    frame.setAttribute('aria-label', T(GROUPS[name].label));
    const corner = document.createElement('span');
    corner.className = 'pad-corner';
    corner.append(icon('resize'));
    frame.append(corner);
    editor.insertBefore(frame, panel);
    frames[name] = frame;
  }
  function placePanel() {
    const area = controls.getBoundingClientRect(),
      wide = wideMq.matches,
      onPicture = wide || ui.hidden;
    let left, top, width;
    if (onPicture) {
      const middle = area.left + area.width / 2,
        // between the shoulder buttons, wherever they normally are
        { zl, zr } = side().preset === 'own' || !boxes.zl ? normalBoxes() : boxes,
        base = wide ? zr.x - zl.x - zl.w - 28 : 376;
      width = Math.min(clamp(296, base, 376), window.innerWidth - 24);
      left = middle - width / 2;
      top = wide ? area.top - 2 : area.top + 60;
    } else {
      const view = el('viewport').getBoundingClientRect();
      width = view.width;
      left = view.left;
      top = view.top;
    }
    panel.style.width = width + 'px';
    panel.classList.toggle('narrow', width < 345);
    const height = panel.offsetHeight;
    // Upright it covers the picture; when it is taller, it grows upwards and leaves the buttons in sight.
    if (!onPicture) top = Math.min(top, el('viewport').getBoundingClientRect().bottom - height);
    if (panelAt) ({ left, top } = panelAt);
    panel.style.left = clamp(4, left, Math.max(4, window.innerWidth - width - 4)) + 'px';
    panel.style.top = clamp(4, top, Math.max(4, window.innerHeight - height - 4)) + 'px';
  }
  function draw() {
    const area = controls.getBoundingClientRect(),
      now = side();
    if (!boxes[chosen]) chosen = 'abxy';
    for (const name of NAMES) {
      const frame = frames[name],
        box = boxes[name],
        edge = name === chosen ? 6 : 4;
      frame.hidden = !box;
      if (!box) continue;
      frame.classList.toggle('on', name === chosen);
      frame.setAttribute('aria-pressed', name === chosen);
      frame.style.left = area.left + box.x - edge + 'px';
      frame.style.top = area.top + box.y - edge + 'px';
      frame.style.width = box.w + edge * 2 + 'px';
      frame.style.height = box.h + edge * 2 + 'px';
    }
    for (const chip of chips) chip.setAttribute('aria-checked', chip.dataset.preset === now.preset);
    const size = now.preset === 'own' ? now.own.groups[chosen].s : boxes[chosen].w / normalBoxes()[chosen].w;
    paintRange(sizeInput, Math.round(size * 100));
    paintRange(fadeInput, now.fade);
    placePanel();
  }
  function paintRange(input, value) {
    input.value = value;
    input.style.setProperty('--fill', ((value - input.min) / (input.max - input.min)) * 100 + '%');
    input.setAttribute('aria-valuetext', value + '%');
    input.nextElementSibling.textContent = value + '%';
  }
  function refresh(keep = true) {
    layout();
    if (editing) draw();
    if (keep) save();
  }
  function choosePreset(name) {
    const now = side();
    if (name === 'own') {
      if (now.own) {
        now.preset = 'own';
        now.fade = now.own.fade;
      } else startOwn();
    } else {
      now.preset = name;
      now.fade = FADES[name];
    }
    refresh();
  }
  for (const chip of chips) chip.addEventListener('click', () => choosePreset(chip.dataset.preset));
  sizeInput.addEventListener('input', () => {
    const value = Number(sizeInput.value) / 100;
    startOwn().groups[chosen].s = value;
    refresh();
  });
  fadeInput.addEventListener('input', () => {
    const now = side();
    now.fade = Number(fadeInput.value);
    if (now.preset === 'own') now.own.fade = now.fade;
    refresh();
  });
  el('padReset').addEventListener('click', () => {
    sides[wideMq.matches ? 'h' : 'v'] = readSide(null);
    panelAt = null;
    refresh();
  });
  el('padDone').addEventListener('click', close);

  // Moves the centre of a group to a point of the buttons' area.
  function moveTo(name, x, y, s) {
    const group = startOwn().groups[name],
      base = natural(name),
      width = controls.offsetWidth || 1;
    group.x = (x - base.x - base.w / 2) / width;
    group.y = (y - base.y - base.h / 2) / width;
    if (s) group.s = s;
  }
  // One finger at a time: a group, its corner, or the panel. A tap only chooses the group, it changes nothing.
  editor.addEventListener('pointerdown', (event) => {
    if (drag || event.button > 0) return;
    const frame = event.target.closest('.pad-frame');
    if (frame) {
      chosen = frame.dataset.group;
      draw();
      const box = boxes[chosen],
        area = controls.getBoundingClientRect();
      drag = { kind: event.target.closest('.pad-corner') ? 'size' : 'move', box: { ...box }, area };
      if (drag.kind === 'size') {
        // The opposite corner stays where it is.
        drag.fixed = { x: GROUPS[chosen].right ? box.x + box.w : box.x, y: box.y + box.h };
        drag.reach = Math.hypot(event.clientX - area.left - drag.fixed.x, event.clientY - area.top - drag.fixed.y) || 1;
        drag.scale = Number(sizeInput.value) / 100;
        drag.one = { w: box.w / drag.scale, h: box.h / drag.scale };
      }
    } else if (event.target.closest('#padPanel') && !event.target.closest('button, input')) {
      drag = { kind: 'panel', left: panel.offsetLeft, top: panel.offsetTop };
    } else return;
    Object.assign(drag, { id: event.pointerId, x: event.clientX, y: event.clientY, moved: false });
    editor.setPointerCapture(event.pointerId);
  });
  editor.addEventListener('pointermove', (event) => {
    if (drag?.id !== event.pointerId) return;
    const dx = event.clientX - drag.x,
      dy = event.clientY - drag.y;
    if (!drag.moved && Math.hypot(dx, dy) < 6) return;
    drag.moved = true;
    if (drag.kind === 'panel') {
      panelAt = { left: drag.left + dx, top: drag.top + dy };
      placePanel();
      return;
    }
    editor.classList.add('moving');
    const { box } = drag;
    if (drag.kind === 'move') {
      // Not past the edge: otherwise coming back would first undo the way travelled off the screen.
      const room = limits();
      moveTo(
        chosen,
        clamp(room.left, box.x + dx, Math.max(room.left, room.right - box.w)) + box.w / 2,
        clamp(room.top, box.y + dy, Math.max(room.top, room.bottom - box.h)) + box.h / 2,
      );
    } else {
      const { fixed, area, one } = drag,
        reach = Math.hypot(event.clientX - area.left - fixed.x, event.clientY - area.top - fixed.y),
        s = clamp(MIN, (drag.scale * reach) / drag.reach, MAX);
      moveTo(chosen, fixed.x + ((GROUPS[chosen].right ? -1 : 1) * one.w * s) / 2, fixed.y - (one.h * s) / 2, s);
    }
    refresh(false);
  });
  const drop = (event) => {
    if (drag?.id !== event.pointerId) return;
    if (drag.moved && drag.kind !== 'panel') save();
    drag = null;
    editor.classList.remove('moving');
  };
  for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) editor.addEventListener(type, drop);
  // The page ignores a second tap within 300 ms (double-tap zoom); here nothing zooms and quick taps on the panel must count.
  editor.addEventListener('touchend', (event) => event.stopPropagation());
  // With a keyboard: Tab to a group, arrows to move it. Nothing typed here reaches the game.
  editor.addEventListener('keydown', (event) => {
    event.stopPropagation();
    if (event.key === 'Escape') return close();
    const step = { ArrowLeft: [-8, 0], ArrowRight: [8, 0], ArrowUp: [0, -8], ArrowDown: [0, 8] }[event.key],
      frame = event.target.closest('.pad-frame');
    if (!step || !frame) return;
    event.preventDefault();
    chosen = frame.dataset.group;
    const box = boxes[chosen];
    moveTo(chosen, box.x + box.w / 2 + step[0], box.y + box.h / 2 + step[1]);
    refresh();
  });
  editor.addEventListener('focusin', (event) => {
    const frame = event.target.closest('.pad-frame');
    if (!frame || drag || chosen === frame.dataset.group) return;
    chosen = frame.dataset.group;
    draw();
  });

  function open() {
    if (editing || !inPlayer()) return;
    if (!grant || controls.hidden) {
      status('Controls are not available yet.');
      return;
    }
    if (!padsShown()) togglePads();
    if (compactMq.matches) ui.menu = false; // the menu covers the buttons on phones
    if (phoneLandscape()) ui.hidden = true; // and there they are only shown over the picture
    releaseControls();
    sendControls();
    applyUi();
    if (!visible()) return;
    editing = true;
    panelAt = null;
    window.scrollTo(0, 0);
    editor.hidden = false;
    document.body.classList.add('pads-editing');
    el('fsHint').hidden = true;
    refresh(false);
    chips.find((chip) => chip.getAttribute('aria-checked') === 'true')?.focus({ preventScroll: true });
  }
  function close() {
    if (!editing) return;
    editing = false;
    drag = null;
    editor.hidden = true;
    editor.classList.remove('moving');
    document.body.classList.remove('pads-editing');
    save();
    wakeCircle();
  }
  let wasWide = wideMq.matches;
  function sync() {
    if (wasWide !== wideMq.matches) {
      // The phone was turned: the other arrangement, and the finger that was dragging no longer counts.
      wasWide = wideMq.matches;
      drag = null;
      panelAt = null;
      editor.classList.remove('moving');
      clearMoves();
    }
    layout();
    if (!editing) return;
    if (!visible() || !inPlayer()) close();
    else draw();
  }
  new ResizeObserver(sync).observe(controls);
  window.addEventListener('resize', sync);
  el('arrangeRow').addEventListener('click', open);
  sync();
  return { open, close, sync, state: () => sides };
})();
