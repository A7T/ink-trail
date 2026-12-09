const $ = (id) => document.getElementById(id);
const canvas = $('screen');
const ctx = canvas.getContext('2d', { alpha: false });
ctx.imageSmoothingEnabled = false;
ctx.fillStyle = '#111310';
ctx.fillRect(0, 0, canvas.width, canvas.height);

const status = $('status');
const overlay = $('boot-screen');
const bootMessage = $('boot-message');
const bootDetail = $('boot-detail');
const progress = $('progress-fill');
const restart = $('restart');
const keyButtons = [...document.querySelectorAll('.key')];
const log = $('log');
const pace = $('pace');

let assets = null;
let worker = null;
let generation = 0;
let running = false;
let frameCount = 0;
let pending = new Map();
let logLines = [];
let serialPartial = '';

function setBoot(message, detail = '', fraction = null) {
  bootMessage.textContent = message;
  bootDetail.textContent = detail;
  if (fraction !== null) progress.style.width = `${Math.max(3, Math.min(100, fraction * 100))}%`;
}

function appendSerial(text) {
  let data = text;
  try {
    const message = JSON.parse(text);
    if (message.t === 'serial') data = message.data;
    else if (message.t === 'emu') data = message.msg;
    else return;
  } catch { data = text; }
  serialPartial += String(data).replaceAll('\r', '');
  const parts = serialPartial.split('\n');
  serialPartial = parts.pop();
  for (const line of parts) {
    if (!line.trim()) continue;
    logLines.push(line);
    if (line.includes('App version:')) canvas.dataset.firmware = line.split(':').pop().trim();
  }
  logLines = logLines.slice(-100);
  log.textContent = [...logLines, serialPartial].filter(Boolean).join('\n');
  log.scrollTop = log.scrollHeight;
}

function drawFrame(buffer) {
  const view = new DataView(buffer);
  if (buffer.byteLength < 5 || view.getUint8(0) !== 1) return;
  const width = view.getUint16(1, true);
  const height = view.getUint16(3, true);
  if (width !== 240 || height !== 135 || buffer.byteLength < 5 + width * height * 2) return;
  const image = ctx.createImageData(width, height);
  const pixels = image.data;
  for (let i = 0; i < width * height; i++) {
    const value = view.getUint16(5 + i * 2, true);
    const r = value >> 11;
    const g = (value >> 5) & 63;
    const b = value & 31;
    pixels[i * 4] = (r << 3) | (r >> 2);
    pixels[i * 4 + 1] = (g << 2) | (g >> 4);
    pixels[i * 4 + 2] = (b << 3) | (b >> 2);
    pixels[i * 4 + 3] = 255;
  }
  ctx.putImageData(image, 0, 0);
  frameCount++;
  canvas.dataset.frames = String(frameCount);
  overlay.classList.add('ready');
  document.body.dataset.state = 'running';
  status.textContent = '固件运行中';
}

function settle(key, value) {
  const request = pending.get(key);
  if (!request) return;
  pending.delete(key);
  clearTimeout(request.timer);
  request.resolve(value);
}

function ask(key, message, transfer = []) {
  return new Promise((resolve, reject) => {
    const timer = setTimeout(() => {
      pending.delete(key);
      reject(new Error(`模拟器响应超时：${key}`));
    }, 30000);
    pending.set(key, { resolve, reject, timer });
    worker.postMessage(message, transfer);
  });
}

function sendButton(pin, value) {
  if (!running || !worker) return;
  worker.postMessage({ op: 'text', data: JSON.stringify({ t: 'btn', pin, v: value }) });
}

const input = new Map([[48, { sources: new Set(), level: false, downAt: 0, timer: null }],
                       [47, { sources: new Set(), level: false, downAt: 0, timer: null }]]);

function updateKeyVisual(pin) {
  const state = input.get(pin);
  document.querySelector(`[data-pin="${pin}"]`).classList.toggle('is-down', state.sources.size > 0);
}

function emitRelease(pin) {
  const state = input.get(pin);
  state.timer = null;
  if (!state.sources.size && state.level) {
    sendButton(pin, 0);
    state.level = false;
  }
}

function press(pin, source) {
  if (!running) return;
  const state = input.get(pin);
  if (state.timer) {
    clearTimeout(state.timer);
    sendButton(pin, 0);
    state.level = false;
    state.timer = null;
  }
  if (!state.sources.size) {
    sendButton(pin, 1);
    state.level = true;
    state.downAt = performance.now();
  }
  state.sources.add(source);
  updateKeyVisual(pin);
}

function release(pin, source) {
  const state = input.get(pin);
  state.sources.delete(source);
  updateKeyVisual(pin);
  if (state.sources.size || !state.level) return;
  clearTimeout(state.timer);
  const wait = Math.max(0, 60 - (performance.now() - state.downAt));
  state.timer = setTimeout(() => emitRelease(pin), wait);
}

function releaseAll(send = true) {
  for (const [pin, state] of input) {
    clearTimeout(state.timer);
    state.timer = null;
    state.sources.clear();
    if (send && state.level) sendButton(pin, 0);
    state.level = false;
    updateKeyVisual(pin);
  }
}

for (const button of keyButtons) {
  const pin = Number(button.dataset.pin);
  button.addEventListener('pointerdown', (event) => {
    if (button.disabled) return;
    event.preventDefault();
    button.setPointerCapture(event.pointerId);
    press(pin, `pointer:${event.pointerId}`);
  });
  for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) {
    button.addEventListener(type, (event) => release(pin, `pointer:${event.pointerId}`));
  }
  button.addEventListener('contextmenu', (event) => event.preventDefault());
}

