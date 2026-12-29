# Roadmap

Directions Capabilities could grow in. Each row is marked:

- **Planned**: the author has decided to do it.
- **Idea**: worth doing when a real project needs it; no date and no promise.
- **Known issue**: something wrong or unfinished today, listed so nobody is surprised by it.

## Plan (2026-12-29)

Decided by the author on 2026-12-29, in this order:

| Phase | Version | Content | Status |
|---|---|---|---|
| 0 | - | The self-block rule in [contract.md](contract.md); this plan | Done in 0.6.1 |
| 1 | 0.6.1 | One blocker matcher, own claims never block their owner (**breaking**, no opt-out); a read-only Blueprint API (`HasActiveTag`, `IsBlocked`, `IsCapabilityActive`, `OnActiveTagChangedBP`); the public test fixture `FCapabilityTestWorld`; the runtime Blueprint drift warning | Done in 0.6.1 |
| 2 | 0.6.2 | A requirements layer: `ActivationRequiredTags` / `ActivationBlockedTags` (and an optional `FGameplayTagQuery`) checked against active tags before `ShouldActivate`, `bDeactivateWhenRequirementsLost`, a debug Requirements column; docs on push (blockers) against pull (requirements) | Done in 0.6.2 |
| 3 | 0.6.3 | A ready-made debug view: `showdebug capabilities` in the runtime module, a Gameplay Debugger category module; a Win64 record | Done in 0.6.3, except the Win64 record (open: needs the author's Windows machine) |
| 4 | 0.6.5 | A code-only sample plugin with a small arena built from engine shapes (dash, sprint, stun pad, emote, `showdebug`), built by `check_plugin.py` and run headless | Done in 0.6.5: [Samples/CapabilitiesDemo](../Samples/CapabilitiesDemo/README.md) |

After the plan, on the author's go-ahead of 2026-12-29 ("sleep instead of polling"): 0.6.6, wake sources and same-frame
requests (Core rows below).

Deferred on purpose: a world tag index, the per-frame cost items below, an editor-time Blueprint
drift validator (the runtime warning and `FindDroppedNative` exist; a validator comes later), prediction, and all
networking work (the author decided on 2026-12-29 not to invest in it now; its rows below stay as they are).

Nothing else is planned for a date. The plugin grows from what the game it was built for needs, so most rows below wait
for a trigger: a project that hits the problem. If one of them is your problem, open an issue with the case; that is
what moves a row up.

## Core

| Direction | Status | Trigger or note |
|---|---|---|
| Fewer per-frame costs: an input routing snapshot sized above 32 capabilities, one component sweep instead of two, no net-log formatting in Shipping | Known issue | 0.6.4 made both sweeps cheaper (claims pruned by instigator, no object-array lookups) but kept two; `PHASES` lines of `Capabilities.Perf` show each section |
| The 0.6.2 benchmark regression: `Capabilities.Perf` rows 5 to 40 % slower than 0.6.1 without any requirement declared | Done in 0.6.4 | the object layout, not the logic; every row is now at or below 0.6.1 ([0.6.4 proof](proofs/2026-12-29-linux-0.6.4/README.md)) |
| Request latency independent of tick order | Done in 0.6.6 | a request is served in the soonest frame whose slot is still ahead of it (`GetSoonestSerialFor`); input edges keep their next-frame stamp |
| Sleeping without polling: wake on input edges, on tag edges, on `Wake()`, and runtime sleep switches | Done in 0.6.6 | `GetWakeInputTags`, `GetWakeTags`, `bSleepsUntilWoken`, `SetActivatesOnRequestOnly`, `SetSleepsUntilWoken` ([contract.md](contract.md#lifecycle)) |
| `InactivePollInterval` staggered and exact (doze mark in the awake mask) | Done in 0.6.7 | phase 0 of the poll LOD research; [contract.md](contract.md#lifecycle) |
| Poll LOD phase 1: `PollIntervalFrames` per capability, a host-set significance bucket per component (`SetSignificanceBucket`, a settings table of poll strides), `ECapabilityThrottle` (`Never` / `PollOnly`), local-player and networked components excluded, requirement tags waking dozers | Deferred (author, 2026-12-29) | prototype, 100 actors x 100 game-like capabilities (about 0.83 µs a call), medians of 4: everything every frame 8.54 ms avg / 9.37 p95; poll stride 2 / 4 / 8 with stagger 6.28 / 5.19 / 4.65 ms (-26 / -39 / -46 %); stride 4 without stagger 5.22 avg but 8.70 p95; buckets 20 % near, 30 % poll 2, 50 % poll 8: 6.01 ms (-30 %). Savings = avoided calls × about 0.85 µs (within 3 %). In the host game only about 0.01 to 0.03 ms at 40 AI. Trigger: a host whose polled game code dominates the frame |
| Poll LOD phase 2: opt-in `TickActive` stride (`PollAndTick`, summed delta, a tick in the activation frame) | Deferred (author, 2026-12-29) | prototype: tick stride 4 alone 5.50 ms (-36 %), poll 4 + tick 4 2.39 ms (-72 %), buckets with ticks 4.55 ms (-47 %); half sleeping plus buckets 2.22 ms. Open: what happens to the delta left at deactivation. In the host game about 0.05 ms at 40 AI, 0.12 ms at 100 AI. A time-sliced ms budget and a Significance Manager adapter come after it, if ever |
| `FGameplayTagQuery` blockers (block "A and not B") | Done in 0.6.2, as a requirement | absorbed by the requirements layer: a capability's `ActivationQuery` matches the published tags; blockers stay plain tags |
| A world-wide index of published tags ("which actors are stunned?") | Idea | when gameplay must query state across arbitrary actors |
| A requirements layer: a capability declares the tags it needs or excludes, and the core checks it | Done in 0.6.2 | [contract.md](contract.md#requirements) |
| A spawn-independent ordering key for capabilities of equal group and order | Idea | when registration order becomes an observable gameplay problem |
| Capability sets swapped by level volumes or data assets | Idea | when level design needs regions that swap reusable sets |
| An editor validator for Blueprints whose saved `InstancedCapabilities` miss a capability their C++ parent now creates | Idea | 0.6.1 warns at `BeginPlay` and has `CapabilityComposition::FindDroppedNative`; a save-time validator is deferred |

## Tooling

| Direction | Status | Trigger or note |
|---|---|---|
| A ready-made debug view (an on-screen table or a Gameplay Debugger category) over `CapabilityDebug::Collect()` | Done in 0.6.3 | `showdebug capabilities` and the `CapabilitiesDebugger` category, text only; [contract.md](contract.md#debugging) |
| A sample project or demo map | Done in 0.6.5 | [Samples/CapabilitiesDemo](../Samples/CapabilitiesDemo/README.md), code only; the editor (PIE) path is described but was not run |
| Win64 and Mac in the release record | Open (Win64 is the rest of phase 3) | Win64 was used for earlier multi-process runs, not built for 0.6.0 to 0.6.4; it needs the author's Windows machine. Mac has never been built |
| CI that builds against an engine (self-hosted runner) | Idea | CI runs only the engine-free checks today; the sample, like the plugin, is built by `check_plugin.py` on a machine with an engine |

## Networking (experimental)

Deferred by the author on 2026-12-29: no networking work is planned now; the rows below wait.

| Direction | Status | Trigger or note |
|---|---|---|
| A multi-process run of the 2026-12 network fixes | Known issue | the fixes pass the plugin's tests; none has run across processes yet |
| `ValidateCrumb` for blocks and unblocks | Known issue | they carry no capability; the server checks key length, count and rate instead |
| An actor that starts replicating after `BeginPlay` goes networked | Known issue | `bNetworked` is decided once |
| Validate a client's payload type before deserializing it | Known issue | the server deserializes the named struct first |
| The movement trail without the engine-private property-condition manager | Known issue | it may change between engine versions |
| Iris replication | Idea | untested |
| Client prediction, rollback, server-side simulation of capabilities | Idea | not designed; the model today trusts the control side and replays elsewhere |
| Saving and loading capability state | Idea | when a project needs it |

## Decided against, for now

These were considered and left out on purpose; the reasons are in [contract.md](contract.md) and the README:

- Blueprint lifecycle hooks (`BlueprintNativeEvent` on every predicate and tick): reflection cost on the hot path and
  a weaker side-effect contract. Blueprint tunes native instances, binds input and reads state (0.6.1).
- Capabilities that reference each other directly: tags keep each one removable and make conflicts visible.
- A schedule per component: it cannot order movement on one actor before gameplay on another.
- Latched requests: a request blocked in its frame expires instead of firing later.
- Attributes, effects and costs: that is what the Gameplay Ability System is for.
