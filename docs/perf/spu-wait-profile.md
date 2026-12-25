# Why the main thread waits for SPU jobs (2026-12-22)

> **Corrected on 2026-12-23:** the `w2` wait below (animation, later listed as `w16`) is mostly the main thread's own code, not job work. See the end of section 18 in `OPTIMIZATION_LOG.md`. The `w6` part still holds.

**Question:** is the wait real job work, or threads spinning? **Answer: real work.** Removing spinning would gain almost nothing. The jobs themselves must get cheaper, starting with the ones that run alone.

**Method:** the game's own counters on the dense street, `LANEPROF=1 LANECONC=1 LANECPU=1 SPURS_PMTIME=1` (`Bench inFamous.cmd` now accepts these from the environment). Five 10 s windows each. Captures `20261222-202550-f2fiiy4d` (8c/16t, 51.4 FPS) and `20261222-202927-7n2kcxa0` (`PS3_AFFINITY=FF`, 4c/8t, 34.9 FPS). The counters and a second program sampling the threads were running, so the FPS here are not benchmark results.

## Where the wait goes

| Per frame | 8c/16t | 4c/8t |
|---|---:|---:|
| Main thread waiting for SPU jobs | 9.8 ms | 17.7 ms |
| ... while exactly one lane of the awaited workload is inside a job run | **5.3 ms (55%)** | **12.2 ms (69%)** |
| ... while no lane is inside a run (wake-up delay, scheduling) | 0.2 ms | 1.1 ms |
| Lane time spent in runs that found work | 94.6% | 98.5% |
| SPU work per frame, all workloads (wall time of those runs) | 111 ms | 132 ms |

- The waited total matches the separate task-wait counter: 9.8 against 9.9 ms on 8 cores, 17.7 against 16.6 ms on 4.
- Lane time in one window (6.57 cores) matches the CPU cycles Windows counted for the same threads in the same run (6.55 cores). Little CPU time is left outside job runs.
- Most of the time outside productive runs is the audio workload `w3` polling on 8 cores. Its settings must not change.
- On 4 cores a lane can be inside a run but without a core: busy runs were on a CPU 81-98% of the time for most workloads, 45% for `w5`. So the 132 ms include some waiting for a core.

## By workload (ms of lane time per frame)

| | w0 | w1 | w2 | w3 audio | w5 | w6 | w7 | w8 | w9 |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 8c/16t | 4.9 | 25.8 | 6.3 | 9.7 | 6.4 | 25.7 | 5.5 | 8.6 | 17.1 |
| 4c/8t | 5.8 | 26.9 | 6.7 | 16.3 | 11.4 | 28.1 | 6.1 | 10.0 | 18.6 |

Waits that matter:

| | 8c/16t waited | one lane only | 4c/8t waited | one lane only |
|---|---:|---:|---:|---:|
| `w6` | 4.8 ms | 2.0 ms | 6.3 ms | 3.5 ms |
| `w2` | 3.9 ms | 2.8 ms | 7.2 ms | 6.3 ms |

**`w2` is not idle polling,** as earlier notes assumed: one lane is inside a run for most of that wait. Waits that cannot be attributed to a workload are also counted as `w2` (`TASKWAIT_W16_WID=2`), so part of it may belong elsewhere.

## Inside the runs

79-92% is translated SPU code (70-86% for `w3`), 2-13% DMA, about 3-11% atomics and channel calls (up to 18% for `w3`), 0% backoff. In the one job profiled so far (`e8de8458194f`, see `w6-profile.md`) about 25% of the instructions are translation overhead: saving and reloading registers and checks at every jump.

## What follows

1. **Name the jobs that run alone during the `w2` and `w6` waits.** Needs a small counter inside the game, per job module.
2. **Better code for those jobs first, then for all of them.** Translate whole regions so registers stay in the CPU between blocks. If the 25% held for every job and could all be removed, SPU work would fall by up to about 28 ms per frame on 8 cores. That is a ceiling, not a forecast.

## Result (same day)

`LANEJOB=1` named the jobs that run alone: `6cbbde2f1bfc` in `w2` (59% of that time on 8 cores, 55% on 4), then `e8de8458194f`, `8be4e1baa334` and `50f371dc382d` in `w6`. So the `w2` wait is real animation work. Captures `20261222-204031-7hst6r7x` and `20261222-204347-q_4dzldx`.

Both steps above are done for the modules that matter most: `SPU_REGIONS`, +3.22 FPS on 8 cores and +2.23 on 4. See section 11 of `OPTIMIZATION_LOG.md`.

## Not reliable: sampling lanes from outside

A sampler that suspends threads (state snapshot, or blind) placed most lane time in `NtWaitForAlertByThreadId`, but Windows counted that time as user code and the in-game counters as job runs. The cause is unknown. It was not added to `tools/`. Treat module shares from `tools/lane_sample.py`, including those in `w6-profile.md`, as provisional until the in-game counter confirms them.
