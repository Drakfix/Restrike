<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="installer/brand/restrike-dark.svg">
    <img src="installer/brand/restrike.svg" alt="Restrike" width="420">
  </picture>
</p>

<p align="center"><b>inFamous (PlayStation 3, 2009) as a native Windows program, made for smooth and responsive play.</b></p>

<p align="center"><img src="docs/images/launcher.png" alt="The Restrike launcher" width="820"></p>

Restrike is a fork of [inFAMOUSreborn Tuned](https://github.com/dombom645/inFAMOUSreborn-tuned) by **dombom645**, which
is a fork of [inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn) by **whompay** and contributors.

| Who | What they made |
|---|---|
| **whompay** and contributors | The port itself: the game running on a PC, its settings, trainer, keyboard and mouse support |
| **dombom645** | Most of the speed, many fixes, picture mods, the launcher with mods and saves. They [allowed us to build on it](https://github.com/dombom645/inFAMOUSreborn-tuned/issues/1) |
| **AletheiaXeno** | RecompLauncher achievements with their cheat protection, the Trophies page and the Vibration setting ([issue 25](https://github.com/Drakfix/Restrike/issues/25)); Photo Mode ([issue 50](https://github.com/Drakfix/Restrike/issues/50)), Steady Sound and the fix for the crash in heavy fights ([issue 49](https://github.com/Drakfix/Restrike/issues/49)) |
| **Restrike** | Lower input delay, fewer freezes, a stable picture at the highest settings, smoother movement, support for the USA PlayStation Store version, and its own launcher, Setup and updates ([details](#what-restrike-adds)) |

**You need your own copy of the game**: the European disc (`BCES00220`, `BCES00591` or `BCES00609`), the USA disc (`BCUS98119`) or the USA PlayStation
Store version (`NPUA80480`).
You build the game on your own PC from that copy. The game and its data files are not included here; the patches quote parts of its translated code.

> **Work in progress.**
>
> Please report problems [here](https://github.com/Drakfix/Restrike/issues) ([what to include](#reporting-a-problem)), not to dombom645 or whompay.

## What Restrike adds

**The PS3's pace at any frame rate**

The game was made for 30 FPS, and many things in it happen once per frame. Above 30 FPS they go wrong. Restrike puts right, among others:

- **Missions:** the helicopter that went missing in "Hunt for the Ray Sphere", and the one that swung too far when hit.
- **Trains, aiming and broken pieces:** trains drive on after a stop, and Cole's aim and debris go by time.
- **Enemies and turrets:** they look for Cole and choose their targets as often as on the PS3.
- **Effects and sound:** round shock grenades, smoke that drifts at the right speed, and music that fades in and out as it should.

*On. SamiEnazi found several of these faults in their own port ([credits](#credits)).*

**Smoother and more direct**

- **Mouse look like in a PC game.** The same hand movement always turns the view by the same angle, with no speed limit and no aim
  assist. *On; **Settings** > **Controls** > **Mouse Look**.*
- **A smoother forward roll.** Cole no longer snaps upright at the end. *On; **Settings** > **Game** > **Forward Roll**
  brings the original back.*
- **Steer the Lightning Storm** by tilting a DualSense or DualShock 4, as on the PS3, or with the left stick, or A and D. *On.*
- **A camera that stays where you left it,** and a small dot instead of the aiming circle. *Off; **Settings** > **Controls** >
  **Camera and aiming**.*
- **Run by default** on the keyboard; Shift then walks. *Off; **Settings** > **Default Movement (Keyboard)**.*

**Photo Mode**

- Stop the world, fly the camera and take a picture without the HUD, with 17 filters, 19 frames and your own brightness and color.
  Made by AletheiaXeno. ***F2**, or **View** + **A** on a controller.*

**A picture that suits your screen and taste**

- **Aspect ratios from 5:4 to 32:9,** with a wider view instead of a stretched picture. Experimental: nobody has played the whole game
  that way yet. ***Settings** > **Display** > **Aspect Ratio**.*
- **More modern light:** **Ambient Occlusion** (soft shade in corners and where things touch), **Bounced Light** (lit walls, streets
  and signs cast some of their colour on what is near them) and **Sun Glow** (the sky shines past the edges of buildings). *All off;
  **Settings** > **Graphics**.*
- **Distance Fog, Bloom, Colour Filter and Cutscene Black Bars** can each be turned off. *On, as in the original; **Settings** >
  **Graphics** > **Effects**.*
- **No more frozen picture at a high detail distance,** and no more green or wrong textures on some starts. *On.*

**Menus you can find and read**

- **Our own settings and cheats menus,** drawn for this game, opened with **F12** and **F10** or from the controller
  ([details](#playing)).
- **A new save and load screen** that shows all details of each save.
- **Button pictures follow what you use:** keys, or the buttons of your controller.
- **All 49 trophies** have a page in the pause menu, and unlock as achievements in RecompLauncher. Written by AletheiaXeno.

**Launcher, Setup and updates**

- **A launcher for mouse, keyboard and controller,** with the picture from your own copy of the game behind it. Settings,
  mods and saves work as in Tuned and are based on dombom645's code.
- **Setup on one page,** without Visual Studio: it downloads only the parts that build the game, about 200 MB.
- **Updates that tell you what is new** and how long they take, and that you can undo.
- **DLSS, DLAA and FSR 3 with one button** ([details](#dlss-and-fsr-optional)).
- **The USA PlayStation Store version** (`NPUA80480`) works too, and the launcher converts saves between it and the European disc
  ([details](#which-copies-work)).
- **Gigawatt Blades:** if you own this add-on, **Mods & DLC** in the launcher adds your own file.

The [changelog](CHANGELOG.md) has everything else, version by version. What was measured, and what did not work, is in
[docs/perf/TUNED_BASE.md](docs/perf/TUNED_BASE.md).

### How it runs

Measured while playing, missions included: 1080p with DLAA, no frame rate limit, on a Ryzen 7 5800X3D and an RTX 4060
(before the newest Tuned version was merged). We have played and tested for much longer since then.

| Settings | Average |
|---|---|
| Default | 167 fps |
| Everything at maximum | about 100-135 fps |

The slowest 1% was at 89 fps. The sewers were not part of this measurement. For slower processors see
[Fewer CPU cores](#fewer-cpu-cores-simulated).

### Planned

- Playing the whole story, and the experimental aspect ratios on real screens.
- Later: Linux and Android. This has not been started.

## What comes from Tuned

This part is dombom645's work and mostly their own description. The numbers come from their test PC.

- **Button icons for your controller** in high resolution: DualShock 3 and 4, DualSense, Xbox 360, One and Series, and Switch
  Pro. The game picks the set by itself, or you choose one under **Settings** > **Controls**. Button mods come first. They
  are not official icons: dombom645 drew them in the style of the game.
- **A better picture with DLSS, DLAA and FSR 3:** the upscaler now knows how cars, people and the train move, so they no longer
  turn into haze far away. Pedestrians are no longer transparent at a distance, and trash on the water at the
  coast no longer flashes black.
- **Lower input delay.** A finished frame is shown right away instead of waiting for the next one to begin, and frames come more
  evenly with a frame rate limit. **Low Latency** goes further, with NVIDIA Reflex on cards that have it.
- **Faster in 4K** with DLSS and DLAA, and scenery that stands fully behind buildings is not drawn (**Skip Covered Scenery**).
- **Detailed City Blocks:** the original keeps the 8 nearest blocks in full detail; up to 16 are possible now. Costs frame rate.
- **TV broadcasts in the corner:** the news and the TV Jacker also play in the top right corner while they run on a TV near
  Cole, with subtitles (**Settings** > **Game** > **TV Broadcasts**).
- **Sharper HUD, menus and maps with DLSS and FSR:** they are drawn at the full output resolution (**Settings** > **Graphics** >
  **Map Icons** for the redrawn map symbols).
- **Saving and loading inside the game's own menu.** Stay on a save for a second to see its details. A deleted save moves to the
  folder `savedata_deleted` next to your saves.
- **Triple buffering**, with double as an option (**Settings** > **Display** > **Buffering**).
- **The USA disc** (`BCUS98119`).
- **Much higher frame rates.** On the test PC (8-core CPU, mid-range RTX card, 1080p) the busy plaza at the
  start went from 38.5 fps in the original to about 155 fps. Other PCs will see other numbers.
  The heaviest parts of the game's code are rewritten by hand, unmoving scenery and its shadows are no
  longer sent to the graphics card from scratch every frame, and more work runs in parallel.
- **Less CPU work.** Unlimited, that mostly turns into a higher frame rate. With a frame rate limit it means a less
  busy CPU. [How it runs with fewer cores](#fewer-cpu-cores-simulated) is below.
- **Fewer stutters** while the city loads in, and shaders are prepared before the game starts.
- **Fixes:** missing map markers and mission icons, a crash when buying upgrades, "device lost" crashes, chirps and
  crackling in the sound, and Cole being thrown high into the air from the edge of a pillar or wall at high frame rates.
- **Picture mods** made for the PS3 game, such as Xbox buttons or other clothes for Cole, with a switch for each
  ([see below](#picture-mods-optional)).
- **Mods and saves in the launcher:** add mods and switch them before you play, back up saves and go back to an earlier one.
- **Options:** shadow quality and distance, distance blur, detail distances, frame rate limits up to 240, controller
  dead zones and camera acceleration, skip intro, FSR 1.0 (built in) and DLSS / DLAA (optional,
  [see below](#dlss-and-fsr-optional)). The original supports DLSS too; this version makes it work better in areas
  without power.
- **Graphics settings apply while you play.** The menu moves to the side, so you can see the change right away.

**The whole game has not been tested yet.** dombom645 has completed the first 9 missions and most of the side missions on
the first island, only on an Evil playthrough. Later missions and a Good playthrough may have unknown problems. If you
find one, please say which mission you were in.

Known problem: Tuned froze once in a long session, and the cause has not been found.

## Install

1. Download **Restrike-Setup.exe** from [Releases](../../releases/latest) and start it.
   Windows may warn about an unknown publisher, because the program is not signed.
2. Choose your game ([which copies work](#which-copies-work)). Setup recognizes the version by itself.
3. Press **Install**. Your PC then builds the game, which took about 9 minutes on a Ryzen 7 5800X3D and takes longer on slower
   ones. If something interrupts it, start Setup again and it continues where it stopped.

<p align="center"><img src="docs/images/setup.png" alt="Restrike Setup" width="820"></p>

Setup gets what the build needs if it is missing: it installs Python, and it downloads Microsoft's build tools (about 200 MB) into
Restrike's folder. Visual Studio is not needed. An installation of Tuned or of the
original version stays separate: Setup refuses its folder. You can copy its saves under **Saves** in the launcher.
dombom645's own version is on [their Releases page](https://github.com/dombom645/inFAMOUSreborn-tuned/releases).

### With RecompLauncher

[RecompLauncher](https://recomplauncher.com) is a launcher for many recompiled games. Every release has a zip for it, and
you need neither Setup nor Python there.

1. Open [Restrike's page](https://recomplauncher.com/game/restrike), or search for Restrike in RecompLauncher, and install it.
2. Choose your game ([which copies work](#which-copies-work)).
3. Tick Microsoft's build tools, which build the game. If you don't have Visual Studio, about 200 MB are downloaded into Restrike's
   folder; nothing is installed in Windows. Tick **NVIDIA DLSS** or **AMD FSR 3** too if you want them.
4. Press **Set Up**, then **Play**.

- **Settings** are on the game's page there, and in the game as always.
- **Updates** come from RecompLauncher, which then builds the game again. Your saves and settings stay. A copy in RecompLauncher
  never updates itself.
- **Saves, settings and logs** are in `recompdata` in the game's folder. RecompLauncher backs the saves up.
- **Your copy of the game is only read.** A folder is used where it is, so keep it there. A disc image is unpacked, and you
  can delete it afterwards.
- **A copy that is still locked** (`EBOOT.BIN` without `EBOOT.elf`) needs `rpcs3.exe` or your `EBOOT.elf`, chosen in the setup.
- **Windows only.** Nobody has tried the setup on Linux or a Steam Deck yet.

An installation made with Setup is separate and stays as it is.

### Which copies work

| Version | Title ID | What to choose in Setup |
|---|---|---|
| European disc | `BCES00220`, `BCES00591` or `BCES00609` | The disc image (`.iso`, encrypted ones with their `.dkey`) or the folder that contains `PS3_GAME` |
| USA disc | `BCUS98119` | Like the European disc |
| USA, PlayStation Store | `NPUA80480` | The folder that contains `PS3_GAME`, or the installed game's folder (`dev_hdd0\game\NPUA80480` in RPCS3) |

**We have no USA disc,** so we can't test it ourselves. Players do use it with Restrike, and dombom645 played it in Tuned for a
short time (disc versions 1.00 and 2.00). Please report anything that looks wrong with it.

**The USA PlayStation Store version is newer.** It has been played from a new game through the intro, with its missions and
cutscenes, and in the bridge mission. Everything after that has not been tried with it yet.

Setup needs the game's program file unlocked (`EBOOT.elf`), or RPCS3 to unlock it. For the PlayStation Store version this was only tried
with a game that already had its `EBOOT.elf`. If Setup can't unlock yours, install the game and its license (`.rap`) in RPCS3,
use **Utilities > Decrypt PS3 Binaries** there on `USRDIR\EBOOT.BIN`, and start Setup again.

A game folder is used where it is and not copied, so keep it there. All other versions are refused,
because each has a different program file.

The European and the USA versions name their saves differently. **Saves** > **Copy from another install** converts them on the way. A European
save has been loaded in the USA version; the other direction has not been tried in the game.

## Updating

Open **Updates and repair** in the launcher. It shows what the newest release brings, how much it downloads and roughly how
long it takes. **Update now** downloads only the changed files and builds only what they affect. Until that has worked, the
game you have stays playable, and afterwards you can go back to it on the same page.

**Repair** checks the game's files and builds what is missing or damaged. `Update Restrike.cmd` in the install folder does
the same as **Update now** without the window.

## Requirements

- Your own copy of inFamous: the European disc, the USA disc or the USA PlayStation Store version ([which copies work](#which-copies-work)).
- Windows 10 or 11 (64-bit) and a GPU with Direct3D 12 support.
- A CPU with AVX2: Intel Core since 2013 or any AMD Ryzen. Many Pentium and Celeron models do not have it.
  On a CPU without AVX2 the installer builds a slower version by itself (it still needs SSE4.1). **That version is
  experimental.** It has only been run on the test PC, where it reached about 80% of the normal version's frame rate.
  Nobody has tried it on a real older CPU yet, so a report either way helps.
- Restrike has been tested on one PC (Ryzen 7 5800X3D, RTX 4060). dombom645 tested Tuned on theirs, and an earlier build
  also ran on a Ryzen 7 5700X with an RTX 3080 Ti. All of these CPUs have 8 cores and 16 threads.
- Two free tools that build the game. **Setup gets them for you if they are missing.** If you would rather do it yourself:
  - [Python 3.10+](https://www.python.org/downloads/) with "Add python.exe to PATH" ticked. The RecompLauncher version brings
    its own.
  - A compiler. Setup downloads Clang, CMake, Ninja and the C++ and Windows libraries from Microsoft into Restrike's folder, under
    [Microsoft's license](https://visualstudio.microsoft.com/license-terms/vs2022-ga-diagnosticbuildtools/). If you already have
    [Visual Studio 2022 or its Build Tools](https://visualstudio.microsoft.com/downloads/) with the **Desktop development with C++**
    workload and the **C++ Clang Compiler for Windows** component, it uses those.
- [RPCS3](https://rpcs3.net), only if your `PS3_GAME\USRDIR` has `EBOOT.BIN`
  but no decrypted `EBOOT.elf`. Setup uses it to decrypt the executable.
- About 12 GB of free disk space and 16 GB of RAM.

## Fewer CPU cores (simulated)

These are dombom645's measurements of Tuned. There was no older PC to test on. Instead, cores of the test PC's
CPU were switched off for the game, and everything else stayed the same:

| Cores / threads left | Average | Slowest 1% |
|---|---|---|
| 8 / 16 (all) | 175 fps | 120 fps |
| 6 / 12 | 158 fps | 119 fps |
| 4 / 8 | 113 fps | 83 fps |
| 4 / 4 | 87 fps | 56 fps |

This is a rough guide, not a promise. The cores that were left are still those of a fast, recent CPU with an unusually large 96 MB
cache. **A real older CPU will be slower than this.** The numbers are from one place, the plaza at the start, at 1080p without a
frame rate limit; other places can be heavier. They are higher than the number at the top of this page because that one was measured
from outside the game, with a tool that takes some speed itself.

With all cores and a 60 fps limit the game kept fewer than 4 of the 16 threads busy.

## Building the programs

You need [Rust](https://rustup.rs) for this.

```bat
cd installer
cargo build --release
target\release\infamous-installer package --root .. --out ..\dist\Restrike-Setup.exe
```

`dist\Restrike-Setup.exe` is then the same Setup a release has. `python installer\tools\make_portable.py --installer
installer\target\release\infamous-installer.exe --out dist` makes the zip for RecompLauncher. Without a window,
`target\release\infamous-installer --root .. --game "D:\Dumps\inFamous"` builds the game inside this folder.
See [installer/README.md](installer/README.md) for every step and the maintainer commands.

## Playing

Start **Restrike** from the desktop or the Start menu and press **Play**. **Settings** open into Display, Graphics, Controls
and Game, saved to `settings.ini`; the same settings are in the game's pause menu under **Settings**.
**Saves** shows how far each save is, makes backups, restores them and copies saves from another install of this port.
Saves that are replaced are backed up first. Backups are in `infamous-recomp\gamedata\save-backups`.
`Restrike.exe --play` or `Play Restrike.cmd` starts the game straight away. The first start prepares the shaders,
so it takes a little longer. Controllers work as on the console, and keyboard and mouse are supported.

**Mouse look** defaults to **Native** on Windows: the same hand movement always turns the view by the same angle, at any speed
and any frame rate, with no smoothing, no acceleration and no aim assist. **Mouse Speed** and **Aim Mouse Speed** are under
**Settings** > **Controls** in the launcher or with **F12** in the game. At 100% and 800 DPI, a full turn takes 11 cm of desk,
14 cm while aiming. **Mouse Look** > **Stick** makes the mouse work like a controller stick instead.
When the mouse or the stick rests while Cole moves, the view slowly turns back behind him, as in the original. **Camera Follows Cole** turns that off,
for mouse and controller. **Aiming Circle** > **Small Dot** puts a dot in place of the big circle.
In `settings.ini`: `PAD_MOUSE_LOOK`, `PAD_MOUSE_AIM` (per cent), `PAD_MOUSE_NATIVE` (`1` Native, `0` Stick), `PAD_MOUSE_FOLLOW` (`1` on, `0` off) and `AIM_DOT` (`1` = the dot).

Hold the right mouse button to aim and click the left button to shoot. Hold **Alt** to release the pointer.
On the map (**Tab**), move the mouse to pan and use the wheel to zoom.

The cheats are off at first: turn on **Settings** > **Game** > **Cheats**, then **F10** opens them. God Mode, Infinite Energy,
Max Health x2/x5/x10, Super Speed, Hide Cole and Player Model (play as Zeke, Trish, Kessler, Alden or John) stay on until you
turn them off; Refill Health, Add XP, Good and Evil Karma, Kill Enemies and Kill Civilians work once. **R** turns everything
off, and so does turning **Cheats** off again.

On a controller, hold **View** (**Select**, **Share**, **Create** or **Minus** on other pads) and press a button: **Y** (**Triangle**)
for the settings, **X** (**Square**) for the cheats, **B** (**Circle**) for the frame rate, **A** (**Cross**) for Photo Mode. View alone still opens the map, when you
let go of it. `PAD_SHORTCUTS=0` turns these shortcuts off.

When you start playing, the keys or buttons are shown in a corner for a few seconds. **Settings** > **Game** > **Key Hints at Start**
turns that off.

In the pause menu, **T** or Triangle (Y on an Xbox controller) shows your trophies.
**F12** opens the settings while you play, without the pause menu. **F1** shows the frame rate, a second press shows
details (a graph of the frame times, the slowest 1% and 0.1%, graphics card, graphics memory and CPU use) and a third press
hides it. If the frame rate often drops for a moment, try **Graphics Memory** on Reserved (**Settings** > **Display**).
**F2** opens Photo Mode; **Settings** > **Game** > **Photo Mode** changes the key. **F11** switches full screen. **F3** to **F9** are test keys and do nothing unless you turn on **Test Keys** in the
settings: some change how the city is drawn, others write test recordings into the game folder.

## Picture mods (optional)

Mods for the PS3 game that replace pictures work here: other button prompts, a recoloured HUD, new clothes for Cole. You
can recognise them by a `texture_patches` folder inside. They belong to their authors and are not included.

1. Open **Mods** in the launcher, press **Add a mod** and choose the file you downloaded, or drop it onto the window.
2. Switch it on or off there and press **Play**.

You can also unpack a mod yourself, into a folder of its own in `mods` in your Restrike folder (**Open mods
folder** creates it), and press **Refresh**:

```
Restrike\
  mods\
    Some Mod\
      mod.json
      texture_patches\
  infamous-recomp\
  ps3recomp\
  ...
```

In the game, every mod also has a row in the **Mods** tab of the settings (F12 or pause menu > Settings), where you can
switch it on and off while playing. If two mods replace the same picture, the upper one is shown. No game file is changed.

The game finds the picture a mod replaces by comparing the two. That works well for recoloured and partly redrawn pictures; one that
looks nothing like the original can be missed or land in the wrong place. The game's Mods tab shows how many were found.

<details>
<summary>If a picture lands in the wrong place</summary>

A text file `mods\places.txt` can correct it, one line per picture: the pack, the place in the mod's file name and the right place in
this version, for example `core.xpp 04ebb080 04f261a0`. `shadercache\picmods.txt` in `infamous-recomp` lists what was found.

</details>

Good to know:

- With other button prompts, the lines on the game's Controls page keep their places from the PlayStation 3 controller, so a
  few of them point at the wrong part.
- Mods that replace whole `.xpp` files (new models, for example) do not work.

## DLSS and FSR (optional)

The game can use NVIDIA DLSS / DLAA or AMD FSR 3 for a better picture. FSR 1.0 is built in.
The others belong to NVIDIA and AMD, so they are not part of the download. Until you add them, the game's own menu shows them as
**Not installed**. The launcher gets them for you:

1. Open **Settings** > **Display** and press **Add** next to **NVIDIA DLSS** or **AMD FSR 3**.
2. Accept the license. The launcher downloads only the files the game needs (60 or 84 MB) straight from NVIDIA's or AMD's own
   GitHub page, checks them, and rebuilds the part of the game that uses them. That takes a few minutes.
3. Choose what you want under **Upscaling**, there or in the game's own menu (pause, **Settings**, **Display**). It
   changes right away.

You can also tick them in Setup, so they are there from the start (in RecompLauncher, only there). **Remove** in the same place takes them out again. Updates
keep them.

- **DLSS and DLAA** need an NVIDIA RTX graphics card. The launcher offers them only if it finds one.
- **FSR 3** works on any modern graphics card (NVIDIA, AMD or Intel). A Radeon RX 9000 card gets FSR 4 automatically.

If you already put a `dlss-sdk` or `fsr-sdk` folder next to `infamous-recomp` by hand, that keeps working, and the launcher
leaves that folder alone.

## Reporting a problem

Before opening an [issue](https://github.com/Drakfix/Restrike/issues), update to the latest release (**Updates and repair** in
the launcher, or the latest zip in RecompLauncher) and check whether the problem still happens.

Please use the bug report form and attach your log file right after the problem occurs (or explain why you cannot provide one):

- **Game problems (Setup install):** `infamous-recomp\play.err.log` — if you already started the game again, the previous run is
  kept in `infamous-recomp\play.err.prev.log`.
- **Game problems (RecompLauncher):** `recompdata\logs\play.err.log` (or `recompdata\logs\play.err.prev.log`).
- **Setup, build or update problems:** `infamous-recomp\build-install.log`, or the error text shown in Setup.

Mention your game version (`BCES00220`, `BCES00591`, `BCES00609`, `BCUS98119` or `NPUA80480`), your CPU/GPU, which mission or area you were in, and any
upscaler or mods you have enabled.

## How it works

| Path | Contents |
|---|---|
| `ps3recomp` | The recompiler toolkit and runtime: PPU and SPU lifters, HLE system libraries, RSX on Direct3D 12, audio and input |
| `infamous-recomp` | The inFamous-specific parts: program entry, game stubs and fixes, asset tools |
| `installer` | Launcher, Setup, updater and installer: reads the disc, regenerates the code from your game, applies `installer/base-patches`, runs this version's passes, builds |
| `installer/infamous.toml` | Everything about the game and the port: pipeline steps, generated files, build and launch settings |
| `installer/base-patches` | The original port's patches for the lifted code, and the hashes of its files |
| `installer/generated.lock` | Hashes of the finished generated files |
| `infamous-recomp/spu/*/native.h`, `infamous-recomp/main_*.h` | Hand-written replacements for the heaviest parts of the game code |

## Credits

- [dombom645](https://github.com/dombom645/inFAMOUSreborn-tuned), who made inFAMOUSreborn Tuned, the version Restrike
  is built on (its launcher's settings, mods and saves are used here too), and allowed us to use it.
- [whompay and the contributors of inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn), who made the port both versions are based on.
- [boingusoalgo](https://github.com/boingusoalgo/inFAMOUSreborn-oalgo), who found how to widen the game's camera and wrote the placing of
  the HUD on ultrawide screens (MIT, in `ps3recomp/libs/video`).
- [AletheiaXeno](https://github.com/AletheiaXeno), who wrote the RecompLauncher achievements, the protection against cheats and changed
  game files, the Trophies page and the Vibration setting.
- [ps3recomp](https://github.com/sp00nznet/ps3recomp) by sp00nznet and
  contributors (see [ps3recomp/CONTRIBUTORS.md](ps3recomp/CONTRIBUTORS.md)).
- [RPCS3](https://rpcs3.net), used to decrypt the game executable.
- Sucker Punch Productions, for the game.
- [Lorenzo Aiello](https://github.com/aiellolorenzo23) and [ibrahimpuri](https://github.com/ibrahimpuri), who supported the original project.
- The menus and the controller icons use the font [Libre Franklin](https://github.com/googlefonts/Libre-Franklin) (SIL Open Font License,
  [text](infamous-recomp/tools/fonts/OFL.txt)).
- [SamiEnazi](https://github.com/SamiEnazi/infamous-port), who makes their own ports of inFAMOUS and
  [inFAMOUS 2](https://github.com/SamiEnazi/infamous2-port) (both MIT): they found many of the faults at high frame rates that Restrike
  puts right, and the frame trace in `ps3_ftrace.h` and the idea behind `main_far.h` are theirs. Setup's own download of the build tools
  follows their `fetch_tools.py` and Mārtiņš Možeiko's [portable-msvc.py](https://gist.github.com/mmozeiko/7f3162ec2988e81e56d5c4e22cde9977) (public domain).
- AMD, for FSR 1.0 (MIT). The notices of all of them are in the files.
