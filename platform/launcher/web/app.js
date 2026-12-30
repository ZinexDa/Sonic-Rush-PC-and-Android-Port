'use strict';

const $ = (selector) => document.querySelector(selector);
const tauri = window.__TAURI__;
const panel = $('#content');
const back = $('#back');
const modal = $('#modal');
const details = $('#details');
let state = { ready: false, running: false, noMods: false, mods: [] };
let view = 'home';
let busy = false;
let controller, launching = false, padHints = false;
let selected = '';
let toastTimer, pollTimer;
let lastHome = 'play';

function el(tag, cls = '', text = '') {
  const node = document.createElement(tag);
  node.className = cls;
  node.textContent = text;
  return node;
}

function button(label, key, run, cls = 'tool', title = label) {
  const b = el('button', cls);
  b.type = 'button';
  b.title = title;
  b.ariaLabel = title;
  b.dataset.key = key;
  b.append(el('span', '', label));
  b.onclick = event => { if (!busy) run(event); };
  return b;
}

function choice(label, key, run) {
  const b = button(label, key, run, 'choice');
  panel.append(b);
  return b;
}

function modSwitch(key, checked, run, title, label = '') {
  const control = button(label, key, run, 'tool mod-switch', title);
  control.setAttribute('role', 'switch');
  control.setAttribute('aria-checked', String(checked));
  control.append(el('span', 'track', checked ? 'ON' : 'OFF'));
  return control;
}

function activate(target) {
  if (!target || target.disabled || target.hidden || modal.open) return;
  const row = target.closest('.mod');
  for (const b of document.querySelectorAll('main .selected')) b.classList.remove('selected');
  (row || target).classList.add('selected');
  if (row) {
    if (!target.matches('.label')) target.classList.add('selected');
    info(state.mods[Number(row.dataset.index)]);
  }
  if (view === 'keyboard') describeKey(target);
  if (view === 'home') lastHome = target.dataset.key;
}

function focusItem(key) {
  const buttons = Array.from(document.querySelectorAll('#content button:enabled, #content input:enabled'));
  const target = buttons.find(b => b.dataset.key === key) || buttons[0] || back;
  target.focus({preventScroll: true});
  target.closest('.mod')?.scrollIntoView({ block: 'nearest' });
  activate(target);
}

function notify(text) {
  const toast = $('#toast');
  clearTimeout(toastTimer);
  toast.textContent = text;
  toast.hidden = false;
  toastTimer = setTimeout(() => toast.hidden = true, 3600);
}

function message(title, text, choices = []) {
  modal.oncancel = null;
  $('#dialogTitle').textContent = title;
  $('#message').textContent = text;
  $('#progress').hidden = true;
  $('#answers').replaceChildren(...choices.map(([name, action, style]) =>
    button(name, '', () => { modal.close(); action?.(); }, style || 'tool')
  ));
  if (!modal.open) modal.showModal();
  $('#answers button')?.focus();
}

function error(text) {
  message('ERROR', String(text), [['OK']]);
}

function activeIds() {
  return state.mods.filter(m => m.enabled).map(m => m.id);
}

function waitForGame() {
  clearTimeout(pollTimer);
  if (state.running) pollTimer = setTimeout(() => call('status'), 1600);
}

