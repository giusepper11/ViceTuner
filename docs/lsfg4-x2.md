# LSFG 4.0 X2 for live gameplay in ViceTuner

**Gameplay integration is pending.** The [title adapter](../src/lsfg/title/README.md)
connects the controller to the native presenter. The Flow 33 host test records
commands with the local pack and simulates producer readiness, GPU completion
and display. This checkout has no live title render loop. The standard
ViceTuner ELF retains its four built-in modes.

## Implementation status

### Local checks

| Area | Evidence |
| --- | --- |
| `fg_engine` preference (defaults, clamp, parse, save, JSON) | `test_resolution` engine/mode save-reload matrix, malformed-preference fallback, JSON fit |
| Renderer status snapshot: session, availability, effective engine, fallback reason | `test_hardening` → `test_fg_renderer_status` |
| Request/acknowledgement separation, stale-status clearing, disconnected renderer reports unavailable | `test_hardening` → `test_fg_renderer_status` |
| `/api/status` engine fields, larger response serialization | `test_web_status` (new): real `handle_client` run over a socketpair at maximum size, balance-checked JSON |
| Web UI: requested vs active engines, multiplier follows the effective path, explanations for unavailable / direct / draining, confirmed pair required before active X2 | `ui/test-ui.cjs` state walkthrough |
| Settings documentation | `SETTINGS.md` `fg_engine` entry |
| Native backend host checks, flows 25/33/50 | `make -C src/fg/lsfg check` with the owner's pack (`2208c528…94603d`) |
| PS5 ELF builds with the LSFG-free standard target | Docker `make` under `-Wall -Wextra -Werror` |

### Missing — what still blocks Lossless Scaling from working

1. **Renderer resources.** A cooperating title supplies its initialized AGC
   context, idle 60 Hz SDR output, registered images and producer fences via
   `vt_title_output`. Capturing pixel values requires coherent readback from
   that title. Metadata alone cannot demonstrate correct image content.
2. **Live render loop.** The title drives the controller and routes completed
   images. A same-thread renderer can bind `vt_bridge_publish_renderer_status`
   to the status sink. The standard payload has no such renderer attached.
3. **The pack delivery path.** The owner's `lsfg4.ngp` lives in
   `lsfg-private/` and must reach the console as
   `/data/openframe/lsfg4.ngp`; no public artifact may embed it.
4. **The section 6 hardware acceptance run.** Host and synthetic results
   cannot establish live gameplay frame rate, image content or display order.
   Requires console contact.

Title-side adapter status: `src/lsfg/title/` implements the state machine
(OFF / BUILTIN / LSFG / DIRECT / DRAINING), the surface-lease registry,
exactly-once present routing, capture metadata FIFO and per-tick status
publishing, with an injectable backend so the console functions plug in
without redesign. Host proof: `make -C src/lsfg/title host` (ASan/UBSan) and
`make -C src/lsfg/title syntax-ps5` both pass; transitions, failed open,
delayed close, per-pair engine exclusivity, A-lease exclusivity and snapshot
semantics are covered by `src/tests/test_frame_generation.c`. Until items 1
and 2 are done on the console, selecting `fg_engine=1` is a saved request
only: the built-in engine keeps rendering and the UI says so.

## What to reuse from Smooth 2x

Keep the order of operations. Wait for the current real frame **B**, retain
the previous real frame **A**, allow one midpoint **M** at phase 0.5, then
confirm display in **A → M → B** order. Only the game produces A and B.
Simulation and input sampling stay at the source rate.

The shared code today is the [pacing logic](../src/fg/fg_sched.h). The
[LSFG presenter](../src/fg/lsfg/present.c) uses the same interval calculation
and tracks confirmed real flips in its own session. The built-in Smooth
queue, shader and presentation loop remain separate. LSFG runs a stateful
graph on final color. It does not require the Smooth motion vectors or depth.

**Choose the presenter before handing over a frame.** The current LSFG
adapter submits both M and B. Calling the normal flip again after it returns
would present B twice. This design reuses Smooth timing while keeping its
interpolation work off the LSFG path.

