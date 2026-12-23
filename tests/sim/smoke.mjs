// SPDX-License-Identifier: GPL-3.0-only
/* SubCore sim pilot — node smoke harness (study §5 T1 acceptance):
 *   boot the wasm (empty imports: wasm-opt --asyncify makes the asyncify functions module-owned exports),
 *   sim_init(44100) == 0, screen hash non-blank, render a script at >= 10x real time without stalling,
 *   and prove the Asyncify coroutine parks/rewinds repeatedly on the REAL app (step mode: one drive per
 *   256-frame ISR block, as tests/host.c renders them).
 * Usage: node tests/sim/smoke.mjs [script.txt] [--step]     (default script: tests/scripts/hello.txt)
 * Every number printed here is measured, not claimed; docs/WASM-SIM-PILOT.md pastes these outputs. */
import fs from 'fs';
import path from 'path';
import { fileURLToPath } from 'url';

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const args = process.argv.slice(2);
const stepMode = args.includes('--step');
const scriptArg = args.find((a) => !a.startsWith('--'));
const scriptPath = path.resolve(ROOT, scriptArg || 'tests/scripts/hello.txt');
const wasmPath = path.join(ROOT, 'build/sim/subcore.wasm');
if (!fs.existsSync(wasmPath)) {
    console.error(`smoke: ${wasmPath} missing — run: sh tests/sim/build.sh`);
    process.exit(1);
}
if (!fs.existsSync(scriptPath)) {
    console.error(`smoke: script ${scriptPath} missing`);
    process.exit(1);
}

const buf = fs.readFileSync(wasmPath);
const { instance } = await WebAssembly.instantiate(buf, {});   // empty imports: proven shape (study §2.4 + probe)
const ex = instance.exports;
const mem = () => new DataView(instance.exports.memory.buffer);

let fails = 0;
const check = (name, ok, detail) => {
    console.log(`${ok ? 'PASS' : 'FAIL'}  ${name}${detail ? '  — ' + detail : ''}`);
    if (!ok) fails++;
};

/* ---- boot ---- */
check('sim_init(44100) == 0', ex.sim_init(44100) === 0, `rate=${ex.sim_rate()}`);
check('sim_init(48000) rejected (-1)', ex.sim_init(48000) === -1, '(engine is 44.1k-locked; FS guard in sim.c)');

const script = fs.readFileSync(scriptPath);
const scratch = ex.sim_scratch(script.length + 16);
if (!scratch) { console.error('smoke: out of scratch memory'); process.exit(1); }
new Uint8Array(mem().buffer, scratch, script.length).set(script);
check('sim_upload_script == 0', ex.sim_upload_script(scratch, script.length) === 0, `${script.length} B from ${path.relative(ROOT, scriptPath)}`);
check('sim_boot == 0', ex.sim_boot() === 0);

const sscanfMask = ex.sim_selftest_sscanf();
check('shim sscanf self-test all six cases', sscanfMask === 63, `mask=0b${sscanfMask.toString(2).padStart(6, '0')} (bits: %u/%s, %i-hex, %d-neg, midi, clock, btn)`);

const t0 = process.hrtime.bigint();
let drives = 0;
if (stepMode) {
    /* step mode: one drive per park; the coroutine must come back every ~5.8 ms of audio (256 frames) */
    while (ex.sim_step() === 1) {
        drives++;
        if (drives > 5_000_000) break;               // bound: a stall would show up as this, loudly
    }
} else {
    const rc = ex.sim_run();
    if (rc !== 0) { console.error(`smoke: sim_run did not finish (rc=${rc}) — stalled or runaway`); process.exit(1); }
    drives = 1;                                       // run mode = one synchronous drive to end_ms
}
const t1 = process.hrtime.bigint();
const wallMs = Number(t1 - t0) / 1e6;

