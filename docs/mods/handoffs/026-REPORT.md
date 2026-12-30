# Report 026: faults above 120 and 300 FPS

Result: done for the European version; not heard or played by a person yet
Branch: `work/026-high-fps-fixes`, on top of `mods/025-achievements`. No handoff file: the user asked for it in chat.

## What changed

- `infamous-recomp/main_fade.h`: two fixes, on by default. `HIGH_FPS_FIX=0` turns both off.
  - Above about 300 FPS a loop of the game (`func_00150FF0`, strongest input of the last 0.1 s) never ends: the game would freeze.
    The answer is worked out by hand only in that case; otherwise the game's own code runs.
  - Above 120 FPS the volume of a sound group stood still during a fade and jumped at its end. Now it moves in every frame.
- `README.md`: credit for SamiEnazi, whose inFAMOUS port (MIT) describes these faults.

## Done when

| Point | Result | Evidence |
|---|---|---|
| Loop | passed | Test program with the translated function itself, 200,000 random cases: 59,709 same answer, 140,291 where the original never ends answered, 0 wrong |
| Fades | passed | Same program: at 144 and 250 FPS 0.00 / 0.00 / 0.00 then 1.00 before, 0.25 / 0.50 / 0.75 / 1.00 after; 30, 60 and 119 FPS and deep slow motion as before |
| Speed | no loss seen | Hidden runs, off / on, 3 each: by the water 276 / 279, Zeke's roof 230 / 230 FPS. Single runs differ by up to 17 % |
| Build, Python tests | passed | `BUILD OK`; 25 tests OK (before the last change to the header) |
| `check.py --base mods/025-achievements` | problems, none from this change | All in the untracked folders `_bench` and `rsxcap` |

## Not tested

- Nobody has listened to it. The endless loop was not met in the game, only in the test program.
- USA versions: the fades fix is meant for them too, but was not built. The loop fix is left out there: its address (`0x150FF0`)
  has to be added to `region_us_addr.h` first.

## Noticed on the way

- The pitch of moving sounds also stops above 120 FPS. Correcting it was tried and taken out: 4 of 4 runs were slower, 6 to 9 % on average.
- Other faults the port describes, not checked here: hits of melee blows, broken pieces, clouds, trains, and more that goes by frames.
