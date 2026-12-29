# 0.6.6: wake sources and same-frame requests, checked on UE 5.9.0 and 5.8.4

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.6.6 export in this repository's working tree, before it was committed

## Commands

The same as for 0.6.5 ([proof](../2026-12-29-linux-0.6.5/README.md)): `check_plugin.py` on each engine with a work
folder of its own, `BuildPlugin -StrictIncludes` on 5.9.0 for the plugin and (with `-Dependencies`) the sample,
`Tools/check_headers.py`. For performance, two work projects built by `check_plugin.py --no-game --no-samples`, one
from the 0.6.5 sources and one from 0.6.6, run back to back on the same four cores (`taskset -c 6,7,14,15`), order
alternating each round:

```bash
<5.9.0 root>/Engine/Binaries/Linux/UnrealEditor-Cmd <work>/PluginCheck.uproject -unattended -nullrhi -nosplash \
  -nopause -nosound -stdout "-ExecCmds=Automation RunTests Capabilities.Perf.<Scale|Blocks|Bench|Stress>;Quit"
```

## Result

- `check_plugin.py` on 5.9.0: `samples: CapabilitiesDemo, CapabilitiesProbe`, `ok build: PluginCheckEditor Linux
  Development, PluginCheck Linux Development, PluginCheck Linux Shipping`, then `132 of 132 passed (0 of them skipped
  themselves)`: the plugin's own 122 (113 and the 9 new `Capabilities.Core.Wake.*`), the sample's 8 and two engine tests
  whose names contain "Capabilities.".
- `check_plugin.py` on 5.8.4: the same samples and three targets, `130 of 130 passed`.
- `BuildPlugin -StrictIncludes` on 5.9.0: `Result: Succeeded` for UnrealEditor Development, UnrealGame Development and
  UnrealGame Shipping, for the plugin and, with `-Dependencies`, for the sample.
- `capdemo.Tour` headless (`-nullrhi`) on each engine: `CapDemo tour: done, 17 passed, 0 failed`.
- `check_headers.py`: `0 finding(s)`.
- `Capabilities.Core.Wake.EquivalenceSoak`: 1200 frames, a polled and a sleeping twin under the same scripted tags,
  blocks, presses and releases activate and deactivate in the same frames; the sleeping twins were asked
  `ShouldActivate` 679 times against 1057 and spent 1644 of 4800 twin-frames asleep.

### Capabilities.Perf, 0.6.5 against 0.6.6

Medians of `tick avg` (ms); Scale and Bench from 5 interleaved rounds, Blocks and Stress from 8. Load average 1.3 to
2.6 over the runs (a 16-thread machine; an editor and other sessions were open). 0.6.5 changed no core code against
0.6.4, so these rows also stand against 0.6.4.

| Row | 0.6.5 | 0.6.6 | |
|---|---|---|---|
| Bench 100x8 | 0.016 | 0.016 | 0 % |
| Bench 1000x8 | 0.165 | 0.169 | +2 % |
| Bench 5000x8 | 1.744 | 1.806 | +4 % |
| Scale 1000x20 idle-polled | 0.687 | 0.688 | 0 % |
| Scale 1000x20 request-only | 0.057 | 0.058 | +2 % |
| Scale 200x15 request-only | 0.009 | 0.009 | 0 % |
| Scale 5000x20 request-only | 0.494 | 0.434 | -12 % |
| Blocks 0 | 0.531 | 0.523 | -2 % |
| Blocks 10 | 0.569 | 0.591 | +4 % |
| Blocks 50 | 0.651 | 0.628 | -4 % |
| Stress requirements idle-polled | 0.887 | 0.883 | 0 % |
| Stress requirements + publish churn 10% | 0.935 | 0.964 | +3 % |
| Stress 20 blockers + block churn 10% | 1.024 | 0.892 | -13 % |
| Stress claims, request-only | 0.162 | 0.153 | -5 % |
| Stress request burst every 30 frames | 0.400 | 0.391 | -2 % |
| Stress 5000x20 claims + requirements + churn | 1.916 | 1.967 | +3 % |

Every row is within the spread of repeated runs (single runs of one build vary by 10 to 40 % on this machine at this
load). The first build of 0.6.6 stored wake sources as two tag containers in every capability and put the wake index's flag
after the component's network fields; a first 5-round A/B had Scale and Stress rows 13 to 50 % slower (load 1.7 to
2.9). Wake sources are now virtual getters (no memory per capability) and the flags sit in padding of a line a tag
edge touches anyway; a component without wake sources tests one bool per edge.
None of the Perf rows declare wake sources, so they measure what an unconverted host pays.

### The host game

One single-player game converted its capabilities where the result is the same as polling (Walk, Dash, Melee and the
player's Slide wake on input; death, downed and three state cameras on tags; the health display and the effect driver
on `Wake()`; two runtime switches). Its schedule benchmark, median of 3 runs, load average 1.7 to 3.7:

| Map | Before (0.6.5) | After (0.6.6, converted) |
|---|---|---|
| player alone | 0.046 ms, 34 of 34 capabilities awake | 0.039 ms, 24 of 34 awake |
| player and 40 AI | 0.252 ms, 274 of 354 awake | 0.233 ms, 224 of 354 awake |

## Not checked

- Win64 and Mac were not built. Networking was not run (no wire change; requests of crumb capabilities keep their
  path).
- Play in the editor was not used; the timing guarantees rest on `Capabilities.Core.Wake.*`.
