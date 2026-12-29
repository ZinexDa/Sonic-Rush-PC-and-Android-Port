'use strict';

// The native reader sends changes only. Browsers without the bundled SDL2
// library can supply the same mask via the Web Gamepad API.
const LauncherPad = (() => {
  const UP = 1, RIGHT = 2, DOWN = 4, LEFT = 8;
  const A = 16, B = 32, START = 64, LB = 128, RB = 256, Y = 512;
  const names = { [UP]: 'ArrowUp', [RIGHT]: 'ArrowRight', [DOWN]: 'ArrowDown', [LEFT]: 'ArrowLeft' };

  function webMask(pad, prior) {
    const standard = pad.mapping === 'standard';
    const held = i => pad.buttons[i]?.pressed;
    const back = standard || pad.buttons.length >= 10 ? 8 : 6;
    let mask = (held(0) ? A : 0) | (held(1) || held(back) ? B : 0) | (held(3) ? Y : 0)
      | (held(back + 1) ? START : 0) | (held(4) ? LB : 0) | (held(5) ? RB : 0);
    if (standard) {
      mask |= (held(12) ? UP : 0) | (held(13) ? DOWN : 0)
        | (held(14) ? LEFT : 0) | (held(15) ? RIGHT : 0);
    }
    const [x = 0, y = 0] = pad.axes;
    if (!(mask & 15)) {
      const axis = Math.abs(x) > Math.abs(y) ? (x > 0 ? RIGHT : LEFT) : (y > 0 ? DOWN : UP);
      if (Math.max(Math.abs(x), Math.abs(y)) >= (prior & axis ? .34 : .55)) mask |= axis;
    }
    return mask;
  }

  function connect(tauri, action, showHints, canRead) {
    let generation = 0, active = false, native = false, count = 0;
    let held = 0, repeat, webPoll, queue = Promise.resolve();
    let subscribed = tauri.event.listen('controller-state', ({payload}) => {
      const [token, devices, mask] = payload;
      if (active && token === generation) sample(devices, mask);
    }).then(() => true, () => false);

    function send(key) {
      if (!active || !canRead() || document.hidden || !document.hasFocus()) return;
      showHints(true);
      action(key);
    }

    function sample(devices, mask) {
      if (!!count !== !!devices) showHints(!!devices);
      count = devices;
      if (held === mask) return;
      clearTimeout(repeat);
      const pressed = mask & ~held;
      held = mask;
      // Only directions repeat. A held button cannot confirm the next dialog.
      if (pressed & B) return send('Escape');
      if (pressed & (A | START)) return send('Enter');
      if (pressed & Y) return send('F5');
      if (pressed & LB) return send('Raise');
      if (pressed & RB) return send('Lower');
      const direction = (mask & (UP | DOWN)) || (mask & (LEFT | RIGHT));
      if (!names[direction] || !(pressed & direction)) return;
      const token = generation;
      function move(delay) {
        send(names[direction]);
        if (active && token === generation && held === mask)
          repeat = setTimeout(() => move(96), delay);
      }
      move(345);
    }

    function pollWeb() {
      let old = new Map();
      function poll() {
        if (!active) return;
        const next = new Map();
        let combined = 0;
        let list;
        try { list = navigator.getGamepads(); } catch { return; }
        for (const pad of list) {
          if (!pad?.connected || pad.buttons.length < 2) continue;
          const prev = old.get(pad.index);
          const mask = webMask(pad, prev?.mask || 0);
          // Suppress controls already held on reconnect or when resuming.
          const blocked = (prev?.id === pad.id ? prev.blocked : mask) & mask;
          next.set(pad.index, { id: pad.id, mask, blocked });
          combined |= mask & ~blocked;
        }
        old = next;
        sample(old.size, combined);
        if (active) webPoll = requestAnimationFrame(poll);
      }
      poll();
    }

    function sync() {
      const enabled = canRead() && !document.hidden && document.hasFocus();
      if (active === enabled) return queue;
      active = enabled;
      const token = ++generation;
      cancelAnimationFrame(webPoll);
      clearTimeout(repeat);
      count = held = 0;
      showHints(false);
      // Serialize blur/re-focus and launch. Do not race a reader shutting
      // down with another reader opening the same Bluetooth device.
      queue = queue.then(async () => {
        if (enabled && token !== generation) return;
        if (await subscribed && (enabled || native)) {
          native = await tauri.core.invoke('controller_input', {enabled, generation: token})
            .catch(() => false) && enabled;
        }
        if (!native && enabled && active && token === generation && navigator.getGamepads)
          pollWeb();
      });
      return queue;
    }

    window.addEventListener('focus', sync);
    window.addEventListener('blur', sync);
    document.addEventListener('visibilitychange', sync);
    sync();
    return { sync };
  }

  return { connect };
})();
