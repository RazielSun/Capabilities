# Capabilities Demo

A code-only sample for [Capabilities](../../README.md): a small arena built at runtime from the engine's basic shapes
(`/Engine/BasicShapes`) and a pawn made of seven capabilities. No `.umap`, no `.uasset`, no template content, so it
builds and runs the same on Unreal Engine 5.8 and 5.9.

## Run it

1. Copy this folder **next to** the plugin, as a plugin of its own: `<Project>/Plugins/CapabilitiesDemo` beside
   `<Project>/Plugins/Capabilities` (a plugin inside another plugin's folder is not found). Enable it in the
   `.uproject` (`{ "Name": "CapabilitiesDemo", "Enabled": true }`) or in **Edit > Plugins > Samples**, and build the
   editor target.
2. Start it on an empty map with the demo's game mode, either way:
   - command line: `UnrealEditor <Project>.uproject "/Engine/Maps/Entry?game=/Script/CapabilitiesDemo.CapDemoGameMode" -game`
   - editor: **File > New Level > Empty Level**, then **World Settings > GameMode Override** `CapDemoGameMode`, and Play.
3. `showdebug capabilities` is on from the start (the game mode types it); type it in the console (`` ` ``) to hide or
   show it again. `capabilities.Dump` logs the same rows to `LogCapabilities`.

| Input | Capability | What it shows |
|---|---|---|
| WASD, left stick | `UCapDemoMoveCapability` | always on; held down while someone else blocks `CapDemo.Capability.Movement` (`bDeactivateWhenBlocked`) |
| Shift held, left shoulder | `UCapDemoSprintCapability` | held input read from the input snapshot (`IsActioning`); requires `CapDemo.State.Grounded` |
| Space, face bottom | `UCapDemoJumpCapability` | a one-shot request; requires `CapDemo.State.Grounded` |
| Q, face right | `UCapDemoDashCapability` | blocks `CapDemo.Capability.Movement` while active: sprint, move and jump stop, the dash itself does not (own claims never block their owner); a stun still ends it |
| E, face top | `UCapDemoEmoteCapability` | request-only, so it **sleeps** between requests; requirements: needs `Grounded`, refuses `CapDemo.State.Stunned`, ends when a stun lands |
| the magenta pad | `UCapDemoStunCapability` | the pad requests it; for 2 s it blocks `CapDemo.Capability.Movement` (a blocker claim) and publishes `Stunned` |
| - | `UCapDemoGroundCapability` | publishes `CapDemo.State.Grounded` while the character walks |

The body colour follows the published tags (blue idle, yellow sprinting, cyan dashing, green emoting, red stunned):
the pawn listens to `OnActiveTagChanged` and never asks a capability. Things to try with `showdebug` on: dash while
sprinting (Sprint turns `blocked` with `blockers=...(CapDemoDashCapability_0)`), emote in the air (`unmet`,
`requirements=missing:CapDemo.State.Grounded`), stand on the pad and press Q and E (both refused).

`capdemo.Tour` plays all of that by itself and logs one `CapDemo tour: PASS|FAIL` line per check; `capdemo.Tour quit`
ends the game afterwards and `shots` saves three screenshots to `Saved/Screenshots`. Headless:
`UnrealEditor <Project>.uproject "/Engine/Maps/Entry?game=/Script/CapabilitiesDemo.CapDemoGameMode" -game -nullrhi -ExecCmds="capdemo.Tour quit"`.

## Read it

| File | |
|---|---|
| `CapDemoMovementCapabilities.h/.cpp` | Ground, Move, Sprint, Jump, Dash, and the shared base with its log lines |
| `CapDemoActionCapabilities.h/.cpp` | Stun (push: a blocker) and Emote (pull: requirements) |
| `CapDemoCharacter.h/.cpp` | composition in the constructor, input made in code and bound with `UCapabilityInputComponent::BindInput` |
| `CapDemoStunPad`, `CapDemoArena`, `CapDemoShapes` | the world: a trigger that requests a capability, shapes, labels, lights |
| `CapDemoGameMode.h/.cpp` | game mode, an Enhanced Input player controller, a HUD with the controls |
| `CapDemoTour.h/.cpp` | the scripted tour |
| `CapabilitiesDemoTests` | `Capabilities.Demo.*`: the same rules in a test world with fixed capability frames |

The tags are native (`CapDemoTags.h`), prefixed `CapDemo.` so they cannot clash with a project's own. The meshes are
loaded by path from `/Engine/BasicShapes`; a cooked build would have to cook them, which this sample does not set up:
it is meant for the editor and `-game` runs.
