# Capabilities contract

The behaviour every host can rely on. Networking has its own page: [networking.md](networking.md).

## Runtime model

| Type | Responsibility |
|---|---|
| `UBaseCapability` | One behaviour's predicate, activation, active tick and cleanup |
| `UCapabilityComponent` | The capability instances and tag claims of one actor |
| `UCapabilityInputComponent` | The actor's semantic action/axis snapshot, shared by its capabilities |
| `UCapabilitySystem` | One ordered schedule and frame serial per Game/PIE world (a world subsystem) |

An actor gets capabilities by owning one `UCapabilityComponent`. Only one capability component is accepted per
actor, and only one instance of each exact capability class per component, so `AddCapability()` is idempotent and
returns the existing instance.

Capabilities come from three places:

- classes in `DefaultCapabilities`, created in `BeginPlay`;
- inline objects in `InstancedCapabilities`, the Blueprint tuning seam: the behaviour stays native, its
  `EditDefaultsOnly` properties stay editable;
- `AddCapability()` at runtime.

`UBaseCapability` is `BlueprintType`, `EditInlineNew` and `DefaultToInstanced`, but not `Blueprintable`: lifecycle
hooks are C++ virtual functions.

Native constructors use one of two typed helpers:

```cpp
CapabilityComponent->AddDefaultCapability<UMyCapability>();

UMyCapability* Capability = CapabilityComponent->CreateDefaultCapability<UMyCapability>(
    ObjectInitializer, TEXT("MyCapability"));
Capability->TunableValue = 2.0f;
```

`AddDefaultCapability<T>()` records an exact class for creation in `BeginPlay` and is idempotent.
`CreateDefaultCapability<T>()` creates a named default subobject with the component as its Outer, adds it to
`InstancedCapabilities` and returns the typed instance for tuning. A configured instance replaces a class-only
declaration of the same exact type. The helper works only in a constructor, with the owner's `FObjectInitializer`.

`FindCapability<T>()` returns the exact class first, then the first subclass of `T`. The non-template
`FindCapability(TSubclassOf)` matches the exact class only.

## Lifecycle

Every capability frame applies this sequence to each scheduled capability:

