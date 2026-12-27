# Using dombom645's work: port parts, or start from their version? (2026-12-25)

dombom645 allowed the use of their code: https://github.com/dombom645/inFAMOUSreborn-tuned/issues/1. Credit: README and every commit that uses it.

**Status (2026-12-25):** way B was chosen. The branch is `next/tuned-base`, from `tuned/main` (`e37695a`), in its own folder. `main` stays as it is until the user has played the new version and is happy with it.

## Facts

- Both forks start from the same commit of the original, `06a6555`, and theirs is two commits on top of it (`dd1cc3e`, `e37695a`; remote `tuned`).
- Changed since then: theirs 361 files, ours 116, both 34. A trial merge (`git merge-tree`) conflicts in 24 files, most of all in `rsx_d3d12_backend.c` (58 places).
- Speed, measured with `dd1cc3e` on our street: theirs 129-134 FPS, ours 83 (2026-12-24) and 91-94 now. CPU time per frame 79 ms against 110 (2026-12-24). `e37695a` builds here without errors, and all 184 generated files match its lock file. Its speed is not measured yet.
- Their own numbers are from the plaza at the start, a lighter place than our street.
- **Origin of the code:** both commits are dombom645's. Marked as coming from elsewhere: AMD FSR 1.0 (MIT) and `ps3_ftrace.h` from SamiEnazi/infamous2-port (MIT). Keep both notices. Only marked origins can be seen this way.
- Their README says the first 9 missions and most side missions of the first island were played, on an Evil playthrough, and that the game froze once for an unknown reason.

## Part by part

| Area | Theirs | Ours | Take |
|---|---|---|---|
| Helper jobs (SPU) | by hand, 12 job modules, the job manager and plugins | generated regions, one job by hand | theirs |
| Main thread | by hand (`main_*.h`) | generator changes only | theirs, then try ours on top |
| Command walker, scenery, shadows | `WALK_FAST`, `SHADOW_LISTS`, `PIC_LISTS`, `CHUNK_PAR` | `GCM_LANE`, `DRAWPREP_ASYNC`, `SHADOW_BATCH` | theirs; both rewrote the same code, they cannot run together |
| Animation pass | `ANIM_PAR` | `ANIM_PAR` | theirs |
| City loading | `zone_load.cpp` | none | theirs |
| Unchanged textures | `TEX_WW` | `TEX_WW`, `TEX_VQ` | theirs, then test whether `TEX_VQ` still helps |
| New shaders | `PSO_PREP`, built before the start | `PSO_ASYNC`, `SHC_SLIM`, built while playing | both, they complement each other |
| Generated main-thread code | none like it | `PORT_PPU_LIVE`, `PORT_PPU_STACK` | ours; the same tool was changed on both sides (3 places) |
| Input delay | none found | `FLIP_HAND`, `FRAME_PARTS`, `PRESENT_BUFFERS` | ours |
| Anti-aliasing | FSR 1.0, reworked motion data | SMAA, jitter fix for DLAA | both; check whether the jitter fault exists there |
| Forward roll | none | `ROLL_SMOOTH` | ours |
| Map markers | fixed | `fix/map-markers`, off | theirs |
| Launcher | own rewrite | Restrike's launcher, Setup and updates | ours, on top of their settings, mods and saves |
| Benchmarks, replays | own tools | `tools/`, `spu_replay.c` | ours, theirs where useful |

## Two ways

**A. Move their parts into ours one at a time.** Each step can be measured, but the largest gains are tied together: their lists need their walker, and their job code needs their job runner. Most of our renderer and job work would be replaced anyway.

**B. Start from their version and add what only we have.** The speed is there on the first day, and about eight features of ours have to be moved, each tested by itself. Our replaced work stays in the history.

**Recommendation: B**, on a new branch, with `main` untouched until it is at least as good in every way the user cares about: speed, stutter, sound, input delay, picture, missions.

## Order for B

