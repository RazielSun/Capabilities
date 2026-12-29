# 0.6.4: the 0.6.2 regression found and fixed; every benchmark row faster than 0.6.1

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS (8 cores, 16 MB L3), Linux 7.0, UE 5.9.0 and 5.8.4 (bundled clang), python3. Shared with
other work: load average 1.3 to 2.4 during the series. No `perf` (perf_event_paranoid 4) and no valgrind on the
machine, so the evidence is A/B timing and record layouts from the compiler.
Commit: the 0.6.4 export in this repository's working tree, before it was committed

## Commands

```bash
python3 Tools/check_plugin.py --engine <engine root> --work <work>          # 5.9.0, then 5.8.4
<5.9.0 root>/Engine/Build/BatchFiles/RunUAT.sh BuildPlugin -Plugin=$PWD/Capabilities.uplugin -Package=<dir> \
  -StrictIncludes -TargetPlatforms=Linux
python3 Tools/check_headers.py
```

Benchmarks ran **outside** the game: one `check_plugin.py` project per version (0.6.1, 0.6.3 and 0.6.4 from their
sources, editor Development), `UnrealEditor-Cmd -nullrhi` with `Automation RunTests
Capabilities.Perf.Scale+Capabilities.Perf.Blocks+Capabilities.Perf.Bench`, pinned with `taskset -c 6,7,14,15`, versions
interleaved run by run (ABC, CBA, ...), 5 runs each; numbers are medians of the tick average per frame in ms. Record
layouts come from clang's `-fdump-record-layouts` with the build's own response file.

## Root cause

0.6.2 appended the requirements properties (two tag containers, a tag query, a bool: 144 bytes) to `UBaseCapability`.
Two things followed, neither of them the requirements logic:

- A subclass's first fields moved 144 bytes away. `UCapBench::bWant`, read by `ShouldActivate` every poll frame, sat at
  offset 424 in 0.6.1, on the same cache line as the blocker cache (`BlockCacheGeneration` at 412); in 0.6.3 it is at
  569, a line of its own. A polled capability with blockers on its component touched one line more.
- The object grew from 440 to 584 bytes (allocator bin 448 to 640): more memory per capability for the large rows.

Proof, all four built from source and run in the same interleaved series:

| Row | 0.6.1 | 0.6.3 | 0.6.1 + a 144-byte pad at the end of `UBaseCapability` (no other change) | 0.6.3 with the requirements moved before the blocker cache |
|---|---|---|---|---|
| Bench 5000x8 | 2.804 | 2.974 | 2.965 | 3.293 |
| Bench 1000x8 | 0.225 | 0.239 | 0.236 | 0.229 |
| Blocks 10 per actor | 1.009 | 1.088 | 1.104 | 1.043 |
| Blocks 50 per actor | 1.736 | 1.859 | 1.821 | 1.733 |
| Blocks 0 per actor | 0.612 | 0.646 | 0.677 | 0.526 |
| Scale 1000x20 idle-polled | 0.695 | 0.856 | 0.686 | 0.750 |

The padded 0.6.1 reproduces 0.6.3 on the rows that regressed (Bench, Blocks 10 and 50), with none of the 0.6.2 code.
Moving the fields back next to each other fixes Blocks 50 and 0 but makes Bench 5000x8 worse: the cost is where the
fields fall, so 0.6.4 lays the hot path out on purpose instead of moving one block.

## What the frame costs (0.6.3 against 0.6.4)

`FCapabilityScheduleStats::LastSectionMs` (new in 0.6.4) splits each frame; the benches log it as `PHASES`. 0.6.3 here
is 0.6.3 with only the section stats added (one run each; 0.6.4 from the final series):

| Row | Section | 0.6.3 | 0.6.4 |
|---|---|---|---|
| Stress 5000x20 claims + requirements + churn | ClaimPrune | 1.813 | 0.659 |
| | Slots (three phases) | 1.220 | 0.997 |
| | Prerequisites | 0.304 | 0.167 |
| Bench 5000x8 | ClaimPrune | 0.850 | 0.195 |
| | Slots | 1.936 | 1.346 |
| | Prerequisites | 0.297 | 0.156 |
| Blocks 50 per actor | ClaimPrune | 0.680 | 0.033 |
| | Slots | 1.141 | 0.542 |
| Scale 1000x20 idle-polled | Slots | 0.809 | 0.555 |
| Scale 5000x20 request-only | Slots | 0.420 | 0.269 |
| | Prerequisites | 0.142 | 0.096 |

The two bottlenecks were the claim prune (every claim of every component each frame: a map walk, a weak-pointer check
and a heap array per claim) and cache misses in the slot loop (about ten lines per polled capability: the object, its
`GUObjectArray` item for `IsValid`, three lines of its component, its actor). Mutations, NetPre and NetPost stay under
0.001 ms in all rows (no networked components in the benches).

