# 0.6.5: the code-only sample builds and passes its checks on UE 5.9.0 and 5.8.4

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.6.5 export in this repository's working tree, before it was committed

## Commands

From the root of this repository, one engine after the other, each with a work folder of its own:

```bash
python3 Tools/check_plugin.py --engine <engine root> --work <work>       # now also builds Samples/*
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/Capabilities.uplugin -Package=<dir> \
  -StrictIncludes -TargetPlatforms=Linux
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/Samples/CapabilitiesDemo/CapabilitiesDemo.uplugin \
  -Dependencies=$PWD/Capabilities.uplugin -Package=<dir> -StrictIncludes -TargetPlatforms=Linux
python3 Tools/check_headers.py
```

Then the sample in each work project (`PluginCheck.uproject`, which holds the plugin and both samples), headless:

```bash
<engine root>/Engine/Binaries/Linux/UnrealEditor <work>/PluginCheck.uproject \
  "/Engine/Maps/Entry?game=/Script/CapabilitiesDemo.CapDemoGameMode" -game -nullrhi -ExecCmds="capdemo.Tour quit"
```

and once on 5.9.0 with real frames: the same with `-RenderOffscreen -ForceRes -resx=1600 -resy=900` instead of
`-nullrhi` and `capdemo.Tour quit shots`.

## Result

- `check_plugin.py` on 5.9.0: `samples: CapabilitiesDemo, CapabilitiesProbe`, `ok build: PluginCheckEditor Linux
  Development, PluginCheck Linux Development, PluginCheck Linux Shipping`, then `123 of 123 passed (0 of them skipped
  themselves)`: the plugin's own 113, the sample's 8 `Capabilities.Demo.*` and two engine tests whose names contain
  "Capabilities.".
- `check_plugin.py` on 5.8.4: the same samples and three targets, `121 of 121 passed`.
- The probe sample (`Samples/CapabilitiesProbe`) had not been built by `check_plugin.py` before; it built on both
  engines with no change. It has no tests and stays inert without `-CapProbe`.
- `BuildPlugin -StrictIncludes` on 5.9.0: `Result: Succeeded` for UnrealEditor Development, UnrealGame Development and
  UnrealGame Shipping, for the plugin and, with `-Dependencies`, for the sample.
- `check_headers.py`: 0 findings.
- New specs (8): `Capabilities.Demo.Arena` (six shapes, player start, pad; the basic shape material has the `Color`
  parameter), `Composition` (seven capabilities; Grounded published; request-driven ones sleep; `showdebug` lines),
  `Sprint.HeldInput`, `Dash.OwnBlock` (the dash blocks `CapDemo.Capability.Movement` and is not blocked by it; Sprint
  and Move are, one frame later since they run before it; both resume), `Stun.BlocksMovement` (through the pad's
  `Stun`), `Stun.EndsDash` (`bBlocked`), `Emote.SleepsAndWakes`, `Emote.Requirements` (`missing:CapDemo.State.Grounded`,
  `present:CapDemo.State.Stunned`, `bRequirementsLost`).
- Headless tour, 5.9.0 and 5.8.4: `CapDemo tour: done, 17 passed, 0 failed`, game exit 0. On 5.9.0 its log, timestamps
  removed, includes:

  ```
  CapDemoDashCapability started
  CapDemoSprintCapability stopped after 1.00 s (blocked by someone else)
  CapDemo tour: Sprint row: blocked  CapDemoSprintCapability  Movement/-1  0.10s  [Movement]  tags=CapDemo.Capability.Movement.Sprint  blockers=CapDemo.Capability.Movement(CapDemoDashCapability_0)  requirements=met
  CapDemo tour: Emote row: unmet  CapDemoEmoteCapability  Gameplay/0  0.65s  [Action]  tags=CapDemo.Capability.Action.Emote  blockers=-  requirements=missing:CapDemo.State.Grounded
  Stun pad: CapDemoCharacter_0 stepped on it, stun requested
  CapDemo tour: Dash row: blocked  CapDemoDashCapability  ActionMovement/0  8.91s  [Movement]  tags=CapDemo.Capability.Movement.Dash  blockers=CapDemo.Capability.Movement(CapDemoStunCapability_0)  requirements=-
  CapDemo tour: PASS Emote refused: CapDemo.State.Stunned is present
  ```

  The pawn walked onto the pad with the engine's character movement and physics (no teleport); the jump left the
  ground (Grounded withdrawn) before the emote request.
- **Pictures** (5.9.0, three frames, looked at, not committed: the HUD's own `showdebug` header names the machine). The
  arena (grey floor and walls, a block, the magenta pad and its label, shadows from the spawned sun) seen from above;
  the pawn a cylinder whose colour follows its published tags (cyan while dashing, green while emoting, red while
  stunned); top left the HUD's `Showing Debug for CapDemoCharacter_0`, then the plugin's lines: while dashing Sprint,
  Move and Jump `blocked` in red with `blockers=CapDemo.Capability.Movement(CapDemoDashCapability_0)`, the dash
  `active` in green, Stun and Emote `sleeping`; while stunned Sprint, Move, Jump and Dash blocked by
  `CapDemoStunCapability_0`, the emote `unmet` in orange with `requirements=present:CapDemo.State.Stunned`. The three
  help lines at the bottom. The sky above the floor rendered black (the spawned sky atmosphere was not visible from
  that camera angle).

In the game the plugin is developed in, the sample is not built (a plugin inside another plugin's folder is not
discovered); its editor build and its `Capabilities.` suite were run after the change and pass.

## Not shown

- Play in the editor (PIE) with the game mode as a level's GameMode Override, and keyboard or gamepad input: the README
  describes both; only the tour's synthetic input (the same `UCapabilityInputComponent` handlers the bindings call)
  was run. The Enhanced Input mapping made in code was built, not pressed.
- A cooked or packaged game (the shapes are loaded by path and are not set up to be cooked).
- Win64 and Mac: not built. 5.8.4: no strict-includes build and no picture. CI builds neither the plugin nor the
  sample (no engine there); it runs the engine-free checks.
