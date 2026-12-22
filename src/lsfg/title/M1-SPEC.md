# M1: Surface discovery + status sink wiring (console glue, part 1)

Goal: the resident ViceTuner payload discovers the running game's final-color
swapchain surfaces and starts publishing renderer-status snapshots through the
existing bridge, so `/api/status` shows a live LSFG session while the game
runs. No GPU/AGC work in this milestone.

## Files to create (all new; do not modify existing files except the two noted)

1. `src/lsfg/title/discovery.h` / `discovery.c`
   - `struct vt_fgt_io` = injectable memory-io struct: `{ void*ud; int
     (*read_mem)(void*ud, uint32_t pid, uint64_t va, void*dst, size_t n);
     void (*log)(void*ud, const char*lvl, const char*msg); }` (same pattern as
     the `g_io` calls in `src/vt/vt_bridge.c`).
   - `vt_fgt_discover(const struct vt_fgt_io*io, uint32_t pid, uint64_t base,
     const struct vt_build_profile*prof, struct vt_fgt_discovery*out)`.
     Read `struct fg_rt_ctx` at `base + prof->fg_rt_ctx_rva` (256 B, defined
     in `src/fg/fg_runtime.h`). Extract `swap_bufs[0..1]`, `vo_handle`,
     `reg_state`, `exec_mode`. Require `reg_state` bit0 (seen) and nonzero
     swap VAs; otherwise return -1 with a reason string in `out`.
   - Fill `out` with the two surface VAs, the handle, and a stable session id
     derived from the pair (e.g. FNV-1a of both VAs + pid). Include a
     `char note[96]` (JSON-safe, bounded) describing what was seen, e.g.
     `"swap 3840x2160 from fg_rt reg_state=0x1f"`.
   - Dimensions: the ctx does not carry them; take 3840x2160 as the expected
     resolved size and record `out->assumed = 1`. Do not guess other sizes.
2. `src/lsfg/title/glue.h` / `glue.c`
   - Owns one `struct vt_fgt` (frame_generation instance from
     `frame_generation.h`) with the publish sink bound to
     `vt_bridge_set_renderer_status()` (declared in `src/vt/vt_bridge.h`;
     link-time dependency, not dlopen).
   - `vt_fgt_glue_tick(const struct vt_fgt_io*io, uint32_t pid, uint64_t
     base, const struct vt_build_profile*prof, uint32_t engine_req)`:
     - state machine: detached -> discovering -> session-live -> detached;
       rediscover when pid or session changes; on discovery failure publish
       the OFF snapshot with the bounded failure note.
     - when engine_req==1 and a session is live, publish session state
       STARTING and availability per the discovery result; the actual
       generated-frame path stays out of scope (pairs=0).
     - call cadence: once per bridge poll; must be cheap (one ctx read).
3. Wire-in (modify these two existing files, minimal diffs):
   - `src/Makefile`: append `lsfg/title/discovery.c lsfg/title/glue.c
     lsfg/title/final_color.c lsfg/title/frame_generation.c
     lsfg/title/present_routing.c lsfg/title/frame_capture.c` to the payload
     link and add `-Ilsfg/title` to CFLAGS. The title sources must compile
     for PS5 (their console-only AGC/VideoOut branches are already guarded by
     `!defined(VT_TITLE_HOST) && !defined(HOST_TEST)` - keep those guards
     intact). If the guarded branches still pull PS5-only headers at link
     time in ways the payload does not provide, exclude those specific .c
     files from the payload link rather than loosening the guards, and say
     so in the summary.
   - `src/gtavi-unlockfps.c`: in the main poll loop (the `for (;;)` at
     ~line 634 region, next to the existing `vt_bridge_poll(...)` calls),
     call `vt_fgt_glue_tick(...)` only while a game is attached; pass the
     same io callbacks vt_bridge already uses (see `g_io` setup) and
     `st->cfg.fg_engine` as the request. Idle cost must stay negligible.
4. `src/tests/test_fgt_glue.c` (new): host ASan/UBSan test with a fake io
   (in-memory fg_rt_ctx), asserting: discovery success path (session id
   stable, note JSON-safe), failure path (reg_state 0), pid-change
   rediscovery, engine_req=1 STARTING publish values, and that the published
   snapshot reaches an injected `vt_bridge_set_renderer_status` recorder.
   Follow the link style of `src/tests/test_hardening.c` (stub
   `vt_bridge_set_renderer_status` in the test; do not link vt_bridge.c).

## Constraints
- C99, `-Wall -Wextra -Werror` clean in both host and PS5 builds.
- Reuse `final_color.c`, `frame_generation.c` etc. as-is; if their existing
  API needs a tiny shim, prefer adding functions over changing signatures.
- No AGC, no VideoOut opens, no GPU submits, no game memory writes.
- Comments in English, plain and technical; SPDX GPL-3.0-or-later headers.
- Do not commit. Report every file you touched.

## Reference points on disk
- State contract + status snapshot fields: `docs/lsfg4-x2.md` sections 1-2
- Existing adapter: `src/lsfg/title/frame_generation.h` (publish sink API)
- Bridge snapshot setter: `src/vt/vt_bridge.h` +
  `src/vt/vt_bridge.c` (g_io usage pattern, ~line 439-470)
- fg_rt_ctx definition: `src/fg/fg_runtime.h` (~line 186)
- Profile RVAs: `src/core/build_profile.c` (profile 1, PPSA01547 v01.003.001)
- Main loop: `src/gtavi-unlockfps.c` (`for (;;)` ~line 634; poll at ~1583)