## Fixes, one commit each

1. Claims are pruned by distinct instigator (`FCapabilityTagClaims` keeps its claimants with counts); the maps are
   walked only when one of them is gone.
2. Hot-path layout: `CapabilityTags`, the component and owner pointers, the request serials, durations, poll interval,
   cache generations, net mode and per-frame flags fill bytes 48 to 160 of the capability; the component's
   `bEndingPlay`, `bNetworked` and the claims' generations sit together; `IsNetworked()` inline; an own capability's
   blocker verdict compares the generation without looking into the claim map; the slot loop tests
   `RF_MirroredGarbage` instead of `IsValid`.
3. The two component sweeps use the same flag test; the movement search compares the component count first.

## Result

- `check_plugin.py` on 5.9.0: the three targets built, `115 of 115 passed` (the plugin's own 113 and two engine tests
  whose names contain "Capabilities."). New: `Perf.Stress`, `Core.Tags.Cleanup.PruneChecksEveryClaimant`.
- `check_plugin.py` on 5.8.4: the three targets built, `113 of 113 passed`.
- `BuildPlugin -StrictIncludes` on 5.9.0: `BUILD SUCCESSFUL` (UnrealEditor, UnrealGame Development and Shipping).
- `check_headers.py`: 0 findings.
- Benchmarks, UE 5.9.0, 5 interleaved runs each, medians in ms (5.8.4: 0.6.4 alone, 3 runs):

  | Row | 0.6.1 | 0.6.3 | 0.6.4 | 0.6.4 vs 0.6.1 | 0.6.4 on 5.8.4 |
  |---|---|---|---|---|---|
  | Perf.Blocks, 0 blocks per actor | 0.662 | 0.769 | 0.530 | -20 % | 0.587 |
  | Perf.Blocks, 10 blocks per actor | 0.882 | 1.035 | 0.573 | -35 % | 0.593 |
  | Perf.Blocks, 50 blocks per actor | 1.726 | 1.907 | 0.629 | -64 % | 0.602 |
  | Perf.Scale, 1000x20 idle-polled | 0.730 | 0.811 | 0.603 | -17 % | 0.832 |
  | Perf.Scale, 1000x20 request-only | 0.066 | 0.068 | 0.057 | -14 % | 0.057 |
  | Perf.Scale, 200x15 request-only | 0.010 | 0.011 | 0.009 | -10 % | 0.009 |
  | Perf.Scale, 5000x20 request-only | 0.708 | 0.653 | 0.447 | -37 % | 0.466 |
  | Perf.Bench, 100x8 steady | 0.021 | 0.021 | 0.016 | -24 % | 0.016 |
  | Perf.Bench, 1000x8 steady | 0.229 | 0.232 | 0.164 | -28 % | 0.162 |
  | Perf.Bench, 5000x8 steady | 2.771 | 2.996 | 1.714 | -38 % | 1.773 |

- `Capabilities.Perf.Stress` (new; 0.6.3 is 0.6.3 with the spec and the section stats added, 4 runs; 0.6.4 3 runs):

  | Case | 0.6.3 | 0.6.4 | 0.6.4 on 5.8.4 |
  |---|---|---|---|
  | requirements on every request-driven capability, idle-polled | 1.139 | 0.807 | 0.937 |
  | the same + 10 % of actors toggle a published tag per frame | 1.123 | 0.838 | 0.858 |
  | 20 blockers from 7 instigators + 10 % block churn per frame | 1.735 | 0.848 | 1.054 |
  | claims made by active capabilities, request-only, 4 requests/actor/s | 0.220 | 0.158 | 0.162 |
  | request burst (every actor, every ability) every 30 frames | 0.524 | 0.359 | 0.376 |
  | 5000x20: claims + requirements + publish and block churn | 3.387 | 1.823 | 1.884 |

- In the game the plugin is developed in, a map spec of its own (40 rifle enemies with AI, editor
  build, one run): 354 capabilities, all awake, 0.281 ms per frame, of it 0.205 ms in the PostPhysics slots.

## Not shown

- No profiler sample: `perf` is not permitted on the machine and valgrind is not installed; the cache-line account is
  inferred from the record layouts and the A/B numbers, not from counters.
- 0.6.1 and 0.6.3 were not run on 5.8.4; the 5.8.4 column is 0.6.4 alone. Its idle-polled row (0.832) is above the
  5.9.0 one and was not investigated.
- The game spec has no 0.6.3 counterpart (it reads the 0.6.4 section stats).
- Win64 and Mac: not built. No network run (no networked component in any benchmark; the wire format is unchanged).
