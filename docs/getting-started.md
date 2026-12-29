# Getting started

This page goes past the [README quick start](../README.md#quick-start): what the dash did, then a stun that blocks
it, input from Enhanced Input, tuning in Blueprint, and a test for a capability of your own. The authoritative rules
are in [contract.md](contract.md); this page shows them in use.

## 1. What the quick start did

- `AddDefaultCapability<UMyDashCapability>()` in the constructor recorded a class. `BeginPlay` of the
  `UCapabilityComponent` created the instance and registered it with the world's `UCapabilitySystem`.
- `bActivatesOnRequestOnly` made it sleep: the schedule skips it until a request, and `ShouldActivate` runs only in
  the frame the request targets. `capabilities.Dump` shows it as sleeping; so does `showdebug capabilities`, which
  draws the character's capabilities on screen while you play (or the `Capabilities` Gameplay Debugger category).
- `RequestCapability<UMyDashCapability>()` is a one-frame pulse. It never adds a capability; for a class the actor
  does not have it returns `false` and warns.
- On the next capability frame the dash activated (`OnActivated`), was asked `ShouldDeactivate` every frame,
  including the first, and stopped after `Duration` (`OnDeactivated`), then went back to sleep.

The rule to keep: whatever `OnActivated` changes, `OnDeactivated` restores. A capability that is removed, or whose
actor is destroyed, is deactivated first.

## 2. A stun that blocks the dash

Capabilities never reference each other. They tag themselves, and other capabilities (or any code) block tags on the
actor. Declare the tags once in your game module, here as native tags (a `Config/Tags/*.ini` file works too):

```cpp
// MyTags.h
#pragma once
#include "NativeGameplayTags.h"

UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_Capability_Movement);
UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_Capability_Movement_Dash);
UE_DECLARE_GAMEPLAY_TAG_EXTERN(TAG_State_Stunned);

// MyTags.cpp
#include "MyTags.h"

UE_DEFINE_GAMEPLAY_TAG(TAG_Capability_Movement, "Capability.Movement");
UE_DEFINE_GAMEPLAY_TAG(TAG_Capability_Movement_Dash, "Capability.Movement.Dash");
UE_DEFINE_GAMEPLAY_TAG(TAG_State_Stunned, "State.Stunned");
```

Tag the dash in its constructor, and let a block end it early:

```cpp
CapabilityTags.AddTag(TAG_Capability_Movement_Dash);
bDeactivateWhenBlocked = true;
```

A stun capability blocks the parent tag while it is active and publishes a state tag others can query:

```cpp
// MyStunCapability.h
#pragma once

#include "Capabilities/BaseCapability.h"
#include "MyStunCapability.generated.h"

UCLASS()
class MYGAME_API UMyStunCapability : public UBaseCapability
{
	GENERATED_BODY()

public:
	UMyStunCapability()
	{
		TickGroup = ECapabilityTickGroup::Gameplay;
		bActivatesOnRequestOnly = true;
	}

protected:
	virtual bool ShouldActivate() const override { return true; }
	virtual bool ShouldDeactivate() const override { return GetActiveDuration() >= 1.5f; }
	virtual void OnActivated() override;
	virtual void OnDeactivated() override;
};

// MyStunCapability.cpp
#include "MyStunCapability.h"
#include "Capabilities/CapabilityComponent.h"
#include "MyTags.h"

void UMyStunCapability::OnActivated()
{
	GetCapabilityComponent()->BlockCapabilities(TAG_Capability_Movement, this);
	GetCapabilityComponent()->AddActiveTag(TAG_State_Stunned, this);
}

void UMyStunCapability::OnDeactivated()
{
	GetCapabilityComponent()->UnblockCapabilities(TAG_Capability_Movement, this);
	GetCapabilityComponent()->RemoveActiveTag(TAG_State_Stunned, this);
}
```

Add it next to the dash (`Capabilities->AddDefaultCapability<UMyStunCapability>();`) and an `Exec` function that
requests it. Now `Stun` then `Dash` does nothing: the dash request expires in its frame because a blocker vetoes it,
and it never fires late. `Dash` then `Stun` cuts the dash short. `capabilities.Dump` lists the matching
blocker on the dash's row. Blocking `Capability.Movement` blocks every child (`Capability.Movement.Dash`, `.Sprint`, ...); blocking a child
never blocks the parent. `Capabilities->HasActiveTag(TAG_State_Stunned)` answers "is it stunned?" for UI or AI.

### The other direction: a capability that refuses a state

The stun pushes: it knows what it stops. A capability can also pull: declare the published tags it needs or refuses,
and the core checks them before `ShouldActivate` (since 0.6.2). An emote that never starts while stunned, and stops when a
stun lands:

```cpp
UMyEmoteCapability::UMyEmoteCapability()
{
	bActivatesOnRequestOnly = true;
	ActivationBlockedTags.AddTag(TAG_State_Stunned);   // State.Stunned or any child of it
	bDeactivateWhenRequirementsLost = true;            // off by default: then it only gates the start
}
```

`ActivationRequiredTags` works the other way round (every tag must be published) and `ActivationQuery` takes an
`FGameplayTagQuery` for what neither expresses. `capabilities.Dump` shows `requirements=present:State.Stunned` on the
emote's row while it is refused. Which to use when: [contract.md](contract.md#requirements).

## 3. Input from Enhanced Input

The actor binds input; capabilities never do. Give the character a `UCapabilityInputComponent` and two arrays:

```cpp
// in AMyCharacter
UPROPERTY(VisibleAnywhere, Category = "Capabilities")
TObjectPtr<UCapabilityInputComponent> CapabilityInput;   // CreateDefaultSubobject in the constructor

UPROPERTY(EditDefaultsOnly, Category = "Capabilities")
TArray<FCapabilityInputBinding> PulseBindings;           // Input action -> capability class to request

UPROPERTY(EditDefaultsOnly, Category = "Capabilities")
TArray<FCapabilityInputStateBinding> StateBindings;      // Input action -> input tag in the snapshot

virtual void SetupPlayerInputComponent(UInputComponent* PlayerInputComponent) override
{
	Super::SetupPlayerInputComponent(PlayerInputComponent);
	CapabilityInput->BindInput(Cast<UEnhancedInputComponent>(PlayerInputComponent), PulseBindings, StateBindings);
}
```

Fill the rows in the character's Blueprint defaults: `IA_Dash` with `Started` requests `UMyDashCapability`. A
capability that needs held input or an axis (sprint, movement) reads the snapshot under a tag:
`GetCapabilityInput()->IsActioning(Tag)`, `WasActionStarted(Tag)`, `GetAxis2D(Tag)`. Several capabilities can compete
for one key: the first that wants it calls `ConsumeAction(Tag, this)` and later ones see no Started edge. A cutscene or a
menu gates input with `SetInputFilter`. You still add the input mapping context yourself, as in any Enhanced Input
project.

**Sleeping on input** (0.6.6). A capability that starts only on a press (a toggle, a melee swing) need not be polled
every frame: make it request-only and name the input it wakes on. It then decides only in the press's frame, exactly
when `WasActionStarted` would have been true for a polled one:

```cpp
UMyEmoteCapability::UMyEmoteCapability()
{
	bActivatesOnRequestOnly = true;
}

// ShouldActivate: GetCapabilityInput()->WasActionStarted(TAG_Input_Emote)
void UMyEmoteCapability::GetWakeInputTags(FGameplayTagContainer& OutInputTags) const
{
	OutInputTags.AddTag(TAG_Input_Emote);
}
```

A press while it is blocked expires, and holding the button through the end of the block does not start it (held input
is no edge). A capability that should start on held input as soon as nothing blocks it keeps polling, or uses
`bSleepsUntilWoken`, which keeps polling while blocked. A state-driven capability (a camera while a state tag is
published) uses `bSleepsUntilWoken` and `GetWakeTags` (its requirement tags wake it on their own); anything else that
changes its verdict calls `Wake()`. The contract's *Sleeping* section has the frame rules.

## 4. Tuning in Blueprint

Behaviour stays in C++; numbers can live in Blueprint. Instead of `AddDefaultCapability`, create an instance in the
constructor:

```cpp
AMyCharacter::AMyCharacter(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	Capabilities = CreateDefaultSubobject<UCapabilityComponent>(TEXT("Capabilities"));
	Capabilities->CreateDefaultCapability<UMyDashCapability>(ObjectInitializer, TEXT("Dash"));
}
```

The instance appears under the component's `InstancedCapabilities` in a Blueprint subclass, with its
`EditDefaultsOnly` properties (`Duration`) editable. Designers can also add capability instances there. Two things
to know:

- A Blueprint saves its own copy of that list. A capability you later add in the C++ constructor with
  `CreateDefaultCapability` does not appear in Blueprints saved before; untuned capabilities belong in
  `AddDefaultCapability`, which every subclass picks up.
- Renaming or moving a capability class needs a CoreRedirect in `Config/DefaultEngine.ini`, or Blueprints drop the
  instance silently.

## 5. Order between capabilities

Each capability has a `TickGroup` (Input, BeforeMovement, Movement, ActionMovement in the engine's PrePhysics;
LastMovement, Gameplay after physics; AfterGameplay after cameras) and a `TickGroupOrder` inside it. Ties are broken by
registration order. The order is global: a Movement capability on one actor runs before a Gameplay capability on any
other. Use groups for "before or after movement" and `TickGroupOrder` for the rare case inside a group; capabilities
should not depend on finer order than that. See [contract.md](contract.md#scheduling).

## 6. Testing a capability of your own

The system can be ticked without a map or a running game. `Capabilities/CapabilityTestWorld.h` (header-only, in the
runtime module, compiled where `WITH_DEV_AUTOMATION_TESTS` is set) holds the fixture the plugin's own tests use: a
throwaway `Game` world whose capability frames you run with fixed deltas. Your test module needs `Capabilities`,
`Engine`, `CoreUObject` and `GameplayTags` in its dependencies, nothing else.

```cpp
#include "Capabilities/CapabilityComponent.h"
#include "Capabilities/CapabilityTestWorld.h"
#include "Misc/AutomationTest.h"
#include "MyCharacter.h"
#include "MyDashCapability.h"
#include "MyStunCapability.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMyStunBlocksDashTest, "MyGame.Capabilities.StunBlocksDash",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FMyStunBlocksDashTest::RunTest(const FString&)
{
	FCapabilityTestWorld World;
	AMyCharacter* Character = World.Spawn<AMyCharacter>();     // BeginPlay: its capabilities register
	UCapabilityComponent* Capabilities = Character->FindComponentByClass<UCapabilityComponent>();

	Capabilities->RequestCapability<UMyStunCapability>();
	World.Tick();
	Capabilities->RequestCapability<UMyDashCapability>();
	World.Tick();
	TestFalse(TEXT("the stun blocks the dash"), Capabilities->IsCapabilityActive(UMyDashCapability::StaticClass()));

	World.Tick(120);                                          // 2 s of 1/60 s frames: the stun is over
	Capabilities->RequestCapability<UMyDashCapability>();
	World.Tick();
	TestTrue(TEXT("the dash runs"), Capabilities->IsCapabilityActive(UMyDashCapability::StaticClass()));
	return true;
}

#endif
```

`SpawnDeferred<T>()` then `FCapabilityTestWorld::FinishSpawning(Actor)` lets you add or tune capabilities before
`BeginPlay`. The world never ticks the engine: movement components and timers do not run, only the capability schedule.
Run the test with the Session Frontend or `-ExecCmds="Automation RunTests MyGame.Capabilities"`.

## 7. The sample

Everything above, on screen: [`Samples/CapabilitiesDemo`](../Samples/CapabilitiesDemo/README.md) is a code-only plugin
(copy it to `<Project>/Plugins/CapabilitiesDemo`, enable it, build) whose game mode builds an arena from the engine's
basic shapes on an empty map:

```text
UnrealEditor <Project>.uproject "/Engine/Maps/Entry?game=/Script/CapabilitiesDemo.CapDemoGameMode" -game
```

Its dash is section 2's dash with the block the other way round: it blocks `CapDemo.Capability.Movement` itself and
still runs (own claims never block their owner), while the stun pad's block ends it. Its emote is section 2's emote
(requirements, sleeping between requests); its sprint reads held input as in section 3. `showdebug capabilities` is on
from the start, so each rule shows as a row turning `blocked` or `unmet`. Its tests (`Capabilities.Demo.*`) are section
6's fixture on the real pawn.

## 8. Networking

Leave it until the rest works, and read [networking.md](networking.md) first: it is experimental. In short, a
capability with `NetMode = ECapabilityNetMode::Crumb` decides on the controlling machine and is replayed on the
others; anything the other machines need goes in `PreActivation` params, never in local state read in
`OnActivated`.
