# M2 engineering review — LSFG 4.0 Flow 33

**Hold live flip takeover.** Proceed with passive observation and isolated hardware validation. The critical missing evidence is that the game can keep rendering while LSFG retains its two real buffers. A CPU timeout cannot revoke GPU access, undo a queued flip or unblock a driver call. The proposed universal one-pair recovery and zero crash risk are unachievable with the synchronous presenter and shared resources described here.

This is a source review. No console behavior, timing or image match was measured. Paths below are relative to the repository except for LPZ references under `/home/gro/LPZ-Framegen/source/mihawk/`.

## Q1 — Execution and queue ownership

**Keep execution in the initialized title. Start with a title-sanctioned, serialized DCB submission path. Defer a second hardware queue.** Thread placement and queue ownership are independent decisions. A worker can prepare commands off the present thread. Before it submits, establish that the driver supports that caller, its thread-local state, concurrent title submissions and the suspend-point contract. If only the renderer can submit, use its approved submission boundary or decline activation. A private queue still needs explicit producer, completion and reuse dependencies and shares GPU resources.

* M2.0 currently has no reliable context source. In `src/fg`, `gpu_ctx_va` has a declaration and comment but no writer. A pointer sampled on another thread cannot establish worker eligibility. Do not dereference guessed queue layouts or initialize a second device. Record supported initialization evidence, thread and session identity, output and ownership instead. Unknown capability fails closed.
* `fg_runtime.c` submits built-in compute via `fn_agc_compute` on pipe 0x48. `src/fg/lsfg/submit.c` appends `ng_emit_done`, prepares memory, calls `sceAgcDriverSubmitDcb`, then `sceAgcSuspendPoint`, then waits for the ticket. Its `vt_agc_queue` describes serialization and completion. It creates no hardware queue. A successful MEC marker would leave the actual submission path untested. Never destroy a borrowed queue. Keep adapter DCBs out of the game's held-frame matching and timing logic.
* LPZ `main.c:1345,2825,3513` covers mode selection, combo control and conditional pack loading. The decisive distinction is in `blob.c:44–123`. `mh_snapshot` submits a separate DCB. `mh_live` appends work to the current command buffer, checks cursor bounds and capacity, optionally requests growth and can skip on invalid index, insufficient space or failed safe-render wait emission. This gives stream ordering but puts GPU delay directly in the game's path. It supplies no evidence for an independent live worker queue or fault isolation.

## Q2 — One owner for the entire pair

**Choose the route before suppressing the game's real flip. Only the selected presenter may call the underlying VideoOut operation.** For the native path use its direct, non-reentrant submission for both M and B. Never add a midpoint producer beside the existing pacing thread. Share timing calculations. Disable the old queue consumer and drain outstanding work before transferring ownership.

The GOT hook `fg_hook_submit_flip` only counts and forwards. `fg_hook_dcb_set_flip` can withhold a real command, and `fg_hook_submit_dcb` associates a submitted producer with its held slot. A second caller can race an embedded flip, duplicate B or leave B suppressed forever. Account for both paths, including warm-up, failed DCB submission, unmatched end-of-pipe signals, repeated indices, queue saturation and mode changes. Prove that the game's flip arguments, completion notifications and safe-to-render waits remain correct when B is presented externally. The native presenter assigns its own tags. If the title needs its original token and no mapping is verified, retain ordinary presentation.

Require an idle handle, no pending flips, 59.94/60 Hz SDR and rate zero. Save and restore the title's rate at a clean handoff. Use actual registrations. Built-in slots are **14 and 15** in set 3, despite logical buffer names. `fg_hook_get_flip_status` masks generated indices for the game. Observe unmodified status for evidence. `video_ps5.c:flip` currently matches only the shown argument and timestamps the poll. Require a fresh display count, expected index and unique tag on the same handle/session. Distinguish observation time from display time. A foreign flip, stale tag or missing confirmation invalidates proof.

