<a name="top"></a>

<p align="center"><img src="docs/images/banner.webp" alt="Restrike: the first inFAMOUS, running natively on Windows" width="100%"></p>

<p align="center">
  <a href="https://github.com/Drakfix/Restrike/releases/latest/download/Restrike-Setup.exe"><img src="docs/images/button-download.png" alt="Download Restrike Setup for Windows" height="62"></a>
  <a href="https://recomplauncher.com/game/restrike"><img src="docs/images/button-recomplauncher.png" alt="Get it on RecompLauncher" height="62"></a>
  <a href="https://quiverlauncher.com/apps/infamous-restrike"><img src="docs/images/button-quiver.png" alt="Get it on Quiver Launcher" height="62"></a>
</p>

<p align="center">
  <a href="https://github.com/Drakfix/Restrike/releases/latest"><img src="https://img.shields.io/github/v/release/Drakfix/Restrike?label=version&style=flat-square&labelColor=17130E&color=F2A81D" alt="Newest version"></a>
  <a href="https://github.com/Drakfix/Restrike/releases"><img src="https://img.shields.io/github/downloads/Drakfix/Restrike/total?label=downloads&style=flat-square&labelColor=17130E&color=F2A81D" alt="Downloads"></a>
  <a href="https://github.com/Drakfix/Restrike/stargazers"><img src="https://img.shields.io/github/stars/Drakfix/Restrike?label=stars&style=flat-square&labelColor=17130E&color=F2A81D" alt="Stars"></a>
  <a href="#requirements"><img src="https://img.shields.io/badge/Windows-10%20%7C%2011-F2A81D?style=flat-square&labelColor=17130E" alt="Windows 10 and 11"></a>
  <a href="#requirements"><img src="https://img.shields.io/badge/Direct3D-12-F2A81D?style=flat-square&labelColor=17130E" alt="Direct3D 12"></a>
</p>

<p align="center">
  <a href="#install">Install</a> ·
  <a href="#what-restrike-adds">Features</a> ·
  <a href="#playing">Controls</a> ·
  <a href="#questions">Questions</a> ·
  <a href="#reporting-a-problem">Report a problem</a> ·
  <a href="CHANGELOG.md">What's new</a> ·
  <a href="#credits">Credits</a>
</p>

Restrike runs the first inFamous (PlayStation 3, 2009) as a normal Windows program. It is not an emulator: the game's own PS3 code is
translated to C++, and your PC builds it from your copy of the game.

The PS3 game was made for 30 FPS, and plenty of it breaks when it runs faster. Trains stop and don't start again, turrets aim too
well, and in one mission the helicopter can be missing. Much of Restrike is finding those and fixing them.

