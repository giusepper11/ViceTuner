# M2/W1b spec: context capture rework + observation ring tuning

Background: the M2 passive pass (findings, m2-pass-20261222) DISPROVED the
DCB-hook capture point: on PPSA01547 the SubmitDcb hook thread's
fs:[-0x28] held ASCII ("e=0x4800"), not a pointer, and the hook never fired
during ~115 s of gameplay. Meanwhile fg_rt's OWN compute path demonstrably
works on hardware (T# vel/depth/mid_px lines every ~52 ms via fn_agc_compute
from the pacing thread). Capture from what is proven, not what is assumed.

## Deliverable 1: context capture rework (src/fg/fg_runtime.c)
- READ the working submit path first: find exactly which context/queue
  pointer fg_rt's successful fn_agc_compute submissions actually use
  (argument source, resolved-symbol state, or dcb-set-flip plumbing).
  Capture THAT pointer (write-once, CAS, same as before) into
  fg_rt_ctx.gpu_ctx_va (+0x60), and record the SOURCE in the one-time
  vt_bridge log line: `fg_rt: gpu_ctx=0x%llx (src=<name>)` where <name> is
  e.g. `pace-submit` / `regbuf2-arg` / `dcb-tls`. If the working path uses
  more than one candidate pointer, log each distinct one ONCE (separate
  one-time lines, still bounded).
- Additionally, if trivial in budget: keep a SECOND tagged capture from the
  pacing-thread-entry fs:[-0x28] under a different source name, so the
  console run can compare provenance candidates in one session. If budget
  does not allow both, prefer the proven-path capture and say so.
- If the working submit path's context is a stack/temporary rather than a
  stable pointer, capture it at the submit call itself (inside the same
  thread, immediately before fn_agc_compute) - validity is only needed
  across the submit, and M2 does not dereference it yet. Document the
  lifetime caveat in the comment.
- Blob budget: HARD limit 9,216 B. Report before/after FG_RUNTIME_BLOB size
  lines. Current: 9,031/9,216. If over budget, drop the secondary TLS
  capture first, then report.
- Remove or demote the disproven DCB-hook TLS capture: keep the hook
  read-only-probe behavior, but its capture must be tagged `dcb-tls` and
  must NOT overwrite a capture from a proven source (write-once per source
  slot is fine; the one-time log reports the proven source preferentially).

## Deliverable 2: observation ring tuning (src/lsfg/title/*)
- Problem: the 64-slot ring flooded with per-tick PRODUCE/SHOW; REG/REUSE
  were pushed out before the detach dump.
- Fix: PRODUCE and SHOW become delta-records - at most ONE record per tick
  per kind, carrying count_delta (already implemented) instead of one record
  per counter change. Do not record a PRODUCE/SHOW event at all on a tick
  where the respective counter did not advance.
- Widen the ring 64 -> 256 (uint16 indices if needed) while keeping the
  struct small; keep oldest-drop + drop counter semantics and update
  test_fgt_obs.c bounds tests.
- Keep REUSE classification exactly as verified (prior-REG-per-handle rule).

## Verification you must run and report
1. Host: test_fgt_obs.c (updated bounds + delta tests), test_fgt_glue.c
   (both variants), make -C src/lsfg/title host - all pass ASan/UBSan.
2. CI suites: test_resolution, test_hardening, test_web_status - pass
   (exact build.yml link lines).
3. docker gtavi-ps5-sdk make - clean; report ELF size + sha256 AND the
   FG_RUNTIME_BLOB size line (<= 9216).
4. git status: deltas only in src/fg/fg_runtime.c, src/vt/vt_bridge.c,
   src/lsfg/title/{observe.h,observe.c,glue.c,Makefile},
   src/tests/test_fgt_obs.c (pre-existing dirty entries in other files are
   not yours). No commits.

Allowed files: exactly those above.
