# Capabilities

<p>
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-blue.svg" alt="License: MIT"></a>
  <img src="https://img.shields.io/badge/Unreal_Engine-5.8_%7C_5.9-313131.svg" alt="Unreal Engine 5.8 and 5.9">
  <img src="https://img.shields.io/badge/tested_on-Linux-lightgrey.svg" alt="Tested on Linux">
  <img src="https://img.shields.io/badge/version-0.6.7_beta-orange.svg" alt="Version 0.6.7 beta">
</p>

Small native behaviour units for Unreal Engine: each capability is one C++ class that owns one behaviour (when it
starts, what it does while active, what it undoes when it stops), and capabilities coordinate only through gameplay
tags on their actor, in one ordered schedule per world.

**Status:** beta, version 0.6.7, for Unreal Engine 5.8 and 5.9 (built and tested on Linux for this release; see
[What was run](#what-was-run)). The core is used every day by one single-player game in development; the networking
half is **experimental** ([docs/networking.md](docs/networking.md)). The C++ API may change between minor versions;
breaking changes are marked in [CHANGELOG.md](CHANGELOG.md). License: [MIT](LICENSE).

<p align="center"><img src="docs/images/schedule.png" alt="One frame of the capability schedule: three engine phases (PrePhysics, PostPhysics, LateUpdate) hold the tick groups Input, Movement, Gameplay and AfterGameplay; capabilities of a Player and a Guard actor interleave in one order; the Guard's stun capability blocks the Move tag on the Player, so the Player's dash capability is blocked, and the Player's fire capability sleeps until it is requested" width="100%"></p>

## Why

A character in Unreal tends to grow one large class: sprint, crouch, dash, slide, aim, interact and stun each add
flags to `Tick`, checks to every input handler ("can I dash while crouched? while stunned?") and cleanup code that
must remember every other state. Moving each into its own component helps with files but not with order or
conflicts: components tick in whatever order the engine picks, and each still has to know about the others.

Capabilities splits that class by behaviour and makes the rules between behaviours data:

- **One behaviour per class, with a fixed lifecycle.** `ShouldActivate`, `OnActivated`, `TickActive`,
  `ShouldDeactivate`, `OnDeactivated`. What `OnActivated` changes, `OnDeactivated` undoes; a removed or destroyed
  capability cleans up its tag claims.
- **Conflicts are tags, not references.** A stun blocks `Capability.Movement`; dash, sprint and slide are tagged under
  it and simply do not start. The other way round, a capability declares the published state it needs or refuses
  (`ActivationRequiredTags`, `ActivationBlockedTags`, a tag query) and the core checks it before `ShouldActivate`. No
  capability includes another, so any one can be removed without editing the rest.
- **One order for the whole world.** Every capability of every actor runs in one schedule, by tick group, then group
  order, then registration, inside three engine tick phases (before movement, after physics, after cameras). Input
  is read before movement on the same frame; gameplay after it.
- **Idle costs nothing.** A request-driven capability (an ability, an emote) sleeps until `RequestCapability` or a
  press of its input; a state-driven one (a camera on a state tag) sleeps until that tag changes, deciding in the same
  frame polling would; a polled one can check every N seconds, staggered across actors and skipped untouched in between. The plugin's benchmark runs 5000 actors with 20 capabilities each
  (`Capabilities.Perf`).
- **Inspectable and tested.** `showdebug capabilities` draws an actor's capabilities on screen, a Gameplay Debugger
  category shows them for the selected actor, and `capabilities.Dump` prints the live schedule with blockers; tests tick the system with
  fixed steps and no map. The plugin ships its tests (`Capabilities.Core`, `Capabilities.Net`, `Capabilities.Perf`).

**It is not for** projects that author gameplay in Blueprint: lifecycle hooks are C++ virtual functions by design
(Blueprint can tune a capability's properties, bind input to it and read state, not implement one). It is not an attribute or
effect system: there are no attributes, gameplay effects, costs or cooldown objects. It is not a production-ready
networking layer: a networked game would have to finish and check the experimental half first. And it brings no
content: no characters, animations, maps or concrete abilities (a code-only [sample](#sample) shows the ideas on engine
shapes). See [Limitations](#limitations).

## Install

1. A C++ project (a Blueprint-only project gets a C++ class from **Tools > New C++ Class** first).
2. Put the plugin in `<Project>/Plugins/Capabilities`:
   `git clone https://github.com/RazielSun/Capabilities Plugins/Capabilities`, or unpack a release there. Copy or
   clone it; do not symlink it, since UnrealBuildTool can fail on a plugin reached through a link. A plugin kept
   outside the project is listed in the `.uproject`'s `AdditionalPluginDirectories`.
3. Enable it in the `.uproject` (or **Edit > Plugins > Gameplay > Capabilities**). It enables the engine's
   `EnhancedInput` plugin, which it needs.

   ```json
   "Plugins": [ { "Name": "Capabilities", "Enabled": true } ]
   ```

4. Add the module to your game module's `Build.cs`:

   ```csharp
   PublicDependencyModuleNames.AddRange(new string[] { "Capabilities", "GameplayTags", "EnhancedInput" });
   ```

5. Build the editor target. Headers are included as `Capabilities/<Header>.h`. The runtime module depends only on
   engine modules (`Core`, `CoreUObject`, `Engine`, `GameplayTags`, `EnhancedInput`, and `NetCore` privately).

## Quick start

A dash that a console command requests, in a character of your own. Replace `MYGAME_API` with your module's API
macro.

1. The capability, `MyDashCapability.h` and `.cpp` in your game module:

   ```cpp
   #pragma once

   #include "Capabilities/BaseCapability.h"
   #include "MyDashCapability.generated.h"

   UCLASS()
   class MYGAME_API UMyDashCapability : public UBaseCapability
   {
   	GENERATED_BODY()

   public:
   	UMyDashCapability()
   	{
   		TickGroup = ECapabilityTickGroup::Movement;
   		bActivatesOnRequestOnly = true; // sleeps until RequestCapability()
   	}

   protected:
   	virtual bool ShouldActivate() const override { return true; }
   	virtual bool ShouldDeactivate() const override { return GetActiveDuration() >= Duration; }
   	virtual void OnActivated() override;
   	virtual void OnDeactivated() override;

   	UPROPERTY(EditDefaultsOnly, Category = "Dash")
   	float Duration = 0.2f;
   };
   ```

   ```cpp
   #include "MyDashCapability.h"
   #include "GameFramework/Character.h"

   void UMyDashCapability::OnActivated()
   {
   	if (ACharacter* Character = Cast<ACharacter>(GetOwnerActor()))
   	{
   		Character->LaunchCharacter(Character->GetActorForwardVector() * 1500.0f, true, false);
   	}
   	UE_LOG(LogTemp, Display, TEXT("Dash started"));
   }

   void UMyDashCapability::OnDeactivated()
   {
   	UE_LOG(LogTemp, Display, TEXT("Dash ended after %.2f s"), GetActiveDuration());
   }
   ```

2. A character that composes it once, and a game mode that spawns that character:

   ```cpp
   // MyCharacter.h
   #pragma once

   #include "GameFramework/Character.h"
   #include "GameFramework/GameModeBase.h"
   #include "MyCharacter.generated.h"

   class UCapabilityComponent;

   UCLASS()
   class MYGAME_API AMyCharacter : public ACharacter
   {
   	GENERATED_BODY()

   public:
   	AMyCharacter();

   	UFUNCTION(Exec)
   	void Dash();

   	UPROPERTY(VisibleAnywhere, Category = "Capabilities")
   	TObjectPtr<UCapabilityComponent> Capabilities;
   };

   UCLASS()
   class MYGAME_API AMyGameMode : public AGameModeBase
   {
   	GENERATED_BODY()

   public:
   	AMyGameMode() { DefaultPawnClass = AMyCharacter::StaticClass(); }
   };
   ```

   ```cpp
   // MyCharacter.cpp
   #include "MyCharacter.h"
   #include "Capabilities/CapabilityComponent.h"
   #include "MyDashCapability.h"

   AMyCharacter::AMyCharacter()
   {
   	Capabilities = CreateDefaultSubobject<UCapabilityComponent>(TEXT("Capabilities"));
   	Capabilities->AddDefaultCapability<UMyDashCapability>();
   }

   void AMyCharacter::Dash()
   {
   	Capabilities->RequestCapability<UMyDashCapability>();
   }
   ```

3. Build the editor target, open the editor and set **Project Settings > Maps & Modes > Default GameMode** to
   `MyGameMode`.
4. Press Play, open the console (`` ` ``) and type `capabilities.Dump`: the log lists `UMyDashCapability` in the
   Movement group, sleeping.
5. Type `Dash`: the character jumps forward, the log says `Dash started`, then `Dash ended after 0.20 s`.

In a real game the request comes from Enhanced Input: `UCapabilityInputComponent::BindInput` binds rows of
`FCapabilityInputBinding` (an input action requests a capability class). Blocking, input state, tuning in Blueprint
and a second capability that stops the dash are in [docs/getting-started.md](docs/getting-started.md).

## Sample

[`Samples/CapabilitiesDemo`](Samples/CapabilitiesDemo/README.md) is a plugin of its own with no assets: an arena built at
runtime from the engine's basic shapes and a pawn with sprint (held input), dash (blocks the other movement capabilities,
never itself), jump, an emote that sleeps between requests and needs the pawn grounded and unstunned, and a pad that
stuns (a blocker claim). Copy the folder to `<Project>/Plugins/CapabilitiesDemo` next to this plugin, enable it, build,
and run

```text
UnrealEditor <Project>.uproject "/Engine/Maps/Entry?game=/Script/CapabilitiesDemo.CapDemoGameMode" -game
```

or set `CapDemoGameMode` as an empty level's GameMode Override and press Play. `showdebug capabilities` is on from the
start; `capdemo.Tour` plays the demo by itself and checks each step.

## Compared with what you would use otherwise

| | Plain actor components / `Tick` | Gameplay Ability System (GAS) | StateTree | Capabilities |
|---|---|---|---|---|
| Unit of behaviour | a component or a branch in `Tick` | a `UGameplayAbility`, plus effects and attributes | a state with tasks | a `UBaseCapability` |
| Authoring | C++ or Blueprint | C++ and Blueprint | a StateTree asset in an editor | C++ only; Blueprint tunes properties |
| Conflicts between behaviours | by hand, each knows the others | tags on abilities (block, cancel, required) | the tree's transitions | tags on the actor: blockers and published state |
| Order within a frame | engine tick groups and prerequisites, per component | activated by events; tasks tick on their own | per tree | one world schedule: tick group, group order, registration |
| Idle cost | every component ticks unless you switch it off | abilities are inactive objects | the tree ticks | sleeping capabilities are skipped |
| Attributes, effects, costs, cooldowns | none | built in | none | none |
| Networking | replication you write | replicated, with client prediction | none built in | experimental: control side decides, others replay (no prediction or rollback) |
| Tooling | the engine's | debugger, gameplay debugger category, many tutorials | visual editor and debugger | `showdebug capabilities`, a Gameplay Debugger category (text), a console dump and a snapshot API |
| Status | stable, part of the engine | stable, used in shipped games, part of the engine | stable, part of the engine | one author, beta |

Where the others are better: **GAS** has what Capabilities deliberately leaves out (attributes, gameplay effects,
costs, cooldowns, prediction keys, Blueprint abilities) and a large community; a networked game with RPG-style stats
should start there. **StateTree** is the better tool for decisions that read as a tree of states and for designers who
want a visual editor; a StateTree can request capabilities rather than repeat their mechanics. **Plain components**
need no plugin and are what every Unreal programmer already knows; for two or three behaviours that never conflict
they are enough. **Smart Objects** solve a different problem (reserving and using objects in the world) and combine
with any of these. Capabilities is for the middle case: one C++ team, many small character behaviours that conflict
with each other, and a need to know in which order they run.

## Documentation

Read these in this order:

| Document | For |
|---|---|
| [docs/getting-started.md](docs/getting-started.md) | The quick start explained, then blocking, input, Blueprint tuning, tests of your own capabilities |
| [docs/contract.md](docs/contract.md) | The behaviour every host can rely on: lifecycle, sleeping, schedule, tags, input, debugging |
| [docs/networking.md](docs/networking.md) | The experimental networking half: trust model, crumb trail, wire format, known open issues |
| [docs/roadmap.md](docs/roadmap.md) | Directions the plugin could grow in, marked as ideas or planned |
| [CHANGELOG.md](CHANGELOG.md) | What changed per version; breaking changes are marked |
| [CONTRIBUTING.md](CONTRIBUTING.md), [AGENTS.md](AGENTS.md) | Working on the plugin: rules, build and test commands |

**Coding agents** in a project that uses Capabilities: add a line to the project's own `AGENTS.md` / `CLAUDE.md` such
as "Character behaviours are capabilities (Capabilities plugin); read `Plugins/Capabilities/docs/getting-started.md`
and `docs/contract.md` first; capabilities never reference each other, they block and publish gameplay tags; undo in
`OnDeactivated` what `OnActivated` did". The plugin's own `AGENTS.md` is for working on the plugin itself.

## Modules

| Module | Type | Purpose |
|---|---|---|
| `Capabilities` | Runtime | `UBaseCapability`, `UCapabilityComponent`, `UCapabilityInputComponent`, `UCapabilitySystem`, input binding structs, the debug snapshot and the networking path. |
| `CapabilitiesDebugger` | Runtime | The `Capabilities` Gameplay Debugger category. Built only where the target uses the Gameplay Debugger (`bUseGameplayDebugger`, by default not Shipping or Test); elsewhere it compiles to nothing. Depends on the engine's `GameplayDebugger` module. |
| `CapabilitiesTests` | Editor | Automation tests and benchmarks; editor targets only, so a game build carries neither. Test-only `CapTest.*` tags are registered by the tests, so your tag pickers never see them. |

`Samples/CapabilitiesDemo` is the [sample](#sample), a plugin of its own. `Samples/CapabilitiesProbe` is a separate test plugin, not built unless you copy it into `Plugins/`. With
`-CapProbe` on the command line it gives every `ACharacter` a capability component with sprint, emote and jump
capabilities, a bot and a server stun, so single-player and network checks run in any project without code.

The code is platform-neutral (engine modules only, no platform-specific code); the descriptor lists no platforms.

## Console

| Command | Effect |
|---|---|
| `showdebug capabilities` | Draw the HUD debug target's capabilities (see [Debugging](#debugging)) |
| `capabilities.Dump` | Log the world's capability schedule to `LogCapabilities` |
| `capabilities.Filter <text>` | Filter debug rows by owner, category or class; no argument clears |
| `capabilities.Debug 0/1` | Flag a debug renderer of yours reads through `CapabilityDebug::IsEnabled()` |
| `capabilities.ProfileScopes 1` | One Insights CPU scope per capability tick |
| `capabilities.LegacyTickableSchedule 1` | The 0.1 single-tickable schedule |
| `capabilities.Net.*` | Networking limits and delays, listed in [docs/networking.md](docs/networking.md) |

## Debugging

- **`showdebug capabilities`** (console, outside Shipping): the HUD's debug target, which is the view target, or the actor
  picked with PageUp / PageDown or `ShowDebugForReticleTargetToggle`, with one line per capability: state (active, idle,
  sleeping, blocked, unmet), class, group and order, duration, category, tags, `blockers=` and `requirements=`, plus the
  actor's published tags. A pawn without a capability component shows its controller's (and the other way round). It
  runs only while that `showdebug` category is on; the hook is a delegate the HUD calls only while `showdebug` is shown.
- **Gameplay Debugger** (`'` in play, outside Shipping): the `Capabilities` category, off by default, toggled with its
  slot key; the same lines for the selected actor, or the player's pawn with nothing selected.
- **`capabilities.Filter <text>`** narrows both views and the dump; **`capabilities.Dump`** logs every row, the half a
  headless run can read.
- Your own view: `CapabilityDebug::CollectActor(Actor)` or `Collect(World)` give the rows, `MakeTextLines(Snapshot)` the
  lines above. Details in [contract.md](docs/contract.md#debugging).

## Limitations

- C++ only: capabilities cannot be written in Blueprint. A Blueprint subclass of an actor keeps its own saved copy of
  `InstancedCapabilities`, so a tuned capability added later in C++ does not reach it (`BeginPlay` warns about it
  outside Shipping); put untuned capabilities in `DefaultCapabilities` (`AddDefaultCapability`), and add a CoreRedirect
  when you rename a capability class.
- One `UCapabilityComponent` per actor and one instance per capability class.
- No attributes, effects, costs, cooldowns, compound capabilities or save/load of capability state.
- Networking is experimental: no prediction or rollback, the server does not simulate capabilities, Iris is untested,
  and [docs/networking.md](docs/networking.md#known-open-issues) lists open issues.
- No editor UI; the on-screen views are text only (no shapes, no history).
- Mac is never built; Win64 was not built for 0.6.0 (see below).

## What was run

Unreal Engine 5.8 and 5.9 only; earlier engines are no longer checked.

| Engine, platform | Version, date | What ran |
|---|---|---|
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.7, 2026-12-29 | `check_plugin.py --strict` on each engine: three targets, every `Capabilities.*` test (137 of 137 on 5.9.0 and 135 of 135 on 5.8.4, with the five new `Capabilities.Core.PollInterval.*`), `BuildPlugin -StrictIncludes` for the plugin and both samples; the tour headless on each engine; `Capabilities.Perf` within noise of 0.6.6, the new interval-polled row 13 % lower at p95 ([proof](docs/proofs/2026-12-29-linux-0.6.7/README.md)). Play in the editor was not used |
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.6, 2026-12-29 | the same checks: 132 of 132 tests on 5.9.0 and 130 of 130 on 5.8.4 (the plugin's 122 with nine new `Capabilities.Core.Wake` tests, the sample's 8), `BuildPlugin -StrictIncludes` on 5.9.0 for the plugin and the sample, the tour headless on each engine; `Capabilities.Perf` within noise of 0.6.5 ([proof](docs/proofs/2026-12-29-linux-0.6.6/README.md)). Play in the editor was not used |
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.5, 2026-12-29 | `check_plugin.py` now builds the samples too: 121 of 121 tests on each engine (the plugin's 113 and the sample's 8; 123 with two engine tests on 5.9.0), `BuildPlugin -StrictIncludes` on 5.9.0 for the plugin and the sample; the sample's tour, 17 of 17 checks, in a headless game on each engine and on screen on 5.9.0 ([proof](docs/proofs/2026-12-29-linux-0.6.5/README.md)). Play in the editor was not used |
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.4, 2026-12-29 | the same checks: 113 of 113 plugin tests on each engine (115 with two engine tests on 5.9.0), `BuildPlugin -StrictIncludes` on 5.9.0; `Capabilities.Perf` faster than 0.6.1 on every row, the 0.6.2 regression found and fixed ([proof](docs/proofs/2026-12-29-linux-0.6.4/README.md)) |
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.3, 2026-12-29 | the same checks: 111 of 111 plugin tests on each engine (113 with two engine tests on 5.9.0), `BuildPlugin -StrictIncludes` on 5.9.0; `Capabilities.Perf` unchanged against 0.6.2; `showdebug capabilities` seen in a game frame ([proof](docs/proofs/2026-12-29-linux-0.6.3/README.md)). The Gameplay Debugger category was not seen on screen |
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.2, 2026-12-29 | the same checks: 104 of 104 plugin tests on each engine (106 with two engine tests on 5.9.0), `BuildPlugin -StrictIncludes` on 5.9.0; `Capabilities.Perf` is slower than 0.6.1 on most rows, a known issue ([proof](docs/proofs/2026-12-29-linux-0.6.2/README.md)). The quick start was not rerun |
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.1, 2026-12-29 | the same checks: `check_plugin.py` built the three targets and passed every `Capabilities.*` test, 95 of 95, on each engine; `BuildPlugin -StrictIncludes` on 5.9.0 succeeded; `Capabilities.Perf` before and after ([proof](docs/proofs/2026-12-29-linux-0.6.1/README.md)). The quick start was not rerun |
| 5.9.0 and 5.8.4, Linux (bundled clang) | 0.6.0, 2026-12-29 | `python3 Tools/check_plugin.py --engine <root>` from this repository: editor, Development and Shipping game builds of a project holding only this plugin, and every `Capabilities.*` test: 85 of 85 passed on each engine. On 5.9.0 also `BuildPlugin -StrictIncludes` (editor, Development, Shipping), the quick start in that project in a headless game, and getting started section 2 ([proof](docs/proofs/2026-12-29-linux-check-plugin/README.md)) |
| Win64 | 0.5.0 and earlier | multi-process network runs of the probe sample ([networking.md](docs/networking.md)); nothing recorded for 0.6.0 |
| Win64 for 0.6.0 to 0.6.7, Mac | | not built |

## Test

Inside a project: build the editor target, then run `Plugins/Capabilities/Tools/cap_test.sh` (Linux) or
`Tools\cap_test_win64.ps1` (Windows). On its own: `python3 Tools/check_plugin.py --engine <engine root>` builds the
plugin and its samples in a throwaway project (editor, Development, Shipping) and runs every `Capabilities.` test,
the sample's `Capabilities.Demo.*` included.
`python3 Tools/check_headers.py` runs the checks that need no engine (CI runs it on every push).

## License

MIT, see [LICENSE](LICENSE). Issues and pull requests: [CONTRIBUTING.md](CONTRIBUTING.md).
