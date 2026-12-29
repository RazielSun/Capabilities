# 0.6.1 builds alone and passes every test on UE 5.9.0 and 5.8.4; benchmarks before and after

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.6.1 export in this repository's working tree, before it was committed

## Commands

As for [0.6.0](../2026-12-29-linux-check-plugin/README.md), one engine after the other, each with its own work folder:

```bash
python3 Tools/check_plugin.py --engine <engine root> --work <work>
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/Capabilities.uplugin -Package=<dir> \
  -StrictIncludes -TargetPlatforms=Linux
python3 Tools/check_headers.py
```

The benchmarks ran in the project the plugin is developed in (editor build, headless, fixed 60 Hz step), once on 0.6.0
and once on 0.6.1, filter `Capabilities.Perf.`.

## Result

- `check_plugin.py` on 5.9.0: `ok build: PluginCheckEditor Linux Development, PluginCheck Linux Development,
  PluginCheck Linux Shipping`, then `ok tests [Capabilities.]: 97 of 97 passed`. As in 0.6.0, two of the 97 are engine
  tests whose names contain "Capabilities."; the plugin's own are 95 (85 in 0.6.0, plus `Core.SelfBlock.*` (6),
  `Core.BlueprintApi.*` (2), `Core.BlueprintDrift.WarnsUnlessOmitted`, `Core.TestWorld.PublicFixture`).
- `check_plugin.py` on 5.8.4: the same three targets built, `95 of 95 passed`.
- `BuildPlugin -StrictIncludes` on 5.9.0: `BUILD SUCCESSFUL` (UnrealEditor, UnrealGame Development and Shipping).
- `check_headers.py`: 0 findings.
- Benchmarks, tick average per frame (one run each, so differences of about 10 % are within run-to-run noise on this
  machine):

  | Row | 0.6.0 | 0.6.1 |
  |---|---|---|
  | Perf.Blocks, 1000x20 idle-polled, 0 blocks per actor | 0.626 ms | 0.614 ms, 0.626 ms |
  | Perf.Blocks, 10 blocks per actor | 0.799 ms | 0.965 ms, 0.885 ms |
  | Perf.Blocks, 50 blocks per actor | 1.713 ms | 1.598 ms, 1.624 ms |
  | Perf.Scale, 1000x20 idle-polled | 0.901 ms | 0.696 ms |
  | Perf.Scale, 1000x20 request-only | 0.065 ms | 0.063 ms |
  | Perf.Scale, 5000x20 request-only | 0.620 ms | 0.637 ms |
  | Perf.Bench, 5000x8 steady | 2.762 ms | 2.789 ms |
  | Perf.Bench, 1000x8 steady | 0.222 ms | 0.224 ms |

  The blocker verdict stays cached per claims generation; the benchmarks claim their blockers once, so the extra
  generation bumps of 0.6.1 (every claimant, not only a tag's first) do not occur in the measured frames. The
  blocks-10 row is the only one above noise in both 0.6.1 runs; it was not investigated further.

## Not shown

- Win64 and Mac: not built. 5.8.4: no strict-includes build.
- The README quick start and the getting-started section 6 example were not compiled or run in a clean project for
  0.6.1 (section 6 is new); the plugin's own specs use the same fixture.
- No Blueprint graph was opened: the Blueprint API is checked through reflection (`ProcessEvent`, a bound dynamic
  delegate), the drift warning with a Blueprint created by the spec.
- No PIE, no picture, no multi-process network run, no cooked game.
