# M2/W1 spec: populate fg_rt_ctx.gpu_ctx_va (context source)

Goal: the in-game FG runtime must record the game's AGC GPU context
(`fs:[-0x28]` on in-game threads) into the existing ctx field at +0x60, so
the payload can later establish worker eligibility. M2 does NOT dereference
or submit anything with it yet - capture only.

## Rules
- fg_runtime blob hard limit: 9,216 B (Makefile `test $$sz -le 9216`;
  last measured 9,000 B). If the addition does not fit, STOP and report the
  measured sizes and alternatives - never truncate or drop existing features
  to make room.
- Capture must be write-once and idempotent (first nonzero value wins), taken
  on a thread that actually runs inside the game: the pacing thread entry or
  the earliest in-game hook invocation. Choose one point, justify in a
  comment. Read the value with the game's own convention
  (`%fs:-0x28`); the file already references this convention at
  fg_runtime.h:205 (`gpu_ctx_va` +0x60, comment "fs:[-0x28] game's AGC GPU
  context").
- Inline asm or compiler intrinsic is fine; keep it tiny and freestanding
  (the blob compiles with the FG_CFLAGS freestanding flags in src/Makefile).
- Host build must stay green: fg_runtime.c also compiles in the host test
  path? Verify - if the capture code cannot compile host-side, guard it with
  the same #ifndef used for other PS5-only parts of that file.
- Also add: when vt_bridge.c samples the ctx (the block near line 1035 that
  reads struct fg_rt_ctx), log the captured gpu_ctx_va exactly once when it
  first becomes nonzero, via the existing logmsg path, format:
  `fg_rt: gpu_ctx=0x%llx (captured)`. Do not log per tick.

## Files allowed to change
- src/fg/fg_runtime.c (blob code + any host-side guard)
- src/fg/fg_runtime.h (comment update only if needed; field already exists)
- src/vt/vt_bridge.c (the one-time log line only)
Nothing else. No commits.

## Verification you must run and report
1. `docker run --rm --platform=linux/amd64 -v "$PWD:/repo" -w /repo/src \
   gtavi-ps5-sdk sh -c 'make 2>&1 | tail -3'` - must build clean and print
   the blob size line; report the exact `FG_RUNTIME_BLOB size: N / 9216 B`
   value before and after your change.
2. Host suites (CI lines from .github/workflows/build.yml): test_resolution,
   test_hardening, test_web_status - all must pass.
3. `git status --short` before/after - only the allowed files.
