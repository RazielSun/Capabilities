# Changelog

Newest first. Versions below 1.0 may change the C++ API in a minor version; such changes are marked **Breaking**.

## 0.6.7 — 2026-12-29

`InactivePollInterval` fixed: a staggered, exact doze instead of a per-frame countdown. A capability without an
interval behaves as in 0.6.6. Hosts rebuild (the schedule block has a phase array; no field of `UBaseCapability`
moved).

### Core
- **Behaviour change: `InactivePollInterval` counts whole frames.** The property keeps its name and its unit (seconds):
  after a slot that leaves the capability inactive it dozes for round(interval / the frame's dilated delta) capability
  frames, clamped to 2..255 (1 or less polls every frame), and polls on the frames where
  `(frame serial + component phase) % N == 0`. Under fixed deltas the poll frames are exact and deterministic; a long
  frame no longer brings the next poll forward, and an interval above 255 frames polls every 255. 0.6.6 counted seconds
  down: actors spawned in one frame all polled in the same frame (full-cost spikes), float residue made an interval of
  4 frames poll every 5th, and the slot ran on every skipped frame.
- The schedule's per-slot awake byte carries the doze stride (0 asleep, 1 every frame, N dozing); a dozing slot is
  skipped without touching the capability object. Each component gets a schedule phase when it registers
  (consecutive, wrapping at 256), stored beside the slot, so compaction keeps every poll frame.
  The poll-frame test is out of line: the scan over sleeping slots costs what it did in 0.6.6 (inlined, it was about
  45 % slower in the PostPhysics and LateUpdate loops of `Perf.Scale 5000x20 request-only`, 18 % on the row).
- Requests, `Wake()`, wake tags, input edges, activation (replayed too) and control changes end the doze at once: the
  capability decides in its soonest slot, as without an interval. A capability held by a blocker of someone else does
  not doze, so a released block is seen in the frame polling sees it (whatever releases it: unblock, pruning, net
  blocks). Active capabilities never doze.
- `IsDozing()`, `UCapabilitySystem::CountDozing()`, `SetScheduleSlotMark`; `CountAwake()` counts dozing slots once
  (it summed the byte). The debug dump marks a dozing row `(dozing)`. `GetDeactiveDuration()` stays exact while dozing.

### Tests
- `Capabilities.Core.PollInterval.*` (5 new): exact frames (4 frames at 60 Hz, 0.1 s at 30 Hz, one frame polls every
  frame, idle time exact, nothing asked on skipped frames), stagger (100 actors spawned together: 25 polls in every
  frame; a compacting block keeps the poll frames), every wake against an unthrottled twin, blockers and active
  capabilities against a twin, determinism over two worlds.
- `Core.PollInterval` (renamed `Core.PollInterval.SixFrames`: as a leaf beside the new group it no longer ran) and
  `Core.Requirements.PolledAndRequestOnly` expect exact frames.
- `Capabilities.Perf.Scale` has a row `1000x20 interval-polled 4f`.

### Docs
- contract.md *Sleeping* (`InactivePollInterval`); roadmap: poll LOD research, phases 1 and 2 deferred with their numbers.

## 0.6.6 — 2026-12-29

Sleep instead of polling: wake sources, same-frame requests and runtime sleep switches. A capability that declares none
of them behaves as in 0.6.5, except for the request timing below. Hosts rebuild (the object layout changed).

### Core
- **Behaviour change: same-frame requests.** `RequestActivation()` targets the soonest frame in which the capability's
  slot has not run (`UCapabilitySystem::GetSoonestSerialFor`): a request from a capability earlier in the schedule, or
  from anything that runs between the phases, is served in that frame; after the slot ran, between frames or before the
  first slot it targets the next frame, as before. 0.6.5 aimed every request at the next frame (the roadmap's "request
  latency independent of tick order"). Blocked or unmet requests still expire. Input edges keep their next-frame stamp
  (`GetRequestTargetSerial()`).
- `bSleepsUntilWoken`: an inactive capability polls in every slot it is awake for and falls asleep after an unblocked
  poll that did not activate it (blocked by someone else, it keeps polling). It wakes on its wake sources, its
  requirement tags (`ActivationRequiredTags`, `ActivationBlockedTags`, the tags of `ActivationQuery`), requests and
  `Wake()`, in its soonest slot: the frame a polled capability sees the change in.
- Wake sources, virtual so they cost no memory per capability: `GetWakeTags` (edges of published tags of the component;
  a published child counts) and `GetWakeInputTags` (Started edges recorded through `UCapabilityInputComponent`, for the
  frame the edge is stamped for, also while the capability is active). For a request-only capability a wake is one
  decision frame, not a request (`WasActivationRequestedThisFrame` stays false); requirement tags wake only
  `bSleepsUntilWoken` capabilities (no change for request-only ones). `OnWakeSourcesChanged()` after a runtime change.
- `Wake()` is public: decide in the soonest slot (also a request-only capability, once).
- `SetActivatesOnRequestOnly(bool)` and `SetSleepsUntilWoken(bool)`: supported runtime switches, read in every slot;
  switched off, the capability is woken and polls from its soonest slot.
- The component keeps a wake index (rebuilt on composition changes); a component without wake sources pays one flag
  test per tag or input edge, and the schedule pays nothing.

### Tests
- `Capabilities.Core.Wake.*` (9): input edges between and inside frames equal polling, an edge while active, tag edges
  before and after the slot, same-frame requests (before the slot, after it, between phases, blocked, unmet), held
  input across a block (request-only does not resume, `bSleepsUntilWoken` does, as polled), the runtime switches and
  `Wake`, what wakes a sleeper, removal and runtime adds, and a 1200-frame soak comparing polled and sleeping twins under
  scripted tags, blocks, presses and releases.
- `Core.RequestPulse.PendingRequestKeepsItsFrame` now requests from after the ability's slot (from before it the request
  is served in the same frame).

### Docs
- contract.md *Lifecycle* (requests, sleeping, wake sources, runtime switches) and *Input*; getting started section 3;
  roadmap (request latency done).

## 0.6.5 — 2026-12-29

A sample (phase 4 of the plan). Nothing changes in the plugin's modules; hosts need not rebuild.

### Sample
- `Samples/CapabilitiesDemo`, a code-only plugin of its own (depends on Capabilities and Enhanced Input; no `.umap` or
  `.uasset`): on `/Engine/Maps/Entry?game=/Script/CapabilitiesDemo.CapDemoGameMode` (or any empty level with that
  game mode) it builds an arena from `/Engine/BasicShapes` and spawns a pawn of seven capabilities: Ground (publishes
  `CapDemo.State.Grounded`), Move, Sprint (held input), Jump (one-shot), Dash (blocks `CapDemo.Capability.Movement`,
  not itself; a stun ends it), Stun (requested by a pad; a blocker claim) and Emote (sleeps between requests; requires
  Grounded, refuses Stunned). `showdebug capabilities` is on from the start; a HUD lists the controls.
- `capdemo.Tour [quit] [shots]` plays the demo by itself through the input snapshot and `RequestCapability` and logs a
  PASS or FAIL line per check (17), headless or on screen.
- `Capabilities.Demo.*` (8 specs) drive the arena and the pawn in a test world: arena, composition, sprint, the dash's
  own block, the stun's block, the stun ending a dash, the emote sleeping and waking, the emote's requirements.

### Tools
- `check_plugin.py` copies every plugin under `Samples/` next to the plugin and builds and tests them with it
  (`--no-samples` leaves them out). The probe is now built by it too.

### Docs
- README *Sample*, getting started section 7 (networking is now 8), the sample's own README; roadmap phase 4 done.

## 0.6.4 — 2026-12-29

Performance. The 0.6.2 regression is found and fixed, and the schedule is faster than 0.6.1 on every benchmark row.
No API or behaviour changes; hosts rebuild (the object layout of `UBaseCapability` and `UCapabilityComponent` changed).

### Cause of the 0.6.2 regression
- The requirements properties (about 144 bytes) were appended to `UBaseCapability`: a subclass's first fields, which
  `ShouldActivate` reads, left the cache line they shared with the blocker cache, and each capability grew from 440 to
  584 bytes. 0.6.1 with nothing but a 144-byte pad in the same place reproduces 0.6.3 on every row; the requirements
  logic costs nothing measurable ([proof](docs/proofs/2026-12-29-linux-0.6.4/README.md)).

### Core
- Stale claims are pruned by distinct instigator: `FCapabilityTagClaims` keeps its claimants with claim counts and
  walks its maps only when one of them is gone (it walked every claim of every component each frame).
- The fields the schedule reads for an awake capability fill its first three cache lines (declaration order only);
  the component's `bEndingPlay`, `bNetworked` and the claims' generation counters sit together; `IsNetworked()` is
  inline; an own capability's blocker verdict compares the cached generation without looking into the claim map.
- The slot loop and the two component sweeps test the mirrored garbage flag instead of `IsValid` (no object-array
  lookup per capability); the movement prerequisite search compares the component count first.
- `FCapabilityScheduleStats::LastSectionMs` / `AvgSectionMs` split each frame by `ECapabilityScheduleSection`
  (mutations, claim prune, net, the slots of each phase, prerequisites); `GetScheduleSectionName`.

### Tests
- `Capabilities.Perf.Stress` (six worst cases: requirements everywhere, publish churn, blockers from several instigators
  with churn, claims made by active capabilities, request bursts, 5000x20 with all of it); Scale, Blocks, Bench and
  Stress log a `PHASES` line. `Core.Tags.Cleanup.PruneChecksEveryClaimant`.

## 0.6.3 — 2026-12-29

Tooling (phase 3 of the plan): ready-made on-screen views over the debug snapshot. Nothing changes in the schedule; the
views cost nothing while hidden.

### Debugging
- `showdebug capabilities`: the runtime module hooks `AHUD::OnShowDebugInfo` (Engine only) outside Shipping and
  dedicated servers. It draws the HUD's debug target (view target, PageUp/PageDown or reticle pick; a pawn falls back
  to its controller and back) one line per capability: state, class, group/order, duration, category, tags, Blockers
  and Requirements, and the actor's published tags. The HUD calls the hook only while `showdebug` is on.
