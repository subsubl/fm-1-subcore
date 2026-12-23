// SPDX-License-Identifier: GPL-3.0-only
/* SubCore sim pilot — parity renderer (T2 side B): render a script through the wasm sim and dump the WAV that
 * host.c's OWN write_wav produced (captured through the shim's FILE layer), plus measured stats as JSON.
 * Usage: node tests/sim/render_wav.mjs <script.txt> <out.wav> [--stats out.json] [--step]
 * Run mode (default) = one synchronous drive to end_ms: the script executes exactly once, straight through —
 * the determinism the parity contract needs. --step additionally demonstrates the Asyncify coroutine
 * (one drive per 256-frame ISR block) and must produce the SAME samples (the gate checks that too). */
import fs from 'fs';
import path from 'path';
import crypto from 'crypto';
import { fileURLToPath } from 'url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const args = process.argv.slice(2);
const stepMode = args.includes('--step');
const rest = args.filter((a) => !a.startsWith('--'));
const statsIdx = args.indexOf('--stats');
const statsPath = statsIdx >= 0 ? args[statsIdx + 1] : null;
if (rest.length < 2) {
    console.error('usage: node tests/sim/render_wav.mjs <script.txt> <out.wav> [--stats out.json] [--step]');
    process.exit(2);
}
const scriptPath = path.resolve(ROOT, rest[0]);
const outPath = path.resolve(ROOT, rest[1]);
const wasmPath = path.join(ROOT, 'build/sim/subcore.wasm');
for (const [p, what] of [[scriptPath, 'script'], [wasmPath, 'wasm (run sh tests/sim/build.sh first)']]) {
    if (!fs.existsSync(p)) { console.error(`render: ${what} missing: ${p}`); process.exit(1); }
}

const buf = fs.readFileSync(wasmPath);
const { instance } = await WebAssembly.instantiate(buf, {});
const ex = instance.exports;
const dv = () => new DataView(instance.exports.memory.buffer);

if (ex.sim_init(44100) !== 0) { console.error('render: sim_init(44100) failed'); process.exit(1); }
const script = fs.readFileSync(scriptPath);
const scratch = ex.sim_scratch(script.length + 16);
new Uint8Array(dv().buffer, scratch, script.length).set(script);
if (ex.sim_upload_script(scratch, script.length) !== 0 || ex.sim_boot() !== 0) {
    console.error('render: sim_upload_script/sim_boot failed');
    process.exit(1);
}

const t0 = process.hrtime.bigint();
if (stepMode) {
    let n = 0;
    while (ex.sim_step() === 1 && n++ < 5_000_000);
} else if (ex.sim_run() !== 0) {
    console.error('render: sim_run stalled/runaway');
    process.exit(1);
}
const t1 = process.hrtime.bigint();
const wallMs = Number(t1 - t0) / 1e6;

if (ex.sim_done() !== 1) { console.error(`render: did not finish (exit_code=${ex.sim_exit_code()})`); process.exit(1); }

/* find the .wav capture among host.c's writes */
let wavPtr = -1, wavLen = -1;
for (let i = 0; i < ex.sim_capture_count(); i++) {
    const np = ex.sim_capture_name(i);
    let name = '';
    for (let o = np; dv().getUint8(o) !== 0; o++) name += String.fromCharCode(dv().getUint8(o));
    if (name.endsWith('.wav')) { wavPtr = ex.sim_capture_data(i); wavLen = ex.sim_capture_len(i); }
}
if (wavPtr < 0) { console.error('render: no .wav capture found'); process.exit(1); }
fs.writeFileSync(outPath, Buffer.from(dv().buffer, wavPtr, wavLen));

const frames = ex.sim_wav_frames();
const stats = {
    script: path.relative(ROOT, scriptPath),
    wasm_sha256: crypto.createHash('sha256').update(fs.readFileSync(wasmPath)).digest('hex'),
    mode: stepMode ? 'step' : 'run',
    wav_bytes: wavLen,
    frames,
    audio_seconds: +(frames / 44100).toFixed(4),
    wall_ms: +wallMs.toFixed(2),
    realtime_factor: +(frames / 44100 / (wallMs / 1000)).toFixed(2),
    park_count: ex.sim_park_count(),
    fb_hash: '0x' + (ex.sim_fb_hash() >>> 0).toString(16),
    exit_code: ex.sim_exit_code(),
};
if (statsPath) fs.writeFileSync(path.resolve(ROOT, statsPath), JSON.stringify(stats, null, 1) + '\n');
console.log(JSON.stringify(stats));