1. Branch from `tuned/main`, credits in the README, our benchmark tools. Same speed as their build in their folder?
2. The user's settings: DLAA, no black pictures, low delay (`FLIP_HAND`, `FRAME_PARTS`, `PRESENT_BUFFERS`).
3. Forward roll.
4. `SHC_SLIM` and `PSO_PREP_ALL`: slow frames when a new shader appears. Done, see the results. `TEX_VQ` and `PSO_ASYNC` are not needed.
5. `PORT_PPU_LIVE`/`STACK`, with a new compiler profile.
6. Launcher. Done: Restrike's own, with dombom645's settings, mods and saves.
7. Play test by the user, then the question of `main`.

Found later, also only in ours: `PAD_RUN_DEFAULT` (walk or run by default; moved in step 8), the experimental ultrawide mode `INFAMOUS_ASPECT`, SMAA. To be moved between steps 4 and 6.

**Risks:** missions nobody has played on their version, the freeze they report, save games (made by the original game code, so they should fit; the benchmark save loaded in both), and x86-only hand-written code that Linux on PC can use but Android needs in another form.

## Results on the new branch (2026-12-25)

Ryzen 7 5800X3D, RTX 4060, 1080p, no upscaler unless named, our scripted street run (60 s), our detail-distance table on both sides. One value per run.

**Step 1, unchanged.** All 184 generated files match the lock file.

| Build | FPS | CPU time per frame |
|---|---|---|
| this branch, unchanged | 170.6, 168.0 | 52.5 ms |
| dombom645's `e37695a` in its own folder | 167.7, 167.8 | 52.7 ms |

The earlier version reached 91-94 FPS on this street. That was another day and another script, so read it as a rough comparison.

**Step 2, `FLIP_HAND` + `PRESENT_BUFFERS=3`** (`LATPROF=1`: controller read to picture finished by the GPU; screen and controller are not included).

| | Off | On |
|---|---|---|
| no limit, 2 runs each: delay, mean of 2 windows per run | 17.3, 16.9 ms | 15.3, 15.4 ms |
| no limit: FPS | 166.4, 166.9 | 172.5, 169.5 |
| no limit: mean change from one frame to the next | 0.95 ms | 1.41 ms |
| limit 60, 1 run each: delay mean / p99 | 29.8 / 32.7 ms | 16.8 / 19.5 ms |
| limit 60: mean change from one frame to the next | 1.29 ms | 1.43 ms |

- No late or lost sound blocks in any of the 8 runs. Silence only while loading, the same with it on and off.
- The frame rhythm is a little less even with it on. At 60 FPS the difference is 0.14 ms.
- **Black pictures come from the two back buffers, with or without `FLIP_HAND`** (DLAA, VSync off, one run each, 30-a-second screenshots of the middle of the screen):

