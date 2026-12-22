# OpenFrame and Lossless Scaling Frame Generation 4

The local React panel builds packs on the PC. A homebrew title links the adapter
for its existing renderer and supplies finished color frames. The regular
ViceTuner payload and its four Frame Gen modes remain unchanged.

| Existing renderer | Input and output | Files | What ran here |
| --- | --- | --- | --- |
| [AGC](../../src/fg/lsfg/README.md) | 3840 × 2160 SDR, X2, Flow 25, 33 or 50 | Native NGP1 pack and AGC library | Real pack and command recording on Linux. GPU completion and display simulated. PS5 test title cross-compiled. |
| [Vulkan with OpenFrame OGM](../../src/lsfg/vt_lsfg.h) | 1920 × 1080 SDR, X2, Flow 33 | Viewer headers and a private Vulkan archive | Real LSFG graph on Vulkan with lavapipe, synthetic inputs and simulated display. PS5 archive cross-compiled. |

Use Flow 33 for a first run. The percentage controls optical flow resolution.
X2 targets one generated frame per pair, such as 30 fps input on a 60 Hz display.
The homebrew still advances simulation at its original rate. The tests establish
no real-time performance or HDR support on PS5. The last local Lab 42 log
reported 501 attempts, zero offered pairs and `no-offer`. A cooperating renderer
must supply frames.

## Build on the PC

Keep the original DLL, prepared kit, packs, headers and any binaries containing
the shaders under private local storage. The default output tree is ignored by
Git. Use Python 3.12+ on x86-64 Linux or WSL and your own matching Lossless
Scaling installation. For a fresh checkout, prepare these dependencies.

* Use [OpenFramePS5 6fc1fd8](https://github.com/giusepper11/OpenFramePS5/tree/6fc1fd8bf6f927767a9e5b1ef9c58204f34231ef)
  in `lsfg-private/OpenFramePS5` or set `OPENFRAME` to the absolute checkout path.
* Set `OF_NGP_KIT` to the prepared [FGNG v2 kit](https://github.com/Swordpdf/ps5-fgng/releases/tag/v1.0.0)
  or place it in `lsfg-private/fgng-lsfg4-kit`. Repacking uses its verified
  writer, three manifests and 32 compiled NGS files. The Viewer also requires
  the 32 matching SPIR-V modules, `glslangValidator` and `spirv-val`.
* For a clean compilation use the original archive at `lsfg-private/kit.tar.xz`
  or pass `--archive`. Pass `--dll /path/to/Lossless.dll` for version 3.3.0.0.
  This workspace automatically detects a single matching DLL attachment and
  has a verified private Linux preparation helper at `lsfg-private/prep.py`.
  Without that helper use WSL with Windows PowerShell interop or a prepared kit.

From the repository root, start the panel with Node.js and npm.

```sh
npm --prefix tools/openframe/ui ci
npm --prefix tools/openframe/ui run build
python3 tools/openframe/build.py serve
```

Open [the panel](http://127.0.0.1:6170). Choose **Nativo · 4K** for a pack
or **Viewer · 1080p** for the Flow 33 pack plus OpenFrame headers. The server
only listens on loopback. The API accepts the profile and Viewer choice.
Files stay on the host. Stop with Ctrl+C.

The command line uses the same builder. Run the commands you need.

```sh
python3 tools/openframe/build.py status
python3 tools/openframe/build.py build --flow 33
python3 tools/openframe/build.py build --all --viewer
python3 tools/openframe/build.py build --all --viewer --recompile --dll /path/to/Lossless.dll
```

The final command rebuilds the shader inventory in temporary storage. Each
native output is replaced only after the entire pack matches its reference
SHA-256. The Viewer uses OpenFrame's inventory check and validates the
combined graph header. A Viewer failure leaves successfully built native
packs available.

| Output under `lsfg-private/build/` | Use |
| --- | --- |
| `native-25/lsfg4.ngp`, `native-33/lsfg4.ngp`, `native-50/lsfg4.ngp` | Select the matching profile when opening the AGC stream |
| `viewer/` | OpenFrame tables, SPIR-V and shaders for the Vulkan build |
| `ps5/libvt_lsfg_owner.a` | PS5 Vulkan archive after `make -C src/lsfg ps5`. Contains private shaders |

## Connect the renderer

For AGC, follow the [native integration guide](../../src/fg/lsfg/README.md).
The [standalone PS5 test](../../src/tests/test_lsfg_agc_ps5.c) uses its own
AGC queue and VideoOut. Its default input is Flow 33 at
`/data/openframe/lsfg4.ngp`. It runs as a homebrew title and reports
confirmed flips and the position of a moving test square.

For Vulkan, link one instance of the OpenFrame executor. Use the same device
and serialized queue as the renderer. See [the full example](../../src/tests/test_lsfg_vulkan.c).

1. Call `vt_lsfg_open(&owner, 1)` once. Provide a RADV context, function
   resolver, recording and submission callbacks, deadlines and display
   confirmations. Failure to initialize the optional graph keeps real frames
   available.
2. After the producer fence, call `vt_lsfg_push(&frame, cut)` before the normal
   flip. Supply a resolved 1080p BGRA8 sRGB image in
   `VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL`, a separate transfer-destination
   storage buffer and a unique lease. Use consecutive sequences within a
   nonzero session. On a cut, mark the first frame of the new scene.
3. The owner supplies a separate tiled output of at least `LAB_WORDS * 4`
   bytes. Wait for the GPU fence before presentation. Return increasing
   confirmation tags for displayed frames. The adapter presents the real
   frame itself, including when it skips a midpoint.
4. `VT_LSFG_X2` means both the midpoint and the real endpoint were confirmed.
   `VT_LSFG_INVALID` leaves the lease with the caller. If blocked, stop
   pushing and retry `vt_lsfg_close()` after draining the queue and replacing
   the last scanout. Reuse frames only after the retirement callback.

The native graph executes 300 real passes per state at Flow 25/33 or 332
at Flow 50, then an added pass for each midpoint. The existing single-pass
ViceTuner shader has a different interface. At Flow 33 the fixed data,
workspace, midpoint, command buffer and marker use 58,392,576 bytes
including allocation rounding for the standard 4K midpoint. The graph
aligns internal linear images to 16 KiB. The adapters borrow both real
frames from the renderer and retain them across presentation.

## Checks

```sh
python3 -B -m unittest discover -s tools/openframe -v
npm --prefix tools/openframe/ui test
export VULKAN_INCLUDE=/absolute/path/to/include
make -C src/lsfg check check-vulkan check-private
export PS5_PAYLOAD_SDK=/absolute/path/to/ps5-payload-sdk
make -C src/lsfg ps5
for flow in 25 33 50; do make -C src/fg/lsfg check FLOW="$flow" || exit 1; done
make -C src/fg/lsfg ps5
```

Browser tests need Playwright Chromium. Vulkan tests need Vulkan headers, the
loader and a compute driver. `check` exercises state changes and failure
handling. `check-vulkan` verifies copies and synchronization with a sentinel.
`check-private` runs the generated graph and compares every tiled output pixel
with a linear readback. It checks that the square's center moves between
endpoints for two pairs and that replay after a cut is byte-identical.
