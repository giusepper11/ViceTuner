# M2 plan v2: AGC init + first real LSFG pair (reviewed draft - NOT for implementation yet)

Revision: incorporates Astra's source review (M2-REVIEW.md, 2026-12-22).
Headline change: **live flip takeover is on hold.** M2 delivers passive
observation and isolated hardware validation; the two-buffer ownership
problem must be proven solved before the adapter may withhold or replace a
single game flip.

## Architecture decisions (revised)

D1 (execution): LSFG worker thread in-game, per the fg_rt precedent. But
submission goes through the title-sanctioned serialized DCB path only:
fg_runtime already resolves libSceAgcDriver (fn_agc_compute pipe 0x48,
fn_submit_dcb, fn_dcb_set_flip) and submit.c shows the exact sequence
(prepare -> sceAgcDriverSubmitDcb -> sceAgcSuspendPoint -> ticket wait).
No second device, no guessed context layouts, never destroy a borrowed
queue. Unknown capability fails closed.
- Correction adopted from review: fg_rt_ctx.gpu_ctx_va (+0x60) is declared
  but NEVER written in src/fg. There is no working context source today.
  Establishing one is its own work item (W1) and gates everything else.

D2 (ownership): one owner per pair; the presenter route is chosen before
the game's real flip is ever withheld. The adapter's DCBs stay outside the
game's held-frame matching and timing logic. Midpoint producer is never run
"beside" the existing pacing thread - ownership transfer requires drain of
outstanding work (fg_hook_dcb_set_flip can already sleep 500x200us in drain).

D3 (memory, corrected numbers): Flow 33 graph+midpoint = 58,392,576 B.
Keeping the built-in 64 MiB block and borrowing one M costs 91,947,008 B;
a separate full LSFG allocation costs 125,501,440 B. The old "fits beside
the 64 MB reservation" assumption was wrong. Gate at every session open and
registration change (video_ps5.c:reserve_graph caps at 67,108,864; keep it
and check real pool use). Before any slot reuse, prove FG_SCRATCH_OFF
(0x01fe0000, 33,423,360 B past slot 0) disjointness from the rounded
32 MiB clearing - the scheduler/fence/descriptor tail lives there.

D4 (capture): bind resolved TILED A/B directly when they satisfy the native
contract (agc.c:image_ok: layout, dims, pitch, extent, alignment, no
unsupported compression). Linear work storage stays internal. A GPU copy
path exists only if conversion/isolation is needed, separately fenced, with
source protected until copy completion. Producer fence = per-sequence, after
last resolve + UI write + visibility transition; fg_hook_register_buffers
dimension inference is not proof. Never wait for C to release A.

## Work items in order (each gated, fail-closed, DIRECT on failure)

W1 context source (new, prerequisite): capture the game's AGC context
legitimately. Options to evaluate: in-game runtime blob records fs:[-0x28]
during init (blob budget is 9216 B - check headroom) or a title-sanctioned
init hook. Deliverable: written context source with recorded evidence fields
(thread/session identity, output, ownership). If none is available, M2
stops at observation.
W2 passive observation (M2.0 reworked): record registration, raw display,
producer and reuse traces from the existing hooks; establish render-ahead
feasibility, baseline present latency, and build the ownership state machine
(M2.6's design) before touching anything. Observe unmodified flip status;
distinguish observation time from display time.
W3 memory + pack: verify pack off the render path (429,580 B, digest
2208c528...); full alloc + unwind drill; DCB path test with fresh cleared
cache-visible ticket, one known GPU write + coherent CPU readback; a stale
marker must fail; distinguish skipped vs uncertain submission.
W4 synthetic pair, private surfaces: tiled private fixtures, seed A then
process B; checks = color, motion direction, midpoint position, padding
guards, completion; reference + tolerance defined BEFORE comparing; never
overwrite registered game inputs.
W5 live color + fences without display takeover: verify real resolved color
and producer fences while the game keeps presenting normally.
W6 first live pair A -> M1 -> B (B confirmed, real frame delivery
exactly-once). A second pair must show A -> M1 -> B -> M2 -> C; ending on M2
leaves a real endpoint unverified. Record sequence, raw shown count/index/
tag/time, ticket, deadline, retirement.
W7 bounded admission + failure drills (host-first): one absolute deadline
per pair (<= 15,683 us after confirmed A at 29.97 Hz; measure A-to-B-ready
first); present thread never takes worker locks, joins, allocs, pack I/O,
logging, GPU polls or display waits; expire unclaimed work atomically; on
uncertain submit latch OFF new work and keep everything alive - never kill
the thread, recycle a ticket, free memory or start built-in FG to recover a
pair; if completion stays unknown, remain blocked until safe teardown.
Drill: suspend/resume, detach, re-registration, blanking, worker loss,
stale callbacks, pauses >= 250 ms, late B, full queue, rejected flips.
W8 soak + integration: 10 pairs then 60 s soak at gameplay with cuts;
zero duplicate/lost real frames, premature reuse, stale-session submits;
report DIRECT separately from DRAINING; publish X2 only after a confirmed
pair in the current session; then wire into frame_generation + status sink.

## Release gate (from review)

A synthetic pass or a clean soak does NOT resolve two-buffer ownership.
Live flip selection ships only with evidence of: bounded title-side work,
safe A/B reuse, correct handoff under every drilled failure, and the
verified real-replacement rule before releasing the last lease (drain's
flip-to -1 scanout replacement needs a verified real replacement first).

## Sequencing note

W2 needs console time with the game running but changes nothing - safe to
run any time the console is free. W3-W4 are console-only but do not touch
game state beyond the sanctioned DCB path. W5-W8 are the takeover ladder,
each gated on the previous. The original outage taught us to keep every
step individually reversible; that constraint is now baked into the gates.
