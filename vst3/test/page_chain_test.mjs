// Checks the plugin's output stage against Chrome itself.
// The page's Harmonizer (seeded, as in port_test.mjs) sings a voice; its harmonies and the voice
// then go once through Chrome's own ConvolverNode and DynamicsCompressorNode, wired as index.html
// wires them, and once through page_out.h (out_stage_test.exe). The two outputs are compared.
//
//   node test/page_chain_test.mjs <out_stage_test.exe> <voice audio file> <scratch folder>
//   (environment: SR for the sample rate, HARM, DRY, REVERB for the sliders)
//
// Needs ffmpeg on the PATH and Chrome or Edge. Starts its own browser with a throwaway profile.
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import os from 'node:os';
import { spawn, execFileSync } from 'node:child_process';

const [exe, voiceFile, scratch] = process.argv.slice(2);
if (!scratch) { console.error('usage: node test/page_chain_test.mjs <out_stage_test.exe> <voice file> <scratch folder>'); process.exit(2); }
fs.mkdirSync(scratch, { recursive: true });
const SR = Number(process.env.SR || 48000), SECONDS = 8;
// First take, unless HARM, DRY, REVERB are set
const settings = { harm: Number(process.env.HARM ?? 0.9), dry: Number(process.env.DRY ?? 0.6), reverb: Number(process.env.REVERB ?? 0.25) };
const notes = [57, 60, 64];

// 1. the voice, mono float at 48 kHz
const voice = path.join(scratch, 'voice.f32');
execFileSync('ffmpeg', ['-v', 'error', '-y', '-i', voiceFile, '-t', String(SECONDS), '-ac', '1', '-ar', String(SR), '-f', 'f32le', voice]);
const vb = fs.readFileSync(voice); const inp = new Float32Array(vb.buffer, vb.byteOffset, vb.length / 4);

// 2. the page's Harmonizer on it
const html = fs.readFileSync(new URL('../../index.html', import.meta.url), 'utf8');
const src = html.slice(html.indexOf('function workletMain'), html.indexOf('</script>'));
let s = 0x9E3779B9 >>> 0;
Math.random = () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; };
const Harmonizer = new Function(src + '; return workletMain();')();
const h = new Harmonizer(SR); h.stack = [0];
Object.assign(h, { formant: 1, width: 0.6, detune: 7, rough: 0, scatter: 0, wobble: 0, track: 0 });
for (const n of notes) h.noteOn(n);
const frames = Math.floor(inp.length / 128) * 128;
const three = new Float32Array(frames * 3);
const L = new Float32Array(128), R = new Float32Array(128);
for (let i = 0; i < frames; i += 128) {
  h.process(inp.subarray(i, i + 128), L, R, 128);
  for (let j = 0; j < 128; j++) { three[(i + j) * 3] = L[j]; three[(i + j) * 3 + 1] = R[j]; three[(i + j) * 3 + 2] = inp[i + j]; }
}
fs.writeFileSync(path.join(scratch, 'in.f32'), Buffer.from(three.buffer));

// 3. the plugin's output stage
execFileSync(exe, [path.join(scratch, 'in.f32'), path.join(scratch, 'out_cpp.f32'), path.join(scratch, 'ir.f32'),
  String(SR), String(settings.harm), String(settings.dry), String(settings.reverb)]);