async function call(command, args = {}, focus, success) {
  if (busy || !tauri) return;
  busy = true;
  const prior = state;
  const previousFocus = document.activeElement?.dataset.key;
  const pending = setTimeout(() => {
    if (!modal.open && command !== 'status')
      message('PLEASE WAIT', command === 'import_rom' ? 'Select your Sonic Rush .nds file.' : 'Working…');
  }, 380);
  try {
    if (command === 'launch') {
      launching = true;
      await controller?.sync();
    }
    const next = await tauri.core.invoke(command, args);
    if (modal.open && !(command === 'status' && next?.running && !next.saveLocked)) modal.close();
    if (!next) return;
    if (command === 'pick_save') return confirmImport(next);
    state = next;
    if (state.ready && state.disc && (!prior.ready || prior.disc !== state.disc || command === 'pick_disc' || command === 'import_rom'))
      loadBackgrounds(state.disc);
    if (command === 'install_mod') {
      const added = state.mods.find(m => !prior.mods.some(old => old.folder === m.folder));
      if (added) focus = 'mod-' + added.folder;
    }
    if (state.running || command === 'import_rom' || command === 'pick_disc') {
      view = 'home';
      focus = 'play';
    }
    if (!prior.running || !state.running || state.saveLocked !== prior.saveLocked) draw(focus || previousFocus);
    if (state.error && state.error !== prior.error) error(state.error);
    else if (success) notify(success);
  } catch (e) {
    if (modal.open) modal.close();
    error(e);
  } finally {
    clearTimeout(pending);
    busy = false;
    launching = false;
    controller?.sync();
    waitForGame();
  }
}

function go(page, focus = '') {
  view = page;
  $('#toast').hidden = true;
  draw(page === 'home' ? lastHome : focus);
}

function returnHome() {
  if (busy || state.running) return;
  if (view === 'home') tauri.window.getCurrentWindow().close();
  else if (view === 'assign') go('gamepad', 'pad-' + padButton);
  else if (view === 'camera' || view === 'hud') go('display', view);
  else if (['saves', 'keyboard', 'gamepad', 'display', 'audio'].includes(view)) {
    const page = view;
    go('options');
    focusItem(page);
  }
  else go('home');
}

function play() {
  if (!state.ready) return call('import_rom');
  call('launch');
}

function home() {
  $('#heading').textContent = 'MENU';
  if (state.running) {
    const box = el('div', 'empty');
    box.append(el('strong', '', state.saveLocked ? 'SAVE IN USE' : 'GAME RUNNING'),
      el('p', '', state.saveLocked ? 'Close the other game or finish the save transfer.' :
        'Return to the game window to keep playing.'));
    panel.append(box);
    if (!state.saveLocked) choice('CLOSE GAME', 'close-game', () => {
      message('CLOSE GAME?', 'Unsaved progress will be lost.',
        [['CANCEL'], ['CLOSE', () => call('close_game', {}, 'play', 'Close requested.'), 'tool danger']]);
    });
    return;
  }
  choice(state.ready ? 'PLAY' : 'IMPORT .NDS', 'play', play);
  choice('MODS', 'mods', () => go('mods'));
  choice('GAME DATA', 'data', () => go('data'));
  choice('OPTIONS', 'options', () => go('options'));
  choice('EXIT', 'exit', () => tauri.window.getCurrentWindow().close());
}

function options() {
  $('#heading').textContent = 'OPTIONS';
  details.hidden = false;
  details.replaceChildren(el('strong', '', 'GAME SETTINGS'),
    el('p', '', 'Transfer saves, customize your keyboard or gamepad, and adjust display and audio settings.'),
    el('strong', '', 'DIAGNOSTICS'),
    el('p', '', 'Export the last two game logs and current mod settings as a text file. Review it before sharing. Nothing is uploaded.'));
  choice('SAVE DATA', 'saves', () => go('saves'));
  choice('KEYBOARD', 'keyboard', () => go('keyboard'));
  choice('GAMEPAD', 'gamepad', () => go('gamepad'));
  choice('AUDIO', 'audio', () => go('audio'));
  choice('DISPLAY', 'display', () => go('display'));
  choice('EXPORT LOGS', 'export', () => call('export_logs', {}, 'export', 'Logs saved.'));
}

function replacementNote() {
  switch (state.currentSave.status) {
    case 'missing': return 'This will become your current save.';
    case 'damaged': return 'The damaged save will be kept separately. Your backup will stay intact.';
    default: return 'Your current save will replace the local backup. You can restore it later.';
  }
}

function confirmImport(filename) {
  const finish = confirm => call('import_save', {confirm}, 'import-save', confirm && 'Save imported.');
  message('IMPORT SAVE?', 'Use “' + filename + '” as your save?\n' + replacementNote(),
    [['CANCEL', () => finish(false)], ['IMPORT', () => finish(true)]]);
  modal.oncancel = () => finish(false);
}

