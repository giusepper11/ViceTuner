# M2/W3 implementation spec (payload-side drill; blob untouched)

Build on src/lsfg/title/W3-SPEC.md v2 (read it first). This file pins the
concrete code plan. Scope: W3.1 (pack+SHA), W3.2 (Oberon baseline), W3.3
(alloc/unwind x2, conditional), W3.4 (latency baseline). NO GPU submits, NO
blob changes (fg_runtime.c must end byte-identical; blob stays 9102/9216).

## New files

1. src/lsfg/title/drill.h / drill.c - the drill worker (payload process):
   - `struct vt_drill_io`: injectable callbacks, same owner style as
     vt_fgt_io: { void*ud; int (*read_ctx)(...); (reuse the fg_rt_ctx 256 B
     read the bridge already does) int (*read_mem)(pid,va,dst,n);
     void (*log)(ud,lvl,msg); int (*pool_use)(ud,uint64_t*used,uint64_t*cap);
     } - pool_use backed by whatever fg_host.c already uses to log
     "reserved 64 MB from main pool (6236 -> 6172 MB)" (find that call
     chain; if it is a kernel syscall wrapper in ps5_sys.c, call it via a
     function pointer injected by gtavi-unlockfps.c so the drill stays
     host-testable).
   - Streaming SHA-256 (compact, self-contained, no external deps; FIPS
     test vectors in the host test) + `vt_drill_verify_pack(path_or_fd)`
     reading in 64 KiB chunks: length must equal 429,580 and digest equal
     2208c528f2a3ac5ab8f57bf0b6d609a645f12ddcd3d458560a2a098ea694603d.
     Pack path from a constant with /data/openframe/lsfg4.ngp default.
   - State machine (one step per worker-loop iteration, never blocking >1
     ms except the explicit file/hash/alloc steps which run on THIS worker
     thread by design): IDLE -> GATE (pool_use, enforce 64 MiB policy,
     record numbers) -> ALLOC1 (alloc+map+touch 4 KiB stride+verify) ->
     UNWIND1 (checked rc) -> ALLOC2/UNWIND2 -> BASELINE (Oberon: sample ctx
     K=600 consecutive reads with gpu_rc1==0 and flips advancing; K splits
     across iterations) -> LATENCY (parse flip_st_raw[8] per fg_runtime.h
     comments; collect present-latency samples before/during/after the
     alloc steps; report min/avg/max + worst-case queue delay) -> DONE.
   - Ownership phases exactly per W3-SPEC v2 W3.3 (phase-3 code present but
     not triggerable in W3 - no submits exist; assert that in a comment).
   - Report: writes /data/openframe/w3-drill.txt incrementally (one section
     per stage, flushed) + one-time logmsg lines per transition
     (`w3: GATE ok used=... cap=...` style). Failure latches
     vt_fgt_drill_failed, skips remaining stages, unwinds per phase, logs
     reason.
   - All console-only pieces (actual syscalls, file IO) behind function
     pointers so host tests inject fakes.

2. src/tests/test_drill.c - host ASan/UBSan:
   - SHA-256 FIPS vectors + empty input + 64 KiB chunking; a fake 429,580 B
     stream with the real digest is too slow to generate bit-by-bit - use
     the FIPS vectors for correctness and a small fake file for the
     streaming path; length check unit test.
   - State machine: gate pass/fail (pool numbers), alloc/unwind rc chains
     with an injected failing-unwind to prove checked-rc handling, baseline
     K-split across iterations, latency parsing from a crafted
     flip_st_raw[8], failure latch skips remaining stages, report text
     contains the required sections.
   - Deterministic clock/PRNG like test_fgt_obs.c.

## Modified files (minimal diffs)
- src/gtavi-unlockfps.c: spawn the drill worker once, only when the bridge
  is attached and (sampled via the existing ctx read in poll_game_bridge's
  io) reg_state has bit0 set AND flips > 600; pass the io (proc_read +
  logmsg wrappers already exist) plus a pool_use wrapper and the pack path.
  Worker is a detached payload pthread; it never touches the game thread.
- src/Makefile: add lsfg/title/drill.c to TITLE_SRCS, nothing else.
- src/lsfg/title/Makefile: add drill.c + test_drill to the host target.

## Constraints
- fg_runtime.c byte-identical at the end (verify: rebuild blob, must print
  9102/9216). No fg_runtime.h changes. No web API changes. No game memory
  writes outside drill-owned mappings (alloc/map via the same syscall path
  fg_host.c uses for the 64 MB reserve - find and reuse it).
- C99, -Wall -Wextra -Werror host + PS5. Console-only syscalls behind
  pointers/HOST_TEST guards like the rest of the adapter.
- No commits.

## Verification you must run and report
1. Host: test_drill.c, test_fgt_obs.c, test_fgt_glue.c (both variants),
   make -C src/lsfg/title host - all pass ASan/UBSan.
2. CI suites test_resolution, test_hardening, test_web_status - pass.
3. docker gtavi-ps5-sdk make - clean; report ELF size + sha256 AND the
   FG_RUNTIME_BLOB line (must be exactly 9102/9216 with fg_runtime.c
   unmodified - prove with `git diff --stat src/fg/fg_runtime.c` empty).
4. git status: new deltas only in the files listed above.