// 4. Chrome's nodes
const server = http.createServer((req, res) => {
  if (req.url === '/') { res.setHeader('Content-Type', 'text/html'); res.end('<!doctype html><title>chain</title>'); return; }
  const f = path.join(scratch, path.basename(req.url));
  if (req.method === 'PUT') { const parts = []; req.on('data', c => parts.push(c)); req.on('end', () => { fs.writeFileSync(f, Buffer.concat(parts)); res.end('ok'); }); return; }
  if (!fs.existsSync(f)) { res.statusCode = 404; res.end(); return; } res.end(fs.readFileSync(f));
}).listen(0, '127.0.0.1');
await new Promise(r => server.on('listening', r));
const base = `http://127.0.0.1:${server.address().port}/`;
const browser = ['C:/Program Files/Google/Chrome/Application/chrome.exe', 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe',
  'C:/Program Files/Microsoft/Edge/Application/msedge.exe'].find(fs.existsSync);
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'knifty-chain-'));
const DEBUG = 9300 + Math.floor(Math.random() * 500);
const chrome = spawn(browser, ['--headless=new', `--remote-debugging-port=${DEBUG}`, `--user-data-dir=${profile}`, '--no-first-run', '--mute-audio', base], { stdio: 'ignore' });
const sleep = ms => new Promise(r => setTimeout(r, ms));
let code = 0;
try {
  let target;
  for (let i = 0; i < 50 && !target; i++) { await sleep(200); try { target = (await (await fetch(`http://127.0.0.1:${DEBUG}/json`)).json()).find(t => t.type === 'page'); } catch {} }
  const ws = new WebSocket(target.webSocketDebuggerUrl);
  await new Promise((res, rej) => { ws.onopen = res; ws.onerror = rej; });
  let id = 0; const pending = new Map();
  ws.onmessage = ev => { const m = JSON.parse(ev.data); if (m.id && pending.has(m.id)) { pending.get(m.id)(m); pending.delete(m.id); } };
  const send = (method, params) => new Promise(res => { pending.set(++id, res); ws.send(JSON.stringify({ id, method, params })); });
  await send('Page.enable', {}); await send('Page.navigate', { url: base }); await sleep(800);
  const run = `(async () => {
    const get = async n => new Float32Array(await (await fetch('${base}' + n)).arrayBuffer());
    const three = await get('in.f32'), ir = await get('ir.f32');
    const n = three.length / 3, SR = ${SR};
    const ctx = new OfflineAudioContext(2, n, SR);
    const wet = ctx.createBuffer(2, n, SR), dry = ctx.createBuffer(1, n, SR);
    const wl = wet.getChannelData(0), wr = wet.getChannelData(1), d = dry.getChannelData(0);
    for (let i = 0; i < n; i++) { wl[i] = three[i * 3]; wr[i] = three[i * 3 + 1]; d[i] = three[i * 3 + 2]; }
    const imp = ctx.createBuffer(2, ir.length / 2, SR);
    imp.copyToChannel(ir.subarray(0, ir.length / 2), 0); imp.copyToChannel(ir.subarray(ir.length / 2), 1);
    // as index.html
    const master = ctx.createDynamicsCompressor();
    master.threshold.value = -8; master.ratio.value = 12; master.attack.value = 0.003; master.release.value = 0.15;
    master.connect(ctx.destination);
    const dryGain = ctx.createGain(), harmGain = ctx.createGain(), revGain = ctx.createGain();
    const rev = ctx.createConvolver(); rev.buffer = imp;
    harmGain.connect(master); harmGain.connect(rev); rev.connect(revGain); revGain.connect(master); dryGain.connect(master);
    harmGain.gain.value = ${settings.harm}; dryGain.gain.value = ${settings.dry}; revGain.gain.value = ${settings.reverb};
    const a = ctx.createBufferSource(); a.buffer = wet; a.connect(harmGain); a.start(0);
    const b = ctx.createBufferSource(); b.buffer = dry; b.connect(dryGain); b.start(0);
    const out = await ctx.startRendering();
    const o = new Float32Array(n * 2), l = out.getChannelData(0), r = out.getChannelData(1);
    for (let i = 0; i < n; i++) { o[i * 2] = l[i]; o[i * 2 + 1] = r[i]; }
    await fetch('${base}out_chrome.f32', { method: 'PUT', body: o.buffer });
    return navigator.userAgent;
  })()`;
  const r = await send('Runtime.evaluate', { expression: run, awaitPromise: true, returnByValue: true });
  if (r.result?.exceptionDetails) throw new Error(r.result.exceptionDetails.exception?.description);
  console.log('browser:', r.result.result.value.match(/(Chrome|Edg)\/[\d.]+/g).join(' '));
  ws.close();

  // 5. compare
  const rd = f => { const b = fs.readFileSync(path.join(scratch, f)); return new Float32Array(b.buffer, b.byteOffset, b.length / 4); };
  const c = rd('out_cpp.f32'), g = rd('out_chrome.f32');
  const n = Math.min(c.length, g.length);
  let maxD = 0, eD = 0, eG = 0, peakG = 0, peakC = 0;
  for (let i = 0; i < n; i++) { const dd = c[i] - g[i]; maxD = Math.max(maxD, Math.abs(dd)); eD += dd * dd; eG += g[i] * g[i]; peakG = Math.max(peakG, Math.abs(g[i])); peakC = Math.max(peakC, Math.abs(c[i])); }
  const db = x => (20 * Math.log10(x)).toFixed(1);
  const rms = x => Math.sqrt(x / n);
  console.log(`frames ${n / 2}  level chrome ${db(rms(eG))} dBFS rms, peak ${peakG.toFixed(3)}  plugin peak ${peakC.toFixed(3)}`);
  console.log(`difference: rms ${db(rms(eD))} dBFS (${db(Math.sqrt(eD / eG))} dB under the signal), largest ${maxD.toExponential(2)}`);
  if (Math.sqrt(eD / eG) > 0.01) { console.log('FAIL: more than -40 dB of difference'); code = 1; } else console.log('ok');
} catch (e) { console.error(e.stack || e); code = 2; }
finally { chrome.kill(); server.close(); await sleep(400); try { fs.rmSync(profile, { recursive: true, force: true }); } catch {} }
process.exit(code);
