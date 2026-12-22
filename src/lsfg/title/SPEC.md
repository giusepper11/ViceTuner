# SPEC — title-side LSFG 4.0 X2 adapter (docs/lsfg4-x2.md §1)

## Hard constraints
- Create ONLY these paths (all new): `src/lsfg/title/final_color.h`, `src/lsfg/title/final_color.c`,
  `src/lsfg/title/frame_generation.h`, `src/lsfg/title/frame_generation.c`,
  `src/lsfg/title/present_routing.h`, `src/lsfg/title/present_routing.c`,
  `src/lsfg/title/frame_capture.h`, `src/lsfg/title/frame_capture.c`,
  `src/lsfg/title/Makefile`, `src/lsfg/title/README.md`,
  `src/tests/test_frame_generation.c`.
- Do NOT modify, delete, commit, stash or checkout ANY existing file. Do not touch `lsfg-private/`
  (read-only includes from it are allowed at compile time).
- C99 (`-std=c99`), `-Wall -Wextra -Werror` clean. Every .c/.h starts with
  `/* SPDX-License-Identifier: GPL-3.0-or-later */`. Comments in English, plain, technical, no filler.
  Match the style of `src/fg/lsfg/*.h/.c` (dense contract comments above each struct/API).
- Host-testable code must compile with only: repo includes plus
  `-Ilsfg-private/OpenFramePS5/games/present/native_graph -Ilsfg-private/ps5-fgng/gpu -Ilsfg-private/ps5-fgng/common`
  (needed because `agc.h` → `recorder.h` → `ng_graph.h`/`ng_gpu.h`).
- Console-only work (live AGC init, VideoOut ownership, discovering the game's final color surface,
  GPU pixel copies) is STUBS: functions return a documented "not implemented on host" value and carry
  `/* TODO(console): ... */` comments naming the exact LPZ reference (listed below). Never fake success.

## Backend API (EXISTING, read-only — src/fg/lsfg/)
- `agc.h`: `enum vt_agc_result { VT_AGC_INVALID=-2, VT_AGC_BLOCKED=-1, VT_AGC_DIRECT, VT_AGC_SEED, VT_AGC_X2 }`;
  `struct vt_agc_frame` (ng_image, session, sequence, sdr_ready, lease); `struct vt_lsfg_stats`
  (state, flow, pairs, direct, flips, late_before_gpu, late_after_gpu); `enum vt_lsfg_state`
  (VT_LSFG_NO_OWNER..VT_LSFG_DRAINING).
- `present.h`: `struct vt_surface { int index; struct ng_image image; }`;
  `struct vt_renderer { void *user; uint64_t session; const struct vt_surface *real; unsigned count;
  struct vt_surface mid; int (*ready)(void*,int,uint64_t,unsigned); void (*retire)(void*,int,uint64_t); }`.
- `video_ps5.h`: `struct vt_video` (zero-init before open; `pair`, `on_pair`, `presenter.stream.stats`);
  `int vt_video_open(struct vt_video*, int handle, const struct vt_renderer*, uint32_t flow,
  const void *pack, size_t bytes, int (*sha256)(const void*,size_t,uint8_t[32]))`;
  `int vt_video_open_file(..., const char *path, ...)` — pack path `/data/openframe/lsfg4.ngp`,
  flow `VT_VIDEO_FLOW` (33); zero return = ownership stays with the title;
  `enum vt_agc_result vt_video_frame(struct vt_video*, int index, uint64_t sequence, int cut, uint64_t deadline_us)`;
  `int vt_video_close(struct vt_video*)` (retry until success).
- Status sink (src/vt/vt_config.h + vt_bridge.h): `struct vt_fg_renderer_status { uint64_t session;
  uint32_t available, effective, session_state, pairs, direct; char fallback[48]; }`;
  `VT_FG_SESSION_OFF=0, STARTING=1, ACTIVE=2, DIRECT=3, DRAINING=4`. `effective`: 0 = built-in, 1 = LSFG.
  Publish via an INJECTED callback (see below) — never link or call `vt_bridge.c` from this code or its test.