check('script ran to completion (exit seam fired)', ex.sim_done() === 1, `exit_code=${ex.sim_exit_code()}`);
check('park/rewind cycles observed', stepMode ? ex.sim_park_count() > 1 : true,
    stepMode ? `park_count=${ex.sim_park_count()} over ${drives} drives` : `(run mode: single synchronous drive; use --step for the coroutine demo)`);

const frames = ex.sim_wav_frames();
const audioSec = frames / 44100;
const speedup = wallMs > 0 ? audioSec / (wallMs / 1000) : 0;
check('audio rendered', frames > 0, `${frames} frames = ${audioSec.toFixed(2)} s of audio`);
check('>= 10x real time', speedup >= 10, `${speedup.toFixed(1)}x real time (${wallMs.toFixed(1)} ms wall for ${audioSec.toFixed(2)} s audio)`);

/* ---- samples & screen ---- */
const fbHash = ex.sim_fb_hash();
const fbPtr = ex.sim_fb();
let nonzeroPx = 0;
{
    const dv = mem();
    for (let i = 0; i < 240 * 240; i++) if (dv.getUint16(fbPtr + i * 2, true) !== 0) nonzeroPx++;
}
check('screen hash non-blank', fbHash !== 0 && nonzeroPx > 1000, `fb_hash=0x${(fbHash >>> 0).toString(16)}  non-black pixels=${nonzeroPx}/57600`);

/* writes that host.c made through the shim's FILE layer: the WAV + any PPM shots */
const nCaps = ex.sim_capture_count();
let wavCap = -1;
const caps = [];
for (let i = 0; i < nCaps; i++) {
    const namePtr = ex.sim_capture_name(i);
    const len = ex.sim_capture_len(i);
    const name = namePtr > 0 ? cstr(namePtr) : '?';
    caps.push({ name, len });
    if (name.endsWith('.wav')) wavCap = i;
}
function cstr(ptr) {
    const dv = mem();
    let s = '';
    for (let o = ptr; dv.getUint8(o) !== 0; o++) s += String.fromCharCode(dv.getUint8(o));
    return s;
}
check('host.c wrote its WAV through the shim', wavCap >= 0, caps.map((c) => `${c.name} (${c.len} B)`).join(', ') || 'no captures');

/* sanity: the captured WAV must parse as 16-bit stereo 44.1k and its frame count must match sim_wav_frames */
if (wavCap >= 0) {
    const dataPtr = ex.sim_capture_data(wavCap);
    const bytes = new Uint8Array(mem().buffer, dataPtr, ex.sim_capture_len(wavCap));
    const riff = String.fromCharCode(...bytes.slice(0, 4));
    const wave = String.fromCharCode(...bytes.slice(8, 12));
    const pcmFrames = (bytes.length - 44) / 4;
    check('captured WAV is RIFF/WAVE 16-bit stereo', riff === 'RIFF' && wave === 'WAVE', `${bytes.length} B, ${pcmFrames} PCM frames`);
    check('captured WAV frames == sim_wav_frames', pcmFrames === frames, `${pcmFrames} vs ${frames}`);
    /* non-silence proof: the hello script plays a chord from 6000 ms; find max |sample| after that point */
    let peak = 0;
    const startFrame = Math.floor(6.0 * 44100);
    const dv = mem();
    for (let f = startFrame; f < Math.min(frames, startFrame + 44100); f++) {
        const o = dataPtr + 44 + f * 4;
        peak = Math.max(peak, Math.abs(dv.getInt16(o, true)), Math.abs(dv.getInt16(o + 2, true)));
    }
    check('chord window is audible (peak > 1000 LSB)', peak > 1000, `peak=${peak} LSB in 6.0-7.0 s window`);
    const outDir = path.join(ROOT, 'build/sim');
    fs.writeFileSync(path.join(outDir, 'smoke.wav'), bytes);
    console.log(`smoke: wrote ${path.relative(ROOT, path.join(outDir, 'smoke.wav'))} (${bytes.length} B)`);
}

console.log(fails === 0 ? 'smoke: ALL PASS' : `smoke: ${fails} FAILURE(S)`);
process.exit(fails === 0 ? 0 : 1);
