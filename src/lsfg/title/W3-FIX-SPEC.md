# W3 fix round spec (post-Astra ruling): deferred-alloc semantics + evidence persistence

Astra's ruling on the W3 console pass: W3.3 is "gate verified, full
allocation deferred - exclusive ownership required". The full-size alloc
moves to a W4 exclusive-allocation pass (fresh session, built-in alloc
suppressed from startup, independent readiness trigger). W3's remaining
duty: produce the passive evidence EVEN WHEN the gate refuses. Blob stays
UNTOUCHED (9102/9216).

## Changes

1. drill.c state machine: GATE refusal is no longer a FAILURE. On refusal:
   - record the refusal line (existing format) plus `alloc=deferred`;
   - mark `d->alloc_deferred = 1` (new field), skip ALLOC1/UNWIND1/ALLOC2/
     UNWIND2 stages;
   - CONTINUE into BASELINE and LATENCY stages exactly as specified
     (reorder: BASELINE and LATENCY now run immediately after GATE, before
     any alloc stage - unconditional evidence first);
   - final state DONE with the report explicitly stating
     `alloc=deferred reason=budget` and all unconditional-evidence sections
     present. Only genuine failures (pack SHA mismatch, ctx loss, report
     errors, ownership-phase violations) latch FAILED.
   - Keep the three ownership phases intact for W4 (phase-3 UNCERTAIN
     retention code stays, still untriggerable in W3).
2. drill.h: add `int alloc_deferred;` to struct vt_drill; report/dump
   includes it.
3. gtavi-unlockfps.c: REMOVE the temporary w3dbg probe block from
   bridge_read (restore the pre-probe form: rc check + n check + trigger).
   The trigger keeps fg_flip_cnt > 600 (proven live) - W4 will replace the
   readiness trigger, not W3.
4. test_drill.c: update/extend - gate-refusal path now runs to DONE with
   alloc_deferred=1 and BASELINE/LATENCY sections present; FAILED only on
   genuine failures; keep all existing coverage (SHA vectors, ownership
   phases, latency parsing, report sections).

## Constraints
- Allowed files: src/lsfg/title/{drill.h,drill.c}, src/gtavi-unlockfps.c
  (w3dbg removal only), src/tests/test_drill.c. Nothing else. No commits.
- fg_runtime.c byte-identical (blob 9102/9216).

## Verification you must run and report
1. Host: test_drill.c, test_fgt_obs.c, test_fgt_glue.c (both variants),
   make -C src/lsfg/title host - all pass ASan/UBSan.
2. CI suites test_resolution, test_hardening, test_web_status - pass.
3. docker gtavi-ps5-sdk make - clean; ELF size + sha256; blob line exactly
   9102/9216; `git diff src/fg/fg_runtime.c` shows only the pre-existing
   WIP (no W3-round delta).
4. git status: new deltas only in the allowed files.