| User selection | Generator for this pair | Who submits flips |
| --- | --- | --- |
| Frame generation off | None | The title's ordinary presenter |
| Built-in engine | Only the selected built-in mode | The existing built-in path |
| LSFG ready with eligible A and B | Only LSFG 4.0 X2 | The LSFG adapter presents M, then B |
| LSFG open in direct fallback | None | The LSFG adapter presents B once |
| LSFG failed to open | None | The title retains presentation |
| GPU or display completion uncertain | No new work | The current owner drains before any handoff |

## 1. Integrate the title adapter

The [adapter guide](../src/lsfg/title/README.md) describes the renderer
callbacks and ownership rules. The Flow 33 case in
[src/tests/test_lsfg_video.c](../src/tests/test_lsfg_video.c) exercises three
source images through the controller and native presenter. It checks the
simulated A → M₁ → B → M₂ → C sequence, status snapshots, metadata and drain.

### Surface and session contract

1. Initialize AGC in the title. Begin with an idle SDR VideoOut handle at
   59.94 or 60 Hz, no pending flip and one flip permitted per refresh.
2. Register at least two real surfaces and a dedicated midpoint. Use resolved
   3840 × 2160, 8-bit SDR color in `64KB_R_X` layout. Verify channel order
   between `NG_FMT_RGBA8` and VideoOut with a color reference. Check pitch,
   allocation size and physical separation even when virtual addresses differ.
3. Keep the registration table stable. Use a nonzero session ID and increasing
   64-bit sequences. Wait for all producer writes before returning success
   from `ready`. A timeout leaves the producer responsible for its own fence.
4. Open with `vt_video_open_file(&video, handle, &renderer, VT_VIDEO_FLOW, NULL, sha256)`.
   A zero return leaves ownership with the title. After success inspect
   `video.presenter.stream.stats.state`. Only `VT_LSFG_READY` indicates that
   the graph is ready to seed. Opening alone proves no interpolation.
5. Submit A once. The adapter initializes history and confirms A. Next submit
   only B. The adapter retains A through GPU use and display replacement,
   releases A through `retire` and keeps B as the next previous frame.

### Timing and engine changes

For a nominal 29.97 Hz source, the scheduler uses 33,366 µs per real frame.
Half that period minus the 1,000 µs submission margin leaves **15,683 µs
after the confirmed display of A**. Waiting for B and running the graph both
consume that interval. A renderer that starts a 33 ms render only after
showing A will miss every midpoint. Arrange for B to be in progress before
A is shown. Measure the extra input-to-display latency under load.

Pass zero for the default deadline or an earlier absolute time in
`CLOCK_MONOTONIC` microseconds. A later deadline cannot extend the budget.
A camera cut, sequence gap or pause of at least 250 ms breaks history.
After a discontinuity, show the next eligible real frame and seed again
before interpolating.

To switch engines, stop accepting frames, save the current counters and
wait for the active presenter to release its images. For LSFG, retry
`vt_video_close` until it succeeds. The current close path replaces the last
scanout with a blank frame. If the title requires a seamless live switch,
it still needs a verified replacement-frame handoff. Start the next engine
with fresh history. Never use both generators to recover the same pair.

## 2. Connect the existing native backend

The files in this section already exist. **Reuse** means the library provides
the operation. The title still has to satisfy the contract and verify the
result on the console.

