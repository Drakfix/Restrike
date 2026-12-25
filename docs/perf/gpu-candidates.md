# Which work could move to the GPU? (2026-12-23)

**Answer: no SPU job is a good first candidate.** The GPU is only about a third busy, but the jobs that make the main thread wait return their results to the CPU.

**Method:** the DMA commands of the recorded jobs (`--spu-replay` recordings, dense street) show where each job writes. Lane time and waits come from the captures in `spu-wait-profile.md`, taken **before** `SPU_REGIONS`. Only the street was recorded, so a job may write elsewhere in other scenes.

| Job | Lane time, 8c / 4c (of 4.12 / 2.94) | Main thread waits for it, 8c / 4c | Writes to | GPU? |
|---|---:|---:|---|---|
| `e8de8458194f` | 0.94 / 0.74 | 0.45 / 0.27 (`w6` only) | main memory | No: the CPU reads the result in the same frame |
| `50f371dc382d` | 0.82 / 0.46 | about 0.01 | main memory, very little | No: mostly searching, almost no output |
| `2e6aac472eee` | 0.79 / 0.50 | 0.04 / 0.11 | graphics memory, plus an 80-144 byte record per job in main memory | Not now, see below |
| `6cbbde2f1bfc` (animation) | 0.29 / 0.22 | 0.29 / 0.22 | main memory (lists) | No: the CPU needs it |
| `8be4e1baa334` | 0.04 / 0.03 | about 0.02 | graphics memory and atomics | Too small |

**`2e6aac472eee`** looks like the geometry job: each run allocates space with an atomic, writes 1.7-23 KB of data there, and writes a small record that matches a draw command. The amount of data differs per run, so the CPU has to know the result before it can draw. Moving it would need the whole job rewritten as a shader and the draws changed to indirect ones. It would free up to 0.8 lanes, but the main thread hardly waits for it, so 8-core PCs would gain little. It is worth another look only for 4-core PCs.

**What to do instead:** cheaper code for the jobs the main thread does wait for (`e8de8458194f` first), and fewer, larger draws.

## Memory on the dense street

| | MB |
|---|---:|
| Game process, RAM in use | about 4,100 |
| Video memory | about 1,900-2,000 |
| Graphics buffers in system memory | about 2,250 |
| ... of which per-draw constants | 693 |
| Converted-vertex cache (video memory) | 1,536, full, about 45 entries replaced per frame |