- New optional module `CapabilitiesDebugger`: the `Capabilities` Gameplay Debugger category (off by default; the
  selected actor, else the player's pawn). Built with `SetupGameplayDebuggerSupport`; compiles to nothing where the
  target has no Gameplay Debugger (by default Shipping and Test).
- `CapabilityDebug::MakeTextLines(Snapshot)` (pure; both views draw it), `CollectActor(Actor)`, `FindDebugTarget(Actor)`,
  `PassesFilter(Row, Filter)`, `GetLineColorName(Kind)`, `IsShowDebugRegistered()`; `ECapabilityDebugLineKind`,
  `FCapabilityDebugTextLine`. `capabilities.Filter` narrows the views too.

### Docs and tests
- README *Debugging*, contract.md *Debugging* (the line format), getting started section 1, roadmap (phase 3 done but
  the Win64 record).
- `Capabilities.Core.DebugView.*` (5) and `Capabilities.Debugger.*` (2: the category registers, its lines).

## 0.6.2 — 2026-12-29

A requirements layer (pull), next to the blockers (push). Nothing changes for a capability that declares no requirements.

### Core
- `UBaseCapability::ActivationRequiredTags`, `ActivationBlockedTags` and an optional `ActivationQuery`
  (`FGameplayTagQuery`): checked against the component's published tags after the blockers and before
  `ShouldActivate`, which is not called while they fail. A parent tag is met by a published child. Evaluated where
  `ShouldActivate` would run: in a request's frame for `bActivatesOnRequestOnly` (a failed request expires, a later
  publication does not wake it), on poll frames for `InactivePollInterval`.