| File | Current role | Remaining integration or verification |
| --- | --- | --- |
| [src/fg/fg_sched.h](../src/fg/fg_sched.h) | Shares `fg_sched_select_frame_us`, `fg_sched_smooth_step_us` and `fg_sched_on_real_flip`. | Reuse the X2 step and reset pacing per session. Verify that only confirmed real displays feed the estimator. Preserve built-in X3 and high-refresh behavior. |
| [src/fg/lsfg/present.h](../src/fg/lsfg/present.h) | Defines `vt_surface`, `vt_renderer` and the producer callbacks. | Bind the title's registered slots and completion signals. Keep their storage alive until close succeeds. |
| [src/fg/lsfg/present.c](../src/fg/lsfg/present.c) | Validates surfaces, rejects stale submissions and calculates the midpoint deadline. | Verify real indices across rotations, cuts, pauses and output changes. Trace producer wait time separately from graph time. |
| [src/fg/lsfg/video_ps5.h](../src/fg/lsfg/video_ps5.h) | Exposes the session, `shown`, `on_pair` and `vt_video_pair`. | Install observers after open. Copy `video.pair` before the next frame call clears it. Keep observers synchronous and non-reentrant. |
| [src/fg/lsfg/video_ps5.c](../src/fg/lsfg/video_ps5.c) | Reads the pack, reserves graph storage, submits flips, checks shown tags and drains the session. | Use the title's own handle and make this the sole presenter while selected. Verify each shown index and time against the title's registrations. |
| [src/fg/lsfg/agc.h](../src/fg/lsfg/agc.h) | Defines session states, frame results, ownership and counters. | Map each result to a title action. Preserve the distinction between a direct frame, a refused frame and a retained frame. |
| [src/fg/lsfg/agc.c](../src/fg/lsfg/agc.c) | Validates the profile, seeds the graph, records one midpoint and counts completed pairs. | Verify that a late GPU completion can preserve updated history while skipping M. Check that a pre-submit miss leads to a fresh seed. |
| [src/fg/lsfg/submit.h](../src/fg/lsfg/submit.h) | Defines a serialized queue and completion ticket contract. | Confirm the renderer gives the adapter exclusive use of its command storage and marker until completion. |
| [src/fg/lsfg/submit.c](../src/fg/lsfg/submit.c) | Submits native commands and distinguishes skipped, complete and uncertain results. | Exercise the timeout path. A successful enqueue alone cannot release an image or count a pair. |
| [src/fg/lsfg/direct_ps5.h](../src/fg/lsfg/direct_ps5.h) | Allocates direct memory and publishes CPU writes. | Measure rounded allocations on hardware. Verify cache visibility for readback and release memory only after the GPU and display are idle. |

### Return handling in the title

| `vt_video_frame` result | What the title must do |
| --- | --- |
| `VT_AGC_SEED` | The first real frame is visible. Keep its slot reserved and supply the next consecutive frame. |
| `VT_AGC_X2` | M and B were confirmed. Record the pair. B remains held. |
| `VT_AGC_DIRECT` | The real frame was already shown. Record the reason and skip any additional flip for B. |
| `VT_AGC_INVALID` | No new frame was accepted. Check the index, producer fence, sequence and current ownership. Never overwrite a slot still held from an earlier call. |
| `VT_AGC_BLOCKED` | Stop delivery. Preserve all accepted images, the pack and graph storage until close succeeds. |

The existing automatic fallback presents **real frames only** when a pack
is unavailable, an allocation fails or the midpoint misses its deadline.
A policy that selects Smooth 2x after persistent failure is separate work.
Apply it only after a successful handoff, on a future frame, and preserve
the user's selected built-in mode.

### Transition tests for the title

| Starting state and event | Expected next action | Failure to catch |
| --- | --- | --- |
| Smooth 2x active, LSFG requested | Finish the last built-in presentation. Open the adapter on the idle output and seed with a new real frame. | Reusing an image that the old presenter still owns. |
| LSFG active, B arrives late | Present B once through the adapter. If no graph work ran for B, seed on the next eligible frame. | Running Smooth on the same pair or showing a stale M. |
| LSFG active, Smooth requested | Stop delivery and close LSFG. Restore the saved built-in settings after the last surface is returned. | Activating Smooth before the last LSFG flip retires. |
| Draining, another preference arrives | Remember the latest request. Recheck output compatibility after close succeeds. | Opening a second session or freeing a pending command buffer. |
| Either engine active, FG disabled | Finish outstanding work and return presentation to the title. Keep both preferences for the next enable. | Continuing to generate frames or overwriting the saved mode. |

