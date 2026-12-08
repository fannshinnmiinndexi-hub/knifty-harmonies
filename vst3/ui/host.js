// The page (index.html, unchanged) as the plugin's window sees it. This file is loaded before the
// page's own scripts. The page wants an AudioContext and an AudioWorklet; here it gets stand-ins with
// no sound, so no audio device is opened: the sliders, modes and presets become the plugin's
// parameters, the keys play the plugin, and the voice comes from the track the plugin sits on.
(() => {
const host = window.chrome && window.chrome.webview;
const send = (m) => { if (host) host.postMessage(JSON.stringify(m)); };

// ---- the plugin's parameters, as in source/plugin.cpp ----
const P = { harm: 0, dry: 1, formant: 2, width: 3, detune: 4, reverb: 5, rough: 6, scatter: 7, wobble: 8,
            mode: 9, stack: 10, track: 11, freeze: 12, bypass: 13 };
const RANGE = { harm: [0, 1.5], dry: [0, 1.5], formant: [-12, 12], width: [0, 1], detune: [0, 25], reverb: [0, 1],
                rough: [0, 1], scatter: [0, 1], wobble: [0, 1], track: [0, 1] };
const STACKS = [[0], [0, 12], [-12, 0, 12], [-12, 12], [0, 12, 19], [-24, -12]];
const toNorm = (k, v) => (v - RANGE[k][0]) / (RANGE[k][1] - RANGE[k][0]);
const toPlain = (k, n) => RANGE[k][0] + n * (RANGE[k][1] - RANGE[k][0]);
const listNorm = (i, count) => (count > 1 ? i / (count - 1) : 0);
const listIndex = (n, count) => Math.min(count - 1, Math.floor(n * count));

let syncing = 0;          // while the window follows the plugin, nothing is sent back
const sent = {};
function edit(k, n) {
  if (syncing) return;
  n = Math.min(1, Math.max(0, n));
  if (sent[k] !== undefined && Math.abs(sent[k] - n) < 1e-9) return;
  sent[k] = n;
  send({ t: 'edit', id: P[k], v: n });
}
const stackIndex = (s) => {
  const i = STACKS.findIndex((x) => x.length === s.length && x.every((v, k) => v === s[k]));
  return i < 0 ? 0 : i;
};

// ---- stand-ins for Web Audio ----
const param = (onSet) => {
  let v = 0;
  return { get value() { return v; }, set value(x) { v = x; if (onSet) onSet(x); }, setValueAtTime() {}, linearRampToValueAtTime() {} };
};
const nodeBase = () => ({ connect() {}, disconnect() {} });
let gainCount = 0;
class StandInContext {
  constructor() { this.sampleRate = 48000; this.state = 'running'; this.destination = nodeBase(); this.audioWorklet = { addModule: () => Promise.resolve() }; }
  get currentTime() { return performance.now() / 1000; }
  resume() { return Promise.resolve(); }
  close() { return Promise.resolve(); }
  createDynamicsCompressor() { return Object.assign(nodeBase(), { threshold: param(), ratio: param(), attack: param(), release: param(), knee: param() }); }
  // the page makes three: your own voice, the harmonies, the reverb (see ensureAudio)
  createGain() {
    const which = ['dry', 'harm', 'reverb'][gainCount++];
    return Object.assign(nodeBase(), { gain: param((x) => { if (which) edit(which, toNorm(which, x)); }) });
  }
  createConvolver() { return Object.assign(nodeBase(), { buffer: null }); }
  createBuffer(channels, length) { const d = new Float32Array(length); return { getChannelData: () => d, length, numberOfChannels: channels }; }
}
window.AudioContext = StandInContext;

// The harmonizer's port: notes go to the plugin, settings become parameters.
class StandInNode {
  constructor() {
    Object.assign(this, nodeBase());
    this.port = {
      onmessage: null,
      postMessage: (m) => {
        if ('on' in m) send({ t: 'on', n: m.on });
        else if ('off' in m) send({ t: 'off', n: m.off });
        else if (m.clear) send({ t: 'clear' });
        else if (m.param === 'formant') edit('formant', toNorm('formant', 12 * Math.log2(m.value)));
        else if (m.param === 'mode') edit('mode', listNorm(m.value, 3));
        else if (m.param === 'stack') edit('stack', listNorm(stackIndex(m.value), STACKS.length));
        else if (m.param === 'freeze') edit('freeze', m.value ? 1 : 0);
        else if (RANGE[m.param]) edit(m.param, toNorm(m.param, m.value));
      }
    };
  }
}
window.AudioWorkletNode = StandInNode;

// MIDI comes from Cubase, not from the window.
try { Object.defineProperty(navigator, 'requestMIDIAccess', { value: undefined }); } catch {}

// ---- the window is not a browser page ----
const style = document.createElement('style');
style.textContent = `
  main { max-width: 980px; padding: 14px 18px 18px; }
  h1 { font-size: 19px; }
  p.sub { margin: 0 0 10px; }
  .row:has(#mic) { display: none; }
  #status { display: block; color: var(--dim); margin: -6px 0 8px; }
  #piano { height: 120px; margin: 4px 0 6px; }
  .w.midi, .b.midi { background: color-mix(in srgb, var(--acc) 45%, var(--key)); color: #fff; }
  .b.midi { background: color-mix(in srgb, var(--acc) 55%, var(--black)); }
  .w.held, .b.held { background: var(--acc); }
  .hint { margin: 0 0 10px; }
  .row { margin-bottom: 10px; }
  .sliders { grid-template-columns: repeat(3, 1fr); }
  #bypass-note { color: var(--acc); }
`;
document.head.appendChild(style);

// ---- after the page's scripts ----
addEventListener('DOMContentLoaded', async () => {
  // the status line moves under the title, since there is no source to choose
  const status = document.getElementById('status');
  document.querySelector('p.sub').after(status);
  for (const p of document.querySelectorAll('p.hint'))
    p.textContent = 'Notes on a MIDI track sent to this plugin sing, and so do the keys here (the letters, the mouse, Z and X for the octave), which are not recorded. Click outside the window to give the keys back to Cubase.';

  // the page starts its sound with its own settings; the plugin's come right after, so send none of these
  syncing++;
  try { await ensureAudio(); } finally { syncing--; }
  sourceLabel = 'Voice from the track';
  status.textContent = sourceLabel + ' · voice: –';

  // the page's own "clear" also lets go the keys here when the window closes
  addEventListener('pagehide', () => send({ t: 'clear' }));
  if (host) send({ t: 'hello' });
});

// ---- the window follows the plugin ----
const near = (a, b) => Math.abs(a - b) < 1e-6;
function presetNow() {
  const all = { ...PRESETS, ...saved };
  for (const [name, p] of Object.entries(all)) {
    if ((p.mode || 0) !== mode || stackIndex(p.stack) !== stackIndex(stack) || !near(p.track || 0, track)) continue;
    let ok = true;
    for (const el of document.querySelectorAll('.sliders input')) if (p[el.id] !== undefined && Math.abs(p[el.id] - +el.value) > 0.006) { ok = false; break; }
    if (ok) return name;
  }
  return '';
}
function follow(id, n) {
  const k = Object.keys(P).find((x) => P[x] === id);
  if (!k) return;
  sent[k] = n;
  syncing++;
  try {
    if (k === 'mode') setMode(listIndex(n, 3));
    else if (k === 'stack') stack = STACKS[listIndex(n, STACKS.length)];
    else if (k === 'track') track = toPlain('track', n);
    else if (k === 'freeze') { frozen = n >= 0.5; document.getElementById('freeze').classList.toggle('on', frozen); }
    else if (k === 'bypass') document.querySelector('h1').textContent = n >= 0.5 ? 'Knifty Harmonies (bypassed)' : 'Knifty Harmonies';
    else setSlider(k, toPlain(k, n));
  } finally { syncing--; }
}
let lastMidi = '';
function paintMidi(list) {
  const key = list.join(',');
  if (key === lastMidi) return;
  lastMidi = key;
  const on = new Set(list);
  for (const el of document.getElementById('piano').children) el.classList.toggle('midi', on.has(+el.dataset.note));
}
let lastHz = -1;
if (host) host.addEventListener('message', (e) => {
  const m = e.data;
  if (!m || !m.t) return;
  if (m.t === 'state') {
    m.norm.forEach((n, id) => follow(id, n));
    current = presetNow(); buildPresets();
  } else if (m.t === 'param') {
    follow(m.id, m.v);
    const c = presetNow();
    if (c !== current) { current = c; buildPresets(); }
  } else if (m.t === 'live') {
    paintMidi(m.midi);
    if (m.hz !== lastHz) { lastHz = m.hz; sungHz = m.hz; showStatus(); }
  }
});
// the piano is built again on Octave − / +: paint the track's notes on the new keys
addEventListener('DOMContentLoaded', () => {
  new MutationObserver(() => { const l = lastMidi; lastMidi = '#'; paintMidi(l ? l.split(',').map(Number) : []); })
    .observe(document.getElementById('piano'), { childList: true });
});
})();