- `bDeactivateWhenRequirementsLost` (default off): the deciding side ends an active capability in the first frame its
  requirements fail, before `ShouldDeactivate`; `FCapabilityDeactivationParams::bRequirementsLost` records it.
- `MeetsActivationRequirements()`, `HasActivationRequirements()` and getters, public; `CouldActivate()` now includes
  the requirements. `OnActivationRequirementsChanged()` for code that changes them after `Initialize`.
- `FCapabilityTagClaims::ActiveGeneration()` changes on every publish edge; the verdict is cached per generation.
  `HasAllActiveTags`, `HasAnyActiveTag`, `MakeActiveTagContainer` (published tags with parents, for a query). The
  claims keep their 0.6.1 size: the new counter fits the padding, and no cached container is stored.
- This absorbs the roadmap's "`FGameplayTagQuery` blockers" idea: a query is a requirement, not a blocker.
- **Known issue (fixed in 0.6.4):** `Capabilities.Perf` is slower than 0.6.1 on most rows (Blocks 10 about +38 %, Scale
  idle-polled +23 %, Bench +5 %), with no requirements declared; the cause was the object layout, see 0.6.4
  ([proof](docs/proofs/2026-12-29-linux-0.6.2/README.md)).

### Debugging
- `FCapabilityDebugRow::Requirements` (`-`, `met`, or `missing:` / `present:` / `query:fails`) and `bRequirementsMet`;
  `capabilities.Dump` prints `requirements=`.

