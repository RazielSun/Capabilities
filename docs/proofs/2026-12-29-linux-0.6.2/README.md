# 0.6.2 builds alone and passes every test on UE 5.9.0 and 5.8.4; benchmarks against 0.6.1

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.6.2 export in this repository's working tree, before it was committed

## Commands

As for [0.6.1](../2026-12-29-linux-0.6.1/README.md), one engine after the other, each with its own work folder:

```bash
python3 Tools/check_plugin.py --engine <engine root> --work <work>
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/Capabilities.uplugin -Package=<dir> \
  -StrictIncludes -TargetPlatforms=Linux
python3 Tools/check_headers.py
```

The benchmarks ran in the project the plugin is developed in (editor build, headless, fixed 60 Hz step), filter
`Capabilities.Perf.`: three runs on 0.6.1 rebuilt from its commit, then three on 0.6.2, back to back on the same
machine.

## Result

- `check_plugin.py` on 5.9.0: `ok build: PluginCheckEditor Linux Development, PluginCheck Linux Development,
  PluginCheck Linux Shipping`, then `ok tests [Capabilities.]: 106 of 106 passed`. As before, two of them are engine
  tests whose names contain "Capabilities."; the plugin's own are 104.
- `check_plugin.py` on 5.8.4: the same three targets built, `104 of 104 passed`.
- `BuildPlugin -StrictIncludes` on 5.9.0: `BUILD SUCCESSFUL` (UnrealEditor, UnrealGame Development and Shipping).
- `check_headers.py`: 0 findings.
- The plugin's own tests are 104 (95 in 0.6.1, plus `Core.Requirements.*` (9): required tag missing, excluded tag
  present, query, parent matching, lost requirements end the capability in the same frame with
  `bDeactivateWhenRequirementsLost` and not without it, a sleeping request-only and a polled capability, cache
  invalidation on publish edges, the debug column).
- Benchmarks, tick average per frame in ms. The machine was shared with other work during both series (load average
  4 to 8), so single runs vary by about 10 %; the 0.6.1 proof's numbers are shown for reference.

  | Row | 0.6.1 proof | 0.6.1 rebuilt, 3 runs | 0.6.2, 3 runs |
  |---|---|---|---|
  | Perf.Blocks, 1000x20 idle-polled, 0 blocks per actor | 0.614, 0.626 | 0.595, 0.610, 0.648 | 0.540, 0.672, 0.690 |
  | Perf.Blocks, 10 blocks per actor | 0.965, 0.885 | 0.887, 0.896, 0.899 | 1.227, 1.239, 1.260 |
  | Perf.Blocks, 50 blocks per actor | 1.598, 1.624 | 1.610, 1.642, 1.743 | 1.906, 1.909, 1.919 |
  | Perf.Scale, 1000x20 idle-polled | 0.696 | 0.671, 0.679, 0.727 | 0.802, 0.833, 0.949 |
  | Perf.Scale, 1000x20 request-only | 0.063 | 0.065, 0.066, 0.067 | 0.074, 0.074, 0.074 |
  | Perf.Scale, 5000x20 request-only | 0.637 | 0.609, 0.657, 0.677 | 0.699, 0.711, 0.744 |
  | Perf.Bench, 5000x8 steady | 2.789 | 2.837, 2.874, 2.931 | 2.929, 3.049, 3.145 |
  | Perf.Bench, 1000x8 steady | 0.224 | 0.234, 0.234, 0.243 | 0.241, 0.242, 0.266 |

  **0.6.2 is slower on most benchmark rows** although no benchmark capability declares requirements: by the medians,
  Blocks 10 +38 %, Scale idle-polled +23 %, Blocks 50 +16 %, Scale request-only +12 % (1000x20) and +8 % (5000x20),
  Bench +4 to 6 %; Blocks 0 is unchanged. Earlier series of the same day on 0.6.2 (before the changes below) gave
  Blocks 10 at 1.03 to 1.21 ms, so the size of the gap moves with the machine's load. What was tried, each measured three
  times, without a clear change: requirement evaluation out of line (`EvaluateActivationRequirements`, the schedule
  reads one bool `bHasRequirements` first); `FCapabilityTagClaims` kept at its 0.6.1 size (no cached container; the new
  counter fits the padding); the requirement properties moved after the hot fields so the config and hot layout of
  `UBaseCapability` match 0.6.1. Not tried: the remaining difference is that each capability object is about 140 bytes
  larger (two tag containers and a tag query); whether that is the cause was not measured. Recorded as a known issue in
  the roadmap.

## Not shown

- Win64 and Mac: not built. 5.8.4: no strict-includes build.
- The getting-started emote example was not compiled in a clean project; the specs cover the same properties.
- No Blueprint graph or details panel was opened: the new properties were not edited in the editor.
- No PIE, no picture, no multi-process network run, no cooked game.