## 3. Preserve the four existing modes — **IMPLEMENTED AND TESTED**

The engine preference ships as `fg_engine` (no longer a proposal).
The current configuration clamps `fg_mode=4` to 1, which selects Smooth 2x.
Keep the following values stable across saves, presets, shortcuts and engine
changes.

| `fg_mode` | Built-in mode | Regression check |
| --- | --- | --- |
| 0 | Low-Latency 2x | Retain its ATW setting and existing low-latency behavior. |
| 1 | Smooth 2x | Keep the default, midpoint pacing and pause handling. |
| 2 | Smooth 3x | Keep the existing 120 Hz eligibility and 60 Hz fallback. A saved X3 preference must never make LSFG report X3. |
| 3 | MOTION 2x | Preserve Enhanced HUD and keep it specific to MOTION. |

### Settings and user interface files — **ALL DONE, see status table above**

| File | State | Covered by |
| --- | --- | --- |
| [src/vt/vt_config.h](../src/vt/vt_config.h) | **Done.** `fg_engine` field defined; `fg` stays the master switch, `fg_mode` the built-in selection. | Missing preference selects existing behavior (`test_resolution`). |
| [src/vt/vt_config.c](../src/vt/vt_config.c) | **Done.** Defaults, clamp (`>1` → 0), text parsing, saving, JSON. Existing mode validation untouched. | Legacy config + all four modes survive save/reload; unknown values fall back (`test_resolution`). |
| [src/vt/vt_bridge.h](../src/vt/vt_bridge.h) | **Done.** `struct vt_fg_renderer_status` + `VT_FG_SESSION_*` in `vt_config.h`; setter/getter declared. No image addresses or GPU handles in the interface. | Header-only; exercised via the bridge. |
| [src/vt/vt_bridge.c](../src/vt/vt_bridge.c) | **Done.** `vt_bridge_set_renderer_status()` normalizes, sanitizes the fallback text, drops counters across sessions, clears on zero session; `vt_bridge_detach()` clears. Shortcut order untouched. | Settings change alone cannot set LSFG active; disconnected renderer reports unavailable (`test_hardening`). A live producer is required. |
| [src/vt/vt_web.h](../src/vt/vt_web.h) | **Done.** `vt_state.fg_status` stores one consistent snapshot copy next to the counters. | Old session counters are not attributed to a new session (`test_hardening`). |
| [src/vt/vt_web.c](../src/vt/vt_web.c) | **Done.** `/api/status` gained `fg_engine_active`, `fg_session`, `fg_session_state`, `fg_pairs`, `fg_direct`, `fg_lsfg_available`, `fg_fallback`; availability gated on a live session; buffers enlarged. `/api/config` carries `fg_engine` through the existing config JSON. | Maximum-size responses parse as complete JSON (`test_web_status`, new, registered in CI). |
| [ui/index.html](../ui/index.html) | **Done.** Separate requested/active engines; multiplier, warnings and enabled controls follow the effective path; saved built-in options preserved; redraw signature includes the snapshot. | Missing capability, direct fallback and draining each show an explanation; a confirmed pair is required before active X2 (`ui/test-ui.cjs`). |

### Files to keep compatible

The existing payload has its own presentation environment. A title that
only exposes final color does not automatically provide the built-in Smooth
renderer or its other inputs. Advertise only the engines that the running
title actually supports.

| File | Compatibility requirement |
| --- | --- |
| [src/fg/fg_runtime.c](../src/fg/fg_runtime.c) | Keep the four built-in behaviors as the reference for regression testing. Sharing the scheduler does not connect the LSFG presenter to this runtime. |
| [src/fg/fg_runtime.h](../src/fg/fg_runtime.h) | Preserve the existing mode numbering and binary interface. Keep title-owned LSFG session state separate. |
| [src/fg/fg_blend.s](../src/fg/fg_blend.s) | Preserve the built-in shader and its mode-specific effects. The native Flow 33 pack represents a multi-pass graph. |
| [src/fg/fg_host.c](../src/fg/fg_host.c) | Keep built-in counters attributable to the built-in engine. They cannot establish an LSFG pair. |
| [src/gtavi-unlockfps.c](../src/gtavi-unlockfps.c) | Preserve normal startup and current defaults. A running ViceTuner service does not establish that a renderer supplied a frame. |

