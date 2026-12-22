# M2/W2 fix round: Astra review verdict FAIL - three defects to close

Context: src/lsfg/title/M2-REVIEW.md is Astra's review. Its re-review of the
W1/W2 implementation returned FAIL with the items below. Fix exactly these;
change nothing else; still strictly passive (no flip actions, no game-memory
writes); keep all tests green.

## Defect 1: observation completeness (M2-REVIEW.md:69 requires registration,
raw display, producer AND reuse traces)
a) VT_OBS_REUSE exists (observe.h:7) but glue.c never emits it. Emit it when
   the observation tap sees re-registration evidence in the fg_rt_ctx
   snapshot: fg_buf_rc changing to a fresh success, or last_buf_idx/
   reg_state transitions indicating the game re-registered its buffers.
   Classify conservatively: if you cannot distinguish reuse from first
   registration, record the event as REUSE with a reason only when a prior
   REG for the same handle was already recorded in the ring; otherwise REG.
b) glue.c:34-35 truncates the display argument to 32 bits but
   fg_runtime.c:877 treats the display as 64-bit. Widen the observation
   record (and ring/dump formats) to carry the full 64-bit value.
c) Polling collapses multiple intervening displays into one SHOW event.
   Record the count delta: add a `count_delta` (or carry before/after raw
   counts) to the record and dump format, so collapsed polls are visible as
   such instead of looking like single displays.

## Defect 2: GAME-state fail-open transitions in frame_generation.c
Re-audit every transition out of VT_FOW_GAME (and into VT_FOW_ADMIT) against
M2-REVIEW.md Q2: admission requires idle evidence (no pending flips, idle
handle) - if the event struct's idle evidence is absent or false, the
machine must NOT admit; it stays GAME (or DRAIN) with a bounded reason.
Fail closed, add the missing rows to the test table
(src/tests/test_fgt_obs.c) so the fail-open case is covered: ENGINE_ON in
GAME without idle evidence -> stay GAME; ENGINE_ON with idle -> ADMIT.

## Verification you must run and report
1. test_fgt_obs.c (extended table), test_fgt_glue.c (with and without
   observe.c), make -C src/lsfg/title host - all pass, ASan/UBSan.
2. CI suites: test_resolution, test_hardening, test_web_status - pass
   (link lines in .github/workflows/build.yml).
3. docker run --rm --platform=linux/amd64 -v "$PWD:/repo" -w /repo/src
   gtavi-ps5-sdk sh -c 'make 2>&1 | tail -3' - clean; report ELF size +
   sha256 and the FG_RUNTIME_BLOB size line (must stay 9031/9216 - if the
   blob changed, you touched forbidden files).
4. git status: only src/lsfg/title/{observe.h,observe.c,glue.c,
   frame_generation.c,frame_generation.h}, src/lsfg/title/Makefile,
   src/tests/test_fgt_obs.c may show your deltas (pre-existing dirty-tree
   entries in other files are not yours).

Allowed files: exactly the ones above. No commits.