### Docs and tests
- contract.md: *Requirements*, with when to push (blockers) and when to pull (requirements); getting started section 2
  shows an emote that refuses a stun.
- `Capabilities.Core.Requirements.*` (9 specs).

## 0.6.1 — 2026-12-29

**Breaking:** a capability's own blocker claims no longer block it. Code that relied on a capability blocking itself
(through a tag it blocks for others, or its parent) changes behaviour; see below.

### Core
- **Own claims never block their owner** (breaking, no opt-out). A dash tagged `Movement.Dash` that blocks `Movement`
  used to veto itself: `IsBlockedNow()` was true while it ran, `bDeactivateWhenBlocked` ended it in its first frame and
  `RouteInput` withheld its input. Now only someone else's claims count, for activation, `CouldActivate()`,
  `IsBlockedNow()`, `bDeactivateWhenBlocked`, `RouteInput` and the debug rows. `UCapabilityComponent::IsBlocked(Tag)`
  still counts every claim (it asks about a tag, not a capability).
- One blocker matcher, `FCapabilityTagClaims::FindMatchingBlocks(ExpandedTags, IgnoreInstigator, OutMatches)`, used by
  the cached verdict, the cross-component `CanActivate` and the debug snapshot (each had its own copy). The debug
  Blockers column lists only claims that veto the row.
- `UBaseCapability::IsBlockedByOthers()`, public: the verdict hosts used to rebuild from `GetBlockedTagClaims()`.
- `FCapabilityTagClaims::Generation()` changes on every blocker claim added or released, not only when a tag starts or
  stops being blocked: the cached verdict depends on who claims a tag.
- Blueprint drift warning: `UCapabilityComponent::BeginPlay` warns (outside Shipping) for each capability the nearest
  native class composes that a Blueprint actor lacks; `CapabilityComposition::FindDroppedNative(Actor)` for editor
  checks; `OmittedNativeCapabilities` lists deliberate removals.

### Blueprint (read-only)
- `UCapabilityComponent::HasActiveTag`, `IsBlocked` and the new `IsCapabilityActive(Class)` are `BlueprintPure`;
  `OnActiveTagChangedBP` (`BlueprintAssignable`) carries the active-tag edges, broadcast only while bound. No lifecycle
  hooks.

### Tests
- `Capabilities/CapabilityTestWorld.h`: the tests' world fixture is public (`FCapabilityTestWorld`, header-only, in the
  runtime module) for hosts' own tests; getting started section 6 shows one.
- `Capabilities.Core.SelfBlock.*`, `BlueprintApi.*`, `BlueprintDrift.WarnsUnlessOmitted`, `TestWorld.PublicFixture`.
  `CapabilitiesTests` depends on `UnrealEd` (the drift spec creates a Blueprint).

## 0.6.0 — 2026-12-29

First public release from its own repository. Breaking: `FindCapability<T>()` also returns subclasses (below);
`FCapabilityPlayback::Enqueue(const FCapabilityCrumbBatch&)` and `UCapabilitySystem::FrameStartCycles` are gone.

### Open-source preparation
- MIT licence (`LICENSE`, file headers). README with install and quick start; the behaviour contract moved into the
  plugin (`docs/contract.md`), networking into `docs/networking.md` and marked experimental with its known issues.
- `Tools/cap_test.sh` / `cap_test_win64.ps1`: portable headless test runners. `net_win64.ps1` and `probe_win64.ps1`
  take `CAP_HOSTS_ROOT` / `CAP_OUT_ROOT` and find engines through the registry or `UE_ROOT` instead of fixed paths.
  The author's multi-host scripts (sync, package, scenario matrix, shared runner) are no longer shipped.