const keyMap = { ArrowLeft: 48, ArrowRight: 47 };
window.addEventListener('keydown', (event) => {
  const pin = keyMap[event.key];
  if (!pin || event.repeat || event.target.closest('input, textarea, [contenteditable="true"]')) return;
  if (!running) return;
  event.preventDefault();
  press(pin, `key:${event.key}`);
});
window.addEventListener('keyup', (event) => {
  const pin = keyMap[event.key];
  if (!pin) return;
  event.preventDefault();
  release(pin, `key:${event.key}`);
});
window.addEventListener('blur', () => releaseAll());
document.addEventListener('visibilitychange', () => { if (document.hidden) releaseAll(); });

async function fetchBuffer(url) {
  const response = await fetch(url);
  if (!response.ok) throw new Error(`${url}：HTTP ${response.status}`);
  return response.arrayBuffer();
}

async function prepare() {
  const files = [
    ['rom', 0, 'wasm/fw/esp32s3_rev0_rom.elf'],
    ['bootloader', 1, 'wasm/fw/bootloader.bin'],
    ['partition table', 2, 'wasm/fw/partition-table.bin'],
    ['firmware', 3, 'wasm/fw/ink_trail.bin'],
  ];
  let complete = 0;
  const loaded = async (url) => {
    const data = await fetchBuffer(url);
    complete++;
    setBoot('正在装载固件', `${complete} / 5 个运行文件`, complete / 6);
    return data;
  };
  const [wasm, ...images] = await Promise.all([loaded('wasm/esp32sim.wasm'), ...files.map((file) => loaded(file[2]))]);
  assets = { wasm, images: images.map((data, index) => ({ kind: files[index][1], name: files[index][0], data })) };
}

function rejectPending(error) {
  for (const request of pending.values()) {
    clearTimeout(request.timer);
    request.reject?.(error);
  }
  pending.clear();
}

async function boot(id) {
  releaseAll(false);
  running = false;
  document.body.dataset.state = 'loading';
  keyButtons.forEach((button) => { button.disabled = true; });
  restart.disabled = true;
  status.textContent = '正在开机';
  overlay.classList.remove('ready', 'error');
  setBoot('正在启动 ESP32-S3', 'mask ROM → bootloader → 墨径', 5 / 6);
  ctx.fillStyle = '#111310';
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  frameCount = 0;
  canvas.dataset.frames = '0';
  delete canvas.dataset.firmware;
  logLines = [];
  serialPartial = '';
  log.textContent = '';
  pace.textContent = '本地 WebAssembly';

  if (worker) worker.terminate();
  rejectPending(new Error('模拟器已重新启动'));
  worker = new Worker('wasm/worker.js', { type: 'module' });
  const mine = worker;
  mine.onmessage = (event) => {
    if (id !== generation) return;
    const message = event.data;
    if (message.bin !== undefined) {
      try { drawFrame(message.bin); }
      finally { if (message.ack) mine.postMessage({ op: 'frame-ack' }); }
      return;
    }
    if (message.text !== undefined) { appendSerial(message.text); return; }
    if (message.log !== undefined) { console.debug(message.log); appendSerial(message.log); return; }
    if (message.ready) settle('ready', true);
    if (message.created !== undefined) settle('created', message.created);
    if (message.loaded !== undefined) settle(`load${message.loaded}`, message.ok);
    if (message.started !== undefined) settle('started', { ok: message.started, error: message.error });
    if (message.stopped !== undefined && running) {
      fail(new Error(`模拟器停止，代码 ${message.stopped}`), id);
    }
    if (message.pace && running) {
      pace.textContent = message.pace.speed >= .95 ? '实时运行' : `${Math.floor(message.pace.speed * 100)}% 实时速度`;
    }
  };
  mine.onerror = (event) => {
    if (id === generation) fail(new Error(event.message || 'Web Worker 启动失败'), id);
  };

  const wasm = assets.wasm.slice(0);
  await ask('ready', { op: 'init', wasm, frameAck: true }, [wasm]);
  const created = await ask('created', { op: 'create', board: 'ink-trail', flash_mb: 4, psram_mb: 2, jit: true, experiments: [] });
  if (!created) throw new Error('无法创建 ink-trail 虚拟板卡');
  for (const image of assets.images) {
    const data = image.data.slice(0);
    const ok = await ask(`load${image.kind}`, { op: 'load', kind: image.kind, data }, [data]);
    if (!ok) throw new Error(`无法装载 ${image.name}`);
  }
  setBoot('固件已启动', '正在等待 ST7789 的第一帧', 1);
  const startResult = await ask('started', { op: 'start', appDirect: false });
  if (!startResult.ok) throw new Error(startResult.error || '固件启动失败');
  running = true;
  document.body.dataset.bootCount = String(Number(document.body.dataset.bootCount || 0) + 1);
  keyButtons.forEach((button) => { button.disabled = false; });
  restart.disabled = false;
  status.textContent = '固件运行中';
}

function fail(error, id) {
  if (id !== generation) return;
  console.error(error);
  running = false;
  releaseAll(false);
  keyButtons.forEach((button) => { button.disabled = true; });
  restart.disabled = false;
  document.body.dataset.state = 'error';
  overlay.classList.remove('ready');
  overlay.classList.add('error');
  setBoot('开机没有成功', error.message || String(error));
  status.textContent = '启动失败';
}

async function start() {
  const id = ++generation;
  try {
    if (!assets) await prepare();
    if (id === generation) await boot(id);
  } catch (error) { fail(error, id); }
}

restart.addEventListener('click', () => { void start(); });
start();
