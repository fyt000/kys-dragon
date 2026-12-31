// The canvas owns game gestures. Only pointers starting on a control belong here.
function setupDragonTouch(canvas, mobile, suppressedKeyUps) {
  if (!mobile && !matchMedia('(any-pointer:coarse)').matches && !navigator.maxTouchPoints) return null;
  // Keep mouse-first laptops on the desktop layout until someone touches the game.
  let active = mobile;
  function activate(event) {
    if (event.pointerType !== 'touch') return;
    canvas.removeEventListener('pointerdown', activate);
    active = true;
    document.body.classList.add('touch');
    layout();
  }
  if (active) document.body.classList.add('touch');
  else canvas.addEventListener('pointerdown', activate);
  const byId = id => document.getElementById(id);
  const root = byId('controls'), pad = byId('pad'), toggle = byId('toggle-pad');
  const dialog = byId('pad-options'), form = dialog.querySelector('form');
  const defaults = {scale:110, inset:0, lift:0, opacity:85, enabled:true, floating:false};
  const storage = 'dragon.touch.v1';
  const prefs = {...defaults};
  try {
    const saved = JSON.parse(localStorage.getItem(storage) || '{}');
    for (const [name, value] of Object.entries(defaults)) {
      if (typeof value === 'boolean') {
        if (typeof saved[name] === 'boolean') prefs[name] = saved[name];
      } else {
        const range = form.elements[name];
        if (Number.isInteger(saved[name]) && saved[name] >= +range.min && saved[name] <= +range.max)
          prefs[name] = saved[name];
      }
    }
  } catch { /* Storage can be unavailable in private browsing. */ }

  let mode = 'title', timer;
  const controls = new Map();
  // Use the SDL browser keyboard backend so polls and events agree about holds.
  const codes = {ArrowLeft:37, ArrowUp:38, ArrowRight:39, ArrowDown:40, Enter:13, Escape:27};
  function key(type, code) {
    canvas.dispatchEvent(new KeyboardEvent(type, {code, key:code, keyCode:codes[code],
      which:codes[code], bubbles:true, cancelable:true}));
  }
  // Center Up halfway between straight up and the projected (+18, -9) step.
  const tilt = Math.atan2(18, 9) / 2;
  const arrows = pad.querySelectorAll('[data-key]');
  let angle = 0;
  function direction(event, held) {
    const box = pad.getBoundingClientRect(), radius = box.width / 2;
    const dx = (event.clientX - box.left) / radius - 1, dy = (event.clientY - box.top) / radius - 1;
    const distance = Math.hypot(dx, dy);
    if (distance < .12 || distance > 1.4) return null;
    // Undo the visual rotation and allow a little drift across a sector edge.
    const x = dx * Math.cos(angle) + dy * Math.sin(angle);
    const y = dy * Math.cos(angle) - dx * Math.sin(angle);
    if (held) {
      const along = {ArrowLeft:-x, ArrowRight:x, ArrowUp:-y, ArrowDown:y}[held];
      if (along + .1 >= Math.max(Math.abs(x), Math.abs(y))) return held;
    }
    if (Math.abs(x) > Math.abs(y)) return x < 0 ? 'ArrowLeft' : 'ArrowRight';
    return y < 0 ? 'ArrowUp' : 'ArrowDown';
  }
  function bind(button, code) {
    let pointer = null, held = null, idle;
    function reveal() {
      clearTimeout(idle);
      button.classList.remove('idle');
      if (pointer === null) idle = setTimeout(() => button.classList.add('idle'), 2500);
    }
    function press(next) {
      if (held === next) return;
      const previous = held;
      held = next;
      if (code) {
        button.classList.toggle('pressed', !!held);
      } else {
        if (previous) key('keyup', previous);
        if (next) key('keydown', next);
        for (const arrow of arrows) arrow.classList.toggle('pressed', arrow.dataset.key === held);
      }
    }
    function release(event) {
      if (pointer === null || (event && event.pointerId !== pointer)) return;
      pointer = null;
      press(null);
      reveal();
      // Menus act on key-up. A canceled touch must never confirm or back out.
      if (code && event?.type === 'pointerup') {
        key('keydown', code);
        key('keyup', code);
      }
    }
    button.onpointerdown = event => {
      event.preventDefault();
      if (pointer !== null || event.button !== 0) return;
      pointer = event.pointerId;
      button.setPointerCapture(pointer);
      canvas.focus();
      reveal();
      press(code || direction(event));
    };
    button.onpointermove = event => {
      if (!code && event.pointerId === pointer) press(direction(event, held));
    };
    button.onpointerup = button.onpointercancel = button.onlostpointercapture = release;
    controls.set(button, {release, reveal});
  }
  bind(pad);
  bind(byId('confirm-pad'), 'Enter');
  bind(byId('back-pad'), 'Escape');

  function releaseAll() {
    clearTimeout(timer);
    timer = null;
    for (const control of controls.values()) control.release();
  }
  function layout() {
    if (!active) return;
    releaseAll();
    root.hidden = ['dialogue', 'cutscene', 'text'].includes(mode);
    const stick = prefs.floating && (mode === 'world' || mode === 'scene');
    angle = ['world', 'scene', 'target'].includes(mode) ? tilt : 0;
    pad.style.setProperty('--tilt', angle + 'rad');
    for (const [button, control] of controls) {
      button.hidden = !prefs.enabled || (button === pad && stick);
      control.reveal();
    }
    if (root.hidden) return;
    const w = root.clientWidth, h = root.clientHeight;
    const size = Math.min(Math.min(144, Math.max(114, w / 6)) * prefs.scale / 100, w/2 - 16, h - 64);
    const prop = (name, value) => root.style.setProperty('--' + name, Math.max(0, value) + 'px');
    prop('size', size);
    prop('x', Math.min(prefs.inset, w/2 - size - 16));
    prop('y', Math.min(prefs.lift, h - size - 64));
    root.style.setProperty('--alpha', prefs.opacity / 100);
  }
  function save() {
    try { localStorage.setItem(storage, JSON.stringify(prefs)); } catch {}
    layout();
  }
  function options() {
    releaseAll();
    for (const input of form.querySelectorAll('input')) {
      if (input.type === 'checkbox') input.checked = prefs[input.name];
      else input.value = prefs[input.name];
    }
    dialog.returnValue = 'cancel';
    dialog.showModal();
  }
  root.oncontextmenu = event => event.preventDefault();
  toggle.onpointerdown = event => {
    event.preventDefault();
    if (timer || event.button !== 0) return;
    toggle.setPointerCapture(event.pointerId);
    timer = setTimeout(options, 550);
  };
  toggle.onpointerup = event => {
    if (!timer || !toggle.hasPointerCapture(event.pointerId)) return;
    prefs.enabled = !prefs.enabled;
    save();
  };
  toggle.onpointercancel = toggle.onlostpointercapture = releaseAll;
  toggle.onclick = event => { if (event.detail === 0) options(); };
  for (const button of form.querySelectorAll('button[type=button]'))
    button.onclick = () => dialog.close(button.value);
  dialog.onkeydown = event => {
    // The dialog can close before key-up, leaving the canvas focused.
    if (['Escape', 'Enter', ' '].includes(event.key)) suppressedKeyUps.add(event.code);
    if (event.key === 'Enter' && event.target.matches('input')) {
      event.preventDefault();
      dialog.close('save');
    }
  };
  dialog.onclose = () => {
    if (dialog.returnValue === 'defaults') Object.assign(prefs, defaults);
    if (dialog.returnValue === 'save') {
      for (const input of form.querySelectorAll('input'))
        prefs[input.name] = input.type === 'checkbox' ? input.checked : input.valueAsNumber;
    }
    save();
    canvas.focus();
  };
  addEventListener('blur', releaseAll);
  addEventListener('resize', layout);
  document.addEventListener('visibilitychange', releaseAll);
  document.addEventListener('focusin', e => { if (e.target.closest('dialog')) releaseAll(); });
  return {
    layout,
    get floating() { return active && prefs.enabled && prefs.floating; },
    setMode(next) {
      mode = next;
      layout();
    }
  };
}
