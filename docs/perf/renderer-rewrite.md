# Phase 5: renderer rewrite, feasibility and design

2026-12-22, branch `perf/5-native-renderer`. All numbers are from the dense `street` route on a Ryzen 7 5800X3D and RTX 4060, draw prep on, `LOD_CLASS_SCALE=1.5`.

## Decision

- **Go: replace the shadow-map path.** It is 53-56% of all draws and almost completely uniform. Free shadow draws would give **44 -> 49 FPS**.
- **Go, next: find out why the main thread polls `w2` for 2.2 ms/frame** while no `w2` SPU code runs.
- **Later: colour pass, then a native `w6` draw builder.** The builder is worth less than expected (below).
- **No-go: hooking the game above the SPU draw builder and replacing the whole renderer.** Even with all 3D drawing and the builder's emitters free, the game reaches about 62 FPS.

## Ceilings

Each row removes the work completely, so a real implementation lands below it.

| What is free | FPS | Frame | Main thread waits for SPU | Main thread's own work |
|---|---:|---:|---:|---:|
| Nothing | 44-45 | 23.0 ms | 10.2 | 12.9 |
| Indexed shadow draws | 49 | - | 9.8 | - |
| All indexed draws | 55 | 18.3 ms | 9.8 | 8.4 |
| All indexed draws + the SPU emitters | 62 | 15.9 ms | 7.9 | 8.0 |

- Captures: `20261222-165823-yfqkka20` (`CEILING=1`) and `20261222-170621-qz5jhbq_` (`CEILING=2`), two launches each.
- FPS is fitted from `[HEARTBEAT]` flip counts, standard error 1.2-1.4 FPS. The fit agrees with the per-frame log where both exist (43.9 against 44.3, 48.9 against 49.5). The last two rows differ between launches by up to 7 FPS (57.1 and 52.2; 65.7 and 59.0), so read them as about +/-3.
- The ms columns are means of `[RFBOUND]` windows from `CEILING=2`; the shadow row's wait is from `CEILING=1`.
- The main thread's own work drops 4.5 ms when drawing is free. It does the same work, so this is most likely cores and cache shared with the graphics threads. Not proven.
- The wait on the dense street (`20261222-152721-zvmhpl39`): `w6` 5.1 ms, `w2` 3.5 ms (1.3 running, **2.2 idle polling**), `w9` and other 0.6 ms.

## Who writes the frame

`FIFO_CAPTURE` recorded 18 street frames (3 spots, 6 frames each). Per frame: 11,900-13,800 draws, 620,000-720,000 command words.

| Writer | Words | Draws |
|---|---:|---:|
| SPU job `e8de8458194f` (in `w6`) | 89% | 92-97% |
| No SPU write seen (PPU code or reused buffers) | 8-9% | 0-3% |
| SPU jobs `2e6aac472eee`, `8be4e1baa334` | 2-3% | 3-6% |

`e8de8458194f` walks an array of 12-byte draw items, fetches each item's model part by DMA and calls one of three emitters (`0xC2F8`, `0x9838`, `0xB2C8`). It is ordinary compiled C++ using the SDK's command macros. A native port could be checked byte for byte against the translated job.

## The shadow pass

Depth surface `0xF340000`, 1024 x 1024, no colour writes, three cascades side by side in time (scissor per cascade).

| Property | Value |
|---|---|
| Draws per frame | 6,700-7,700 |
| Sharing one 4-instruction vertex program (matrix multiply) | 96-98% |
| Input | position only, 3 floats; 86% with a 12-byte stride |
| Constants sent per draw | one 4x4 matrix (about 70%), or none (26-29%) |
| Pipelines / pipeline runs | 45-48 / 108-123 |
| Same geometry as in the previous frame | 94-95% |
| Same geometry and matrix | 0% (the cascades follow the camera) |

So the geometry can stay on the GPU, and only a matrix per draw has to move.

**Status 2026-12-22: built and on by default.** Results are in `OPTIMIZATION_LOG.md`, step 5b. Two points differ from the design below: step 1 (the fast decode loop) is not built, so the walker still decodes every packet, and the matrix is a per-instance vertex stream instead of a lookup by draw id. All shadow draws share one depth state (LEQUAL, write on), so order does not matter.

### Design (`SHADOW_BATCH`, default off)

1. **Decode.** While the depth-only 1024 surface is bound, a small loop in the walker reads the few packets these draws use. Any other packet returns to the normal path, with state written back first.
2. **Record.** 16 bytes per draw (geometry id, matrix id, cascade, pipeline) plus a matrix array. No `DrawPrepSnap`, no draw record, no per-draw constant slot.
3. **Geometry.** Positions and indices live in one GPU buffer, keyed like the vertex cache and checked with the existing write watch. A miss uploads once.
4. **Draw.** One `ExecuteIndirect` per pipeline run. The vertex shader reads its matrix by draw id.
5. **Fallback.** Other vertex programs (2-4%), other layouts and anything that discards pixels stay on the existing path. Depth-only draws with a less-equal test do not depend on order, so mixing both paths is safe. Check the depth function and which of the 45-49 pixel programs discard before relying on this.

### Checks and gate

- `SHADOW_BATCH_CHECK=1`: draw the pass both ways into two depth surfaces and compare them. Required: 0 differing texels.
- A/B on the street with `SHADOW_BATCH_PHASE`, normal gate. Expected +3 to +4.5 FPS of the 5 available.
- **Stop** if step 1 alone does not take the shadow share of the walk below 2 ms, or if texels differ for a reason we cannot explain.

## After that

| Step | Ceiling | Note |
|---|---|---|
| `w2` wait | see `spu-wait-profile.md` | Not idle polling: one lane is inside a job run for most of it |
| Colour pass: kept draws | the rest of 49 -> 55 FPS | 370-480 pipelines and about 3,000 texture changes, so much harder than shadows |
| Native `w6` emitters | about 2 ms, 55 -> 62 FPS | Only after the graphics thread is no longer close behind |

Together a realistic target is **55-60 FPS on the dense street**, from 44-46 now. Going well past that needs the main thread's own 8 ms of game code to shrink, which none of these steps touch.

## Tools

- `FIFO_CAPTURE=<folder>`: create `<folder>/go` while playing to record 6 frames. Read them with `python -I tools/fifo_analyze.py <file>`. The files contain game data; never commit them.
- `CEILING=1` or `2` with `PS3_AB=1`: the modes above. The picture is wrong on purpose. Mode 2 also needs this at the top of the three emitters in the generated `spu_recomp_rc.c` of `e8de8458194f` (undo it afterwards):
  `{ extern int rsx_ceiling_no_builder(void); if (rsx_ceiling_no_builder()) { ctx->pc = ctx->gpr[0]._u32[0]; return; } }`
- `[ABFPS]` and `[ABFRAME]` skip frames under 500 draws, so use the flip counts for the no-draw modes.