| Outcome | Action |
| --- | --- |
| Open failed or frame refused before transfer | Title retains responsibility. Respect readiness and any older leases. A stale duplicate earns no extra flip. |
| Open succeeded in direct mode, or accepted SEED/DIRECT | Adapter presents the real frame once. No caller resubmission. |
| X2 | Count only after M and B are both confirmed. Retain B as next A. |
| BLOCKED or ambiguous ownership | Stop admission, preserve accepted leases and drain. Never blindly retry B, including after M was shown. |

## Q3 — Final color

**Bind resolved tiled A and B directly when they satisfy the native contract.** `agc.c:image_ok` constructs a tiled RGBA8 reference and checks layout, dimensions, pitch, extent and alignment. The linear allocation is internal work storage. Validate 3840×2160, 64KB_R_X, actual channel order with color bars, transfer function, and resolved, readable color without unsupported compression or auxiliary state. Check physical aliases as well as VA ranges. `fg_hook_register_buffers` infers dimensions from address spacing and publishes addresses before registration succeeds. Neither is proof. Require a coherent snapshot of successful registrations and backing extents.

LPZ `main.c:2561–2608` requests diagnostic capture, polls a counter up to 60 times at 50 ms, sleeps again and copies selected internal capture images to RGBA files. Those delays cannot fence a live frame. `lsfg_build.h` binds display images with tiled descriptors (swizzle 27) separately from internal images. The title capture FIFO records metadata. Neither that FIFO nor motion/depth observations establish final-color completion.

Require a per-sequence producer fence after the last resolve, UI write and visibility transition. Verify the game actually honors retirement before writing again. With two real slots, A can still be scanned out and read by LSFG while B is complete and the game wants A for C. Trace this dependency before taking a single flip. Never wait for C to release A. If format conversion or isolation is necessary, budget a separately fenced GPU copy and its lifetime, including source protection until copy completion. Reject unsupported layouts until verified. Keep readback outside presentation.

## Q4 — Memory gate

**Check at each session open and registration change.** Validate the generation on every frame. Internal 55% rendering and scene changes alone say nothing about scanout size. Drain and reopen on handle, backing, extent, pitch, format, output mode or profile changes. Reset temporal history on cuts without reallocating unchanged surfaces.

| Flow 33 storage | Rounded bytes |
| --- | ---: |
| Fixed | 589,824 |
| Linear work | 23,920,640 |
| Commands and ticket | 327,680 |
| Graph subtotal | 24,838,144 |
| Dedicated midpoint | 33,554,432 |
| **Total including midpoint** | **58,392,576** |

`video_ps5.c:reserve_graph` rounds M to 2 MiB and caps the total at 67,108,864 bytes. Maximum rounded M is 40 MiB. Keep this gate and separately check actual peak pool use, fragmentation, mapping constraints and rollback. The two borrowed real images and CPU pack are excluded. Retaining the entire built-in 64 MiB block and borrowing one M still consumes **91,947,008 bytes** with the graph. A separate full LSFG allocation alongside it costs **125,501,440 bytes**. Neither fits a shared 64 MiB allowance.

**Corruption risk:** `FG_SCRATCH_OFF` is 0x01fe0000, exactly 33,423,360 bytes from the first generated slot's base, where the nominal tiled image ends. The scheduler, fence and descriptors occupy that tail. Clearing the rounded 32 MiB slot can overwrite live state. Prove disjoint access including padding and metadata before reuse. Releasing the whole block while keeping the pacing thread also invalidates its state. A successful 4 MiB touch proves neither full allocation nor GPU visibility. Validate actual mapped addresses, alignment and graph address constraints. Unmap before releasing successfully mapped memory, track partial failures and quarantine uncertain mappings.

## Q5 — Watchdog and hard limits

**No watchdog can provide the stated guarantee.** Make admission optional and bounded. If uninterrupted real presentation during arbitrary worker failure is mandatory, keep the title in control and restrict M2 to observation or isolated tests until a failure-independent real path and resource lifetime are demonstrated.

