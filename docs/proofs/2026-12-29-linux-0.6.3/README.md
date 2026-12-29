# 0.6.3 builds alone and passes every test on UE 5.9.0 and 5.8.4; `showdebug capabilities` seen on screen

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.6.3 export in this repository's working tree, before it was committed

## Commands

As for [0.6.2](../2026-12-29-linux-0.6.2/README.md), one engine after the other, each with its own work folder:

```bash
python3 Tools/check_plugin.py --engine <engine root> --work <work>
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/Capabilities.uplugin -Package=<dir> \
  -StrictIncludes -TargetPlatforms=Linux
python3 Tools/check_headers.py
```

In the project the plugin is developed in (editor build, headless, fixed 60 Hz step): `Capabilities.Perf.` once, and a
picture of a game process (`-game -RenderOffscreen`, 1920x1080, a level with the player's character) with
`showdebug capabilities` given on its command line.

## Result

- `check_plugin.py` on 5.9.0: `ok build: PluginCheckEditor Linux Development, PluginCheck Linux Development,
  PluginCheck Linux Shipping` (the new `CapabilitiesDebugger` module included, empty in Shipping), then
  `113 of 113 passed`: the plugin's own 111 and two engine tests whose names contain "Capabilities.".
- `check_plugin.py` on 5.8.4: the same three targets built, `111 of 111 passed`.
- `BuildPlugin -StrictIncludes` on 5.9.0: `BUILD SUCCESSFUL`.
- `check_headers.py`: 0 findings.
- New tests (7): `Core.DebugView.TextLinesFromRows` (the exact lines and kinds for hand-made rows),
  `TextLinesFilterAndEmpty`, `LiveRowsKindsAndColumns` (active, blocked with its Blockers column, unmet with its
  Requirements column, sleeping, idle from a ticked world), `CollectActorAndTarget`, `ShowDebugRegistered`;
  `Debugger.CategoryRegistered` (the category has a Gameplay Debugger slot) and `Debugger.CategoryLines` (its lines
  are the text lines with colour tags).
- Benchmarks, one run, tick average per frame in ms, load average 4 to 5.6 (other work on the machine). Nothing on the
  schedule's path changed; the rows sit inside the 0.6.2 series:

  | Row | 0.6.2, 3 runs | 0.6.3, 1 run |
  |---|---|---|
  | Perf.Blocks, 0 blocks per actor | 0.540, 0.672, 0.690 | 0.675 |
  | Perf.Blocks, 10 blocks per actor | 1.227, 1.239, 1.260 | 0.957 |
  | Perf.Blocks, 50 blocks per actor | 1.906, 1.909, 1.919 | 1.845 |
  | Perf.Scale, 1000x20 idle-polled | 0.802, 0.833, 0.949 | 0.669 |
  | Perf.Scale, 1000x20 request-only | 0.074, 0.074, 0.074 | 0.068 |
  | Perf.Scale, 5000x20 request-only | 0.699, 0.711, 0.744 | 0.688 |
  | Perf.Bench, 5000x8 steady | 2.929, 3.049, 3.145 | 3.030 |
  | Perf.Bench, 1000x8 steady | 0.241, 0.242, 0.266 | 0.236 |

  Lower numbers than 0.6.2 on some rows are the machine, not this release: one run, a shared machine, no code on that
  path. The 0.6.2 regression stays a known issue.
- **Picture.** The game frame showed the HUD's header ("Showing Debug for <the player's character>") followed by the
  plugin's lines: `Capabilities: 34 rows, 11 active, frame 899`, the owner line with `published=`, then one line per
  capability in schedule order (`active  MovementCapability  BeforeMovement/0 ...  blockers=-  requirements=-`,
  `idle  SprintCapability ... requirements=met`), active rows green, idle ones white. A first run with the command
  given before the character existed showed `Capabilities: SpectatorPawn_0 has no capability component`: the HUD keeps
  its target from when `showdebug` was turned on until that actor is gone.

## Not shown

- The Gameplay Debugger category was not seen on screen (no picture with the debugger open); its registration and its
  lines are tested. No blocked, unmet or sleeping row was seen on screen; their colours come from tested kinds.
- PageUp / PageDown and reticle targeting, a networked game, a dedicated server.
- Win64 and Mac: not built (the Win64 record needs the author's Windows machine). 5.8.4: no strict-includes build.