- `Tools/check_plugin.py` builds the plugin alone in a throwaway project (editor, Development, Shipping) and runs its
  tests; `Tools/check_headers.py` holds the engine-free checks CI runs. CONTRIBUTING, issue forms, a getting-started
  guide, a roadmap, a schedule diagram and `Resources/Icon128.png`; `Config/FilterPlugin.ini` ships README, LICENSE,
  CHANGELOG, docs and the probe sample in a packaged plugin.
- `CapabilitiesTests` is an `Editor` module (was `UncookedOnly`); it never compiles into game targets either way.
- Descriptor: `DocsURL`, `SupportURL`; the probe sample follows the plugin version.

### Cleanup
- Removed the unused `UCapabilitySystem::FrameStartCycles`, the input state's `ConsumedBy`, and the copying
  `FCapabilityPlayback::Enqueue(const FCapabilityCrumbBatch&)` overload (take the crumbs instead). The debug snapshot
  copies the schedule once.

### Network fixes (experimental half)
- A control client that drops its held crumbs (no channel beyond `MaxHeldCrumbs`) hands their seqs out again; the server
  used to refuse every later crumb of the epoch as a jump above `MaxSeqJump`.
- Payloads of queued crumbs (outgoing, held before BeginPlay, waiting for playback) are reported to the garbage
  collector, so object references in them no longer dangle.
- A `SetControlPlayer` override no longer outlives a pawn's possession; pawns always follow possession.
- A late server rejection of a block or unblock undoes it only if no newer block or unblock of the same tag and key
  followed.
- Activations of unknown capability ids are no longer remembered as rejected (the set grew without bound).
- Movement samples with a NaN rotation are refused; a sample the server corrects takes the server's velocity too.

### Input
- `UCapabilityInputComponent::BindInput` / `BindInputState` bind `FCapabilityInputBinding` and
  `FCapabilityInputStateBinding` rows to Enhanced Input (they used to be structs only, every host wrote the binder);
  `SetInputFilter` is the host's gate; `HandleInputStarted/Triggered/Stopped` take synthetic edges.

### Core fixes
- A movement component added after the owner's first prerequisite search is found (the search repeats when the
  owner's component count changes); it used to be cached as missing forever.
- A tuned `InstancedCapabilities` entry wins over a `DefaultCapabilities` class of the same exact type; the instance
  used to be dropped with a warning.
- A tag listener that claims a tag again while claims are cleaned up no longer receives that tag's stale falling edge.
- A component that begins play again appends its capabilities after the ones already scheduled (`RegisterOrder` is
  reset).
- `CouldActivate()` is the blocker verdict only; it used to call the game's `ShouldActivate()`.
- Test hooks (`-CapNetLog=`, `-CapTravel=`, `-CapQuitAfter=` ...) need `-CapTestHooks` as well, in every build that
  compiles them in.

### Fixes
- Tick prerequisites are installed when a component registers, not first in LateUpdate.
- Routed input is withheld from blocked capabilities, active ones included.
- A replayed component works; activation requests and the re-entrant tick guard hold.
- Unregistering after the system's Deinitialize no longer indexes the emptied schedule.
- The sole-component check sees every sibling component; deactivation params are reset on shutdown and skip.

### Core

- `UCapabilityComponent::FindCapability<T>()` returns the exact class first, then the first subclass of `T`; it used to
  match the exact class only, so a Blueprint or derived capability was invisible to it while hand-written `Cast` loops
  found it (two lookup semantics). The non-template `FindCapability(TSubclassOf)` keeps exact matching. (2026-12-06)

## 0.5.0 — 2026-11-18

Not released on its own. The server now guards what a client control side sends, the
trust model is explicit, and composition changes no longer cost a pass over the whole schedule.

### Network: trust and hygiene
- **Trust modes** (`ECapabilityNetTrust`, `UCapabilityComponent::NetTrust`, `capabilities.Net.Trusted`). Default is
  **Validated**: the server refuses an activation its own network blocks forbid (a stun the client has not applied
  yet, or never applies) and a crumb event of a capability that is not active there
  (`UBaseCapability::bAllowEventsWhileInactive` opts out). **Trusted** (co-op) takes the control side's decisions as
  they come. Both modes keep the hygiene below.
