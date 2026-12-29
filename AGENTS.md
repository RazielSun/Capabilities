# AGENTS.md — Capabilities

Rules for a coding agent working inside the Capabilities plugin. A host project's own
`AGENTS.md` / `CLAUDE.md` rules apply on top of these.

- **No host includes.** The plugin never includes a host project's headers, gameplay tags or
  types, nor Slate, ImGui or editor headers. Runtime depends only on `Core`, `CoreUObject`,
  `Engine`, `GameplayTags` and `EnhancedInput`. The optional `CapabilitiesDebugger` module adds only the engine's
  `GameplayDebugger` (through `SetupGameplayDebuggerSupport`), and its code stays behind `WITH_GAMEPLAY_DEBUGGER_MENU`.
- Debug views cost nothing while hidden: `showdebug capabilities` is a hook the HUD calls only while shown, compiled out
  of Shipping; no debug code on the schedule's path.
- **Only the core lives here.** Concrete capabilities (movement, weapons, cover, …), their tags
  and debug UI belong to the host. A new type enters the plugin only when it is game-agnostic.
- **Native behaviour, no Blueprint hooks.** `UBaseCapability` stays `EditInlineNew` and
  `DefaultToInstanced` but not `Blueprintable`; lifecycle hooks are C++ virtuals.
- **Renaming or moving a reflected type needs a CoreRedirect** in the host's config, or authored
  Blueprints silently lose their capability data.
- Console names use the `capabilities.` prefix.
- Networking: a `Crumb` capability decides only on the control side; remote sides must not read input or local
  state in `OnActivated` - put what they need in `PreActivation` params. Blocks set in OnActivated are reproduced
  by replay; blocks from outside go through `NetBlockCapabilities`.
- An actor that raises crumbs in the frame it dies must die through `DestroyOwnerAfterCrumbs()` /
  `TearOffOwnerAfterCrumbs()`: the engine refuses RPCs from an actor after `Destroy()`/`TearOff()`.
- Test-only command-line hooks go through `CapabilityTestHooks.h` and stay behind `CAPABILITIES_TEST_HOOKS`
  (compiled out of Shipping).
- Verify network changes with `Tools/net_win64.ps1` (multi-process + compare tool), not
  only single-process PIE. Run them from PowerShell: Git Bash rewrites `/Game/...` map arguments into file paths.
  Every run ends with a quiesce + state dump; `net_compare.py` requires identical crumb state on all processes.
  Use `-Port` when two runs overlap (default 7777).
- Projects without demo code use `Samples/CapabilitiesProbe` (`-CapProbe`, `-Probe` in the net script); it is a
  separate test plugin, never a dependency of `Capabilities`.
- `Samples/CapabilitiesDemo` is the learning sample: a plugin of its own, code only (engine basic shapes, no `.umap` or
  `.uasset`), tags under `CapDemo.`, tests `Capabilities.Demo.*`; `check_plugin.py` builds every `Samples/` plugin. Keep
  its README, `capdemo.Tour` and its specs in step with what it shows.
- Request-driven capabilities (abilities, actions) set `bActivatesOnRequestOnly`: they sleep while idle. Press-driven
  and state-driven ones declare wake sources (`GetWakeInputTags`, `GetWakeTags`, `bSleepsUntilWoken`) only where the
  result equals polling (contract.md *Sleeping*); anything else that changes a sleeper's verdict calls the public
  `UBaseCapability::Wake`. Wake and request timing is held by `Capabilities.Core.Wake`.
- The batch wire format lives in `CapabilityWire.cpp`; change it together with `Capabilities.Core.NetWire` and
  check `Capabilities.Perf.WireSize` before/after. Capabilities travel by crumb-table index: never change a
  component's crumb capabilities on one machine only.
- Performance changes are measured, not assumed: `Capabilities.Perf` (Scale, Blocks, Bench) before and after, and a
  probe traffic run (`net_win64.ps1 -Probe -Extra "-CapProbeStress=30"`) for network changes.
- Tests live in the `CapabilitiesTests` module (`Capabilities.Core`, `Capabilities.Net`, `Capabilities.Perf`, `Capabilities.Debugger`); test-only tags go in
  `Source/CapabilitiesTests/Tags/CapabilitiesTests.ini` (registered by the specs, never from `Config/Tags`: hosts must not see them).
- Server-side checks of client crumbs live in `FCapabilityServerRelay` (plain data, `Capabilities.Core.ServerRelay`); trust
  modes: Validated (default) and Trusted (`NetTrust`, `capabilities.Net.Trusted`). A wire format change bumps
  `CapabilityWire::Version`.
- `net_win64.ps1` and `probe_win64.ps1` need `CAP_HOSTS_ROOT` (the folder holding host projects) and optionally
  `CAP_OUT_ROOT`. Tests run with `Tools/cap_test.sh` / `Tools/cap_test_win64.ps1` inside a project, or
  `python3 Tools/check_plugin.py --engine <root>` on the plugin alone.
- The behaviour contract is `docs/contract.md`; networking is `docs/networking.md` (experimental). Change them with the code.