## 4. Verify memory, pack and build outputs

Use the native 4K SDR Flow 33 pack. The local file is
`lsfg-private/build/native-33/lsfg4.ngp`. The default console location is
`/data/openframe/lsfg4.ngp`. Expected size is **429,580 bytes** and SHA-256
is `2208c528f2a3ac5ab8f57bf0b6d609a645f12ddcd3d458560a2a098ea694603d`.
Keep the pack, original DLL and generated shaders private.

| Flow 33 resource | Rounded bytes |
| --- | ---: |
| Fixed graph data | 589,824 |
| 227 linear work images | 23,920,640 |
| Commands and completion marker | 327,680 |
| Dedicated midpoint | 33,554,432 |
| **Additional GPU memory** | **58,392,576** |
| **Remaining within 64 MiB** | **8,716,288** |

The **55.6875 MiB** estimate includes the midpoint once. It assumes the title
already owns A and B. It excludes the CPU pack, any additional render-ahead
surfaces and unrelated renderer allocations. Internal linear images use
16 KiB alignment. The work allocation and tiled surfaces retain 64 KiB
alignment. The midpoint budget rounds up to 2 MiB increments. Record actual
peak memory during engine changes and output recreation on the console.

| File | Build responsibility |
| --- | --- |
| [tools/openframe/pack.py](../tools/openframe/pack.py) | Reuse the native profile checks. Verify the pack digest against the backend before testing. |
| [tools/openframe/build.py](../tools/openframe/build.py) | Use the existing local pack inventory. Keep the 1080p Vulkan viewer artifacts separate from native AGC inputs. |
| [src/fg/lsfg/Makefile](../src/fg/lsfg/Makefile) | Keep the library and diagnostic targets separate. The title build consumes `build/ps5/libvt_lsfg_agc.a`. The `probe-ps5` target uses synthetic frames. |
| [src/Makefile](../src/Makefile) | Preserve the standard build without private dependencies. Identify any future cooperating title build separately in the artifact list. **Unchanged — still pending, depends on section 1.** |
| [.github/workflows/build.yml](../.github/workflows/build.yml) | Keep public regressions runnable without private assets. Run pack-dependent checks in a private environment and publish no proprietary inputs. **Done:** `test_web_status` registered in CI; pack-dependent checks stay local to `lsfg-private/`. |
| [SETTINGS.md](../SETTINGS.md) | When selection ships, document engine precedence, legacy mode IDs and direct fallback. **Done:** `fg_engine` entry documents request-vs-acknowledgement, safe fallback and legacy behavior. |
| [SETUP.md](../SETUP.md) | Once hardware validation passes, document supported title builds, output requirements and how to identify a live session. **Still pending — blocked on section 6.** |

## 5. Verify the implementation file by file