function saveLabel(file) {
  if (file.status !== 'ready')
    return ({missing: 'None', damaged: 'Damaged', unavailable: 'Unavailable'})[file.status];
  if (!file.modified) return 'Ready';
  const date = new Date(file.modified * 1000);
  const two = n => String(n).padStart(2, '0');
  return [date.getFullYear(), two(date.getMonth() + 1), two(date.getDate())].join('-') +
    '  ' + two(date.getHours()) + ':' + two(date.getMinutes());
}

function saves() {
  $('#heading').textContent = 'SAVE DATA';
  const {currentSave, backupSave} = state;
  details.hidden = false;
  details.replaceChildren(el('strong', '', 'SAVE DATA'),
    el('p', '', 'Current save · ' + saveLabel(currentSave)),
    el('p', '', 'Backup · ' + saveLabel(backupSave)),
    el('p', '', 'Transfer a .sav between PC and Android. Backups stay on this device.'));
  if (currentSave.status === 'missing')
    details.append(el('p', '', 'Play the game to create your first save.'));
  if (currentSave.status === 'unavailable')
    details.append(el('p', '', 'Check file permissions and press F5 to refresh.'));
  const unavailable = currentSave.status === 'unavailable';
  choice('IMPORT SAVE', 'import-save', () => call('pick_save')).disabled = unavailable;
  choice('EXPORT SAVE', 'export-save', () => call('export_save', {}, 'export-save',
    'Save exported.')).disabled = currentSave.status !== 'ready';
  choice('BACKUP SAVE', 'backup-save', () => {
    const backup = () => call('backup_save', {}, 'backup-save', 'Backup created.');
    if (backupSave.status === 'missing') return backup();
    message('REPLACE BACKUP?', 'Replace the local backup with a copy of your current save?',
      [['CANCEL'], ['BACK UP', backup]]);
  }).disabled = currentSave.status !== 'ready';
  choice('RESTORE BACKUP', 'restore-save', () => {
    message('RESTORE BACKUP?', 'Use your local backup as your save?\n' + replacementNote(),
      [['CANCEL'], ['RESTORE', () => call('restore_backup', {}, 'restore-save', 'Backup restored.')]]);
  }).disabled = unavailable || backupSave.status !== 'ready';
}

function data() {
  $('#heading').textContent = 'GAME DATA';
  const path = el('div', 'path');
  path.append(el('strong', '', state.ready ? 'GAME READY' : 'IMPORT GAME DATA'),
    el('div', '', state.ready ? state.disc : 'Select your European Sonic Rush ROM (.nds) or the disc folder containing your extracted game files.'));
  if (state.save) path.title = 'Save file: ' + state.save;
  panel.append(path);
  choice('IMPORT .NDS', 'import', () => call('import_rom'));
  choice('SELECT FOLDER', 'disc', () => call('pick_disc'));
}

function info(m) {
  selected = m ? m.folder : '';
  details.hidden = !m;
  if (!m) return;
  details.replaceChildren(el('strong', '', m.name || m.folder || m.id),
    el('small', '', [m.version, m.author].filter(Boolean).join('  /  ')));
  if (m.error) {
    details.append(el('p', '', m.error));
    return;
  }
  if (m.description) details.append(el('p', '', m.description));
  details.append(el('p', '', 'Files: ' + m.files + '   ·   Overridden: ' + m.shadowed));
  if (m.shadowed) details.append(el('p', '', 'Mods higher in the list take priority when they replace the same file.'));
}

function move(m, offset) {
  const ids = activeIds();
  const i = ids.indexOf(m.id), j = i + offset;
  if (i < 0 || j < 0 || j >= ids.length) return;
  [ids[i], ids[j]] = [ids[j], ids[i]];
  call('set_order', { ids }, 'mod-' + m.folder);
}

