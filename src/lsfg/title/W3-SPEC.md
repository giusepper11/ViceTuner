# M2/W3 spec v2 (Astra-reviewed): memory + pack drill, narrowed scope

Revision: incorporates Astra's W3 review (2026-12-22). Headline changes:
the runtime blob stays UNTOUCHED (9,102 B preserved); title-visible staging
is HELD until a mapping contract exists; the known-GPU-write and
stale-ticket tests move to W4 prerequisites; the rollback is split into
three ownership phases because a timeout cannot revoke GPU access.

## Scope per Astra's disposition table

| Item | W3 disposition |
|---|---|
| Payload pack access, exact length, SHA-256 | Proceed |
| Passive Oberon completion + pixel observations | Proceed |
| Full alloc/unwind twice | Conditional: pre-alloc memory gate + correct ownership |
| Title-visible staging | HOLD (needs mapping contract, see W3.5) |
| Known GPU write + coherent readback | W4 prerequisite (moved out of W3) |
| Stale-ticket negative test | W4 prerequisite |
| Synthetic pair | After all preceding gates pass |
| Live presentation takeover | Hold (unchanged) |

## W3.1 pack access (payload-side)
- Read the pack (path per Q3 resolution - default /data/openframe/lsfg4.ngp,
  fallback the payload upload dir), assert exact length 429,580 B, verify
  SHA-256 2208c528f2a3ac5ab8f57bf0b6d609a645f12ddcd3d458560a2a098ea694603d
  streamed (no full-file heap buffer).
- Runs on a payload-process worker thread. The in-game pacing thread does
  NO filesystem access, hashing, allocation, page touching, report writing,
  cache sweeps or synchronous waits (Astra's threading discipline: a 1 ms
  target cannot bound a blocking syscall).

## W3.2 passive Oberon observations (no new GPU work)
- The existing proven compute (T# vel/depth captures, mid_px readbacks,
  gpu_rc1) is recorded as the W3 coherence baseline: N consecutive frames
  with gpu_rc1==0 and plausible mid_px motion, sampled from the ctx the
  bridge already reads. Nothing new is submitted.

## W3.3 alloc/unwind drill (conditional)
- Pre-alloc memory gate FIRST: read the game's current pool use at the
  active resolution (Res 55% baseline) and enforce the 64 MiB policy
  (src/fg/lsfg/README.md). Record the numbers before allocating; refuse and
  latch if over gate.
- AllocateDirectMemory + Map for 58,392,576 B + rounding, write-touch every
  4 KiB, verify, then unmap+free with CHECKED return codes; run the full
  cycle twice.
- Ownership phases (Astra's correction - replaces the old "unwind
  everything" rule):
  1. Before any submission: unwind owned resources freely (checked rc).
  2. After confirmed completion: verify, then unwind.
  3. After an UNCERTAIN submission: latch further submissions off and
     RETAIN every potentially referenced resource until safe completion or
     teardown is established. Zero-reservations is an acceptance condition
     of a successful drain only - never imposed on an unresolved submit.
- W3.3 never submits anything (no GPU work), so phase 3 should not trigger;
  the discipline is implemented now because W4 inherits it.

## W3.4 present-latency baseline (new, per Astra)
- Measure actual present latency, refresh misses and worst-case queue delay
  before vs during vs after the drill, from fg_rt's existing flip-status
  raw data (flip_st_raw[8] in the ctx) - continued flips and unchanged skip
  counts alone are insufficient evidence of non-stall.

## W3.5 mapping contract (new prerequisite work item, unlocks staging in W4)
- Establish and document how payload-written direct memory becomes visible
  and coherent to in-game readers: who maps (payload syscall vs in-game
  fg_map path), cache attributes of the mapped region on both sides, what
  fence/ticket ordering makes a CPU write GPU-visible and a GPU write
  CPU-visible. Deliverable: a written contract in src/fg/lsfg/README.md +
  probe evidence. Title-visible staging (writing the staged pack bytes into
  game-visible memory) waits for this.

## Trigger, evidence, safety
- One drill run per game session, automatic, after reg_state registered AND
  flips > 600 AND a fixed warmup delay. No new web API surface.
- Evidence: /data/openframe/w3-drill.txt (rc chains, timings, budget
  numbers, SHA verdict, latency table) + bounded one-time log lines.
- Rollback: drill failure latches vt_fgt_drill_failed, skips remaining
  steps, unwinds per the ownership phase in effect. Built-in FG pacing is
  never blocked: every blocking operation (file IO, hashing, alloc) happens
  on the payload worker thread only.
- Blob: UNTOUCHED. Any change to fg_runtime.c is out of W3 scope.

## W4 prerequisites carried forward (from this review)
Known GPU write + coherent readback; stale-ticket negative test; execution
vehicle decision (second cave vs ctx-flag vs deferred) - to be specified
after W3.5's mapping contract exists.
