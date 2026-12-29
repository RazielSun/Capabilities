# 0.6.0 builds alone and passes every test on UE 5.9.0 and 5.8.4; the quick start runs in a clean project

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.6.0 export in this repository's working tree, before it was committed

## Commands

From the root of this repository, once per engine, one after the other (two UnrealBuildTool runs at once collide on
their shared log file), each with a work folder of its own:

```bash
python3 Tools/check_plugin.py --engine <engine root> --work <work>
```

Strict includes (no unity build, no shared PCH), 5.9.0 only:

```bash
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/Capabilities.uplugin -Package=<dir> \
  -StrictIncludes -TargetPlatforms=Linux
```

Then the README quick start, literally, in a copy of the 5.9.0 work project (`PluginCheck.uproject`: the plugin and an
empty game module whose API macro is `PLUGINCHECK_API`):

1. and 2. The four code blocks pasted from the README into the game module; step 4 of the install (`Capabilities`,
   `GameplayTags`, `EnhancedInput`) added to its `Build.cs`.
3. The editor target built; `[/Script/EngineSettings.GameMapsSettings] GlobalDefaultGameMode=/Script/PluginCheck.MyGameMode`
   in `Config/DefaultEngine.ini` (what the Project Settings field writes).
4. and 5. No display was used, so instead of pressing Play: `UnrealEditor PluginCheck.uproject /Engine/Maps/Entry -game
   -nullrhi -ExecCmds="quickstart.run"`, where `quickstart.run` is a console command in the game module (not part of
   the README) that types, through the player controller, `capabilities.Dump` at 2 s, `Dash` at 3 s, and
   `capabilities.Dump` at 3.05 s and 3.5 s.

Getting started section 2: its tags, the stun capability and the two lines for the dash pasted as written, the stun
added to the character with a `Stun` exec function; two runs typed `Stun`, `Dash` (blocked), `capabilities.Dump`,
`Dash` after the stun; and `Dash`, `Stun` 0.1 s later, `capabilities.Dump`, `Dash`.

## Result

- `check_plugin.py` on 5.9.0: `ok build: PluginCheckEditor Linux Development, PluginCheck Linux Development,
  PluginCheck Linux Shipping`, then `ok tests [Capabilities.]: 87 of 87 passed (0 of them skipped themselves), exit 0`.
  The automation filter matches by substring: 85 of the 87 are the plugin's `Capabilities.*` tests, the other two are
  engine tests whose names contain "Capabilities." (`AIAssistant.Toolsets.AgentPluginToolset...`).
- `check_plugin.py` on 5.8.4: the same three targets built, `85 of 85 passed (0 of them skipped themselves), exit 0`;
  the same 85 `Capabilities.*` tests.
- `BuildPlugin -StrictIncludes`: `BUILD SUCCESSFUL` for UnrealEditor, UnrealGame Development and UnrealGame Shipping,
  with no source change. The package holds `README.md`, `LICENSE`, `CHANGELOG.md`, `CONTRIBUTING.md`, `docs/`,
  `Config/FilterPlugin.ini`, `Resources/Icon128.png`, `Samples/` and `Tools/`.
- Quick start (log lines, timestamps removed):

  ```
  quickstart> capabilities.Dump
  LogCapabilities: Capabilities dump: 1 rows, frame serial 3907
  LogCapabilities:   MyCharacter_0/Capabilities [None] MyDashCapability group=Movement order=0 reg=1 active=no (sleeping) duration=2.000 could=yes tags=- blockers=- published=- net=Local/- seq=0 queued=0
  quickstart> Dash
  Dash started
  quickstart> capabilities.Dump
  LogCapabilities:   MyCharacter_0/Capabilities [None] MyDashCapability group=Movement order=0 reg=1 active=yes duration=0.050 ...
  Dash ended after 0.20 s
  quickstart> capabilities.Dump
  LogCapabilities:   MyCharacter_0/Capabilities [None] MyDashCapability group=Movement order=0 reg=1 active=no (sleeping) duration=0.299 ...
  ```

  A first attempt with `-ExecCmds="capabilities.Dump,Dash"` printed `0 rows, frame serial 0`: commands given on the
  command line run before the first frame, when nothing is scheduled yet. Typed in a running game they work as the
  README says; the harness above stands in for typing.
- Getting started section 2: with the stun active, `Dash` printed nothing and the dump showed
  `could=no ... blockers=Capability.Movement(MyStunCapability_0) published=State.Stunned(MyStunCapability_0)`; `Dash`
  after the stun ended ran its full 0.20 s. `Dash` then `Stun` 0.1 s later: `Dash ended after 0.10 s`.

## Not shown

- Win64 and Mac: neither was built for 0.6.0. 5.8.4: `check_plugin.py` only, no strict-includes build or quick start.
- No picture was looked at (`-nullrhi` throughout): that the character moves forward on `Dash` was not observed, only
  the capability's log lines and state. Play in the editor (PIE) was not used.
- Getting started sections 3 to 7 (Enhanced Input, Blueprint tuning, order, tests, networking) were not run in this
  project; the plugin's tests cover input routing and composition.
- No multi-process network run; no cooked game.
