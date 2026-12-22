# OpenFrame native AGC library

This standalone GPL-3.0-or-later library lets a homebrew renderer present one
LSFG 4 midpoint between consecutive 3840×2160 SDR frames. It uses OpenFrame's
native graph recorder, the FGNG command encoder and the owner's AGC queue.
The caller controls presentation. The ViceTuner payload and its built-in
frame generation modes are independent of this library.

## Build and test

Run these commands from the ViceTuner root. The defaults expect the following
local inputs, each overridable by the named variable.

* `OPENFRAME` points to `lsfg-private/OpenFramePS5` with
  `games/present/native_graph/recorder.{c,h}`.
* `FGNG_SOURCE` points to `lsfg-private/ps5-fgng`. Use the `gpu` and `common`
  directories from [FGNG 818e3108](https://github.com/Swordpdf/ps5-fgng/tree/818e3108fc49ed38324f4fdb3623a7db08ff30a0).
* `PLATFORM_INCLUDE` points to `$PS5_PAYLOAD_SDK/target/include` with
  `ps5platform/agc.h`.
* `NGP_PACK` selects the owner's local `lsfg-private/build/native-<FLOW>/lsfg4.ngp`
  for the host test. Only the test reads it. Keep proprietary inputs, generated
  shaders and packs private.

```sh
export PS5_PAYLOAD_SDK=/absolute/path/to/ps5-payload-sdk
for flow in 25 33 50; do
    make -C src/fg/lsfg check FLOW="$flow" || exit 1
done
make -C src/fg/lsfg ps5
```

The Linux host test requires a C compiler and `libmd.so.0`. It verifies the
pack, records real command words, and simulates submission, completion and
display. It covers cuts, gaps, wrong profiles, late frames, overlapping
surfaces, failed allocations, uncertain GPU work and lease retirement.
The PS5 library at `build/ps5/libvt_lsfg_agc.a` contains no shader pack.

## Use the renderer's existing VideoOut

[video_ps5.h](video_ps5.h) provides a synchronous presenter for a homebrew
title that already owns AGC and a 60 Hz VideoOut handle. The integration
point is the title's final color presentation call. The independent probe
links this same code and supplies test images. No live title renderer is
included in the ViceTuner tree.

1. Begin with an idle handle, no pending flip, and at least two resolved
   3840 × 2160 SDR color surfaces and one dedicated midpoint surface already
   registered on that handle. Set flip rate 0 for one flip per vblank.
   Fill each `vt_surface` with its actual index and matching tiled image.
   Check channel order, pitch and backing allocations in the renderer.
   Keep the table immutable for the whole session.
2. Supply a nonzero session, a bounded `ready` callback that checks the
   producer fence and a `retire` callback that returns a real buffer to
   the renderer. Zero a `struct vt_video` and call
   `vt_video_open_file(&video, handle, &renderer, VT_VIDEO_FLOW, NULL, sha256)`.
   This reads the native Flow 33 pack from `/data/openframe/lsfg4.ngp`,
   checks the exact length and SHA-256 and keeps the bytes until drain.
   Pass an explicit path in place of NULL to change the location.
   `vt_video_open` also accepts an immutable pack owned by the renderer.
   Check the return value before transferring any frames. A zero return
   leaves presentation with the renderer. On success, check
   `video.presenter.stream.stats.state`. Missing or invalid packs and
   failed graph allocations automatically select real-only presentation.
3. For each completed frame, call
   `vt_video_frame(&video, index, sequence, cut, deadline_us)` as the
   sole presenter. Pass increasing sequences. An unknown index, a retained
   slot, a repeated sequence or a failed fence check returns
   `VT_AGC_INVALID` without taking ownership. The renderer must still
   respect its producer fence. Other results transfer ownership until
   retirement. A gap, camera cut or pause resets interpolation history.
4. Supply the latest safe midpoint submission time on `CLOCK_MONOTONIC`
   in microseconds. The default deadline is 15,683 µs after the previous
   confirmed real flip, including time spent waiting for the new frame.
   Pass zero for that deadline or an earlier time to shorten it. The
   producer needs to render ahead. Starting a 33 ms render after each
   real flip will miss every midpoint.
5. Confirmed real flips feed [ViceTuner's scheduler](../fg_sched.h).
   `stats.pairs` increases only after a confirmed midpoint and endpoint.
   If a call returns `VT_AGC_BLOCKED`, stop handing over images and retry
   `vt_video_close(&video)` once the work can drain. Close before changing
   output, reallocating or ending a session. The adapter replaces its last
   scanout with a blank and leaves the handle and registered images with
   the title.
6. After `VT_AGC_X2`, `video.pair` holds both source sequences, the
   completed AGC ticket and monotonic observation time, and three
   confirmed VideoOut indices, tags and times in A → M → B order.
   The next call clears it. For pixel verification, assign `video.on_pair`
   after opening. It runs synchronously after B is shown and before A is
   released. Read only CPU-visible mappings with cache synchronization.
   Copy any needed samples before returning. Keep disk I/O off this path.
   Flip tags alone cannot establish the content of the images.

`make -C src/fg/lsfg check-video` exercises the presenter with three
nonsequential buffer indices, a real pack, a simulated producer and fake
AGC and VideoOut calls. It covers a stream longer than the probe's 30 pairs,
pauses, rejected leases, expired deadlines and uncertain display completion.

## Custom owner integration

Include [submit.h](submit.h) with the OpenFrame native graph and FGNG GPU
include paths. Link the static library and the AGC libraries. See [the PS5 owner](video_ps5.c) for the implementation used by the
[standalone example](../../tests/test_lsfg_agc_ps5.c).

1. Initialize AGC from the title. Zero a `struct vt_agc_stream` and provide
   the callbacks in [agc.h](agc.h). Call
   `vt_agc_open(&stream, flow, &owner, pack, bytes)` once on a serialized
   presentation path. Keep the 16-byte aligned pack immutable until close.
   The SHA-256 callback returns 1 and writes 32 digest bytes on success.
   The selected profile must match the size and digest of the pack.
2. A zero return means no session opened. For an open session, check
   `stream.stats.state == VT_LSFG_READY`. If validation or allocation
   fails, the owner can still present real frames directly.
3. Give the graph disjoint GPU allocations for fixed data, work images,
   one tiled midpoint, 65,536 command words and an aligned 8-byte completion
   marker. Honor the high address word supplied to `reserve` and align the fixed
   GPU base to 256 bytes. Align the work allocation and tiled frames to
   64 KiB. The recorder uses 16 KiB offsets for the linear images inside
   the Flow 33 work allocation. The owner must exclude physical aliasing
   across different mappings.
4. Before a regular flip, call `vt_agc_push(&stream, &frame, cut)` with a
   distinct lease, a nonzero session and a consecutive 64-bit sequence.
   Set `sdr_ready` only for a resolved 64KB_R_X RGBA8 surface after producer
   completion and verification of the channel order. Mark camera cuts. A
   discontinuity discards history and seeds again from an eligible frame.
5. The first real-only GPU pass finishes before the first real flip so
   the next display interval is available for generation. The queue's `prepare`
   clears the marker and publishes CPU writes. After the AGC submission,
   `wait_marker` must synchronize caches and confirm the expected ticket
   with a bounded wait. OpenFrame advances history only on completion.
   `in_time` checks the presentation deadline before and after generation.
   A late frame skips the midpoint. `present_and_wait` returns a strictly
   increasing positive tag only after a confirmed flip.
6. `VT_AGC_X2` counts one confirmed midpoint and its real endpoint.
   `VT_AGC_INVALID` accepts no lease. `VT_AGC_BLOCKED` retains all accepted
   leases until successful draining. Stop pushing and retry `vt_agc_close`
   after recovery. The final drain must also replace the last scanout.
   Switch profiles or release storage only after successful close.

### Allocation sizes in bytes

| Flow | Pack | Fixed | Work | Midpoint |
| --- | ---: | ---: | ---: | ---: |
| 25 | 429,580 | 578,048 | 25,427,968 | 33,423,360 |
| 33 | 429,580 | 578,048 | 23,871,488 | 33,423,360 |
| 50 | 434,172 | 598,272 | 61,538,304 | 33,423,360 |

The table excludes allocator rounding, command storage, the marker and both
real images. Flow changes the optical flow resolution. Output stays at
4K SDR with one added frame at phase 0.5.

The VideoOut adapter checks the Flow 33 budget before allocation. With
the standard 4K midpoint rounded to 32 MiB, the three direct allocations
use 589,824 bytes for fixed data, 23,920,640 for linear images and 327,680
for commands and the marker. Together with the midpoint this costs
58,392,576 bytes of additional GPU memory. The renderer already owns both
real frames and the pack resides in CPU memory. If the reported surface
size puts the total over 64 MiB, the adapter presents real frames directly.
The layout checks run on the host. Console allocation and playback still
require hardware validation.

## Optional standalone PS5 test

For `make -C src/fg/lsfg probe-ps5`, set these additional absolute paths.

* `PS5_SHA_INCLUDE` and `PS5_SHA_LIB` identify the headers and PS5 build
  of `libavutil.a`.
* `PS5_AGC_LIB_DIR` contains the `libSceAgc` and `libSceAgcDriver` link stubs.
* `PS5_APP_CRT`, `PS5_PIE_SCRIPT` and `PS5_FP_SOURCE` identify the native
  application startup object, PIE linker script and platform `fp.c`.

The resulting `build/ps5/lsfg-agc-ps5.elf` requires its own title context,
AGC initialization and VideoOut. With no arguments it reads the Flow 33
pack at `/data/openframe/lsfg4.ngp`. Two arguments override the profile
and the file, for example `25 /data/openframe/flow25.ngp`. The test
alternates two synthetic frames and checks 30 midpoint pairs, flip timing
and a sampled midpoint position. When the directory is writable it saves
`/data/openframe/vicetuner-probe.txt` after the run with `input=synthetic`,
the GPU completion tickets and the three display confirmations per pair.
Cross-compilation and the host simulation cannot establish console
performance or image quality. A successful probe does not verify gameplay.