function toggle(m) {
  if (m.error) return;
  const ids = activeIds().filter(id => id !== m.id);
  if (!m.enabled) ids.push(m.id);
  call('set_order', { ids }, 'mod-' + m.folder);
}

function modRow(m, index, activeCount) {
  const row = el('div', 'mod' + (m.enabled ? ' active' : ''));
  row.dataset.index = String(index);
  const name = m.name || m.folder || m.id;
  const label = button(name, 'mod-' + m.folder, () => m.error ? error(m.error) : toggle(m),
    'label', m.error || ((m.enabled ? 'Disable ' : 'Enable ') + name));
  label.prepend(el('b', '', m.error ? '!' : m.enabled ? String(index + 1).padStart(2, '0') : '–'));
  label.querySelector('span').append(el('small', '', m.error ? 'Error' :
    m.enabled && state.noMods ? 'Skipped on launch' :
    m.enabled ? (m.shadowed ? 'Files overridden: ' + m.shadowed : 'Enabled') : 'Disabled'));
  row.append(label);
  if (!m.error) {
    row.append(modSwitch('toggle-' + index, m.enabled, () => toggle(m), name));
    if (m.enabled) {
      const up = button('↑', 'up-' + index, () => move(m, -1), 'tool', 'Move up');
      const down = button('↓', 'down-' + index, () => move(m, 1), 'tool', 'Move down');
      up.disabled = index === 0;
      down.disabled = index === activeCount - 1;
      row.append(up, down);
    }
  }
  if (m.managed) row.append(button('×', 'remove-' + index, () => {
    message('REMOVE MOD?', 'This will delete the folder “' + m.folder + '” and all its files.',
      [['CANCEL'], ['REMOVE', () => call('remove_mod', { id: m.id }, 'zip', 'Mod removed.'), 'tool danger']]);
  }, 'tool danger', 'Remove ' + name));
  return row;
}

function mods() {
  $('#heading').textContent = 'MODS';
  const tools = el('div', 'tools');
  const install = folder => call('install_mod', { folder }, null, 'Mod installed. Select it to enable it.');
  tools.append(button('+ ZIP', 'zip', () => install(false), 'tool', 'Install from ZIP'),
    button('+ FOLDER', 'folder', () => install(true), 'tool', 'Install from folder'),
    button('↻', 'refresh', () => call('status'), 'tool', 'Refresh list'),
    button('…', 'open', () => call('open_mods'), 'tool', 'Open mods folder'));
  panel.append(tools);
  panel.append(modSwitch('no-mods', state.noMods,
    () => call('set_no_mods', { noMods: !state.noMods }, 'no-mods'),
    'Play without mods', 'PLAY WITHOUT MODS'));
  const list = el('div', 'mod-list');
  const orderProblem = state.error?.includes('enabled.txt') || state.mods.some(m => m.error && !m.folder);
  if (orderProblem) {
    const reset = button('RESET LOAD ORDER', 'reset', () => {
      message('RESET LOAD ORDER?', 'This disables all mods and keeps their files installed.',
        [['CANCEL'], ['RESET', () => call('set_order', {ids: []}, 'zip', 'Load order reset.')]]);
    });
    list.append(reset);
  }
  if (state.mods.length) {
    const count = activeIds().length;
    state.mods.forEach((m, i) => list.append(modRow(m, i, count)));
    info(state.mods.find(m => m.folder === selected) || state.mods[0]);
  } else {
    const box = el('div', 'empty');
    box.append(el('strong', '', orderProblem ? 'LOAD ORDER ERROR' : 'NO MODS INSTALLED'),
      el('p', '', orderProblem ? 'Check enabled.txt or reset the load order.' :
        'Choose a ZIP or folder containing mod.ini and disc/. Select the installed mod to enable it.'));
    list.append(box);
  }
  panel.append(list);
}

