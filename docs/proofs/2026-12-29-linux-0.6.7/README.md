# 0.6.7: `InactivePollInterval` staggered and exact, checked on UE 5.9.0 and 5.8.4

Date: 2026-12-29
Machine: AMD Ryzen 7 8845HS, Linux 7.0, UE 5.9.0 and 5.8.4 (each with its bundled clang toolchain), python3
Commit: the 0.6.7 export in this repository's working tree, before it was committed

## Commands

The same as for 0.6.6 ([proof](../2026-12-29-linux-0.6.6/README.md)): `check_plugin.py --strict` on each engine
with a work folder of its own (it builds the editor, Development and Shipping targets of a project holding the plugin
and both samples, runs every `Capabilities.*` test, then `BuildPlugin -StrictIncludes` for the plugin and each
sample), the sample's tour headless on each engine, `Tools/check_headers.py`. For performance, two work projects
built by `check_plugin.py --no-game --no-samples`, one from the 0.6.6 sources (with the new `Perf.Scale` row added so
both builds run the same rows) and one from 0.6.7, run back to back on the same four cores (`taskset -c 6,7,14,15`),
order alternating each round, 7 rounds:

```bash
<5.9.0 root>/Engine/Binaries/Linux/UnrealEditor-Cmd <work>/PluginCheck.uproject -unattended -nullrhi -nosplash \
  -nopause -nosound -stdout \
  "-ExecCmds=Automation RunTests Capabilities.Perf.Scale+Capabilities.Perf.Bench+Capabilities.Perf.Blocks+Capabilities.Perf.Stress;Quit"
```

## Result

- `check_plugin.py --strict` on 5.9.0: `samples: CapabilitiesDemo, CapabilitiesProbe`, `ok build: PluginCheckEditor
  Linux Development, PluginCheck Linux Development, PluginCheck Linux Shipping`, `ok tests [Capabilities.]: 136 of
  136 passed`, then `ok strict` for Capabilities, CapabilitiesDemo and CapabilitiesProbe. Exit 0.
- `check_plugin.py --strict` on 5.8.4: the same samples, three targets and three strict builds; `134 of 134 passed`.
  Exit 0.
- Those runs had 136 and 134 tests, not 137 and 135: the old test `Capabilities.Core.PollInterval` sat beside the new
  group `Capabilities.Core.PollInterval.*`, and the automation framework did not run it. It was renamed
  `Capabilities.Core.PollInterval.SixFrames`, and `check_plugin.py` (without `--strict`; only a test name changed) ran
  again: 137 of 137 on 5.9.0, 135 of 135 on 5.8.4, exit 0 on each.
- `capdemo.Tour` headless (`-nullrhi`) on each engine: `CapDemo tour: done, 17 passed, 0 failed`, exit 0.
- `check_headers.py`: `0 finding(s)`.

### What the new tests pin

`Capabilities.Core.PollInterval.*`, all passing on both engines:

- **ExactFrames.** 4 frames at 60 Hz: the first slot polls, then frames 4, 8 ... 40, so 11 asks and never a gap of
  5 frames. 0.1 s at 30 Hz polls every 3 frames. An interval of one frame or less polls every frame. While dozing the
  capability counts as dozing and as awake. `GetDeactiveDuration()` is exact across skipped frames (41 frames).
  Nothing is asked on a skipped frame.
- **Stagger.** 100 actors are spawned in one frame with a 4-frame interval. Each polls in its first slot, then all
  doze and 25 poll in every frame. A block that compacts (half of the actors removed) keeps every poll frame.
- **WakeEndsDoze.** A dozing twin and an unthrottled twin run under the same script: request (also one from earlier
  in the frame), `Wake()`, wake tag, input press and release, activation. They activate and deactivate in the same
  frames.
- **BlockersAndActive.**
  - A capability held by someone else's blocker does not doze. A release between frames activates it in the next
    slot, with one poll; a release inside the frame activates it in that frame.
  - While active it ticks every frame. A block or a lost requirement ends it in the same frame. Unmet and idle, it
    dozes again.
- **Deterministic.** Two worlds run the same scripted run and poll and activate in the same frames.

### Capabilities.Perf, 0.6.6 against 0.6.7

The table gives medians of `tick avg` (ms) over 7 interleaved rounds. The load average was 1.7 to 3.4 over the runs
(a 16-thread machine with an editor and other sessions open).