| | Two buffers | Three |
|---|---|---|
| `FLIP_HAND=1` | 314 of 1,019 black | 0 of 1,027 |
| `FLIP_HAND=0` (dombom645's way) | 299 of 1,025 black | not run |
| `FLIP_HAND=1`, limit 60 | not run | 0 of 1,124 |

  Not checked: how many of them the eye sees on the monitor. A safeguard that tied `FLIP_HAND` to three buffers was removed again, because it changed nothing.
- `FRAME_PARTS` was not moved over: the part it shortens (`hand>present`) is only 2.3-2.8 ms here.

**Step 3, forward roll** (virtual controller, `PAD_FILE`; switched with the menu command). Highest mean joint speed after 0.55 s, only real forward rolls (trait 129):

| Original | Smoothed |
|---|---|
| 1223, 1254, 1343, 1235, 1248, 1240 cm/s | 585, 576, 577, 569 cm/s |

The roll ends 0.10 s later, as in the earlier version. The other rolls of the test were side or back rolls or did not happen; the correction does not touch those. In this version the game calls hand-written code here, so the hook calls `func_004BBFA8_nat` and `func_004015D8_par`.

**Step 4, stutter in new places**

- **`TEX_VQ` is not needed:** dombom645's `TEX_MIPQ` does the same (remembers which guest memory is committed).
- **75 s of roaming, 2 runs each** (`auto_route.py --route roam`, FPS without a limit). All four start at the same spot, the paths differ:

| | Our earlier version | New version |
|---|---|---|
| Mean FPS | 109, 104 | 200, 207 |
| 1% low | 46, 50 | 84, 108 |
| Frames over 25 ms | 11, 6 | 3, 2 |

- **What was left:** one frame of 219 ms with four `D3DCompile` calls. Five shader combinations were not in `pso_list.txt`. They are in it now.
- **The game's shader archive names everything.** `all_shaders.xpp` holds 192 vertex and 204 pixel programs, each behind a small header; the list names 128 and 145. Every group of vertex programs is followed by a group of as many pixel programs, and the n-th ones belong together: 268 pairs, among them 160 of the 161 in the list and all five gaps. 105 pairs have not been seen yet.
- **`PSO_PREP_ALL=1`** compiles the programs that the list does not name before the game starts. Vertex programs: all of them, exactly. A pixel program's text also depends on which texture units hold cube maps and on the texture transforms; the four usual answers are compiled (62% of the known texts). Whole pipelines are not guessed: a prediction from the other passes hit 22-43%.
- **`SHC_SLIM=1`**, moved over from our earlier version: 1,308 compiles compared, all byte-identical. With the shader cache off, preparing the list takes 19.4 s instead of 32.6 s. (That test compiles every shader once per pipeline that uses it; a normal first start does not.)

Test: a quarter of the vertex and pixel programs taken out of the list (704 of 1,185 lines left), empty shader cache, street 55 s, 1 run each:

| | Off | `SHC_SLIM=1`, `PSO_PREP_ALL=1` |
|---|---|---|
| Slow frames (over 25 ms), all with new shaders | 16 | 4, all in the first second after loading |
| of them after the first two seconds | 10, up to 208 ms | 0 |
| Time in them | 2,644 ms | 408 ms |
| Shaders compiled in them | 81 | 12 |
| Pipelines built while playing | 131 | 134 |
| 1% low | 22.6 FPS | 75.7 FPS |

The driver had most of these pipelines in its own cache, so its part (16 ms median on a first visit, measured in the earlier version) is too small in both columns.

First start with an empty shader cache and the full list: 15.3 s, of which 5.7 s for the additional programs; before both changes 14.7 s. Later starts: 0.27 s, of which 0.015 s for the additional programs.

`PSO_ASYNC` was not moved over: it hides what is left (the driver's part) by leaving draws out for some frames, and too little is left. New combinations are still recorded in `shadercache/pso_list.txt`, and the log names them ("not in the list, built while playing").

**Step 7, first play test by the user** (39 min, 373,500 frames, 1080p, DLAA, missions included; no sewers)

- Default settings, first 35 min: 167 FPS on average; lowest 300-frame window 99 FPS. Settings raised to the maximum: about 100-135 FPS.
- 1% low 89 FPS over the whole session. 7 frames over 25 ms: one of 235 ms right after loading, two of 59 ms when the shadow resolution was changed in the menu.
- Two shader combinations were not in `pso_list.txt`, without a freeze. They are in it now.
- The user saw some texture flickering at the maximum settings.

**`REC_TIGHT=1`: no more split frames at a high detail distance**

- 318 `[FRAME-SPLIT]` in that session, all after the detail distance went to 3x, none in the 35 min before.
- Cause: the walker reserves the most records a chunk could ever take, one for every 256 indices, and lists (`SHADOW_LISTS`, `PIC_LISTS`) as if every draw were written out. At 3x that is about 47,000 of 49,152 records for 14,000 used.
- A split costs a wait for the GPU, and the chunks that find no room take the old way: "draws the old way" was above zero only in windows with splits.
- With `REC_TIGHT=1` a chunk reserves what it really takes (list: 1 or one per draw; triangles of one BEGIN: 2 + a quarter of the draw words) once the buffer is half full. If a list had to be written out or a range was filled to its end, the full room is back for 65,536 chunks.

Test, the user's maximum settings, street 48 s, one run each. A buffer limit of 28,672 records in force every other 4 s, so that it splits often:

| | Off | `REC_TIGHT=1` | `=2`, always tight |
|---|---|---|---|
| Split frames | 2,843 | 0 | 0 |
| Ranges filled to the end (lost draws) | 0 | 0 | 0 |
| Real FPS (flips) | 111 | 119 | 123 |
| Unused records a frame | 28,000-34,000 | 10,000-15,000 | 2,500-3,300 |

With the normal limit of 49,152: 238 splits on the way from the roof to the street, 0 with `REC_TIGHT=1`.

- The splits are not the flickering: on the normal path no picture came out empty or short because of one (`[THIN]`, next section). Ruled out as well, by the log: mipmaps (off for less than two seconds), the vertex cache (as busy at default settings).
- The FPS counter, the window title, `[FRAMEPCT]` and `[HEARTBEAT]` counted each part of a split frame as a frame. They count presented frames now (checked: 1,665 presents for 1,665 flips in a window with 238 splits).

**Step 8, `CULL_POOL=1536`: objects no longer blink at a high detail distance**

- **Cause, in the game itself.** Every visibility job (`jobmod_50f371dc382d`) puts its sorted list of visible objects into one pool that all jobs of the frame share: 360 KB, counter at `0x00915000`. A list that no longer fits is dropped whole (LS `0x4598`). Which one it hits depends on the order the jobs finish in, so other objects are missing in every frame.
- Needed on the test street: up to 280 KB at default settings, 629 KB at detail distance 3x. The unmodified game never gets there; `LOD_CLASS_SCALE` does. Our earlier version and Tuned have the same limit.
- **Fix:** `cull_pool_tick` (`rsx_gfxset.h`) points the pool's three words at 1.5 MB in guest memory of our own (`ps3_host_area`, `sys_memory.c`) once, before the first list. If the words do not look as expected (other game version), nothing is changed and the log says so.
- The pool for the list headers (100 of 256 bytes) was filled to 54 at most.

The user's maximum settings, scripted street run, about 6,000 frames each. "Missing for one frame" = at least 3% fewer scene draws than in the frames before and after, which are alike (`[DIP]`):

| | Without (5 runs) | `CULL_POOL=1536` (6 runs) |
|---|---|---|
| Lists dropped, of 200,000 (3 runs without) | 5,190-6,179 | 0 |
| Frames with objects missing | 47, 87, 96, 83, 87 | 1, 1, 1, 1, 1, 2 |
| Most scene draws missing in one frame | 2,783 of about 8,900 | 303 |
| FPS after the first 30 s | 130.5 (2 runs) | 128.7 (3 runs) |

- Most of what is left is the change from the loading screen. Default settings: 0 lists dropped, 1-2 such frames. The small FPS difference is the objects that are drawn now.
- **Not shown: that this is all the user saw.** It fits "texture flickering at maximum settings", but only a play test can tell.
- **Side effect:** while Cole drops from the roof the frames now hold more, and there is one burst of 109-170 split frames (about a second), with nothing missing in it. `REC_TIGHT=2` and a better estimate for merged triangles did not change it; both given up. The trigger is not known.
- New telemetry with `PS3_TELEM=1`: `[CULLPOOL]` (use of both pools, lists dropped), `[DIP]`, `[THIN]` (a presented frame with less than an eighth of the draws of the one before). `DIPC=1` lists the command chunks that were smaller in such a frame, `FLICK_RT=<colour target>` with `FLICK=1` the draws.
- Only with the `FLICK` meter on (old path, slow) the game also sent frames with nothing but the final full-screen draw. On the normal path none, with and without `REC_TIGHT`.

**Also in step 8**

- **Walk or run by default** (`PAD_RUN_DEFAULT`), moved over. Settings menu "Default Movement (Keyboard)", launcher row, `settings.ini`. Test: W alone 704 and 807 cm/s, with Shift 550 and 541; without the setting 601 and 544, with Shift 763 and 686.
- **Controller stick settings were saved but never read back** (`PAD_PORT_DZ`, `PAD_DZ_RIGHT`, `PAD_DZ_LEFT`, `PAD_CAM_ACCEL` were missing in the list of `main.cpp`). All rows of the settings file are read now. Tuned has the same gap.

**Step 9, dombom645's newest version merged (`127668c`, 2026-12-25)**

- Only `.gitignore` conflicted. The hooked game code matches their lock file; built with their profile r16. Game test below.
- Game test, scripted street run (1080p, DLAA, no limit), one run each, FPS after the first 30 s:

| | Before the merge | Merged |
|---|---|---|
| Default settings: mean / slowest 300-frame window / median 1% low | 158 / 127 / 103 | 173 / 138 / 113 |
| Maximum settings: the same | 128 / 108 / 102 (run of an hour earlier) | 135 / 114 / 83 |
| Lists dropped (`[CULLPOOL]`) | 0 | 0 |
| Frames with objects missing (`[DIP]`) | 3 of 7,000 (default) | 1 of 8,000 (default), 1 of 6,000 (maximum) |

  One run each does not settle how large the gain is; dombom645 names 2-5%. The lower 1% low at maximum settings is one run as well and not explained.
- **One completely black screenshot of 660** in the merged run at default settings (17 s in, FPS counter missing too), none in the other two runs (1,206). With three buffers that makes 1 of 4,017 in all. Cause unknown; it may be the screenshot itself.
- `SNAP_FIX`, picture mods and the launcher's new pages were not tested here.
- **Fresh installs from `aee0c79` would have failed:** the pool counters in `jobmod_50f371dc382d_e3D90/native.h` add four lines to the generated file, but `hand.patch` and `generated.lock` were not renewed. Both are now. `make-patches` in a clean folder: 184 files identical, 0 patched.
- `installer/bin` is gone: the launcher and installer now come with a GitHub release (see `installer/README.md`), so the launcher has the "Default Movement" row. Updates follow releases, not the state of `main`.
- The repository is https://github.com/Drakfix/Restrike now, a fork of dombom645's.

**Step 10, `CMD_BUF_MB=10`: the picture no longer stands still under the bridge (2026-12-26)**

Seen by the user in the USA version at a detail distance of 3x, just after the bridge riot. Turning the detail distance off with F5 brought the picture
back every time.

- **Cause:** the game writes the drawing commands of a frame into a buffer of 5 MB. A frame that needs more does not wait: `func_00298288` hands out
  the last block again and again, and `func_001167C4` then throws the whole frame away and draws an empty one, for as long as the view stays that heavy.
  At 3x a frame under the bridge comes close to 30,000 draw records, and the buffer is full at 27,500 to 30,500.
- **The same with less:** while a film is ready to start, its pictures take 2.6 MB of one buffer and both end after 2.4 MB (`func_00116570`).
- **Fix** (`main_cmdbuf.h`): each frame's commands go to an own buffer of 10 MB. The game still starts in its own, where one jump leads to ours, so the
  film keeps its share. No generated game code changes. `CMD_BUF_MB=0` brings the game's buffers back.
- RSX offsets of the new memory have to stay below 256 MB. Above that the game's jobs never finish and it does not get past loading.

The user's recording in the mission itself, before the fix: 45 dropouts straight out of a view of more than 27,400 records within four minutes, 70 s with
no new picture, the longest 32 s (F5 was pressed in between); 22 of them longer than 200 ms. 21 more dropouts are not in this count, some of them loading.

**The same mission with the fix**, played by the user at the same settings (3x, USA, 11 minutes):

| The whole recording | The game's buffers | 10 MB |
|---|---|---|
| Pictures of 27,400 records and more | 7,592 | 2,178 |
| Dropouts out of them / time without a new picture | 45 / 70 s | 0 / 0 s |
| Most a frame used | 5 MB at most | 6.8 MB |

With the fix no picture of more than 20,000 records took longer than 28 ms (12 of 8,144 longer than 20 ms). The user passed the mission and saw no errors.

For a comparison within one run, before and after were also measured under the same bridge in free play. There the view is lighter, so the test
puts the limit where it is with a film waiting (`CMD_BUF_FILM=1`). The buffers change every 5 s within one run (`PS3_AB=1`, `CMD_BUF_MB_PHASE=1`):

| Under the bridge, 1080p | The game's buffers | 10 MB |
|---|---|---|
| USA, 3x, about 40 s each: empty pictures | 3,240 | 4 |
| World still for more than 200 ms / longest | 11 times / 3.4 s | once, while loading / 0.34 s |
| World still for more than 20 ms | 22 times | 7 times |
| USA, default 1.5x, about 40 s each: empty pictures | 272 | 0 |
| World still for more than 200 ms / longest | 3 times / 0.5 s | never / 0.09 s |
| World still for more than 20 ms | 14 times | once |
| European, 3x, 7 s and 10 s: empty pictures | 191 | 2 |
| World still for more than 20 ms / longest | 5 times / 0.17 s | once / 0.04 s |

- The empty pictures left with 10 MB all come within 6 ms of a change of buffers, so from the test itself.
- **Without the lowered limit** (USA, 4x, on the roof): one dropout of 8 pictures right after a frame of 27,517 records with the game's buffers. With
  10 MB, frames of 27,670 (3x), 29,080 (8x) and 51,098 records (6x) were all drawn. That is a single event, not a rate.
- The most a frame used was 4.5 MB in the free-play runs, where only the drawn frames count.
- The default 1.5x fills the small share only (2.5 of 2.4 MB). The full 5 MB were never reached there.
- **Not tested:** the mission in the European version. There only the free-play test was done.

**Step 11, dombom645's version of 2026-12-26 merged (`ce15a92`)**

- **Taken:** controller button icons, `BACK_BUFFERS` (replaces `PRESENT_BUFFERS`), `TIGHT_ROOM` (replaces `REC_TIGHT`), `VIS_POOL_KB` (replaces
  `CULL_POOL`), the DLSS fixes for pedestrians and coast trash, frame limiter and camera fixes, performance profile r18, the USA disc (`BCUS98119`).
- **Why `VIS_POOL_KB` and not our `CULL_POOL`:** both give the list of visible objects 1.5 MB. Theirs changes generated code, and their hashes for the
  USA disc were made with it. We have no USA disc to renew them. The memory comes from our `ps3_host_area()`, which `CMD_BUF_MB` uses too.
- **On since the user played with it:** `OBJ_MV` (object motion for DLSS and FSR). It was off for the first tests.
- **Kept from Restrike:** launcher, Setup, updates, add-on download, `NPUA80480`, `CMD_BUF_MB`, `FLIP_HAND`, the smooth roll, frame generation as an
  option (Tuned took it out because its picture is not right).
- **The USA disc is a `[[version]]` of our manifest,** like the PlayStation Store version. It builds from the same source with `-DPORT_REGION=US`;
  the lifted code keeps the European names (`region_us.py`). New addresses in our own files go in `PGM()` and into `region_us_addr.h`.
- **Checked without a USA disc:** its SPU steps give the same files as the European ones on a European program whose SPU part was moved to the place it
  has on the disc. No USA disc has been built or played with Restrike.

Played by script (Ryzen 7 5800X3D, RTX 4060, 1080p, DLAA, no limit, street route of 40 s, two runs each; Restrike 8845c9a against the merge):

| | Restrike before | With this merge |
|---|---|---|
| European, maximum settings (3x) | 137, 139 fps | 134, 136 fps |
| European, default settings | 169, 168 fps | 173, 167 fps |
| USA PlayStation Store, maximum / default (one run each) | not measured | 130 / 155 fps |

- `TIGHT_ROOM` does what `REC_TIGHT` did: 6 to 9 million records less promised per 600 frames, the spill zone was never needed.
- Objects missing for one frame (`FLICK=1`): the same as before in the picture, no more than before in the shadows. `FLICK=1` turns the draw lists off, so speed and
  split frames cannot be measured in the same run.
- `OBJ_MV=1`: 280 s in three runs (all DLAA), no crash, no measurable cost, pictures clean on the European version; the NPUA80480 run had the
  wrong textures of step 12, as had a run without it. Later one run each: DLSS Performance 142 fps, FSR 3 Quality 148 fps (both European, 1280x720 to 1920x1080), NPUA80480 with DLAA 134 fps, no crash. Then 64 minutes played by the user (European, DLAA,
  maximum settings): no crash, on by default at their word.
- Icons: seen on the Controls page with the DualSense and the Xbox Series set. The large controller picture there stays the PS3 one.
- Screenshots taken from outside are sometimes completely black, before and after the merge alike; the game's own probe (`[LUMA]`) saw no black picture.

## Step 12: green and wrong textures on some starts (2026-12-26)

Posters, rubble and other textures of the first view showed green stripes or a part of another texture, on some starts only, until the game was closed.
Seen on NPUA80480 with maximum settings; the cause is in every version since the first one (v1.1.0 included).

- **Cause:** textures go to the graphics card through a staging ring of 192 MB. With `RF_EARLY` a frame writes its textures while the card may still be
  copying those of the frame before, so the frames take turns with the two halves of the ring. The ring was made by the first texture, in the middle of the first
  frame: that frame had not chosen a half and began at 0. If the next one had the first half, it overwrote textures the card had not copied yet.
- **Proof:** every upload of a bad start was logged. The game's memory was right, uploading all textures again cured the picture, and 51 of the first frame's 524 textures
  lay where the next frame wrote, among them the sheet with the four posters, with a DXT5 texture on top of it: that gives the green stripes. A clean start had
  the same overlap; there the card was quick enough.
- **Fix:** the ring is made before the first frame chooses its half (`tex_ring_start`). The log names the place for the first four frames with textures
  (`[TEX] frame N: textures from X MB of the staging ring on`); frames that follow each other must have different halves (0 and 96 MB).
- **Test (maximum settings, street):** European version 2 starts, NPUA80480 2 starts, all clean, no crash, and the first frames had different halves each time.
  Both NPUA80480 starts had the memory layout in which 8 of 9 starts were wrong before. Two more starts stayed at the
  autosave notice, which had come up as a Windows message box (step 13); they do not count.
- Why it showed on NPUA80480: there the first frame with textures is the city itself (524 textures); the European version makes the ring during the intro screens (frame 10 or 11).

## Step 13: the autosave notice as a Windows message box (2026-12-26)

- NPUA80480 asks for the notice around its first frame. The dialog code took a Windows message box when no frame had been drawn yet, or when the render thread
  was still loading the font: 3 of 25 starts. The European version asks much later, after its intro screens: none seen.
- Now the notice waits for the next frame, the font is loaded once under a lock, and the message box is left for a missing font or 10 s without a frame.
- The questions before saving and loading by hand (`SAVEDATA_NATIVE_UI`) are still Windows message boxes.
- **Test:** 10 NPUA80480 starts up to the notice: 10 times inside the game, no message box; the first one asked before the first frame, which used to give the box.
  Then one start of each version through the notice into the city, no crash.
