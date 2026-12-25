# `w6` profile on the dense street (2026-12-22)

**Method:** `tools/auto_route.py -- --lanes` (built-in lane counters) and `tools/lane_sample.py` (samples the lane threads from outside, about 75 s). Captures `20261222-155117-o40zxxeb` (counters) and `20261222-155830-5kr434xs` (sampler). The first two sampler versions counted sleeping or yielding lanes as busy; their numbers are not used. The final one agrees with `LANECONC`: one lane active in 37% of the wait against 38-42%.

## Lane counters

- 266-313 us per busy run, on-CPU 95-96% of the wall time, no waiting for a core.
- DMA 11-12%, atomics 2%, channel reads and writes 3%, interpreter **0%**.
- While the main thread waits on `w6`: 1 lane active 37%, 2 lanes 13%, 3 lanes 8%, 4 lanes 12%, 5 lanes 30%.

## Where active lanes spend the time while the main thread waits

| Code | Share of active samples |
|---|---:|
| `jobmod_e8de8458194f` | 62% |
| Runtime DMA and channel calls (`mfc_do_transfer` with its copies, `spu_wrch`, `mfc_channel_write`, `spu_rdch`) | 22% |
| `jobmod_8be4e1baa334` | 6% (35% when only one lane runs) |
| `pm_wwsjob` | 4% |

`jobmod_50f371dc382d` runs mostly when the main thread is not waiting, and `jobmod_2e6aac472eee` is not among the top modules. The plan named both as targets.

## Inside `jobmod_e8de8458194f`

| Instruction kind | Share |
|---|---:|
| Compute | 37% |
| Host stack | 18% |
| Register save and reload to `ctx` | 17% |
| Branches and tests | 12% |
| Local store access | 8% |
| Per-hop checks and `ctx` fields | 6% |
| Rebuilding split registers | 1% |

The time is flat across functions: the largest is 8%. About 25% is overhead that better code generation could remove, which is at most about 1 ms/frame. The compiler already merges many blocks through tail-call inlining, so whole-function regions would gain less than the roadmap's 40-60%.

## Next candidates

1. **DMA and channel calls (22%).** One runtime path shared by every module.
2. **The one-lane part of the wait (37%).** Find out whether `jobmod_8be4e1baa334` is a serial step or an unbalanced last job.
3. **Region codegen for `jobmod_e8de8458194f`.** Most work, at most about 1 ms.