It is a fork of [inFAMOUSreborn Tuned](https://github.com/dombom645/inFAMOUSreborn-tuned) by **dombom645**, which is a fork of
[inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn) by **whompay** and contributors. Most of the speed is
dombom645's work.

**You need your own copy of the game**: the European disc (`BCES00220`, `BCES00591` or `BCES00609`), the USA disc (`BCUS98119`) or the USA PlayStation
Store version (`NPUA80480`). The game is not included here; the patches quote parts of its translated code.

> [!NOTE]
> We haven't played the whole story ourselves yet, so expect a bug here and there. If you find one, [tell us here](#reporting-a-problem), not dombom645 or whompay.

## The short version

<table>
  <tr>
    <td width="33%" valign="top"><b>167 fps on an RTX 4060</b><br>With a Ryzen 7 5800X3D: the average at default settings, 1080p with DLAA. <a href="#how-it-runs">More numbers</a></td>
    <td width="33%" valign="top"><b>A mouse that aims</b><br>It no longer pretends to be a controller stick. A full turn is 11 cm at 800 DPI.</td>
    <td width="33%" valign="top"><b>Photo Mode</b><br>F2 stops the world and lets you fly around in it. By AletheiaXeno.</td>
  </tr>
  <tr>
    <td valign="top"><b>DLSS, DLAA, FSR 3</b><br>The launcher fetches the files. No hunting for DLLs.</td>
    <td valign="top"><b>Lightning Storm by tilting</b><br>Like on the PS3, with a DualSense or DualShock 4. The left stick works too.</td>
    <td valign="top"><b>All 49 trophies</b><br>In the pause menu, and as achievements in RecompLauncher.</td>
  </tr>
  <tr>
    <td valign="top"><b>Ultrawide</b><br>Up to 32:9 with a wider view. Or 5:4, if that monitor is still alive.</td>
    <td valign="top"><b>Your PS3 mods</b><br>Xbox buttons, another jacket for Cole: mods that swap pictures work here too.</td>
    <td valign="top"><b>200 MB, not Visual Studio</b><br>Setup only downloads the parts that build the game.</td>
  </tr>
</table>

<p align="center"><img src="docs/images/launcher.png" alt="The Restrike launcher" width="820"></p>

## Install

There are three ways. They all build the same game.

| | |
|---|---|
| **[Restrike Setup](#with-restrike-setup)** | The usual way. One download, and Restrike's own launcher keeps it up to date. |
| **[RecompLauncher](#with-recomplauncher)** | If your other recompiled games live there. It does the updates and backs up your saves. |
| **[Quiver Launcher](#with-quiver-launcher)** | Downloads Restrike Setup for you. From there it is the same as the first one. |

### With Restrike Setup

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

### With Quiver Launcher

1. Open [Restrike's page](https://quiverlauncher.com/apps/infamous-restrike) and press **Open in Quiver Launcher**.
2. Quiver downloads Restrike Setup. Go on as [above](#with-restrike-setup).
3. For updates, use Restrike's launcher. Running Setup again is not needed.

Quiver holds new versions back for a while to check them, so it can be a version or two behind this page.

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

### Requirements

| | |
|---|---|
| **Game** | Your own copy of inFamous ([which copies work](#which-copies-work)) |
| **Windows** | 10 or 11, 64-bit |
| **Graphics card** | Direct3D 12 |
| **Processor** | With AVX2: Intel Core since 2013 or any AMD Ryzen |
| **Memory and disk** | 16 GB of RAM, about 12 GB of free space |

<details>
<summary><b>More about processors, tested PCs and the tools Setup gets</b></summary>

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

</details>

### Updating

Open **Updates and repair** in the launcher. It shows what the newest release brings, how much it downloads and roughly how
long it takes. **Update now** downloads only the changed files and builds only what they affect. Until that has worked, the
game you have stays playable, and afterwards you can go back to it on the same page.

**Repair** checks the game's files and builds what is missing or damaged. `Update Restrike.cmd` in the install folder does
the same as **Update now** without the window.

<p align="right"><a href="#top">Back to top</a></p>

## What Restrike adds

### Above 30 FPS

Many things in this game happen once per frame. At 240 FPS they happen eight times as often, and it shows. Some of what is fixed:

- In "Hunt for the Ray Sphere" the helicopter could be missing. When it was there, hits made it swing more than twice as fast.
- Above about 100 FPS, a train that had stopped never started again.
- Enemies spotted a half hidden Cole far too soon, and turrets aimed better the faster your PC was.
- A burn in the first mission that takes 17 health at 30 FPS took 142 at 240.
- Shock grenades grew long spikes, smoke drifted at the wrong speed, and above 120 FPS sounds stopped fading in and out.

SamiEnazi found several of these in their own port ([credits](#credits)).

### Controls

- **Mouse:** the same hand movement turns the view by the same angle, fast or slow. No aim assist. The old way is still there under
  **Settings** > **Controls** > **Mouse Look**.
- **Lightning Storm:** tilt the controller, or use the left stick, or **A** and **D**.
- **Camera:** it can stay where you left it instead of turning back behind Cole, and a small dot can replace the big aiming circle. Both are off at
  first, under **Settings** > **Controls** > **Camera and aiming**.
- **Forward roll:** Cole used to snap upright at the end of it. He doesn't now. **Settings** > **Game** > **Forward Roll** brings the snap back.
- **Running:** if you're tired of holding Shift, **Default Movement (Keyboard)** in the settings turns it around.

### Photo Mode

Stop the world, fly the camera, hide the HUD. There are 17 filters, 19 frames and sliders for brightness, color and more. **F2**, or **View** + **A** on a
controller. AletheiaXeno wrote it.

### Picture

- **Aspect ratios from 5:4 to 32:9.** You see more at the sides, nothing is stretched. Nobody has played the whole game that way yet, so it counts as
  experimental. **Settings** > **Display** > **Aspect Ratio**.
- **Ambient Occlusion, Bounced Light and Sun Glow** add soft shadows in corners, colour from lit walls and signs, and sky light around the edges of
  buildings. They are off, because the PS3 game didn't have them. **Settings** > **Graphics**.
- **Fog, bloom, the colour filter and the black bars in cutscenes** can each go, if you don't like them. **Settings** > **Graphics** > **Effects**.
- With a high detail distance the picture used to freeze, and on some starts textures were green. Both are fixed.

### Menus

- **F12** opens the settings in the middle of the game, **F10** the cheats ([all keys](#playing)).
- The save screen shows what is in a save before you load it: karma, progress, powers, districts, dead drops, blast shards and stunts.
- Button pictures switch with you between keyboard and controller.
- All 49 trophies have a page in the pause menu. AletheiaXeno made that too.

### Launcher and updates

- Settings, mods and saves are in the launcher. They come from dombom645's. The picture behind them is from your own copy of the game.
- An update tells you what is new and how long it will take. If you don't like it, go back.
- DLSS, DLAA and FSR 3 are one button each ([how](#dlss-and-fsr-optional)).
- The USA PlayStation Store version (`NPUA80480`) works, and saves can move between it and the European disc ([which copies work](#which-copies-work)).
- Own the Gigawatt Blades? **Mods & DLC** takes your own file.

The [changelog](CHANGELOG.md) has everything else, version by version. What was measured, and what did not work, is in
[docs/perf/TUNED_BASE.md](docs/perf/TUNED_BASE.md).

<p align="right"><a href="#top">Back to top</a></p>

## Playing

Start **Restrike** from the desktop or the Start menu and press **Play**. **Settings** open into Display, Graphics, Controls
and Game, saved to `settings.ini`; the same settings are in the game's pause menu under **Settings**.
**Saves** shows how far each save is, makes backups, restores them and copies saves from another install of this port.
Saves that are replaced are backed up first. Backups are in `infamous-recomp\gamedata\save-backups`.
`Restrike.exe --play` or `Play Restrike.cmd` starts the game straight away. The first start prepares the shaders,
so it takes a little longer. Controllers work as on the console, and keyboard and mouse are supported.

| Keyboard and mouse | |
|---|---|
| Right mouse button, then left | Aim, shoot |
| **Tab** | Map: move the mouse to pan, wheel to zoom |
| **F12** | Settings, while you play |
| **F10** | Cheats (turn them on first: **Settings** > **Game** > **Cheats**) |
| **F2** | Photo Mode (**Settings** > **Game** > **Photo Mode** changes the key) |
| **F1** | Frame rate; again for details, a third time to hide it |
| **F11** | Full screen |
| **Alt** (hold) | Release the pointer |
| **T** in the pause menu | Trophies |

| Controller: hold **View** (Select, Share, Create, Minus) and press | |
|---|---|
| **Y** / Triangle | Settings |
| **X** / Square | Cheats |
| **B** / Circle | Frame rate |
| **A** / Cross | Photo Mode |

View alone still opens the map, when you let go of it. In the pause menu, Triangle (Y) shows your trophies.
`PAD_SHORTCUTS=0` turns these shortcuts off.

When you start playing, the keys or buttons are shown in a corner for a few seconds. **Settings** > **Game** > **Key Hints at Start**
turns that off.

<details>
<summary><b>Mouse look and camera in detail</b></summary>

**Mouse look** defaults to **Native** on Windows: the same hand movement always turns the view by the same angle, at any speed
and any frame rate, with no smoothing, no acceleration and no aim assist. **Mouse Speed** and **Aim Mouse Speed** are under
**Settings** > **Controls** in the launcher or with **F12** in the game. At 100% and 800 DPI, a full turn takes 11 cm of desk,
14 cm while aiming. **Mouse Look** > **Stick** makes the mouse work like a controller stick instead.
When the mouse or the stick rests while Cole moves, the view slowly turns back behind him, as in the original. **Camera Follows Cole** turns that off,
for mouse and controller. **Aiming Circle** > **Small Dot** puts a dot in place of the big circle.
In `settings.ini`: `PAD_MOUSE_LOOK`, `PAD_MOUSE_AIM` (per cent), `PAD_MOUSE_NATIVE` (`1` Native, `0` Stick), `PAD_MOUSE_FOLLOW` (`1` on, `0` off) and `AIM_DOT` (`1` = the dot).

</details>

<details>
<summary><b>Cheats</b></summary>

The cheats are off at first: turn on **Settings** > **Game** > **Cheats**, then **F10** opens them. God Mode, Infinite Energy,
Max Health x2/x5/x10, Super Speed, Hide Cole and Player Model (play as Zeke, Trish, Kessler, Alden or John) stay on until you
turn them off; Refill Health, Add XP, Good and Evil Karma, Kill Enemies and Kill Civilians work once. **R** turns everything
off, and so does turning **Cheats** off again.

</details>

<details>
<summary><b>Frame rate display and test keys</b></summary>

The second press of **F1** shows a graph of the frame times, the slowest 1% and 0.1%, graphics card, graphics memory and CPU use. **F3** to **F9** are test keys and do nothing unless you turn on **Test Keys** in the settings: some change how the city is drawn, others write test recordings into the game folder.

</details>

<p align="right"><a href="#top">Back to top</a></p>

## How it runs

Measured while playing, missions included: 1080p with DLAA, no frame rate limit, on a Ryzen 7 5800X3D and an RTX 4060
(before the newest Tuned version was merged). We have played and tested for much longer since then.

| Settings | Average |
|---|---|
| Default | 167 fps |
| Everything at maximum | about 100-135 fps |

The slowest 1% was at 89 fps. The sewers were not part of this measurement. For slower processors see
[Fewer CPU cores](#how-it-runs).

<details>
<summary><b>Fewer CPU cores (simulated)</b></summary>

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

</details>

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

<p align="right"><a href="#top">Back to top</a></p>

## Questions

<details>
<summary><b>Is the game in the download?</b></summary>

No. You need your own copy. The patches quote a few lines of its translated code, and that is all.

</details>

<details>
<summary><b>Windows says it does not know the publisher</b></summary>

That is because Setup is not signed. If you want to check your download, every release has the checksums in `SHA256SUMS.txt`.

</details>

<details>
<summary><b>Do I lose my saves when I update?</b></summary>

No, updates don't touch them. You can also make a backup under **Saves** in the launcher.

</details>

<details>
<summary><b>I already play Tuned. Can I bring my saves?</b></summary>

Yes: **Saves** > **Copy from another install**. It also converts between the European and the USA version.

</details>

<details>
<summary><b>It stutters</b></summary>

Try **Settings** > **Display** > **Graphics Memory** on Reserved. If that doesn't help, press **F1** twice while it happens and put what you see in your report.

</details>

<details>
<summary><b>Linux? Steam Deck? Android?</b></summary>

Not yet. We want to, but nobody has started on it.

</details>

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

<p align="right"><a href="#top">Back to top</a></p>

## What comes from Tuned

This part is dombom645's work and mostly their own description. The numbers come from their test PC.

<details>
<summary><b>Everything Tuned brought</b></summary>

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
  busy CPU. [How it runs with fewer cores](#how-it-runs) is below.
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

</details>

**The whole game has not been tested yet.** dombom645 has completed the first 9 missions and most of the side missions on
the first island, only on an Evil playthrough. Later missions and a Good playthrough may have unknown problems. If you
find one, please say which mission you were in.

Known problem: Tuned froze once in a long session, and the cause has not been found.

## Planned

- Playing the whole story, and the experimental aspect ratios on real screens.
- Later: Linux and Android. This has not been started.

## For developers

<details>
<summary><b>Building the programs</b></summary>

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

</details>

<details>
<summary><b>How it works</b></summary>

| Path | Contents |
|---|---|
| `ps3recomp` | The recompiler toolkit and runtime: PPU and SPU lifters, HLE system libraries, RSX on Direct3D 12, audio and input |
| `infamous-recomp` | The inFamous-specific parts: program entry, game stubs and fixes, asset tools |
| `installer` | Launcher, Setup, updater and installer: reads the disc, regenerates the code from your game, applies `installer/base-patches`, runs this version's passes, builds |
| `installer/infamous.toml` | Everything about the game and the port: pipeline steps, generated files, build and launch settings |
| `installer/base-patches` | The original port's patches for the lifted code, and the hashes of its files |
| `installer/generated.lock` | Hashes of the finished generated files |
| `infamous-recomp/spu/*/native.h`, `infamous-recomp/main_*.h` | Hand-written replacements for the heaviest parts of the game code |

</details>

## Credits

| Who | What they made |
|---|---|
| **whompay** and contributors | The port itself: the game running on a PC, its settings, trainer, keyboard and mouse support |
| **dombom645** | Most of the speed, many fixes, picture mods, the launcher with mods and saves. They [allowed us to build on it](https://github.com/dombom645/inFAMOUSreborn-tuned/issues/1) |
| **AletheiaXeno** | RecompLauncher achievements with their cheat protection, the Trophies page and the Vibration setting ([issue 25](https://github.com/Drakfix/Restrike/issues/25)); Photo Mode ([issue 50](https://github.com/Drakfix/Restrike/issues/50)), Steady Sound and the fix for the crash in heavy fights ([issue 49](https://github.com/Drakfix/Restrike/issues/49)) |
| **Restrike** | Lower input delay, fewer freezes, a stable picture at the highest settings, smoother movement, support for the USA PlayStation Store version, and its own launcher, Setup and updates ([details](#what-restrike-adds)) |

- [dombom645](https://github.com/dombom645/inFAMOUSreborn-tuned), who made inFAMOUSreborn Tuned, the version Restrike
  is built on (its launcher's settings, mods and saves are used here too), and allowed us to use it.
- [whompay and the contributors of inFAMOUSreborn](https://github.com/whompay/inFAMOUSreborn), who made the port both versions are based on.
- [boingusoalgo](https://github.com/boingusoalgo/inFAMOUSreborn-oalgo), who found how to widen the game's camera and wrote the placing of
  the HUD on ultrawide screens (MIT, in `ps3recomp/libs/video`).
- [AletheiaXeno](https://github.com/AletheiaXeno), who wrote the RecompLauncher achievements, the protection against cheats and changed
  game files, the Trophies page and the Vibration setting, Photo Mode, Steady Sound and the fix for
  the crash in very heavy fights.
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

---

<p align="center"><sub>A fan project. Sony and Sucker Punch have nothing to do with it. inFAMOUS and PlayStation belong to them.</sub></p>