function draw(focus) {
  $('#screen').dataset.view = view;
  panel.replaceChildren();
  back.hidden = view === 'home';
  details.hidden = true;
  const count = activeIds().length;
  if (state.noMods) $('#counter').replaceChildren('MODS ', el('b', '', 'OFF'));
  else $('#counter').replaceChildren('MODS ', el('b', '', String(count).padStart(2, '0')), ' / ' + String(state.mods.length).padStart(2, '0'));
  $('#escapeHint').textContent = view === 'home' ? 'Exit' : 'Back';
  $('#padBack').textContent = view === 'home' ? 'Exit' : 'Back';
  $('#orderHint').hidden = view !== 'mods' || count < 2;
  showHints(padHints);
  ({home, data, options, saves, mods, keyboard, gamepad, assign, display, camera, hud, audio})[view]();
  if (!state.running) focusItem(focus);
}

function showHints(pad) {
  padHints = pad;
  $('#hint').hidden = state.running || pad;
  $('#padHint').hidden = state.running || !pad;
}

back.onclick = returnHome;
document.addEventListener('focusin', e => activate(e.target.closest('main button, main input')));
document.addEventListener('pointerdown', () => showHints(false));
document.addEventListener('pointerover', e => {
  const target = e.target.closest('main button, main input');
  if (!padHints && !busy && target && !target.disabled && !target.classList.contains('selected'))
    target.focus({preventScroll: true});
});
document.addEventListener('keydown', e => {
  showHints(false);
  if (captureKey(e)) return;
  if (!['ArrowLeft', 'ArrowRight', 'ArrowDown', 'ArrowUp', 'Escape', 'F5'].includes(e.key)) return;
  if (modal.open && e.key === 'Escape') return; // Native cancel event.
  e.preventDefault();
  navigate(e.key, e.shiftKey);
});

function navigate(key, shift = false, gamepad = false) {
  if (busy || launching) return;
  if (modal.open) {
    const answers = Array.from($('#answers').children);
    if (!answers.length) return;
    if (key === 'Escape') answers[0].click(); // CANCEL also releases a pending save lock.
    else if (key === 'Enter') (answers.find(b => b === document.activeElement) || answers[0]).click();
    else if (key === 'ArrowRight' || key === 'ArrowDown') answers.at(-1).focus();
    else if (key === 'ArrowLeft' || key === 'ArrowUp') answers[0].focus();
    return;
  }
  if (state.running) return;
  if (key === 'Escape') return returnHome();
  if (key === 'F5') return call('status');
  const current = document.activeElement?.closest('main button, main input') ||
    $('#content button.selected') || $('#content .mod.selected .label') || $('#content button:enabled');
  if (key === 'Enter') return current?.click();
  const row = current?.closest('.mod');
  if (key === 'Raise' || key === 'Lower') {
    if (row) move(state.mods[Number(row.dataset.index)], key === 'Raise' ? -1 : 1);
    return;
  }
  const vertical = key === 'ArrowDown' || key === 'ArrowUp';
  const delta = key === 'ArrowRight' || key === 'ArrowDown' ? 1 : -1;
  if (['audio', 'keyboard', 'gamepad', 'assign', 'display', 'camera', 'hud'].includes(view))
    return navigateOptions(current, vertical, delta);
  if (shift && vertical && row) return move(state.mods[Number(row.dataset.index)], delta);
  const tools = current?.closest('.tools');
  const selector = vertical
    ? '#content .choice,#content .tools button,#content > .mod-switch,#content .label,[data-key="reset"]'
    : '#content button:enabled';
  const group = gamepad && !vertical && (row || tools);
  const buttons = Array.from(group ? group.querySelectorAll('button:enabled') : document.querySelectorAll(selector))
    .filter(b => !b.disabled && !(gamepad && vertical && b.closest('.tools') && b.dataset.key !== 'zip'));
  if (!buttons.length) return;
  const anchor = vertical && row ? row.querySelector('.label') :
    gamepad && vertical && tools ? tools.querySelector('button') : current;
  const pos = buttons.indexOf(anchor);
  const target = buttons[(pos + delta + buttons.length) % buttons.length];
  focusItem(target.dataset.key);
}
modal.addEventListener('cancel', e => { if (busy) e.preventDefault(); });
// Decode only the four 256×192 images from the selected disc. PNG data URLs
// keep the webview isolated from arbitrary filesystem paths.
function menuImage(data) {
  const canvas = document.createElement('canvas');
  canvas.width = 256;
  canvas.height = 192;
  const ctx = canvas.getContext('2d');
  const image = ctx.createImageData(256, 192);
  for (let i = 0; i < 256 * 192; ++i) {
    const index = data[528 + i];
    if (index === 0) continue;
    const p = 16 + 2 * index;
    const c = data[p] | data[p + 1] << 8;
    for (let j = 0; j < 3; ++j) image.data[i * 4 + j] = Math.round(((c >> (5 * j)) & 31) * 255 / 31);
    image.data[4 * i + 3] = 255;
  }
  ctx.putImageData(image, 0, 0);
  return canvas.toDataURL();
}

