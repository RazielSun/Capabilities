# Networking

**Experimental.** The model below runs in the plugin's own tests (`Capabilities.Core`, `Capabilities.Net`) and in
multi-process runs of the probe sample on Win64, but no shipped game uses it yet. Known open issues are listed at the
end of this page; fix or check them before you ship a networked game on this plugin.

## Trust the control side

- **Control side** (`UCapabilityComponent::HasControl()`): the owning client for player pawns, the server for
  everything else. The server replicates `{control player, epoch}` as one struct, so a client never acts on a new
  owner with an old epoch. Possession is followed in the same frame (`ReceiveControllerChangedDelegate`, plus a
  refresh before the frame's crumbs go out). `SetControlPlayer(PlayerState)` (authority) hands a shared non-pawn
  object to a player; pawns follow possession.
- **Net mode** per capability (`NetMode`): `Local` (every machine decides), `ControlOnly`, `Crumb` (control decides,
  others replay), `AuthorityOnly`. `CrumbEvent` follows it: only `Crumb` travels; the other modes run
  `OnCrumbEvent` where the capability decides.
- **Params**: `PreActivation(FCapabilityActivationParams&)` / `PreDeactivation(...)` fill an `FInstancedStruct`
  payload on the control side; `GetActivationParams()` returns the same payload on every side. Payloads with object
  references are rejected by the server unless `bAllowObjectReferencesInPayload`.
- **Events**: `CrumbEvent(Name, Payload)` runs `OnCrumbEvent` now on the control side and at the same point of the
  trail elsewhere (Hazelight's CrumbFunction).
- **Trail**: one ordered stream per actor, batched into reliable RPCs at most every
  `capabilities.Net.MinFlushInterval` (1/60 s) and at most `capabilities.Net.MaxBatchCrumbs` (64) crumbs per batch,
  held back while half the reliable window is unacknowledged. The server checks the sender connection, then admits,
  validates and relays (`FCapabilityServerRelay`, plain data with its own tests):
  - admission: a client batch above `MaxBatchCrumbs` is dropped whole; seqs must grow within the epoch (by at most
    `MaxSeqJump`); control times are clamped (never back, at most `TimeTolerance` ahead of the server's anchor for
    that control side). The relay carries the clamped times.
  - `ValidateCrumb` sees activations and events.
  - `capabilities.Net.MaxCrumbsPerSecond` limits activations, events, blocks and unblocks.
  - Deactivations of active capabilities always pass; deactivations of capabilities that are not active on the
    server change nothing and are not relayed (except the new control side's publication of its state).
  - An unblock is accepted only for a block that exists.
  - A rejected activation, block or unblock (of an existing block) is sent back, and the control side undoes it
    (`OnDeactivated` with `GetDeactivationParams().bRejected`).
  - Names on the wire are created only within `capabilities.Net.MaxWireNames` per process.

  Remote clients play crumbs `capabilities.Net.PlaybackDelay` (0.1 s) behind the control side, on a clock estimate
  kept per control epoch, but hold none longer than `capabilities.Net.MaxHold` (1 s). The server applies crumbs on
  receipt.
- **Trust modes** (`UCapabilityComponent::NetTrust`, default from `capabilities.Net.Trusted`):
  - **Validated** (default): on top of the checks above, the server refuses an activation that one of its own
    network blocks forbids (the client may not have applied the block yet, or never does) and a crumb event of a
    capability that is not active on the server (`bAllowEventsWhileInactive` allows it per capability).
  - **Trusted** (co-op): the control side's activations and events are taken as they come. The hygiene checks
    (order, time, sizes, rates, payload references, `ValidateCrumb`) stay.

  Neither mode simulates the capability on the server: `ShouldActivate` runs only on the control side.

- **Blocks** are not replicated: set them in `OnActivated/OnDeactivated` and every side reproduces them.
  - `NetBlockCapabilities(Tag, Key)` called on the server is a server-owned block. The server keeps the desired set,
    re-sends it to each new control side (`ClientServerBlocks`), and refuses a client's attempt to lift it. While a
    client controls the actor the block reaches everyone through that client's trail; under Validated trust the
    server refuses activations it forbids meanwhile.
  - Called on a control client, it is that side's own block; `capabilities.Net.MaxNetBlocks` caps how many and
    `capabilities.Net.MaxKeyLength` (64) their key length.
  - Keys should come from a small fixed set (per kind of source, not per source instance): an active key costs an
    instigator object, released with the key's last block.
  - `bDeactivateWhenBlocked` stops an active capability on the deciding side.
- **Late join, relevancy, dormancy**:
  - The server keeps a snapshot (active crumb capabilities + params, net blocks, last seq). Every client applies it
    first, the control side included.
  - The snapshot replicates only in a channel's initial bunch (`COND_InitialOnly`): open channels follow the relay
    stream, which already carries every change. The server rebuilds it before each relay, so a channel opened by a
    relay (reliable multicast opens missing channels) still gets the current state.
  - Relay batches carry the previous relayed seq. A client that detects a gap resyncs its state from the snapshot;
    a gap no snapshot repairs within 2 s is logged (`resync-stalled`).
  - A dormant actor is woken for every crumb and control change, and kept awake while a client decides (the server
    re-asserts `DORM_Awake` every frame). A control client without a channel holds its crumbs, at most
    `capabilities.Net.MaxHeldCrumbs`; beyond that it drops them and publishes its state when the channel is back.
- **Wire format** (`CapabilityWire.cpp`, the batch is the only RPC parameter carrying crumbs): sequential seqs cost
  one bit, control times are 0.1 ms offsets from the batch's base time, event names repeated in a batch are back
  references and other names a compact string. Capabilities travel as their index in the component's crumb table;
  every batch carries a 16-bit composition hash, and an indexed batch from a different composition is dropped with
  an error instead of reaching the wrong capability. For `capabilities.Net.CompositionGrace` (2 s) after a
  component's composition changes it sends full 32-bit ids and still decodes compact ids of its previous
  composition, so machines that apply the same change a little later (in either direction, e.g. a capability the
  server grants at runtime) still understand each other. An undecodable batch from the control client gets
  `ClientCompositionMismatch` back: the client sends full ids and publishes its crumb state again. The default
  capabilities created in BeginPlay are the initial composition, not a change. Every batch starts with a 3-bit
  format version (`CapabilityWire::Version`); a batch of another version fails to read (the connection closes).
- **Lifetime**:
  - The engine refuses RPCs from an actor after `Destroy()` or `TearOff()`. Crumbs raised in the frame an actor
    dies (an explosion, a death) only go out through `DestroyOwnerAfterCrumbs()` / `TearOffOwnerAfterCrumbs()`,
    which run the engine call at the end of the frame after the crumbs and server relays.
  - `FlushCrumbsNow()` sends pending crumbs immediately.
  - Remote sides play what they already received when the actor goes away.
  - A torn-off actor goes offline, and every machine decides locally from then on.
- **Movement**: pair client-authoritative CharacterMovement (`bServerAcceptClientAuthoritativePosition`,
  `bIgnoreClientMovementErrorChecksAndCorrection`) with `UCapabilityMovementTrail` to drive remote proxies from
  movement crumbs on the same timeline as activations (`capabilities.Net.MovementTrail`).
  - Samples carry the control epoch: a new control side starts a new timeline on its own clock.
  - Jumps longer than `TeleportDistance` snap instead of interpolating.
  - The server replaces samples farther than `capabilities.Net.MovementTrailServerTolerance` from its own simulation,
    clamps their times like crumb times, accepts at most two calls per send interval and replaces a movement mode out
    of range (or `MOVE_Custom` without `bAllowCustomMovementMode`) by the mode it simulates.
  - Call `SuppressReplicatedMovement(this)` from the owner's `PreReplication`.
- Capabilities are addressed by a stable id (CRC of the class path) and, on the wire, by their crumb-table index:
  the crumb capabilities of an actor must match on every machine (`GetCompositionHash()`).

## Source layout

`CapabilityComponent.cpp` (lifecycle, composition, claims, input), `CapabilityComponentNet.cpp`
(control, trail, blocks, snapshot), `CapabilityWire.cpp` (batch serialization and size accounting).
`CapabilityServerRelay` (server admission, validation, rate limits, relay position, clock guard), `CapabilityCrumbTrail`
(queue, playback position, resync state, clock estimates) and `CapabilityTagClaims` (blocks and published tags) are
plain data with their own tests.

## Test hooks and multi-process runs

Command-line hooks (`CapabilityTestHooks.h`) are inert unless `-CapTestHooks` is also on the command line, and are
compiled out of Shipping unless a test target adds `ProjectDefinitions.Add("CAPABILITIES_TEST_HOOKS=1")`:

- `-CapNetLog=<file>`, `-CapNetTag=<name>`: a per-process crumb trace (`capabilities.Net.LogFile` does the same);
- `-CapQuitAfter=<world s>`, `-CapQuitUtc=<unix s>`, `-CapTravel=<url>`, `-CapClockSkew=<s>`;
- `-CapQuiesceUtc=<unix s>`: crumb decisions and net blocks stop, then each process logs its state.

`Tools/net_win64.ps1` starts a listen or dedicated server and clients of a host project (`CAP_HOSTS_ROOT` names the
folder holding host projects; `CAP_OUT_ROOT` the output, default `%TEMP%\Capabilities`) with emulated lag and loss,
late join and clock skew, with the probe sample (`-Probe`) or a host's own bot. `Tools/net_compare.py` joins the
traces: order and coverage, converged state after the quiesce, latency, per-epoch pose error, schedule cost and
bandwidth. `-CapProbeStress=<hz>` makes every bot-driven probe pawn raise crumb events at that rate (traffic runs).
`Tools/probe_win64.ps1` is the single-player smoke run with the probe.

## Known open issues

Found by a code review in 2026-12. The fixed ones are listed in the CHANGELOG; these remain, and none of the network
fixes has been through a multi-process run yet.

- `ValidateCrumb` is called for activations and events. Blocks and unblocks carry no capability, so it never sees
  them; the server checks their key length, count and rate instead.
- `bNetworked` is decided once in BeginPlay: an actor that starts replicating later stays offline.
- `UCapabilityMovementTrail` turns `ReplicatedMovement` off through `FNetPropertyConditionManager`, the same call the
  engine's `DOREPLIFETIME_ACTIVE_OVERRIDE_FAST` macro expands to; the manager lives in an engine `Private` namespace
  and may change between engine versions.
- The server deserializes the payload struct a client names before validating it.
- Iris: untested.