| Row | 0.6.6 | 0.6.7 | |
|---|---|---|---|
| Bench 100x8 | 0.016 | 0.017 | +6 % |
| Bench 1000x8 | 0.170 | 0.176 | +4 % |
| Bench 5000x8 | 1.886 | 1.884 | 0 % |
| Scale blocks-0 | 0.580 | 0.567 | -2 % |
| Scale blocks-10 | 0.611 | 0.614 | 0 % |
| Scale blocks-50 | 0.640 | 0.665 | +4 % |
| Scale 1000x20 idle-polled | 0.757 | 0.760 | 0 % |
| Scale 1000x20 request-only | 0.060 | 0.062 | +3 % |
| Scale 200x15 request-only | 0.010 | 0.010 | 0 % |
| Scale 5000x20 request-only | 0.467 | 0.484 | +4 % |
| **Scale 1000x20 interval-polled 4f** (new) | 0.591 | 0.573 | -3 % |
| Stress requirements idle-polled | 0.887 | 0.924 | +4 % |
| Stress requirements + publish churn 10% | 0.932 | 0.971 | +4 % |
| Stress 20 blockers + block churn 10% | 0.964 | 0.978 | +1 % |
| Stress claims, request-only | 0.165 | 0.168 | +2 % |
| Stress request burst every 30 frames | 0.411 | 0.432 | +5 % |
| Stress 5000x20 claims + requirements + churn | 2.065 | 2.080 | +1 % |

All rows are within the spread of repeated runs: single runs of one build vary by 10 to 40 % on this machine at this
load. Two earlier versions of 0.6.7 did not pass:

- **First build: hot loop slower.** The poll-frame test was inlined in the hot loop. In 5-round runs (load 1 to 6),
  `Scale 5000x20 request-only` was +18 to +24 % and blocks-50 up to +32 %. Its PostPhysics and LateUpdate loops,
  which scan almost only sleeping slots, went from 0.021 to 0.030 ms in every round.
- **Second build: cached remainder slower.** The test was moved out of line, and those loops returned to 0.021 ms.
  A version that cached the remainder per stride (no division per slot) was slower on the new row, so it was dropped.
  The loop now reads the mark and goes on for 0 or 1; only a dozing slot calls the test.

**The new row flattens the frame.** In `1000x20 interval-polled 4f`, 1000 actors are spawned in one frame and 10
request-driven capabilities each use a 4-frame interval. In 0.6.6 they all count down together. Medians of p50 and
p95 (ms):

| | p50 | p95 | p95 / p50 |
|---|---|---|---|
| 0.6.6, interval-polled 4f | 0.511 | 0.921 | 1.80 |
| 0.6.7, interval-polled 4f | 0.541 | 0.804 | 1.49 |
| 0.6.6, idle-polled (no interval, every frame alike) | 0.699 | 1.049 | 1.50 |
| 0.6.7, idle-polled | 0.713 | 1.038 | 1.46 |

0.6.7's p95 is 13 % lower, and its p95 / p50 equals the row in which every frame does the same work. The rest is
measurement noise. The average falls little because in this row the ten polled capabilities are cheap.
`PollInterval.Stagger` shows the flat frame exactly: 25 of 100 polls in every frame.

### The host game

The host game now sleeps AI Fire without a fire command and AI Crouch between requests. Both are behind runtime
switches that only the AI pawn turns on; the player's Fire and Crouch still poll. No game capability uses
`InactivePollInterval`. The game's schedule benchmark now has a 100 AI
phase. Medians of 3 runs:

| Map | Before (0.6.6, game unconverted) | After (0.6.7, converted) |
|---|---|---|
| player alone | 0.045 ms (one run's line was lost: 0.045 and 0.040), 24 of 34 awake | 0.044 ms, 24 of 34 awake |
| player and 40 AI | 0.244 ms, p95 0.311, 224 of 354 awake | 0.216 ms, p95 0.243, 144 of 354 awake |
| player and 100 AI | 0.550 ms, p95 0.656, 524 of 834 awake | 0.485 ms, p95 0.559, 324 of 834 awake |

The load average was 1.0 to 3.0 before and 1.8 to 2.9 after. Each AI has two fewer awake capabilities (Fire and
Crouch): 80 of 354 at 40 AI and 200 of 834 at 100 AI. The schedule is about 12 % cheaper.
A game spec runs both conversions polled and converted and compares the per-frame
traces:

- fire: automatic and semi-auto, commands, an unready clock, a command ended in its shot's frame;
- crouch: requests, a press, a slide pose released while flying, a hug, its decline and its end.

## Not checked

- Win64 and Mac were not built. Networking was not run: there is no wire change, and a dozing crumb capability
  decides in the same slot as before.
- Play in the editor was not used. The frame guarantees rest on `Capabilities.Core.PollInterval.*`. The game's AI
  conversions rest on its trace specs and its full suite, not on play.
- Hitches (one long frame) were not measured. By design a long frame no longer brings the next poll forward.
- Dilation: the stride is taken from the dilated delta of the frame in which the capability starts dozing, so the
  poll frames under slow motion follow that frame. There is no test with a changing dilation.