// RGBA plates and printable 8x8 RFNT glyphs from the player's SPAK.
function loadPlates(bytes) {
  if (bytes.length !== 82624) return;
  let offset = 0;
  const canvas = document.createElement('canvas');
  const ctx = canvas.getContext('2d');
  for (const [name,w,h] of [['back',32,32],['focus',140,36],['menu',144,24],
                             ['plaque',144,24],['button',128,24],['active',128,24]]) {
    canvas.width = w;
    canvas.height = h;
    const frame = ctx.createImageData(w,h);
    frame.data.set(bytes.subarray(offset, offset + w*h*4));
    offset += w*h*4;
    ctx.putImageData(frame,0,0);
    document.body.style.setProperty('--' + name, 'url(' + canvas.toDataURL() + ')');
  }
  back.textContent = '';
  document.body.classList.remove('plain');
  const heading = $('.latin');
  const title = 'SONIC RUSH';
  canvas.width = title.length*8;
  canvas.height = 8;
  ctx.fillStyle = '#fff';
  for (let i=0; i<title.length; ++i) {
    let any = false;
    const glyph = offset + 64*(title.charCodeAt(i)-32);
    for (let n=0; n<64; ++n) if (bytes[glyph+n]) {
      ctx.fillRect(i*8+n%8,Math.floor(n/8),1,1);
      any = true;
    }
    if (!any && title[i] !== ' ') return;
  }
  canvas.setAttribute('aria-label', title);
  heading.replaceChildren(canvas);
}

async function loadBackgrounds(disc) {
  const block = 528 + 256 * 192;
  const bytes = new Uint8Array(await tauri.core.invoke('menu_backgrounds').catch(() => null));
  if (state.disc !== disc || bytes.length < 4 * block) return;
  const [sonic, blaze, stripes, title] = [0, 1, 2, 3].map(i => menuImage(bytes.subarray(i * block, (i + 1) * block)));
  document.body.style.setProperty('--sonic', 'url(' + sonic + ')');
  document.body.style.setProperty('--blaze', 'url(' + blaze + ')');
  document.body.style.setProperty('--stripes', 'url(' + stripes + ')');
  const img = new Image();
  img.src = title;
  $('.logo').replaceChildren(img);
  document.body.classList.add('imported');
  loadPlates(bytes.subarray(4 * block));
}

const logo = $('.logo img');
const localArt = () => {
  if (document.body.classList.contains('imported')) return;
  document.body.classList.remove('plain');
  back.textContent = '';
};
back.textContent = '↩';
if (logo.complete && logo.naturalWidth) localArt();
else logo.addEventListener('load', localArt);
if (tauri) {
  controller = LauncherPad.connect(tauri, key => navigate(key, false, true), showHints,
    () => !launching && !state.running);
  tauri.event.listen('import-progress', ({payload}) => {
    if (!busy) return;
    message('IMPORT .NDS', payload.stage + '  ' + payload.percent + '%');
    $('#progress').hidden = false;
    $('#progress').value = payload.percent;
  });
  call('status');
} else {
  draw('play');
  error('Open Sonic Rush Launcher to load your game data.');
}
