# M2/W2 spec: passive observation recorder + pair ownership state machine

Goal: implement the observation layer of M2 plan v2 (see M2-PLAN.md, W2 and
the ownership table from M2-REVIEW.md). STRICTLY PASSIVE: this code observes,
classifies and records. It never withholds, replaces or submits a flip, and
never writes game memory. The review's release gate stays in force.

## Deliverable 1: src/lsfg/title/observe.h / observe.c
- Bounded ring buffer (64 events) of
  `{ uint64 seq; uint64 ts_us; uint8 kind; uint32 raw_index; uint32 raw_tag;
     int32 vo_handle; uint64 va; }` with kinds REG, SHOW, PRODUCE, REUSE,
  FLIP (enum + name helper). Oldest-drop on overflow, drop counter exposed.
- `vt_obs_record(...)` is cheap and allocation-free; a detachable
  `vt_obs_dump(cb, ud)` walks oldest->newest calling a printf-style callback
  (used later for /data/openframe dumps and vicetuner.log on detach).
- Pull ts from an injectable clock fn (default: monotonic microseconds) so
  host tests are deterministic.

## Deliverable 2: ownership state machine in frame_generation
- New public API in frame_generation.h: an explicit per-pair owner state
  enum: VT_FOW_IDLE, VT_FOW_GAME (game owns A/B), VT_FOW_ADMIT, VT_FOW_LSFG,
  VT_FOW_DRAIN, VT_FOW_BLOCKED - plus
  `vt_fgt_owner_step(state, event, engine_req, out_decision)` as a PURE
  function: event in {REG_PAIR, SHOW, PRODUCE_DONE, ENGINE_ON, ENGINE_OFF,
  DETACH, STALL}, decision out = {keep_game, admit, present_real_once,
  withhold, drain, block, release} + a bounded reason string.
- Implement EXACTLY the outcome table from M2-REVIEW.md section Q2:
  X2 counts only after M and B both confirmed (classification only here -
  counting stays out of scope); BLOCKED or ambiguous ownership -> stop
  admission, preserve leases, drain, never blindly retry B; OPEN-failed ->
  title retains responsibility. The machine classifies and reports; no
  flip is performed by this code path in M2.
- Unknown event in a state -> BLOCKED with reason (fail closed).
- This lives in frame_generation.c (host-tested; note it is excluded from
  the PS5 payload link - that is fine and intended, the machine is the
  M2.6 design built early, exercised by tests and later by the console
  worker).

## Deliverable 3: glue wiring (passive)
- glue.c: on each tick, if discovery is live, feed observe records from the
  ctx fields it already reads (flip_count changes -> SHOW/PRODUCE
  classification, reg_state changes -> REG). On detach, dump the ring
  through the existing log callback (bounded, one line per event, prefixed
  `fgt-obs:`). No new status JSON fields; no fallback-text changes.

## Deliverable 4: tests
- src/tests/test_fgt_obs.c: ring bounds/oldest-drop/dump order; state
  machine table test covering every review outcome row (open-failed, direct
  SEED, X2-after-M-and-B, BLOCKED no-retry, ENGINE_ON mid-pair, DETACH,
  STALL->BLOCKED, unknown event fail-closed) with deterministic clock.
- Register NOTHING in .github/workflows/build.yml (compiles against
  lsfg-private headers via the adapter). Run locally with the known clang
  line + include set (see test_fgt_glue.c invocation history / W1-SPEC).
- Add observe.c to src/Makefile TITLE_SRCS and to the
  src/lsfg/title/Makefile host target.

## Constraints
- C99, -Wall -Wextra -Werror in host and PS5 (payload) form; PS5-console
  branches keep the existing !VT_TITLE_HOST && !HOST_TEST guards.
- Files allowed: src/lsfg/title/{observe.h,observe.c} (new),
  frame_generation.{h,c}, glue.{h,c}, src/Makefile,
  src/lsfg/title/Makefile, src/tests/test_fgt_obs.c (new). Nothing else.
  No commits.

## Verification you must run and report
1. Host: clang-18 ASan/UBSan run of test_fgt_obs.c AND test_fgt_glue.c AND
   the src/lsfg/title host suite - all pass.
2. CI suites test_resolution, test_hardening, test_web_status - pass.
3. Payload link: docker run ... gtavi-ps5-sdk make - clean, ELF produced;
   report size + sha256.
4. git status before/after - only allowed files.
