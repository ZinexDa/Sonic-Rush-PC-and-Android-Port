// node tests/controller.mjs [path-to-Chrome] [--with-art <disc> <srdc_import_cli>]
// Headless integration with real launcher markup and stub Tauri commands.
// An isolated profile and synthetic state keep the user's files untouched.
import { mkdtempSync, readFileSync, writeFileSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { spawnSync } from 'node:child_process';
import { join, resolve } from 'node:path';
import { pathToFileURL } from 'node:url';
import assert from 'node:assert/strict';

function fixture(fallback, art) {
  const defaultKeys = [[80,4,0],[79,7,0],[82,26,0],[81,22,0],[29,44,13],
    [27,225,14],[6,15,0],[25,12,0],[40,0,0],[20,24,0],[8,18,0]];
  const defaultDisplay = {fps120: false, dualScreen: false, stackedScreens: false,
    wide: 0, camera: 0, zoom: 125, bossZoom: 100, hudScale: 100, hudPosition: 0, hudMode: 0};
  const snapshot = {
    defaultKeys, defaultDisplay, gameOptions: {keys: defaultKeys, music: 100, sfx: 100,
      gamepad: [0,1,2,3,4,5,4,5,6], ...defaultDisplay},
    ready: false, running: false, noMods: false, currentSave: {status:'ready'},
    backupSave: {status:'ready'}, mods: ['one', 'two', 'three'].map(id => ({
      id, name:id, folder:id, managed:true, enabled:true, files:2
    }))
  };
  let listener, epoch, game = false, web = null;
  const log = [], inputs = [];
  Object.defineProperty(document, 'hasFocus', {value: () => !game});
  Object.defineProperty(navigator, 'getGamepads', {value: () => web ? [web] : []});
  // A headless dump advances virtual timers without displaying real frames.
  window.requestAnimationFrame = fn => setTimeout(fn, 16);
  window.cancelAnimationFrame = id => clearTimeout(id);
  window.__TAURI__ = {
    event: {async listen(name, fn) { if (name === 'controller-state') listener = fn; }},
    core: {async invoke(command, args) {
      log.push(command);
      if (command === 'controller_input') {
        epoch = args.generation;
        inputs.push(args.enabled);
        return !fallback;
      }
      if (command === 'import_rom') {
        snapshot.ready = true;
        snapshot.disc = 'imported';
      }
      if (command === 'menu_backgrounds')
        return art && Uint8Array.from(atob(art), c => c.charCodeAt(0));
      if (command === 'pick_save') return 'safe.sav';
      if (command === 'import_save' && args.confirm) throw Error('Wrong default!');
      if (command === 'set_no_mods') snapshot.noMods = args.noMods;
      if (command === 'set_game_options') snapshot.gameOptions = structuredClone(args.options);
      if (command === 'close_game') snapshot.running = false;
      if (command === 'set_order') snapshot.mods = args.ids.map(id => snapshot.mods.find(m => m.id === id));
      if (command === 'launch') {
        if (!fallback && inputs.at(-1) !== false) throw Error('SDL is still running');
        snapshot.running = true;
      }
      return structuredClone(snapshot);
    }}
  };

  const wait = n => new Promise(resolve => setTimeout(resolve,n));
  const check = (x, msg) => { if(!x) throw Error(msg); };
  const input = (mask, token = epoch) => listener({payload:[token, 1, mask]});
  const tap = async mask => { input(mask);input(0);await wait(3); };
  const key = () => document.activeElement?.dataset.key;
  const press = async (code, key = code) => {
    document.dispatchEvent(new KeyboardEvent('keydown', {code, key, bubbles:true, cancelable:true}));
    await wait(6);
  };
  async function test() {
    await wait(20);
    check(key()==='play','initial focus');
    check(document.activeElement.innerText==='IMPORT .NDS' && !log.includes('menu_backgrounds'),
      'first launch should not require a disc');
    const style = selector => getComputedStyle(document.querySelector(selector));
    if (art) {
      check(style('.intro').display==='none' && style('.logo').display!=='none' &&
        document.querySelector('.logo img').naturalWidth===256,'first-run game logo');
      check(style('.portrait').backgroundImage.includes('mnu_titl_bg01_a.png') &&
        style('.stage').backgroundImage.includes('mnu_titl_bg01_b.png'),'first-run menu backgrounds');
      check(style('.plaque').backgroundImage.includes('launcher/menu.png') &&
        style('.choice.selected').backgroundImage.includes('launcher/button_active.png') &&
        style('.choice:not(.selected)').backgroundImage.includes('launcher/button.png') &&
        getComputedStyle(document.activeElement,'::before').backgroundImage.includes('launcher/focus.png'),
        'first-run menu buttons');
    }
    document.activeElement.click();
    await wait(20);
    check(key()==='play' && document.activeElement.innerText==='PLAY','first import');
    if (art) {
      check(log.includes('menu_backgrounds') && document.body.classList.contains('imported') &&
        style('.portrait').backgroundImage.includes('data:image/png') &&
        document.querySelector('.logo img').src.startsWith('data:image/png'), 'imported backgrounds');
      check(style('.choice.selected').backgroundImage.includes('data:image/png') &&
        document.querySelector('.latin canvas'),'imported menu buttons and glyphs');
    }
    if (fallback) {
      const raw = mask => {
        web = {mapping:'standard',connected:true,index:0,id:'test',
          buttons:Array.from({length:16},(_,i)=>({pressed:!!(mask&(1<<i))})),axes:[0,0]};
      };
      raw(1); await wait(65);
      check(!snapshot.running,'held A on attach');
      raw(0); await wait(65);
      raw(1<<13); await wait(65);
      check(key()==='mods','standard D-pad');
      raw(0); await wait(65);
      web.axes[1]=.8; await wait(65);
      check(key()==='data','stick');
      return;
    }
    input(4);await wait(380);
    check(key()==='data','repeat');
    input(0);await tap(1);
    check(key()==='mods','up');
    await tap(64);check(key()==='zip','start');
    await tap(2);check(key()==='folder','toolbar');
    await tap(4);check(key()==='no-mods','switch');
    input(16); await wait(20);
    input(16); await wait(20); input(0);
    check(snapshot.noMods && log.filter(c=>c==='set_no_mods').length===1,'confirm repeated');
    await tap(4);check(key()==='mod-one','row');
    await tap(256);
    check(snapshot.mods[1].id==='one'&&key()==='mod-one','priority');
    await tap(8);check(key()==='remove-1','row buttons');
    await tap(16);check(document.activeElement.innerText==='CANCEL','safe default');
    await tap(2);check(document.activeElement.innerText==='REMOVE','modal selection');
    await tap(32);
    check(!log.includes('remove_mod')&& key()==='remove-1','cancel and restore focus');
    await tap(32);check(key()==='mods','return');
    await tap(4);await tap(16);check(key()==='import','game data');
    await tap(32);await tap(4);await tap(16);await tap(16);check(key()==='import-save','saves');
    await tap(16);await tap(32);
    check(log.includes('import_save')&&key()==='import-save','save lock released');
    await tap(32);await tap(4);await tap(16);
    check(key()==='key-0-0'&&document.querySelectorAll('.slot').length===33,'keyboard grid');
    await tap(2);await tap(4);await tap(16);await press('KeyF', 'ф');
    check(key()==='key-1-1'&&snapshot.gameOptions.keys[1][1]===9,'physical key binding');
    await tap(16);await press('Escape');
    check(!document.querySelector('dialog').open&&snapshot.gameOptions.keys[1][1]===9,'cancel capture');
    await tap(16);await press('KeyA','a');
    check(document.activeElement.innerText==='CANCEL','duplicate defaults to cancel');
    await tap(2);await tap(16);
    check(snapshot.gameOptions.keys[1][1]===4&&snapshot.gameOptions.keys[0][1]===9,'swap');
    await tap(16);await press('Backspace');
    check(snapshot.gameOptions.keys[1][1]===0,'clear alternate');
    await tap(1);await tap(1);await tap(16);await tap(2);await tap(16);
    check(key()==='key-0-0'&&snapshot.gameOptions.keys[1][1]===7,'default controls');
    await tap(32);
    const inPanel = () => {
      const panel = document.querySelector('.panel').getBoundingClientRect();
      for (const node of document.querySelectorAll('.panel button,.plaque')) {
        const box = node.getBoundingClientRect();
        check(box.top >= panel.top - 1 && box.bottom <= panel.bottom + 1 &&
          box.left >= panel.left - 1 && box.right <= panel.right + 1,
          'content overflow on ' + node.innerText);
      }
    };
    inPanel();
    await tap(4);await tap(16);
    check(key()==='pad-0'&&document.querySelectorAll('.slot').length===9,'pad grid');
    inPanel();
    await tap(16);await tap(4);await tap(4);
    check(key()==='action-2'&&document.activeElement.innerText==='Swap with X','swap preview');
    inPanel();
    await tap(16);
    check(key()==='pad-0'&&snapshot.gameOptions.gamepad.join()==='2,1,0,3,4,5,4,5,6','pad swap');
    await tap(16);await tap(32);
    check(key()==='pad-0','cancel pad edit');
    await tap(1);await tap(1);await tap(1);await tap(1);
    check(key()==='pad-6','trigger selection');
    await tap(16);
    check(key()==='action-4','current action selected');
    await tap(1);await tap(16);
    check(key()==='pad-6'&&snapshot.gameOptions.gamepad.join()==='2,1,0,3,4,5,3,5,6','extra binding');
    await tap(4);await tap(4);await tap(4);await tap(16);await tap(2);await tap(16);
    check(key()==='pad-0'&&snapshot.gameOptions.gamepad.join()==='0,1,2,3,4,5,4,5,6','default gamepad');
    await tap(32);await tap(4);await tap(16);
    check(key()==='music','volume menu');
    await tap(8);await tap(4);await tap(8);await tap(8);await tap(4);await tap(16);
    check(snapshot.gameOptions.music===95&&snapshot.gameOptions.sfx===90,'independent audio');
    await tap(32);await tap(4);await tap(16);
    check(key()==='fps120'&&document.activeElement.ariaChecked==='false','display menu');
    await tap(16);await tap(4);await tap(16);
    check(key()==='dualScreen'&&snapshot.gameOptions.dualScreen&&snapshot.gameOptions.fps120 &&
      snapshot.gameOptions.music===95&&snapshot.gameOptions.sfx===90,'display preserves audio');
    const layout = () => document.querySelector('.screen-layout').innerText;
    check(layout()==='SIDE BY SIDE'&&!snapshot.gameOptions.stackedScreens,'side by side');
    await tap(16);
    check(layout()==='STACKED'&&snapshot.gameOptions.stackedScreens&&snapshot.gameOptions.dualScreen,'stacked');
    inPanel();
    await tap(16);
    check(layout()==='OFF'&&!snapshot.gameOptions.stackedScreens&&!snapshot.gameOptions.dualScreen,'single screen');
    await tap(16);
    await tap(32);await tap(16);await tap(16);
    check(!snapshot.gameOptions.fps120&&snapshot.gameOptions.dualScreen,'display toggles independent');
    const wideButton = () => document.querySelector('[data-key="wide"]');
    check(wideButton().disabled && wideButton().innerText.includes('OFF'), 'Dual forces wide off');
    await tap(4);await tap(4);
    check(key()==='camera','navigation skips locked widescreen');
    await tap(1);await tap(8);await tap(4);await tap(2);
    check(key()==='wide' && snapshot.gameOptions.wide===1,'auto aspect');
    await tap(1);await tap(16);
    check(wideButton().disabled && snapshot.gameOptions.wide===1,'dual preserves preference');
    await tap(16);
    check(wideButton().disabled && snapshot.gameOptions.stackedScreens,'stacked locks wide');
    await tap(16);await tap(4);
    check(!snapshot.gameOptions.dualScreen && !wideButton().disabled &&
      wideButton().innerText.includes('AUTO'),'resume widescreen');
    await press('ArrowRight');
    check(snapshot.gameOptions.wide===2&&document.activeElement.innerText.includes('16:9'),'16:9');
    await tap(16);
    check(snapshot.gameOptions.wide===3&&document.activeElement.innerText.includes('16:10'),'16:10');
    await tap(2);await tap(2);await tap(8);
    check(snapshot.gameOptions.wide===4&&document.activeElement.innerText.includes('21:9'),'ratio wrap');
    inPanel();
    await tap(4);await tap(16);await tap(8);
    check(key()==='camera'&&snapshot.gameOptions.camera===2,'center camera');
    inPanel();
    await tap(4);await tap(2);await tap(4);await tap(2);
    check(snapshot.gameOptions.zoom===150&&snapshot.gameOptions.bossZoom===110,'independent zoom');
    await tap(32);
    check(key()==='camera'&&document.querySelector('h1').innerText==='DISPLAY','camera back');
    await tap(4);await tap(16);await tap(8);await tap(8);
    check(key()==='hudScale'&&snapshot.gameOptions.hudScale===200,'HUD scale wrap');
    await tap(4);await tap(16);await tap(4);await tap(16);
    check(snapshot.gameOptions.hudPosition===1&&snapshot.gameOptions.hudMode===1,'HUD edges and minimal');
    inPanel();
    await tap(16);await tap(32);
    check(key()==='hud'&&snapshot.gameOptions.hudMode===2,'HUD hidden and back');
    await tap(4);await tap(16);await tap(16);
    check(key()==='reset-display'&&snapshot.gameOptions.wide===4,'cancel display reset');
    await tap(16);await tap(2);await tap(16);
    check(key()==='fps120'&&Object.entries(defaultDisplay).every(([k,v])=>snapshot.gameOptions[k]===v) &&
      snapshot.gameOptions.music===95&&snapshot.gameOptions.sfx===90,'display reset preserves audio');
    await tap(32);await tap(32);check(key()==='options','restore home selection');
    const old=epoch;
    game=true;dispatchEvent(new Event('blur'));await wait(4);
    input(1,old); check(key()==='options','background');
    game=false;dispatchEvent(new Event('focus'));await wait(4);
    input(1,old); check(key()==='options','stale event');
    await tap(4);await tap(4);await tap(16);
    check(snapshot.running&&inputs.at(-1)===false,'paused while game runs');
    input(16,old);
    check(log.filter(c=>c==='launch').length===1,'launch repeated');
    snapshot.running=false;
    await wait(1670);
    check(key()==='play'&&inputs.at(-1)===true,'game returned');
    await tap(16);
    const close = document.querySelector('[data-key="close-game"]');
    close.click();
    check(document.activeElement.innerText==='CANCEL','close confirmation');
    await wait(1670);
    check(document.querySelector('dialog').open,'poll preserves close prompt');
    document.querySelector('#answers button:last-child').click();
    await wait(20);
    check(!snapshot.running&&log.includes('close_game')&&key()==='play','launcher closed game');
    snapshot.running = snapshot.saveLocked = true;
    await press('F5');
    check(!document.querySelector('[data-key="close-game"]'),'external game protected');
  }
  addEventListener('load',async()=>{
    try { await test();document.body.setAttribute('data-test','ok'); }
    catch(e){ document.body.setAttribute('data-test',e.message); }
  });
}

const args = process.argv.slice(2);
const browser = args[0] && args[0] !== '--with-art' ? args.shift() :
  'C:/Program Files/Google/Chrome/Application/chrome.exe';
const web = new URL('../web/',import.meta.url);
const html = readFileSync(new URL('index.html',web),'utf8');
let art = null;
if (args.length) {
  const [flag, disc, importer] = args;
  assert(flag === '--with-art' && disc && importer, 'Expected --with-art <disc> <srdc_import_cli>');
  const backgrounds = ['mnu_titl_bg01_a','mnu_titl_bg03_a','mnu_titl_bg01_b','title_logo_eng'];
  for (const name of [...backgrounds,'menu','back','plaque','focus','button','button_active']) {
    const png = readFileSync(new URL('launcher/' + name + '.png',web));
    assert.equal(png.readUInt32BE(0),0x89504e47,name);
  }
  assert(readFileSync(new URL('launcher/font8.ttf',web)).length > 0);
  const plates = spawnSync(resolve(importer),['launcher-art'],{cwd:disc,windowsHide:true,timeout:15000});
  assert.ifError(plates.error);
  assert.equal(plates.status,0);
  assert.equal(plates.stdout.length,82624);
  art = Buffer.concat([...backgrounds.map(name =>
    readFileSync(join(disc,'menus/bg',name+'.mnbg'))), plates.stdout]).toString('base64');
}
for(const mode of [false,true]) {
  const tmp = mkdtempSync(join(tmpdir(),'rush-pad-'));
  try {
    const page = join(tmp,'index.html');
    const script = '<head><base href="'+web.href+'"><script>('+fixture+')('+mode+','+JSON.stringify(art)+')</script>';
    writeFileSync(page,html.replace('<head>',()=>script));
    const run = spawnSync(browser,['--headless','--disable-gpu','--no-first-run',
      '--disable-background-networking','--disable-extensions','--disable-sync',
      '--user-data-dir='+join(tmp,'profile'),'--virtual-time-budget=5500',
      '--dump-dom',pathToFileURL(page).href],{encoding:'utf8',timeout:30000,windowsHide:true});
    assert.ifError(run.error);
    assert.equal(run.status,0,run.stderr.slice(-250));
    const result=run.stdout.match(/data-test="([^"]*)"/)?.[1];
    assert.equal(result,'ok',result||run.stderr.slice(-250));
    if (art) console.log('PASS first launch and imported menu art');
    console.log('PASS',mode?'Web Gamepad API':'SDL events, focus and launcher navigation');
  } finally {
    rmSync(tmp,{recursive:true,force:true,maxRetries:3});
  }
}
