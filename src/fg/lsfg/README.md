# Native LSFG 4 for a cooperating renderer

The renderer supplies its own initialized AGC queue, immutable pack, final color
images, monotonic clock and display callbacks. This is a separate static library.
The standard payload can save preferences without linking this library.

## Optional Web UI binding

An owner hosting ViceTuner in the same process can include `web.h` with
`src` on the include path. Zero-initialize the web state and stream, load the
config and choose the owner's pack using `web.cfg.lsfg_flow`. At the start of
each session call `vt_renderer_open(&web, &stream, &owner, pack, bytes)` in
place of `vt_agc_open`. On zero, leave presentation with the existing path.
On success use `vt_agc_push` as usual, including for direct fallback.
Serialize web polling with all renderer operations. The web state borrows the
stream until `vt_renderer_close(&web, &stream)` succeeds. Retry after draining
if it returns zero. Changes made while connected apply on the next open.
A separately running renderer cannot publish through this in-process binding.

## Build

From the repository root, run the following with the PS5 payload SDK available.

```sh
make -C src/fg/lsfg ps5 PS5_PAYLOAD_SDK=/absolute/path/to/ps5-payload-sdk
```

Link `src/fg/lsfg/build/ps5/libvt_lsfg.a` into the title with the AGC driver
and AGC libraries. Include `agc.h` and `submit.h` from this directory.
The library calls sceAgcDriverSubmitDcb and sceAgcSuspendPoint. Initialize AGC
in the title first. Use a single serialized owner, one in-flight submission
and a dedicated completion marker.

## Integrate

1. Read the owner's native NGP1 file into 16-byte-aligned storage. Keep the exact
   bytes immutable through close. Choose Flow 25, 33 or 50 matching the file.
   The library checks the expected length and SHA-256 via the owner's digest
   function before parsing the graph. A profile change requires closing and reopening.
2. Zero initialize a persistent `struct vt_agc_stream`. Call
   `vt_agc_open(&stream, flow, multiplier, &owner, pack, bytes)`. Zero means
   invalid ownership or an already open stream. On success inspect
   `stream.stats.state`. Only VT_LSFG_READY enables generation. A rejected pack
   or failed reservation still permits direct presentation through the owner.
3. Implement `reserve` using the supplied fixed size, work size, high address
   word and number of added slots. Provide GPU-visible command storage for
   65,536 words, a dedicated 8-byte aligned marker, and one distinct tiled
   RGBA8 output per added slot. The entire fixed region must fit the requested
   high 32 bits. Use 64 KiB alignment for work storage and tiled surfaces.
   The CPU mapping must refer to the same fixed allocation. Keep all allocations
   disjoint and reserve them independently of the built-in generator.
   On a failed reserve, free partial allocations. After a successful reserve the
   library calls release, including if initial validation or clearing fails.
4. In `clear_work`, zero the work allocation and make the writes visible.
   In `queue.prepare`, reset the marker and publish changes to fixed memory
   and commands. In `wait_marker`, confirm the exact ticket with a bounded
   wait and appropriate cache visibility. Return 1 on success.
5. Once the producer fence has passed, deliver the final 3840×2160 RGBA8
   64KB_R_X image via `vt_agc_push(&stream, &frame, cut)`. Supply a nonzero
   session ID, consecutive sequence numbers and a unique lease. Set sdr_ready
   only for resolved SDR surfaces. The owner must be able to present any real
   input directly. A gap, cut or session change restarts analysis. The first
   eligible image seeds history with no added flip.
6. Derive deadlines from the last confirmed real flip and the real frame period.
   For zero-based added slot i, the ideal instant is
   `last_real + (i + 1) * period / multiplier`. Return 1 from in_time when
   enough time remains. Slot zero is checked before recording and again after
   GPU completion. X3 checks slot one after the first generated flip.
   In present_and_wait, pace the specified output or the real image when
   the output pointer is NULL. Return an increasing confirmed display tag.
   The callback can identify the output by its GPU address. A queued flip alone
   does not confirm display.
7. Handle VT_AGC_PARTIAL as one confirmed X3 intermediate followed by the real
   frame. VT_AGC_DIRECT means only the real frame was presented. VT_AGC_INVALID
   leaves the lease with the caller. All other results transfer the lease until
   retire. VT_AGC_BLOCKED requires stopping pushes and retrying close after
   the owner resolves outstanding work. Drain must confirm GPU and pending flip
   completion, and replace the final scanout when requested. Never free a lease,
   pack or reservation while close returns zero. On successful close the
   stream and optional status snapshot are cleared.

See [test_lsfg_agc.c](../../tests/test_lsfg_agc.c) for a complete host owner
with simulated queue and display callbacks. The graph recorder is a lower-level
interface. Direct callers must supply enough storage for graph.fixed_bytes,
graph.images_bytes and graph.slots outputs, validate formats and lifetimes, and
re-place with cleared work after a failed recording or abandoned submission.

## Measured host layouts

| Flow | Real passes | X2 fixed bytes | X3 fixed bytes | Work bytes |
|---|---:|---:|---:|---:|
| 25 | 300 | 578048 | 579584 | 25427968 |
| 33 | 300 | 578048 | 579584 | 23871488 |
| 50 | 332 | 598272 | 599808 | 61538304 |

Add 33,423,360 bytes per output, command and marker allocations, the pack and
both retained real frames. Flow 33 uses 16 KiB alignment for linear work images
inside the 64 KiB aligned allocation. Other profiles use 64 KiB. X2 runs one
added pass at 0.5. X3 reuses the same analysis for phases 1/3 and 2/3.

## Verification

`npm run check` includes portable rejection and real-only fallback tests.
To exercise the actual packs, set VT_LSFG_PACK_ROOT to an absolute directory
containing native-25/lsfg4.ngp, native-33/lsfg4.ngp and native-50/lsfg4.ngp.
The extra Linux tests use libmd.so.0. They compile the same recorder and AGC
submission code, inspect phase values and emitted words, then simulate fences
and display acknowledgements. Run just those suites with
`make -C src/fg/lsfg check CC=clang PACK_ROOT=/absolute/path/to/build`.

On a console, verify the color layout, cache visibility, GPU fence completion,
display tags and actual timing for each profile. Test cuts, late outputs and
shutdown while a surface is active. Host passes do not establish GPU correctness,
display order on hardware or performance. HDR and other output sizes are outside
this port.

## Source provenance

The GPU encoder and NGP1/NGS1 declarations in gpu/ and common/ are the
GPL-3.0-or-later FGNG sources from the local ps5-fgng tree. The reference
used by the earlier X2 branch is [FGNG 818e3108](https://github.com/Swordpdf/ps5-fgng/tree/818e3108fc49ed38324f4fdb3623a7db08ff30a0).
ps5platform/agc.h comes from PS5 Platform and retains its license and author.
The stream, submission and owner tests adapt ViceTuner lsfg4-x2 at 18ed480.
The recorder uses the observed two-bank graph and phase schedule from
ef3b47a. No Lossless.dll, compiled shader, proprietary pack or extracted
core is included.