## Injectable-callback rule (mandatory)
No static binding to backend or bridge symbols. Two owner-style function-pointer structs, same pattern
as `struct vt_agc_owner` in agc.h:
- `struct vt_title_backend { void *user; int (*open_file)(struct vt_video*, int handle,
  const struct vt_renderer*, uint32_t flow, const char *path, int (*sha256)(const void*,size_t,uint8_t[32]));
  enum vt_agc_result (*frame)(struct vt_video*, int index, uint64_t sequence, int cut, uint64_t deadline_us);
  int (*close)(struct vt_video*); }` — the title's console glue fills it with `vt_video_*`; host tests
  fill it with mocks. Provide `vt_title_backend_default(struct vt_title_backend*)` under
  `#ifndef VT_TITLE_HOST` only (assigns the real `vt_video_*`).
- `struct vt_title_status_sink { void *user; void (*publish)(void *user, const struct vt_fg_renderer_status*); }`
  — required, may publish NULL fields never; frame_generation calls it once per tick with a snapshot.
sha256 is supplied by the title in the backend open call (console: implement per
src/fg/lsfg/README.md; host: mock).

## 1. final_color.h/.c — resolved-color surface registry (pure logic, host-testable)
Bounded table (`VT_TITLE_COLOR_MAX` = 8) of registered slots: index, `struct ng_image` description,
live flag. Per accepted frame: `session` (nonzero), 64-bit increasing `sequence`, distinct `lease`
pointer (the slot's `vt_surface`), camera-cut flag, producer-completion flag. API (names may be adjusted,
semantics fixed):
- `vt_final_color_reset(reg, session)` — new session, drop history.
- `vt_final_color_register(reg, index, const struct ng_image*)` / unregister (output recreation).
- `vt_final_color_accept(reg, index, sequence, cut)` — records a completed resolved frame; FAILS if the
  slot is unregistered, the sequence is not newer for that slot, or the slot's previous lease is still
  held (A held while B renders on the same slot must fail with reuse of A).
- `vt_final_color_held(reg)` → previous accepted frame (A) still held, with its slot/lease.
- `vt_final_color_replace(reg)` — B confirmed: A becomes writable EXACTLY once (a `writable` latch per
  slot consumed by the retire callback), B becomes the new held A.
- Bounded `ready`/`retire` callbacks compatible with `struct vt_renderer`: `ready` waits/flags producer
  completion for (index, sequence) — pure host version just checks registration and latches;
  `retire(index, sequence)` clears the held lease once. Registry never double-retires.
Host tests prove: distinct lease per accepted frame; A-lease reuse fails while held; A writable exactly
once after replacement; retire idempotent; registration stable across a session.

## 2. frame_generation.h/.c — engine state machine (host-testable with injected ops)
States (internal enum): `VT_FGT_OFF, VT_FGT_BUILTIN, VT_FGT_LSFG, VT_FGT_DIRECT, VT_FGT_DRAINING`.
- Requested engine (0 = built-in, 1 = LSFG) + saved built-in mode are kept separate from the effective
  engine; never overwrite the saved mode.
- One zero-initialized `struct vt_video` per active output. Serialized lifecycle: no second `open`/`frame`
  while a `close` is pending (`pending_close` flag; `close` is retried every tick until the backend
  returns success, then the state machine re-evaluates the LATEST remembered request).
- Per-pair generator exclusivity: per-output counters of built-in calls vs LSFG calls; assert/never allow
  both on one pair (expose counters so the test can assert zero built-in calls during LSFG pairs).
- `vt_fgt_submit(fg, output, index, sequence, cut, now_us, deadline_us)` maps every `vt_video_frame`
  result: SEED → keep slot reserved, session DIRECT→(seeded) ACTIVE path; X2 → record pair, B stays held;
  DIRECT → real frame already shown, record reason, no extra flip for B; INVALID → no frame accepted,
  do not overwrite held slots; BLOCKED → stop delivery, preserve everything until close succeeds.
- Camera cut (`cut=1`) or a `vt_fgt_reset_output(fg, output)` (output recreation) breaks history: close
  path drains, next eligible frame seeds again.
- Publishes `vt_fg_renderer_status` EVERY tick via the injected sink: session id, availability,
  effective engine, VT_FG_SESSION_* state, session-scoped pairs/direct counters (zeroed on session
  change), fallback text (bounded, JSON-safe, empty when none). Draining remembers the latest request.
- Open failure (backend open returns nonzero) → fall back to DIRECT with a recorded fallback reason;
  the title retains presentation.

## 3. present_routing.h/.c — one-route-per-frame guard (host-testable)
Thin layer between the title's final-color handoff and `frame_generation`:
- `vt_route_present(rt, fg, reg, output, index, sequence, cut, now_us, deadline_us)` — accepts the frame
  in the registry, then routes it EXACTLY ONCE through frame_generation (per-sequence dedupe latch;
  a repeated route call for the same (output, sequence) is a no-op).
