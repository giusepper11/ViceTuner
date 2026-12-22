# Title-side LSFG X2 adapter

The adapter borrows resources from a cooperating renderer. The standard
ViceTuner executable has no live producer for this interface.

## Renderer contract

1. Keep one zero-initialized output, color registry and route per swapchain
   at stable addresses. Set up a `vt_title_output` with a fresh nonzero session,
   idle 60 Hz SDR handle, at least two registered 4K real surfaces and a
   dedicated midpoint. The application owns all images and the AGC context.
2. Call `vt_title_video_acquire`. The renderer's `ensure_agc` must return 1
   only when its graphics context is ready. The adapter copies descriptors.
   The native presenter checks image layout and pending flips on open.
   On acquisition failure keep presentation with the application.
3. Supply the SHA-256 implementation, optional pack path, built-in presenter
   and synchronous status sink. Use `vt_title_backend_default` on console.
   The default Flow 33 path is `/data/openframe/lsfg4.ngp`. A title running
   on the same thread as the ViceTuner bridge can assign
   `fg.sink.publish = vt_bridge_publish_renderer_status`. This callback
   does not transport status between processes.
4. Update enabled, requested, saved mode and idle before each `vt_fgt_tick`.
   Route each image once through `vt_route_present` with its source timestamp
   and absolute monotonic deadline in microseconds. The producer's
   `wait_resolve` must check the exact index and sequence within the supplied
   timeout. On failure the producer retains responsibility for the image.
   Check `vt_route_suppressed` before an ordinary flip. Track ordinary and
   built-in scanout fences in the application.
5. To capture confirmed pairs, assign a zeroed queue to `colors.capture`
   after acquisition. Its optional `read_pixel` must synchronously return
   the same pixel position from each coherent image while leased. With no
   reader or any failed read the record has `sampled == 0`. The queue stores
   values only. Pop records before overflow evicts the oldest pair.
6. A seed starts history. Only a confirmed pair activates X2. Pair counts
   accumulate across cuts in the same session. Keep ticking during drain.
   On output recreation call `vt_fgt_reset_output` and wait for session zero
   before freeing resources or acquiring another output.

## Local verification

Run `make -C src/lsfg/title host syntax-ps5` for sanitized controller tests
and a platform header check. With the dependencies in the
[native guide](../../fg/lsfg/README.md), run
`make -C src/fg/lsfg check FLOW=33` for the full controller and graph test.
The host supplies synthetic surfaces and simulates GPU completion and display.
Live input, readback, timing and frame order still require console validation.
