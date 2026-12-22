# LSFG 4.0 X2 — Community post (announcement draft)

## ViceTuner × LSFG 4.0 X2: from "no renderer offered" to a field-proven title-side adapter

Over the past weeks we've been wiring Lossless Scaling's FG 4.0 X2 into
GTA VI Enhanced on PS5 — not by replacing the game's built-in frame
generation, but by studying it from inside and building the title-side
half of an eventual cooperating renderer. Today that work exists as the
[`lsfg4-x2`](./lsfg4-x2-findings.md) branch, and we're inviting people to
kick its tires before it merges.

### What's in the branch

- **Title-side adapter** (`src/lsfg/title/`): surface discovery from the
  live FG runtime context, a status sink into the tuner's web bridge, a
  bounded observation ring with a fail-closed buffer-ownership machine,
  and the functional seams (final color, present routing, frame capture)
  a cooperating renderer will plug into.
- **Runtime provenance layer**: tagged capture slots for the game's
  compute-context identification, observation tapping that adds zero
  extra game-memory reads, and `fg_engine` as an explicit *request*
  separate from the acknowledged renderer state — so the web UI now
  tells you the truth about sessions, availability and fallbacks.
- **A hardware drill harness** (`drill.[ch]`): streamed pack integrity
  verification, a 64 MiB memory-policy gate with honest
  deferred-alloc semantics, a three-phase ownership discipline (because
  a timeout cannot revoke GPU access), an Oberon passive baseline and
  present-latency sampling.
- **Test suites** for all of it, CI-registered, ASan/UBSan clean.

### What the hardware taught us (highlights)

Full log in [`docs/lsfg4-x2-findings.md`](./lsfg4-x2-findings.md); some
favorites:

- The game's own submits **bypass the SubmitFlip GOT hook** once the
  runtime presents via direct calls — so a trigger watching the hooked
  counter silently never fires. The live counter lives elsewhere, and we
  proved which, on hardware.
- The console can ship a *stale* shader-pack variant that passes casual
  inspection and fails an exact-length check — and your payload's log
  buffer will happily hide the evidence until a session boundary. Verify
  digests; read the flushed report, not the tail.
- A timeout cannot revoke GPU access: after an uncertain submission you
  *retain* resources until completion is established. The ownership
  machine encodes that as three phases.
- And three console-wide stability incidents in one afternoon produced a
  real working model of how payload memory-read patterns, observation
  dumping and console storage storms interact — documented, with the
  operational rules (kill-verification, freeze protocol, heartbeat)
  that came out of it.

### Where it stands

Proven on hardware: discovery, session stability, observation
classification, pack gate, memory gate, the drill machinery itself.
Captured but not yet identified: the compute-context provenance triple
(correlation ≠ identity). Deferred by design: memory residency (W4),
synthetic pairs, presenter takeover — the live takeover hold stays until
provenance identity is established.

### How to help

Grab the branch, run the host suites, read `docs/lsfg4-x2.md` +
`docs/lsfg4-x2-findings.md`, and tell us what's missing — especially
if you've seen the game's FG runtime behave differently. No pack
artifacts are distributed in the repo; the integration is against the
interface, and the packs stay private.