- Direct fallback presents B once: after a VT_AGC_DIRECT the router suppresses the title's ordinary
  flip for that frame (title asks `vt_route_suppressed(rt, output, sequence)` before its own present).
- Recovery transitions per docs §2 'Transition tests': builtin→LSFG (finish built-in, open on idle
  output, seed on a new real frame, never reuse an image the old presenter owns), LSFG→builtin (stop
  delivery, close/retry, restore built-in only after the last surface is returned), draining (remember
  latest request, recheck output after close), FG disabled (finish outstanding work, return presentation
  to the title, keep both preferences).

## 4. frame_capture.h/.c — contract + host-testable metadata queue
- Pair metadata record: session, both real sequences, cut flag, input/render timestamp of the source
  frame (recorded separately), GPU completion tag/time, display confirmations for A/M/B.
- `vt_cap_queue_meta(...)` appends to a bounded FIFO; `vt_cap_pop_meta(...)` drains; full queue drops
  oldest and counts the drop. Host tests cover queue/bounds/timestamps.
- The GPU pixel copies are console-only: `vt_cap_copy_samples(...)` is a stub returning
  `VT_CAP_COPY_TODO` with `/* TODO(console): install as vt_video.on_pair (video_ps5.h) and copy
  cache-synchronized samples before A retires; reference: /home/gro/LPZ-Framegen/source/mihawk/main.c
  cap_once() lines 2561-2608 (kernel_proc_copyout loop) and the on_pair contract at
  src/fg/lsfg/video_ps5.h lines 31-35. */`

## 5. src/lsfg/title/Makefile
- `host` target: builds `src/tests/test_frame_generation.c` + the title .c files with
  `CC=clang-18, CFLAGS=-std=c99 -D_POSIX_C_SOURCE=200809L -DVT_TITLE_HOST -DHOST_TEST -Wall -Wextra
  -Werror -Os -fsanitize=address,undefined -fno-omit-frame-pointer` and the -I list above, links -lm,
  runs the binary. `host` is the default target.
- `syntax-ps5` target: `clang-18 -fsyntax-only -std=c99 -Wall -Wextra -Werror` over the title .c files
  with `-Isrc/fg/lsfg -Isrc -Isrc/lsfg/title -I/tmp/PS5_PayloadSDK/platform/include` plus the private
  header includes (proves the PS5-targeted TUs parse against the real platform headers).
- Use repo-root-relative paths via `$(abspath ../..)` style like src/fg/lsfg/Makefile does.

## 6. src/tests/test_frame_generation.c (host, ASan/UBSan, no vt_bridge.c linkage)
Style: like test_hardening.c — plain asserts, may `#include` the title .c files directly or link them;
mock backend ops record call order (open/frame/close) and return scripted `vt_agc_result`s; recorder
sink captures every published snapshot. Required cases:
1. off → builtin → lsfg → direct → builtin transitions (state values in snapshots, effective engine,
   saved built-in mode preserved).
2. Failed open → DIRECT fallback with reason text; presentation retained by title.
3. Delayed close: request change during DRAINING is remembered, applied only after close success;
   no second open while close pending (mock asserts open not called twice).
4. A-lease exclusivity via final_color (reuse while held fails; writable exactly once).
5. Single-owner assertion: per-pair built-in call count is zero while LSFG handles pairs (and vice versa).
6. Status snapshots: session-state values, pairs/direct counters zeroed on session change, fallback
   text bounded/JSON-safe, zero session clears.
7. Camera cut + output reset: history break, reseed on next eligible frame.
8. frame_capture metadata queue bounds + one dedupe case in present_routing.
Console-only paths behind `#ifdef VT_TITLE_HOST` exclusion or mocks.

## 7. src/lsfg/title/README.md
Short: what is implemented, what is stubbed and why, mapping each console TODO to its LPZ reference
(main.c:1345/1361 engine selection, main.c:3513 pack load, main.c:~2825 pacing, main.c:2561-2608
capture copies, lsfg_build.h pack/shader load).

## Verify before reporting (run these yourself)
- `make -C src/lsfg/title host`
- `make -C src/lsfg/title syntax-ps5`
- From repo root: the three CI link lines of .github/workflows/build.yml 'Run host unit &
  fault-injection tests' (test_resolution, test_hardening, test_web_status) still pass.
