// Same as port_test.cpp, but runs the original JS Harmonizer from index.html.
import fs from 'fs';
const html = fs.readFileSync(new URL('../../index.html', import.meta.url), 'utf8');
const src = html.slice(html.indexOf('function workletMain'), html.indexOf('</script>'));
let s = 0x9E3779B9 >>> 0;
Math.random = () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; };
const Harmonizer = new Function(src + '; return workletMain();')();
const [,, inF, outF, sr, mode, stack, notes, fm, rough, scatter, wobble, track, width, detune] = process.argv;
const b = fs.readFileSync(inF); const inp = new Float32Array(b.buffer, b.byteOffset, b.length / 4);
const h = new Harmonizer(+sr); h.mode = +mode; h.stack = stack.split(',').map(Number);
if (fm !== undefined) Object.assign(h, { formant: Math.pow(2, fm / 12), rough: +rough, scatter: +scatter, wobble: +wobble, track: +track, width: +width, detune: +detune });
for (const n of notes.split(',')) h.noteOn(+n);
const L = new Float32Array(128), R = new Float32Array(128), out = new Float32Array(Math.floor(inp.length / 128) * 256);
for (let i = 0, o = 0; i + 128 <= inp.length; i += 128) {
  h.process(inp.subarray(i, i + 128), L, R, 128);
  for (let j = 0; j < 128; j++) { out[o++] = L[j]; out[o++] = R[j]; }
}
fs.writeFileSync(outF, Buffer.from(out.buffer));