1. An inactive, unblocked capability whose [requirements](#requirements) are met and whose `ShouldActivate()`
   returns true is activated (`OnActivated()`). Blockers and requirements are checked first; `ShouldActivate()` is
   not called while either fails.
2. An active capability ends on a blocker (`bDeactivateWhenBlocked`), then on lost requirements
   (`bDeactivateWhenRequirementsLost`), then on `ShouldDeactivate()`; all are evaluated at once, also in the
   activation frame.
3. A capability still active receives `TickActive(DeltaTime)`; otherwise its inactive duration advances.

`ShouldActivate()` and `ShouldDeactivate()` only observe state; nothing but the schedule calls them.
`CouldActivate()` says only that no blocker vetoes an activation and the requirements are met.

Activation and deactivation are symmetric: restore changed state and release every claim in `OnDeactivated()`.
Removal, component shutdown and owner destruction clear leaked claims and warn, but that is a safety net, not the
authoring contract.

A one-shot does its work in `OnActivated()` and returns true from `ShouldDeactivate()`: it deactivates in the same
frame and never receives `TickActive()`.

`RequestActivation()` is a one-frame pulse aimed at the soonest capability frame in which the capability's slot has not
run yet (0.6.6, `UCapabilitySystem::GetSoonestSerialFor`): made by a capability earlier in the schedule, or by anything
running between the phases, it is served in the same frame; made after the slot ran (or between frames, or before the
capability's first slot) it targets the next frame. Before 0.6.6 every request targeted the next frame. It is ignored
while the capability is active or pending removal, and it expires if a blocker or unmet requirements prevent the
activation: a blocked request never fires late.
`UCapabilityComponent::RequestCapability(Class)` finds an existing exact class and forwards the pulse; it returns
`false` for a missing class and never adds one.

**Sleeping.** An inactive capability with nothing to decide leaves the schedule; the system skips it without touching
the object.

- `bActivatesOnRequestOnly` (abilities, actions, emotes): while inactive the capability sleeps until
  `RequestActivation()` wakes it, and `ShouldActivate` runs only in the frame the request targets.
- `bSleepsUntilWoken` (0.6.6; state that changes on known events: cameras on a state tag, a capability woken by its
  data): while inactive the capability polls as usual in every slot it is awake for and falls asleep after a slot in
  which it was asked (blockers, requirements, `ShouldActivate`) and did not activate, unless a blocker of someone else
  holds it: then it keeps polling, so a released block is seen in the slot polling would see it. It wakes on its wake
  sources (below), `RequestActivation()` and `Wake()`. Exactly like polling when `ShouldActivate` reads nothing but its
  wake sources and what `Initialize` fixed. `bActivatesOnRequestOnly` wins when both are set.
- `InactivePollInterval` (seconds; whole frames since 0.6.7): after a slot that leaves it inactive, a polled capability
  **dozes** for N = round(interval / the frame's dilated delta) capability frames (2 to 255; N of 1 or less polls every
  frame) and polls only on the frames where `(frame serial + its component's phase) % N == 0`. The phase is given to
  each component when it registers (consecutive components, consecutive phases), so actors spawned together poll on
  different frames, and it survives a block compacting. The schedule skips a dozing slot without touching the object.
  Requests, `Wake()`, wake tags, input edges, activation (replayed too) and control changes end the doze at once: the
  capability decides in its soonest slot, the frame it would decide in without an interval. A capability held by a
  blocker of someone else does not doze (a release is seen in the frame polling sees it); an active one never dozes
  (blocks, lost requirements and `ShouldDeactivate` still end it in the same frame). Requirement tags are no wake source
  of a polled capability: a publication is seen on its next poll frame, as before. `IsDozing()`,
  `UCapabilitySystem::CountDozing()` and the debug dump (`(dozing)`) show the state; `CountAwake()` counts it as awake.
  0.6.6 counted seconds down per frame: every actor spawned in one frame polled in the same frame, an interval of 4
  frames polled every 5th, and skipped frames still ran the slot.
- `GetDeactiveDuration()` keeps counting while a capability sleeps. `IsSleeping()` and the debug dump show the state.

**Wake sources** (0.6.6). A wake makes the capability decide in its soonest slot: this frame if its slot is still ahead,
else the next one, which is the frame a polled capability sees the change in.

| Source | Wakes on | For a request-only capability |
|---|---|---|
| `GetWakeTags()` (virtual) | a published tag of its own component starting or stopping (first claim, last release; a published child of a listed tag counts) | one decision frame: an edge, not a level |
| requirement tags (`ActivationRequiredTags`, `ActivationBlockedTags`, the tags of `ActivationQuery`) | the same edges, **only with `bSleepsUntilWoken`** | never (0.6.2 rule: a later publication does not wake a request) |
| `GetWakeInputTags()` (virtual) | a Started edge recorded for the input tag (`RecordStarted`, exact tag), in the frame the edge is stamped for (the frame `WasActionStarted` reports it), also while the capability is active | the decision frame of that edge |
| `Wake()` (public) | a call: state outside the declared sources (an attribute, a flag of another component) | one decision frame |

A wake is not a request: `WasActivationRequestedThisFrame()` stays false, and a request-only capability decides in that
frame only. **Held input is no edge**: a request-only capability blocked (or unmet) when its button is pressed does not
start when the block goes while the button is still held; it needs the next press or a request. A capability that must
resume a held input polls, or sets `bSleepsUntilWoken` (blocked, it keeps polling). A component with no wake sources
pays one flag test per tag edge and per input edge; the schedule pays nothing for any of it.

**Runtime switches** (0.6.6). Both flags are read in every slot of the capability. `SetActivatesOnRequestOnly(bool)` and
`SetSleepsUntilWoken(bool)` change them at any time, also from inside a frame: switched on, the capability sleeps after
its next slot with nothing due; switched off, it is woken and polls from its soonest slot (the same frame when that slot
is still ahead). The sources are virtual getters the component asks when it builds its wake index (after `Initialize` and every composition change), so they cost no memory per capability; code whose answer changes later calls `OnWakeSourcesChanged()`.

## Scheduling

`UCapabilitySystem` orders every registered capability in the world by:

1. `ECapabilityTickGroup`;
2. `TickGroupOrder`;
3. `RegisterOrder`, assigned when the capability registers.

The order is global across actors, not per component. The schedule runs in three engine tick functions:

| Tick groups | Phase | Engine group | Ordering |
|---|---|---|---|
| Input, BeforeMovement, Movement, ActionMovement | PrePhysics | `TG_PrePhysics` | after local PlayerControllers, before the owner's movement component |
| LastMovement, Gameplay | PostPhysics | `TG_PostPhysics` | after movement and physics |
| AfterGameplay | LateUpdate | `TG_PostUpdateWork` | after cameras; crumbs are flushed here |

The owner's movement component (`UPawnMovementComponent`) is a tick prerequisite of the PrePhysics phase.

Mutation during a capability callback is safe. Adds initialize at once and join the schedule on the next frame;
removals are marked at once, skipped if their turn has not come, and flushed after the pass. Re-entrant ticking is
refused. Tests call `UCapabilitySystem::TickCapabilities(float)` with fixed deltas instead of ticking a world; the
public `FCapabilityTestWorld` (`Capabilities/CapabilityTestWorld.h`) is that fixture.

`capabilities.LegacyTickableSchedule 1` restores the 0.1 single-tickable schedule.

## Tags and coordination

Capabilities never reach into another capability. The component owns two claim maps keyed by `(tag, instigator)`:

- **blockers** (`BlockCapabilities` / `UnblockCapabilities`) veto every activation, and `RouteInput` withholds routed
  input from blocked capabilities, active ones included;
- **active tags** (`AddActiveTag` / `RemoveActiveTag`) publish observable state.

Both have set semantics, so repeated adds are harmless and one instigator cannot release another's claim.
Instigators are weak references with cached names; stale claims are pruned at capability-frame boundaries.

Hierarchy is directional:

- blocking `Capability.Movement` blocks a capability tagged `Capability.Movement.Dash`; blocking the child does not
  block the parent;
- publishing `State.Movement.Dashing` satisfies a query for `State.Movement`; a parent publication does not pretend
  the more specific child is active.

**Own claims never block their owner.** A blocker counts against a capability only when someone other than that
capability claims it. A dash tagged `Capability.Movement.Dash` that blocks `Capability.Movement` holds every other
movement capability down and still runs, receives routed input and keeps `bDeactivateWhenBlocked` usable; a stun that
blocks `Capability.Movement` as well blocks the dash. One matcher (`FCapabilityTagClaims::FindMatchingBlocks`) gives
this verdict to activation, `CouldActivate()`, `IsBlockedByOthers()` (public) and `IsBlockedNow()` (protected, the
same), `bDeactivateWhenBlocked`, `RouteInput` and the debug rows. `UCapabilityComponent::IsBlocked(Tag)` asks about a
tag, not a capability, and counts every claim.

Blockers only gate activation. An active capability ends on a blocker when it sets `bDeactivateWhenBlocked`, or
when its `ShouldDeactivate()` polls `IsBlockedNow()`.

## Requirements

Blockers are **push**: someone else vetoes a capability by its tags. Requirements are **pull**: a capability declares
which published tags (active tags, see above) of its own component it needs or excludes, and the core checks them.

| Property on `UBaseCapability` | Met when |
|---|---|
| `ActivationRequiredTags` | every tag is published, or a child of it (`State.Health` is met by `State.Health.Dead`) |
| `ActivationBlockedTags` | no tag is published, nor a child of one |
| `ActivationQuery` (`FGameplayTagQuery`, optional) | it matches the published tags with their parents ("A and not B") |
| `bDeactivateWhenRequirementsLost` (default **off**) | - |

- They are checked after the blockers and before `ShouldActivate()`, exactly where `ShouldActivate()` would run: a
  `bActivatesOnRequestOnly` capability in its request's frame (a request whose requirements fail expires, like a
  blocked one, and a later publication does not wake it), an `InactivePollInterval` capability on its poll frames.
- With `bDeactivateWhenRequirementsLost` the deciding side ends an active capability in the first capability frame its
  requirements fail, before `ShouldDeactivate()`; `GetDeactivationParams().bRequirementsLost` says so. A tag published
  by a capability earlier in the schedule ends a later one in the same frame. Off by default: then requirements only
  gate activation, as blockers do without `bDeactivateWhenBlocked`, and an existing capability keeps its behaviour.
- `MeetsActivationRequirements()` (public) is the verdict, and `CouldActivate()` includes it. It is cached per
  `FCapabilityTagClaims::ActiveGeneration()`, which changes on every publish edge (a tag starts or stops being
  published; a second claim of a published tag is no edge). Requirements are read in `Initialize`; code that changes
  them at runtime calls `OnActivationRequirementsChanged()`.
- Requirements gate activation only: they do not withhold routed input (`HandleInput`) and do not count as blockers
  (`IsBlockedByOthers()`, the debug `Unblocked` column).

**Push or pull.** Use a blocker when the *cause* knows what it stops: a stun, a cutscene, a slide that holds the other
movement capabilities down; it lists capability tags and needs no change in the capabilities it stops. Use a
requirement when the *capability* knows what it needs: fire needs an armed state and no death, a death camera needs
death; it names state tags and needs no change in whoever publishes them. A state many capabilities refuse (dead,
downed) can be either; a requirement keeps the rule beside the behaviour it guards, a blocker keeps it in one list.

## Blueprint (read-only)

Blueprint observes, it never drives a capability: `UCapabilityComponent::HasActiveTag`, `IsBlocked` and
`IsCapabilityActive(Class)` (exact class first, then a subclass) are `BlueprintPure`, and `OnActiveTagChangedBP`
(`BlueprintAssignable`) carries the same edges as the native `OnActiveTagChanged`, broadcast only while bound. There
are no Blueprint lifecycle hooks.

**Blueprint drift.** A Blueprint saves its own copy of `InstancedCapabilities`, so a capability its C++ parent composes
later is missing from it. `UCapabilityComponent::BeginPlay` warns (outside Shipping) for each capability of the nearest
native class's same-named component that the actor lacks; `CapabilityComposition::FindDroppedNative(Actor)` returns
them for an editor check of saved Blueprints. List a deliberate removal in `OmittedNativeCapabilities`.

## Input

The actor owns input: binding lifetime and the input snapshot follow possession and input-component replacement,
which are actor concerns. Capabilities never bind themselves or receive an `UEnhancedInputComponent`, and input never
changes composition: a request for a missing class warns and does nothing.

- `FCapabilityInputBinding` (`Action`, `TriggerEvent`, `CapabilityClass`): the event calls `RequestCapability`.
  No Blueprint adds, casts or calls a capability-specific function.
- `FCapabilityInputStateBinding` (`Action`, `InputTag`): the action feeds `UCapabilityInputComponent` under a semantic
  gameplay tag. Capabilities poll `WasActionStarted`, `WasActionStopped`, `IsActioning`, `GetAxis1D/2D/3D` and
  `ConsumeAction`. Started/stopped edges are stamped for the next capability frame (`GetRequestTargetSerial()`), wherever
  they are recorded; held state and values persist until replaced or reset. A Started edge also wakes the capabilities
  whose `GetWakeInputTags` lists its tag for that frame (see *Sleeping*). `ConsumeAction` hides one frame's Started edge from later capabilities, so several
  contextual mechanics can compete for one action.
- Same-frame values: after updating the snapshot, the input callback calls `UCapabilityComponent::RouteInput`, which
  forwards the value to `HandleInput` of every composed capability whose tags are not blocked. The PrePhysics phase may
  already have run when an input event arrives; the route keeps the value from waiting a frame.

The binder is `UCapabilityInputComponent::BindInput(EnhancedInput, Pulses, States)`, called from the actor's
`SetupPlayerInputComponent`; it resets the snapshot and skips incomplete rows with a warning. `BindInputState` binds
one row in code. `SetInputFilter` installs a host gate (a cutscene, a menu): it sees state edges by tag and pulses by
class and may drop them; stopped edges always pass, so nothing stays held.

```cpp
void AMyCharacter::SetupPlayerInputComponent(UInputComponent* PlayerInputComponent)
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	CapabilityInput->BindInput(Cast<UEnhancedInputComponent>(PlayerInputComponent), PulseBindings, StateBindings);
}
```

## Debugging

One read-only snapshot (`CapabilityDebug::Collect()`) feeds every output, so an inspector and the log cannot read the
schedule differently. The plugin draws it as text in two views; a host can render the snapshot however it likes.

```text
capabilities.Debug 1          # flag a host renderer reads through CapabilityDebug::IsEnabled()
capabilities.Filter Dash      # owner, category or class; no argument clears
capabilities.Dump             # log the world's schedule to LogCapabilities
```

Rows hold owner, component, category, class, phase, explicit and registration order, state and duration,
`Unblocked` (no blocker vetoes activation), capability tags, the matching blockers of others (the same verdict as
`Unblocked`; a capability's own claims are not listed), `Requirements` (`-` without any, `met`, or what fails:
`missing:<tags>`, `present:<tags>`, `query:fails`; `bRequirementsMet` holds the verdict) and active publications.
`capabilities.ProfileScopes 1` adds one Insights CPU scope per capability tick. `UCapabilitySystem::GetStats()` holds the schedule's own
cost: `LastFrameMs` and, since 0.6.4, `LastSectionMs` / `AvgSectionMs` per `ECapabilityScheduleSection` (mutations, claim
prune, net, the slots of each phase, prerequisites), which add up to the frame.

**On-screen views** (0.6.3), both text only and both from `CapabilityDebug::MakeTextLines(Snapshot)`, a pure function:
a summary line (`Capabilities: <rows> rows, <active> active, frame <serial>`, and the filter with its count), then per
owner `<owner> (<component>)  published=<tags>`, then per row that passes `Snapshot.Filter`
`  <state>  <class>  <group>/<order>  <duration>s  [category]  tags=...  blockers=...  requirements=...` (and
`net=<mode>/<side> seq=<n> queued=<n>` for a networked row). The state is the first verdict that applies: `active`,
`blocked` (a blocker of someone else), `unmet` (requirements), `sleeping`, else `idle`; `ECapabilityDebugLineKind`
carries it and `GetLineColorName` maps it to an engine colour name.

- `showdebug capabilities`: the `Capabilities` runtime module hooks `AHUD::OnShowDebugInfo` at startup, outside
  Shipping and dedicated servers (`IsShowDebugRegistered()`). The HUD calls the hook only while a `showdebug` category is
  on, and it returns at once unless `Capabilities` is one of them. Target: `AHUD::GetCurrentDebugTargetActor()`
  through `CapabilityDebug::FindDebugTarget` (the actor, else its controller or pawn, whichever has the component);
  rows from `CollectActor(Target)`, in schedule order.
- The `CapabilitiesDebugger` module registers the Gameplay Debugger category `Capabilities` (state `Disabled` until
  toggled) where `WITH_GAMEPLAY_DEBUGGER_MENU` is 1 (the engine's `SetupGameplayDebuggerSupport`); it shows the selected
  actor, or the player's pawn with none selected. It collects on the authority, as every category does.
