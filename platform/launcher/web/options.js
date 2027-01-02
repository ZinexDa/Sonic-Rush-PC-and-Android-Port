'use strict';

// KeyboardEvent.code identifies physical keys independently of the OS layout.
// Keep these SDL2 scancodes in sync with backend/options.rs.
const keyCodes = new Map(), keyNames = new Map();
function physicalKey(code, scan, label = code) {
  keyCodes.set(code, scan);
  keyNames.set(scan, label);
}
for (let i = 0; i < 26; ++i) {
  const letter = String.fromCharCode(65 + i);
  physicalKey('Key' + letter, 4 + i, letter);
}
for (let i = 0; i < 10; ++i) {
  physicalKey('Digit' + i, i ? 29 + i : 39, String(i));
  physicalKey('Numpad' + i, i ? 88 + i : 98, 'Num ' + i);
}
for (let i = 1; i <= 12; ++i) physicalKey('F' + i, 57 + i);
for (const entry of [
  ['Enter',40], ['Tab',43], ['Space',44], ['Minus',45,'-'], ['Equal',46,'='],
  ['BracketLeft',47,'['], ['BracketRight',48,']'], ['Backslash',49,'\\'],
  ['Semicolon',51,';'], ['Quote',52,"'"], ['Backquote',53,'`'], ['Comma',54,','],
  ['Period',55,'.'], ['Slash',56,'/'], ['CapsLock',57,'Caps'], ['Insert',73,'Ins'],
  ['Home',74], ['PageUp',75,'PgUp'], ['Delete',76,'Del'], ['End',77], ['PageDown',78,'PgDn'],
  ['ArrowRight',79,'Right'], ['ArrowLeft',80,'Left'], ['ArrowDown',81,'Down'], ['ArrowUp',82,'Up'],
  ['NumpadDivide',84,'Num /'], ['NumpadMultiply',85,'Num *'], ['NumpadSubtract',86,'Num -'],
  ['NumpadAdd',87,'Num +'], ['NumpadEnter',88,'Num ↵'], ['NumpadDecimal',99,'Num .'],
  ['IntlBackslash',100,'Intl \\'], ['ControlLeft',224,'L Ctrl'], ['ShiftLeft',225,'L Shift'],
  ['AltLeft',226,'L Alt'], ['ControlRight',228,'R Ctrl'], ['ShiftRight',229,'R Shift'],
  ['AltRight',230,'R Alt']
]) physicalKey(...entry);

const actions = [
  ['←', 'Left', 'Move left or select the previous item.'],
  ['→', 'Right', 'Move right or select the next item.'],
  ['↑', 'Up', 'Look up or move up in menus.'],
  ['↓', 'Down', 'Crouch, roll or move down in menus.'],
  ['A', 'Jump', 'Jump, perform tricks and confirm menu choices.'],
  ['X', 'Boost', 'Spend tension to boost.'],
  ['B', 'Trick', 'Jump, perform tricks or cancel a menu choice.'],
  ['Y', 'Alt. boost', 'Boost or use the alternate action.'],
  ['Start', 'Pause', 'Start the game or pause during a stage.'],
  ['L', 'Left trigger', 'Left shoulder button. Also used in Special Stages.'],
  ['R', 'Air action', 'Perform an air action or a grind trick.']
];

function describeKey(target) {
  const action = actions[target.dataset.row];
  details.hidden = false;
  details.replaceChildren(el('strong', '', action ? action[1].toUpperCase() : 'KEYBOARD'),
    el('p', '', action ? action[2] : 'Restore the original keyboard layout.'),
    el('p', '', 'Select a slot and press a key. Changes save automatically. Gamepad controls stay the same.'),
    el('p', '', 'Esc always quits the game.'));
}

function saveKeys(keys, focus) {
  call('set_game_options', {options: {...state.gameOptions, keys}}, focus);
}

