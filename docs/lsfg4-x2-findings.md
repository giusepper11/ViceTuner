# LSFG 4.0 X2 — Field findings log (GTA VI Enhanced, PPSA01547 v01.003.001)

Running record of what the W1–W3 hardware campaigns actually established.
Companion to `docs/lsfg4-x2.md` (architecture) and `src/lsfg/title/`
(implementation). Status vocabulary: **proven** = reproduced on hardware
with archived evidence; **disproven** = hardware said no, design changed;
**candidate** = plausible, identity not yet established.

## 1. Surface discovery (M1) — proven

- The built-in FG runtime's context publishes everything the adapter
  needs while the game runs: `vo_handle`, both swap-buffer virtual
  addresses, `reg_state` and a stable per-session id.
- Positive discovery achieved in a live session: session id byte-stable
  across 18 samples / 90 s, `fg_lsfg_available=1` from the first sample,
  fallback reason empty. Log signature: `swap 3840x2160 from fg_rt
  reg_state=0x1f`.
- First sample takes ~22 s after title start (shader upload, hook
  installation, pool reserve all precede it). Detach zeroes session and
  availability in the first post-close sample.
- Teardown rediscovery (a few discovery notes milliseconds apart right
  before game exit) is benign, not a fault.

## 2. Buffer observation + ownership (W2) — proven as a classifier

- The bounded 64-event ring retains a full session's evidence when
  throttling high-frequency classes: 214 events across a ~90 s session
  including registration from both registration waves (session start and
  a `fg_mode` toggle that forces re-registration with a NEW handle).
- REUSE must be classified conservatively: a mode toggle produces a
  new-handle re-registration, not same-handle reuse. Same-handle REUSE
  was never observed naturally (candidate triggers — DRS change, scene
  transition, suspend-resume — still untested).
- The observation tap must wrap the bridge's existing single `read_mem`
  per tick, not add its own reads.
- Unthrottled per-tick event classes flood the ring and silently evict
  the rare classes (registration/reuse) it exists to catch — fixed with
  throttle + burst-escape, field-verified.

## 3. Context provenance (W1/W1b) — candidates captured, identity open

- The assumed DCB-thread capture point was **disproven** on hardware
  (the value at the tested fs offset decoded to ASCII on that thread) —
  a disproof that redirected the design to three tagged provenance slots.
- Captured in one session: `pace-submit` (value reproducible across
  restarts — deterministic), `pace-tls` (fires exactly at the
  re-registration moment), `dcb-tls` (implausible as a pointer).
- **Identity is still open**: correlating a captured candidate with an
  initialized AGC context, its owning thread and a successful submission
  remains the gate before any takeover logic. A plausible address is a
  candidate, never provenance.

## 4. Drill hardware pass (W3) — pack + gate proven, alloc deferred

- **Pack delivery path proven end to end**: the streamed SHA-256 verify
  (429,580 B, flow-33 pack) completes in ~10 ms on the payload worker —
  after discovering the console held a *stale pack variant* (434,172 B)
  that failed the length check silently. Silent failure mode #1: the
  drill's log lines sat in the payload's buffered log; session-boundary
  flushes, not per-line. Cross-check `w3-drill.txt` (flushed per record)
  whenever the log looks quiet.
- **Trigger field correction**: the trigger keyed on `flip_count`
  (+0x00) which reads **zero** during normal play — the game's own
  submits bypass the SubmitFlip GOT hook once the runtime presents via
  direct calls. The live counter is `fg_flip_cnt` (+0xb8). Verified with
  an in-payload periodic probe; probe removed afterwards. Silent failure
  mode #2: a trigger gated on a dead counter never fires and says
  nothing.
- **Gate refusal is correct behavior**: with built-in FG active, its
  64 MiB carve-out exactly consumes the policy budget
  (`used=67108864 cap=67108864 request=58392576`), so the drill's
  58 MB request is refused by design. Ruled: allocation is mutually
  exclusive with the built-in carve-out — a W4 exclusive-allocation pass
  (fresh session, built-in suppressed, independent readiness trigger).
- **Deferred-alloc semantics**: gate refusal marks `alloc=deferred`,
  skips allocation stages, and continues producing the unconditional
  evidence (Oberon passive baseline, present-latency distribution). A
  refusal is evidence, not failure.
- Transient failures during scene streaming are real: one failed ctx
  read mid-load latched FAILED. Now tolerated up to an 8-read burst
  before failing — supporting evidence that game-memory reads flake
  during IO churn.

## 5. Stability incidents (2026-12-22) — diagnosed, mechanism unproven

Three console-wide incidents during W3 passes:

| # | Context | Signature |
|---|---------|-----------|
| 1 | payload kill/relaunch | LAN drop, console unreachable ~minutes |
| 2 | payload D-state during save-sync storm | process SIGKILL-immune; web listener hung as shared-path casualty |
| 3 | seconds after drill trigger → BASELINE reads began | total hard hang: HDMI loss, klog silent, no AppCrash/panic/thermal lines |

Consistent picture (working model, first steps evidenced, exact blocking
mechanism unproven): the drill worker's frequent independent
process-memory operations + the main bridge's own reads collide with
storage/VM churn (save sync, PlayGo), the observation layer responds to
discovery churn with a synchronous dump burst (94 lines observed),
logging/storage activity spikes, and the payload main loop stops
progressing. SIGKILL-immunity indicates the wedge sits inside a kernel
call — the process only became killable again after the game closed;
incident #3 required a console reboot.

Correlations worth weighing: every incident followed either a payload
kill/relaunch or heavy console-storage activity; both diagnosable freezes
occurred inside the BASELINE stage's independent read loop; the klog
showed *no* kernel-level precursor (no fault, no thermal, no panic).

Operational rules adopted from the incidents:

- The Manager's kill returns `ok:true` even when the signal is not
  delivered — always verify pid disappearance by re-listing processes.
  SIGKILL-immunity = kernel-blocked: close the game or reboot; do not
  fire more kills.
- A wedged payload takes the web listener with it (shared read path) —
  when the web API freezes, suspect the payload main loop, not the
  network.
- Freeze protocol: stop issuing management/HTTP requests, preserve
  heartbeat/klog/last-status/logs, and only then decide. Relaunching
  overwrites `/data/vicetuner/vicetuner.log` (opened `"w"`), and reboots
  clear volatile state — archive first.
- Planned safeguards for the next generation: heartbeat file for
  external liveness checks, drill behind a config kill-switch, and a
  passive rewrite in which the drill consumes bridge snapshots the main
  loop already fetched (zero independent process-memory reads).

## 6. What is and isn't claimed

Proven on hardware: discovery, session stability, observation layer
retention/classification, pack delivery + integrity gate, memory-policy
gate semantics, the flip-counter ground truth, per-stage drilling
machinery, deferred-alloc evidence flow.

Candidates (not provenance): the three captured context slots.

Not yet attempted on hardware: LSFG memory residency (W4 exclusive
pass), synthetic pair generation, presenter takeover, live LSFG in
GTA VI. The built-in FG path remains the only rendering engine; all
`fg_engine` activations to date correctly produced negative evidence
(`fg_lsfg_available=1`, `fg_engine_active=0`, built-in unaffected).

Infra notes: FG registration requires the config armed *before* title
launch (hooks install at attach); a relaunch immediately after close
fails with a title-service busy code — wait for the previous instance
to fully exit.