1. Before transfer, check one available job slot, a healthy worker, current session, producer readiness and remaining budget. Use one absolute monotonic deadline. At 29.97 Hz it is at most **15,683 µs after confirmed A**. Measure A-to-B-ready first. A 33 ms render starting after A misses every opportunity. Do not add a fresh timeout per stage.
2. Keep the present thread free of worker locks, joins, allocation, pack I/O, logging, GPU polling and display waits. Existing `fg_hook_dcb_set_flip` can sleep 500 × 200 µs before drain. `fg_hook_submit_dcb` also waits on prior work. Native marker and flip loops each allow 250 ms, excluding time inside driver calls. Moving those waits to a worker still stalls the game if it owns a required buffer or suppressed B.
3. Track session, sequence, owner, last progress, submission ticket and each flip's submitted/shown state independently of the worker. Expire unclaimed work atomically so a late worker cannot submit after fallback. On a proven pre-submit miss, present real once through the current owner and reseed as required. On confirmed late completion before M submission, skip M and retain valid updated history. A deadline cannot cancel an issued M.
4. On uncertain submit, suspend failure, marker timeout, lost status or worker death after claim, latch off new work. Keep commands, marker, pack, surfaces, callbacks and code alive. Retry drain outside presentation only when completion can be established. Never kill the thread, recycle a ticket, free memory or start built-in FG to recover that pair. If completion stays unknown, remain blocked until safe teardown. A shared GPU hang may require title recovery.
5. Exercise suspend/resume, detach, re-registration, blanking, worker loss and stale callbacks. Current `video_ps5.c:drain` can flip to −1 to replace scanout. A seamless switch needs a verified real replacement before releasing the last lease. Close must succeed before changing owners.

## Q6 — Revised validation order

**Keep synthetic hardware validation before live takeover.** Host recording simulates completion. Use the standalone probe first, then a private-surface run on the intended title submission path with ordinary game flips untouched. Private images isolate writes but still compete for GPU time. Skip the in-title test if headroom or submission safety is unproven.

1. **M2.0** Record passive ring, registration, raw display, producer and reuse traces. Establish render-ahead feasibility, baseline present latency and the ownership state machine from M2.6 now. Reject unsupported builds or stale sessions.
2. **M2.1–2.2** Verify exact Flow 33 length (429,580 bytes) and profile digest off the render path. Exercise full allocation and unwind. Test the actual DCB path with a fresh, cleared, cache-visible ticket, then a known GPU write and coherent CPU readback. A stale marker must fail. Distinguish skipped from uncertain submission.
3. **M2.3** Use private tiled fixtures, seed A, then process B. Check color, motion direction, midpoint position, padding guards and completion. Define the reference, channel conversion and numeric tolerance before comparing. Host repeatability alone supplies no cross-backend tolerance. Separate GPU timing from CPU polling. Never overwrite registered game inputs for this test.
4. **M2.4** First verify live color and fences without changing display ownership where leases permit. Then test a complete **A → M₁ → B**. Two pairs require **A → M₁ → B → M₂ → C**. Ending on M₂ leaves a real endpoint unverified. Record sequence, raw shown count/index/tag/time, ticket, deadline, retirement and exactly-once real delivery.
5. **M2.5–2.6** Run ten pairs and the 60 s soak after controlled failure tests. Include cuts, gaps, pauses ≥250 ms, late B, full queue, allocation failure, rejected flips, lost confirmations and mode changes. Simulate hangs and ambiguous returns in host tests first. Compare worst present-thread time and missed refreshes with baseline. Require zero duplicate or lost real frames, premature reuse and stale-session submissions. Report DIRECT separately from DRAINING. Publish active X2 only after a confirmed pair in the current session.

**Release gate:** A successful synthetic frame or soak cannot resolve the two-buffer ownership problem. Require evidence of bounded title-side work, safe reuse and correct handoff under failure before enabling live selection.
