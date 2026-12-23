# The chip's rules

The FM-1 runs a JieLi AC791N with JieLi's own clang (pi32v2). It is fast enough for a lot of synth, but it
has habits. These are the ones that cost the SLOOP / sloopDX / zp12 people time; the build catches most of them.

## Integers only

- **No `float`, no `double`.** There is no FPU and no libgcc to emulate one: the link fails. Use fixed point:
  Q15 (a value times 32768) for levels, Q12 for gains, a 32-bit phase for oscillators.
- **No 64-bit division.** `int64_t` multiplication is fine; `a / b` or `a % b` on 64-bit values needs
  `__udivdi3`, which is not there: the link fails. Shift instead, or divide 32-bit values.
- **A division by zero does not crash.** It gives a wrong value (the trap is off, as SLOOP has it, because the
  compiler may compute a division ahead of the test that guards it). Test your divisors.
- Compute constants on your computer and write them into the source as numbers (see `INC_C9` in dinghy.c).

## The build checks

`./build.sh` fails, with the reason, when:

- the image, the RAM or the pool is too big;
- code calls or loads an address in the chip ROM (0xFFC00000..0xFFCFFFFF). A constant that happens to look
  like one counts too: `-32767 << 7` is 0xFFC00080, whatever you meant by it. Change the arithmetic so that value
  never appears as a constant (clamp to another range, or shift after the clamp instead of before);
- code outside `hal/` touches a hardware register (a raw address, a `volatile` pointer cast, inline asm): put
  a helper in `hal/` and call it;
- code that runs while the flash is busy (`.ram_text`, the flash driver) calls anything.

## The audio interrupt

`app_audio()` has 5.8 ms for 256 frames, and less in practice: the USB and the key scan interrupt it. When it
runs late the sound crackles; when it never ends the watchdog resets the FM-1.

The exact figure is crystal-derived, not prose: 256 frames x 544 ticks = 139 264 ticks = **5 802.7 us** at
24 MHz (the SDK's own rate is 24 000 000/544 ≈ 44 117.6 Hz). Budget against that, not against "5.8".

- Do the work per frame that has to be per frame. Envelopes, filters' coefficients, LFOs: once per block of
  16 or 32 frames is plenty.
- Measure: `fm1_ticks()` before and after, divided by `FM1_TICKS_PER_US`. Under half the budget (2.9 ms) leaves
  room. This is a **gate, not advice**: with UAC on, TIMER5 nests `uac_service()` inside your render window
  (platform.c), so what you measure is your work *plus* whatever the platform piled in mid-render -- an app
  author cannot know that from the outside. The platform now counts the same thing for you (the `max_us` /
  `late` telemetry in the `.noinit` block, see [API.md](API.md#telemetry)); keep your own measurement too.
- No flash, no screen, no `platform_poll()`, no waiting in it.
- Share with the main loop through `volatile` variables, one writer each. A 32-bit store is atomic; a struct
  is not: write the parts in an order that is safe to see half-done (dinghy.c sets the pitch before the gate).
  This is a **contract rule**, not advice: payload first, flag last, and re-check the flag across any read
  you act on (the voice park protocol in dinghy.c does exactly this).
- Division by zero traps are OFF on this core: a divide-by-zero bug yields garbage, not a crash -- so every
  divisor in the audio path is guarded at its source (`clock_quarter()` clamps tempo to 40..240; the kit's
  averages guard `n == 0`). Guard yours the same way; nothing downstream will catch it for you.

### When the audio path falls behind (the P1-P4 ladder)

The platform renders ahead through a mirror ring over the DMA halves and declares what it does under
overload, so engines do not have to guess:

- **P1 healthy** -- nothing changes for you.
- **P2 low health** (`shed_req`): take it at the top of your render (`ag_shed_take()`), fade ONE voice out
  over `AG_KILL_FADE_FRAMES` (~1.5 ms; use `ag_kill_fade_step()`), one per half while it lasts. Victim choice
  is yours: quietest releasing voice first, else oldest held, protecting each part's lowest POLY note and
  MONO/LEGATO/UNISON leads. A single late half sheds NOTHING (USB bursts and flash transients are normal).
- **P3 silence-while-free**: the platform zeros the FREE DMA half before ack and arms a faded re-entry ramp
  (>= 2 ms) for the refill. You do nothing; do not write to the active half from anywhere else.
- **P4 musical stop**: sustained starvation past `AG_P4_STARVATION_MS` -- `shed_req` stays raised every half
  so your fades COMPLETE, served audio goes silent, state is exported in telemetry. Not a reset: only an
  audio-path restart (`ag_ring_reset()`) clears it.

Raw repeat and raw drop of old audio are excluded by construction: every served half is either the fresh
render or explicit faded silence. See [API.md](API.md#sound) for the engine-side hooks.

## The main loop

- Call `platform_poll()` at least every few ms (USB) and never less than every 8 s (watchdog).
- Draw only what changed: a full screen is 115 KB over SPI.
- A flash erase stops everything for tens of milliseconds, the sound too. Save when silent.

## When it crashes

A fault shows a red screen with three numbers: the vector, the **PC** (where it happened) and the return
address. Look the PC up in `build/dinghy.dis` (the disassembly the build writes). Then it restarts.

If it crashes during boot, twice, the FM-1 starts in the USB rescue by itself, where the updater still works:
install a fixed build. You can always force the rescue: hold **OCT-** while switching on.

If even that is gone (the app is broken before it gets to its boot guard), the FM-1's own boot ROM still
updates over USB: [FM-1-transporter](https://github.com/kurogedelic/FM-1-transporter) gets it back.