let capture = null;
function bindKey(row, column) {
  const keys = state.gameOptions.keys.map(group => group.slice());
  const clear = keys[row][column] && keys[row].filter(Boolean).length > 1;
  const focus = 'key-' + row + '-' + column;
  const cancel = () => { capture = null; };
  const remove = () => {
    cancel();
    keys[row][column] = 0;
    saveKeys(keys, focus);
  };
  const choices = [['CANCEL', cancel]];
  if (clear) choices.push(['CLEAR', remove]);
  message('PRESS A KEY', actions[row][1] + ' · Slot ' + (column + 1) +
    '\nEsc to cancel.' + (clear ? ' Backspace to clear.' : ''), choices);
  modal.oncancel = cancel;
  capture = (event) => {
    if (event.key === 'Escape') return choices[0][1]();
    if (clear && event.key === 'Backspace') return remove();
    const code = keyCodes.get(event.code);
    if (!code) {
      $('#message').textContent = 'That key is unavailable. Try another key or press Esc to cancel.';
      return false;
    }
    const other = keys.findIndex(group => group.includes(code));
    const previous = keys[row][column];
    if (code === previous) return cancel();
    if (other >= 0) {
      if (!previous && keys[other].filter(Boolean).length === 1) {
        $('#message').textContent = 'That is the only key for ' + actions[other][1] + '. Choose another key.';
        return false;
      }
      keys[other][keys[other].indexOf(code)] = previous;
      keys[row][column] = code;
      cancel();
      const action = previous ? 'SWAP' : 'MOVE';
      message(action + ' KEY?', keyNames.get(code) + ' is assigned to ' + actions[other][1] + '.\n' +
        (previous ? 'Swap it with ' + keyNames.get(previous) + '?' : 'Move it to ' + actions[row][1] + '?'),
        [['CANCEL'], [action, () => saveKeys(keys, focus)]]);
      return false;
    }
    cancel();
    keys[row][column] = code;
    saveKeys(keys, focus);
  };
}

function captureKey(event) {
  if (!capture || !modal.open) return false;
  event.preventDefault();
  if (!event.repeat && capture(event) !== false) modal.close();
  return true;
}

function keyboard() {
  $('#heading').textContent = 'KEYBOARD';
  const grid = el('div', 'bindings');
  actions.forEach(([badge, name], row) => {
    const line = el('div', 'binding');
    const label = el('div', 'action', name);
    label.prepend(el('b', '', badge));
    line.append(label);
    state.gameOptions.keys[row].forEach((scan, column) => {
      const key = keyNames.get(scan) || '–';
      const slot = button(key, 'key-' + row + '-' + column, () => bindKey(row, column),
        'tool slot' + (scan ? '' : ' vacant'), name + ' · Key ' + (column + 1) + ' · ' + (scan ? key : 'Empty'));
      slot.dataset.row = row;
      slot.dataset.column = column;
      line.append(slot);
    });
    grid.append(line);
  });
  panel.append(grid);
  panel.append(button('DEFAULTS', 'reset-keys', () => {
    message('RESET KEYS?', 'Restore the original keyboard controls?',
      [['CANCEL'], ['RESET', () => saveKeys(state.defaultKeys, 'key-0-0')]]);
  }));
}

// One action per SDL button position. See GamepadBindings.kt and RUSH_GAMEPAD.
const padPositions = [
  ['A', 'Bottom'], ['B', 'Right'], ['X', 'Left'], ['Y', 'Top'],
  ['LB', 'Left bumper'], ['RB', 'Right bumper'], ['LT', 'Left trigger'],
  ['RT', 'Right trigger'], ['Start', 'Menu']
];
const padActions = ['Jump / Confirm', 'Trick / Cancel', 'Boost', 'Alt. boost',
  'Left trigger', 'Air action', 'Pause'];
const defaultPad = [0, 1, 2, 3, 4, 5, 4, 5, 6];
let padButton = 0;

function padRow(grid, badge, label, value, key, run) {
  const line = el('div', 'binding');
  const name = el('div', 'action', label);
  name.prepend(el('b', '', badge));
  const slot = button(value, key, run, 'tool slot', badge + ' · ' + label + ' · ' + value);
  line.append(name, slot);
  grid.append(line);
}

function savePad(gamepad, focus) {
  call('set_game_options', {options: {...state.gameOptions, gamepad}}, focus);
}

function gamepad() {
  $('#heading').textContent = 'GAMEPAD';
  details.hidden = false;
  details.replaceChildren(el('strong', '', 'BUTTON LAYOUT'),
    el('p', '', 'Select a button, then choose its action. Use the physical positions if the labels on your controller differ.'),
    el('p', '', 'Changes save automatically. Movement, launcher controls and holding Back to quit stay the same.'));
  const grid = el('div', 'bindings pad-grid');
  const mapping = state.gameOptions.gamepad;
  padPositions.forEach(([badge, label], index) => {
    padRow(grid, badge, label, padActions[mapping[index]], 'pad-' + index, () => {
      padButton = index;
      go('assign', 'action-' + mapping[index]);
    });
  });
  panel.append(grid, button('DEFAULTS', 'reset-pad', () => {
    message('RESET GAMEPAD?', 'Restore the original gamepad controls?',
      [['CANCEL'], ['RESET', () => savePad(defaultPad, 'pad-0')]]);
  }));
}