- Server admission (`FCapabilityServerRelay`, plain data with its own tests):
  - client batches above `capabilities.Net.MaxBatchCrumbs` (64) are dropped whole; senders split larger flushes;
  - seqs must grow within an epoch, by at most `capabilities.Net.MaxSeqJump` (1024);
  - control times are clamped: never back, never more than `capabilities.Net.TimeTolerance` (0.5 s) ahead of the
    server's anchor for that control side (taken in the first 2 s of the epoch, movable by 0.5 s at most); movement
    samples follow the same anchor;
  - `Unblock` counts in the rate limit and is accepted only for a block that exists; it never creates an instigator
    and an unknown one is not "undone" on the control side;
  - deactivations of capabilities that are not active on the server are neither applied nor relayed (except the new
    control side's publication at the start of an epoch);
  - block keys longer than `capabilities.Net.MaxKeyLength` (64) are refused.
- Names read from the wire are created only within `capabilities.Net.MaxWireNames` (4096 per process); names the
  process already has always resolve. A refused name makes its crumb invalid (rejected on the server).
- Instigators of network blocks (and unused server keys) are released with their last block.
- Remote sides never hold a crumb longer than `capabilities.Net.MaxHold` (1 s) past its arrival.
- `ServerSamples` is rate limited (half the send interval) and a client's movement mode is checked (`MOVE_Custom` only
  with `UCapabilityMovementTrail::bAllowCustomMovementMode`).

### Network: robustness
- Two-way composition grace: a receiver keeps its previous crumb table for `CompositionGrace`, so a capability the
  server grants at runtime no longer drops the client's batches until the client adds it; an undecodable batch from
  the control client gets `ClientCompositionMismatch` back (full ids for a while, crumb state published again).
- The crumb table is built once at the end of BeginPlay: default capabilities no longer count as a composition change
  (actors used to send full ids for their first 2 s, short-lived ones always).
- Batches carry a 3-bit wire format version (`CapabilityWire::Version` = 1); another version fails to read with an
  error. The composition-mismatch error repeats every 10 s at most.
- Sending splits large flushes (client: `MaxBatchCrumbs`, server: `capabilities.Net.RelayBatchCrumbs`); a control
  client without a channel holds at most `capabilities.Net.MaxHeldCrumbs` (1024), then drops them and publishes its
  crumb state when the channel returns. While a client decides, the server re-asserts `DORM_Awake` every frame (game
  code may set dormancy later).

### Core
- `bActivatesOnRequestOnly` is enforced by the core: `ShouldActivate` runs only in the frame a request targets.
- Schedule in blocks per (tick group, group order): adds append, removals leave holes compacted per block, so a spawn or
  destroy no longer touches every scheduled capability. `GetScheduledCapabilities()` returns a copy;
  `GetNumScheduled()`.
- Fewer crumb copies (RPC parameters decoded and moved in place, queue and relay take crumbs by move), the snapshot's
  arrays are rebuilt only when the active set or blocks changed, net-id lookups are binary and log arguments are not
  evaluated with the log off.
- PrePhysics prerequisites on local controllers are released when a pawn is unpossessed (counted per controller).
- Activations applied from a snapshot carry the playback time instead of 0.
- `CapabilityDebug::Collect` no longer calls `ShouldActivate` (game code); `bCouldActivate` means "no blocker".

### Tests and tools
- Test tags (`CapTest.*`) moved out of `Config/Tags` into `Source/CapabilitiesTests/Tags` and are registered by the
  specs when they first run: hosts, pickers and packaged builds no longer carry them.
- New specs: `Core.ServerRelay`, `Core.WireHostile`, `Core.WireNames`, `Core.CompositionAtBeginPlay`,
  `Core.RequestOnlyGate`, `Core.HoldLimit`, `Core.MovementMode`, `Net.MaliciousClient`, `Net.StunVsSprint`,
  `Net.RuntimeGrant`, `Net.ServerChunks`, `Net.KeepAwake`; bench `Perf.Churn` (spawn/destroy every frame on a 1000 x 20
  background). Net specs run a test-world component as a server for a remote control side (`TestActAsServerFor`).
- `net_win64.ps1 -Warmup <s>` for slow process starts.

## 0.4.0

Not released on its own: sleeping capabilities, hashed claims, compact wire, initial-only snapshot,
component split, composition hash.