| Test file | Required coverage | State |
| --- | --- | --- |
| [src/tests/test_fg_sched.c](../src/tests/test_fg_sched.c) | Preserve built-in X2 and X3 spacing, the refresh floor and reset behavior. Verify the 16,683 µs step for a 33,366 µs source period. | Existing, passing; untouched by the engine work. |
| [src/tests/test_resolution.c](../src/tests/test_resolution.c) | Extend the existing mode clamp and configuration round-trip tests to cover each engine, each mode and missing or malformed preferences. | **Done:** 4 modes × 2 engines save-reload matrix, `fg_engine` clamp, malformed values, JSON fit below the web buffer. |
| [src/tests/test_hardening.c](../src/tests/test_hardening.c) | Check that failed selection leaves built-in settings intact and that stale session status cannot re-enable a retired engine. | **Done:** `test_fg_renderer_status` covers normalization, cross-session counter drops, zero-session clearing and detach. |
| [src/tests/test_web_status.c](../src/tests/test_web_status.c) | Serialization of the larger `/api/status` response. | **Done (new):** real `handle_client` over a socketpair at maximum size; complete balance-checked JSON; disconnected game reports `fg_lsfg_available: 0`. |
| [src/tests/test_lsfg_agc.c](../src/tests/test_lsfg_agc.c) | Retain pack, layout, overlap, cut, marker and incomplete display checks. Verify that no unconfirmed pair increments `stats.pairs`. | Existing, passing (flows 25/33/50). |
| [src/tests/test_lsfg_video.c](../src/tests/test_lsfg_video.c) | Retain nonsequential indices, producer delays, late GPU completion, budget rejection and drain retries. Add repeated mode changes with a pending final flip. | Existing, passing; repeated-mode-change case still lives in the title-side test below. |
| [src/tests/test_lsfg_agc_ps5.c](../src/tests/test_lsfg_agc_ps5.c) | Keep the synthetic probe isolated. Its `input=synthetic` report qualifies only that diagnostic run. | Existing; needs console contact to run. |
| [ui/test-ui.cjs](../ui/test-ui.cjs) | Exercise unavailable, requested, active, direct and draining states. Check that an old status response still renders and that the multiplier follows the active engine. | **Done:** full state walkthrough incl. confirmed-pair gating and old-response render. |
| [src/tests/test_frame_generation.c](../src/tests/test_frame_generation.c) | Count generator calls and confirmed flips for every transition. Test off → Smooth → LSFG → direct → Smooth, including failed open and delayed close. Assert a single owner throughout. | **Done (host):** mocked-backend ASan/UBSan suite; run via `make -C src/lsfg/title host`. Kept out of CI because it compiles against `lsfg-private/` headers (pack-dependent checks stay in the private environment). |
| `src/lsfg/title/` (adapter) | The section 1 files, implemented against the real `src/fg/lsfg/` API with injectable backend. | See the renderer contract in `src/lsfg/title/README.md`. |

Run the existing host checks from the repository root with the
[documented prerequisites](../src/fg/lsfg/README.md#build-and-test).

```sh
for flow in 25 33 50; do
    make -C src/fg/lsfg check FLOW="$flow" || exit 1
done
```

These checks use real packs and command recording with simulated GPU and
display completion. They cannot establish a live gameplay frame rate.

## 6. PS5 gameplay acceptance checklist

- [ ] Record the title and ELF version, ELF hash, pack digest, session,
  display mode and gameplay scene. Capture a real-only baseline under the
  same conditions.
- [ ] Verify engine exclusivity on the running title. For every LSFG pair,
  record zero calls to the built-in interpolator. Verify the four existing
  modes separately on a build that supports them.
- [ ] For a moving scene, capture consecutive real sequences and the
  corresponding `video.pair`. Check distinct indices, increasing tags and
  display times for A, M and B. Check that GPU completion was observed
  before M was shown. Count the pair only after B was confirmed.
- [ ] Use `video.on_pair` to copy CPU-visible, cache-synchronized samples
  before A is retired. Compare a moving feature across A, M and B. Rule
  out a repeated endpoint, an empty image and a stale midpoint. Preserve
  the samples alongside their pair metadata.
- [ ] Measure real frame rate and confirmed display rate over the same
  interval. Report complete pairs, direct frames, `late_before_gpu`,
  `late_after_gpu`, frame intervals and latency from input to B. The GPU
  marker timestamp records when the CPU observed completion.
- [ ] Exercise pauses, cuts, sequence gaps, missing packs, memory pressure,
  output changes and failed display confirmation. Confirm that every
  accepted surface is returned exactly once and no pair crosses a reset.

**Release remains pending** until the cooperating title supplies gameplay
frames and the hardware run establishes both image content and display order.
Keep host results, synthetic console results and gameplay evidence separate.