function assign() {
  const source = padPositions[padButton][0];
  const mapping = state.gameOptions.gamepad;
  const previous = mapping[padButton];
  const swap = mapping.filter(action => action === previous).length === 1;
  $('#heading').textContent = 'BIND ' + source.toUpperCase();
  details.hidden = false;
  details.replaceChildren(el('strong', '', 'CHOOSE AN ACTION'),
    el('p', '', source + ' currently controls ' + padActions[previous] + '.'),
    el('p', '', swap ? 'This is the only button for that action. It will swap with the button shown.' :
      'Another button already has this action. You can reassign ' + source + ' independently.'));
  const grid = el('div', 'bindings pad-grid');
  const badges = ['A', 'B', 'X', 'Y', 'L', 'R', 'Start'];
  padActions.forEach((name, index) => {
    const other = mapping.indexOf(index);
    const label = index === previous ? 'Current' : swap ? 'Swap with ' + padPositions[other][0] : 'Assign';
    padRow(grid, badges[index], name, label, 'action-' + index, () => {
      returnHome();
      if (index === previous) return;
      const next = mapping.slice();
      if (swap) next[other] = previous;
      next[padButton] = index;
      savePad(next, 'pad-' + padButton);
    });
  });
  panel.append(grid, button('CANCEL', 'cancel-pad', returnHome));
}

function saveDisplay(changes, focus) {
  call('set_game_options', {options: {...state.gameOptions, ...changes}}, focus);
}

function displayHelp(title, text, note) {
  details.hidden = false;
  details.replaceChildren(el('strong', '', title), el('p', '', text));
  if (note) details.append(el('p', '', note));
}

// Click or confirm to advance. Left and right step through the same list
// without moving focus or discarding settings for the other screen layout.
function displayRow(key, label, labels, index, select, help) {
  const locked = state.gameOptions.dualScreen && ['wide', 'camera', 'zoom'].includes(key);
  const step = delta => select((index + delta + labels.length) % labels.length);
  const value = locked ? (key === 'wide' ? 'OFF' : 'DUAL') : labels[index];
  const indicator = el('span', 'screen-layout', value);
  const row = button(label, key, event => {
    const box = indicator.getBoundingClientRect();
    const previous = event.target === indicator && event.clientX < box.left + box.width / 2;
    step(previous ? -1 : 1);
  }, 'tool mod-switch', label + ' · ' + value);
  row.append(indicator);
  row.disabled = locked;
  row.changeSetting = step;
  row.onfocus = () => displayHelp(label, help, 'Use Left or Right to change the value. Changes save automatically.');
  panel.append(row);
}

function displaySetting(key, label, labels, help, values = labels.map((_, i) => i)) {
  displayRow(key, label, labels, values.indexOf(state.gameOptions[key]),
    index => saveDisplay({[key]: values[index]}, key), help);
}

function display() {
  $('#heading').textContent = 'DISPLAY';
  const {fullscreen, fps120, dualScreen, stackedScreens} = state.gameOptions;
  const toggleFull = () => saveDisplay({fullscreen: !fullscreen}, 'fullscreen');
  const full = modSwitch('fullscreen', fullscreen, toggleFull, 'FULLSCREEN', 'Fullscreen');
  full.changeSetting = toggleFull;
  full.onfocus = () => displayHelp('FULLSCREEN',
    'Start the game in a borderless fullscreen window. Press F11 or Alt+Enter in game to switch at any time.',
    'Display changes save automatically for the next game.');
  panel.append(full);
  const toggle = () => saveDisplay({fps120: !fps120}, 'fps120');
  const fps = modSwitch('fps120', fps120, toggle, '120 FPS', '120 FPS');
  fps.changeSetting = toggle;
  fps.onfocus = () => displayHelp('120 FPS',
    'Experimental. Smoother motion on supported displays. Game logic stays at 60 Hz.',
    'Display changes save automatically for the next game.');
  panel.append(fps);
  const mode = !dualScreen ? 0 : stackedScreens ? 2 : 1;
  displayRow('dualScreen', 'DUAL SCREEN', ['OFF', 'SIDE BY SIDE', 'STACKED'], mode,
    next => saveDisplay({dualScreen: next !== 0, stackedScreens: next === 2}, 'dualScreen'),
    'Show both DS screens in regular stages. Turn Dual Screen off to restore Widescreen and camera settings.');
  displaySetting('wide', 'WIDESCREEN', ['OFF', 'AUTO', '16:9', '16:10', '21:9'],
    dualScreen ? 'Turn Dual Screen off to use Widescreen. Your preferred aspect ratio stays saved.' :
      'See more of regular stages and Special Stages. Auto follows your window up to 21:9. Off keeps the classic 4:3 view.');
  choice('CAMERA', 'camera', () => go('camera')).onfocus = () =>
    displayHelp('CAMERA', dualScreen ? 'Turn Dual Screen off to adjust stage framing. Boss Zoom stays available.' :
      'Choose how the camera follows you. Set the view distance for stages and bosses separately.');
  choice('HUD', 'hud', () => go('hud')).onfocus = () =>
    displayHelp('HUD', 'Adjust the size, position and visibility of counters in stages and boss fights.');
  choice('DEFAULTS', 'reset-display', () => {
    message('RESET DISPLAY?', 'Restore the original screen, frame rate, camera and HUD settings?',
      [['CANCEL'], ['RESET', () => saveDisplay(state.defaultDisplay, 'fullscreen')]]);
  }).onfocus = () => displayHelp('DISPLAY DEFAULTS',
    'Restore the original display, camera and HUD settings. Your controls and audio stay the same.');
}

function camera() {
  $('#heading').textContent = 'CAMERA';
  displaySetting('camera', 'MODE', ['ADAPTIVE', 'DS', 'CENTER'],
    'Adaptive looks ahead as you move. DS follows the original screen. Center keeps the player near the middle.');
  const zoom = (key, label, values, help) =>
    displaySetting(key, label, values.map(n => (n / 100).toFixed(2) + 'X'), help, values);
  zoom('zoom', 'STAGE ZOOM', [100, 125, 150, 175, 200],
    'Higher values show more of the stage and make the player smaller. The default is 1.25X.');
  zoom('bossZoom', 'BOSS ZOOM', [100, 110, 125],
    'Choose how much of the arena you see in supported boss fights. The default is 1.00X.');
}

function hud() {
  $('#heading').textContent = 'HUD';
  const sizes = [75, 100, 125, 150, 175, 200];
  displaySetting('hudScale', 'SCALE', sizes.map(n => n + '%'),
    'Resize the counters independently of the camera. Large elements shrink to fit when needed.', sizes);
  displaySetting('hudPosition', 'POSITION', ['CLASSIC', 'EDGES'],
    'Classic keeps the counters in the central 4:3 area. Edges moves them to the sides of the view.');
  displaySetting('hudMode', 'VISIBILITY', ['FULL', 'MINIMAL', 'HIDDEN'],
    'Minimal keeps rings and boost. Hidden removes the counters. Essential prompts and boss health stay visible.');
}

function audio() {
  $('#heading').textContent = 'AUDIO';
  details.hidden = false;
  details.replaceChildren(el('strong', '', 'GAME VOLUME'),
    el('p', '', 'Drag a slider or use Left and Right to adjust the volume. Set it to 0% to mute.'),
    el('p', '', 'Select Apply to save your levels for the next game.'));
  const options = {...state.gameOptions};
  for (const [key, label] of [['music', 'MUSIC'], ['sfx', 'SFX']]) {
    const box = el('label', 'channel');
    const value = el('output');
    const slider = el('input');
    slider.type = 'range';
    slider.min = 0;
    slider.max = 100;
    slider.ariaLabel = label === 'SFX' ? 'Sound effects' : 'Music';
    slider.dataset.key = key;
    slider.value = options[key];
    slider.oninput = () => {
      options[key] = Number(slider.value);
      value.textContent = slider.value + '%';
      slider.style.setProperty('--level', value.textContent);
      slider.setAttribute('aria-valuetext', value.textContent);
    };
    slider.oninput();
    box.append(el('span', '', label), value, slider);
    panel.append(box);
  }
  choice('APPLY', 'apply-audio', () => call('set_game_options', {options}, 'apply-audio', 'Volume saved.'));
  choice('DEFAULTS', 'reset-audio', () => {
    for (const slider of panel.querySelectorAll('input')) {
      slider.value = 100;
      slider.oninput();
    }
    focusItem('apply-audio');
  });
}

function navigateOptions(current, vertical, delta) {
  if (!vertical && current.changeSetting) return current.changeSetting(delta);
  if (view === 'keyboard') {
    const row = Number(current.dataset.row ?? actions.length);
    const column = Number(current.dataset.column ?? 0);
    const rows = actions.length + 1;
    const to = vertical ? (row + delta + rows) % rows : row;
    return focusItem(to === actions.length ? 'reset-keys' :
      'key-' + to + '-' + (vertical ? column : (column + delta + 3) % 3));
  }
  if (!vertical && current.matches('input')) {
    current.value = Number(current.value) + delta * 5;
    current.oninput();
    return;
  }
  const controls = [...panel.querySelectorAll('input:enabled,button:enabled')];
  const next = (controls.indexOf(current) + delta + controls.length) % controls.length;
  focusItem(controls[next].dataset.key);
}
