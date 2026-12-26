# Setup, launcher and updater

Three programs from one Rust crate:

| Program | Shipped as | What it does |
|---|---|---|
| `infamous-setup` | `Restrike-Setup.exe` | The window players download. Carries the whole publishable tree inside itself |
| `infamous-launch` | `Restrike.exe` | The launcher: play, settings, updates, saves, repair |
| `infamous-installer` | `installer/infamous-installer.exe` | The command line behind both, and the maintainer's tools |

The game and its data files are not in the repository; the patches quote parts of its translated code. The installer
regenerates the game code from the player's own copy,
applies the port's patches and performance passes, compiles it and writes the launch files.

```bat
cd installer
cargo build --release
cargo test --release
```

`infamous-installer` has no third-party code (`--no-default-features` builds it alone). The two windows use egui.

## The look

- `src/ui.rs` holds everything both windows share: colours, fonts, wordmark, buttons, option rows, controller input.
- `brand/make_brand.py` draws the wordmark and the icon and writes every file in `brand/`.
- `src/launch.rs`, `src/mods.rs` and `src/saves.rs` hold what the launcher does, without any drawing. They are dombom645's,
  with small changes. The settings rows must match the in-game menu (`rsx_ui_overlay.c`, checked by a test) and the mods'
  names must match `rsx_picmods.h`.
- The background picture is `PS3_GAME/PIC1.PNG` from the player's own copy. It is never copied or committed. Without
  it, a city in a storm is drawn (`src/city.rs`). **Screenshots for this repository must show that city.**
- With `--features shots`, `RESTRIKE_SHOT=<file.png>` saves a picture of a window and quits (`RESTRIKE_PAGE`,
  `RESTRIKE_TAB`, `RESTRIKE_KARMA`, `RESTRIKE_POSE` and `RESTRIKE_KEYS` choose what it shows).

## The command line

Double-click `infamous-installer.exe`, or run it from a terminal:

```bat
infamous-installer --game "D:\Dumps\inFamous" --rpcs3 "C:\RPCS3\rpcs3.exe"
infamous-installer --game "C:\RPCS3\dev_hdd0\game\NPUA80480" --rpcs3 "C:\RPCS3\rpcs3.exe"
infamous-installer doctor          :: check the prerequisites only
```

The installer runs these steps:

1. It reads `PARAM.SFO`, which tells it the version, and refuses any version that `infamous.toml` doesn't list.
2. It decrypts `EBOOT.BIN` to `EBOOT.elf` with `rpcs3 --decrypt` if needed. You can also do this
   yourself in RPCS3 with *Utilities → Decrypt PS3 Binaries*.
3. It checks the SHA-256 of `EBOOT.elf` against the executable that version of the port was made from.
4. It links your dump into the checkout (a directory junction, so nothing is copied). An installed PlayStation Store
   game gets a folder with a `PS3_GAME` link in it, so everything finds the layout of a disc.
5. It creates a private Python environment in `.installer\venv` and installs the toolkit's packages.
6. It runs the generation pipeline: PPU lift, SPU images, job manager, the 21 WWS job modules, the
   plugin blobs, the SPU post-passes and the UI assets.
7. The last game-code step (`ps3recomp/tools/perf_passes.py`) checks the lifted files against
   `installer/base-patches/base.lock`, applies the original port's patches from `installer/base-patches/`,
   then runs this version's passes and `installer/hand.patch`. Every file is checked against
   `installer/generated.lock` afterwards. The result is byte-identical to the maintainer's tree.
8. It runs CMake and Ninja with clang-cl, using the same settings as `build.cmd`. On a CPU without AVX2, FMA or BMI2
   CMake switches to the compatibility build (`PORT_CPU_COMPAT`): plain SSE4.1, with the missing instructions replaced
   by `ps3recomp/runtime/ppu/compat_simd.h`.
9. It writes `Play Restrike.cmd`, `Update Restrike.cmd` and `installer/launch.txt`.

Finished steps are skipped when you run the installer again, so an interrupted install continues
where it stopped. `--regen` starts the pipeline over.

### Game versions

`[game]` in `infamous.toml` describes the European disc version. Every other version has a `[[version]]` section with its title
ids, the hash of its executable, its folder in `installer/versions/` and the `vars` that differ. A step with `versions = [...]`
runs only for those. The version's `generated.lock` lists only the files that differ from the main one.

The port's hand-written code names European addresses. `ps3recomp/tools/region_port.py` copies it to `.installer/region/<id>` with
the addresses from `infamous-recomp/tools/region/<id>.txt` before every build, and CMake builds that copy. **New hand-written code
that names a game address needs it in this table;** the build stops and says which one is missing. `ps3recomp/tools/pgo_region.py`
renames the functions in the compiler profile the same way.

Each version is built from its own source folder. If an install changes to another version, the build folder is set up again.

### Add-ons (DLSS, FSR 3)

The repository must never contain NVIDIA's or AMD's files. `[[addon]]` in `infamous.toml` names the maker's repository, a fixed
commit, and size and SHA-256 of each file the game needs. `install --add dlss` (or `fsr`) downloads them from there to `dlss-sdk` /
`fsr-sdk`, checks them and builds; `install --remove dlss` takes them away again. The launcher and Setup use the same two options
and show the maker's license first. CMake turns the feature on when the files are there.

To move to a newer version, change `tag`, `commit` and the file lines, and check which headers the new ones include. Players who
added it get the new files with their next update. Folders filled by hand (no `.installer/addons/<id>`) are used but never changed.

### Updating

```bat
infamous-installer update            :: install the newest release
infamous-installer update --check    :: only report whether there is one
```

The launcher's Updates page runs the same command.

1. It asks GitHub for the newest **release** of `[update].repo` and compares it with `[product].version`.
2. It compares each file's git blob hash at the release's tag with the local file (a CRLF copy of an LF file counts as
   equal), downloads only what differs and checks every download against its hash. The programs come from the release's
   attached files and must match `SHA256SUMS.txt`.
3. It copies the working game to `infamous-recomp/build-previous`, moves the new files into place and hands over to the new
   installer, which rebuilds what changed. If `generated.lock` changed, the game code is regenerated and patched again.
4. Until that has worked, the old game stays playable. An interrupted update continues the next time.

Going back only switches `installer/launch.txt` to the kept copy.

A folder with `.git` in it is never updated unless you pass `--force`. `--branch <name>` follows a branch instead of
releases, for testing. Downloads use `curl.exe` and `tar.exe`, which are part of Windows.

## Releasing

1. If anything changed that affects generated code (the tools in `ps3recomp/tools` or `infamous-recomp/tools`, `hand.patch`, the steps in
   `infamous.toml`), run `make-patches` (see below) and commit the result. Otherwise every fresh install stops at
   "generated file(s) do not match". A development folder doesn't show this, because its files already exist.
2. Raise `[product].version` in `infamous.toml` and add its section to `CHANGELOG.md`.
3. Tag the commit `v<version>` and push the tag. `.github/workflows/release.yml` builds everything and makes a **draft**.
4. Install the game from the draft's Setup into an empty folder, then publish the draft. From then on launchers offer it,
   and RecompLauncher installs the zip.

By hand: `infamous-installer package --out dist\Restrike-Setup.exe` puts everything a release needs into `dist`.

## The setup program

One page: the game (disc image or folder), where to install, and which free tools are missing. **Install** gets the
tools with winget, unpacks the tree, copies the game out of a disc image and runs `infamous-installer install`.
On an existing installation it repairs or updates and keeps saves and settings. It refuses a git checkout and an
installation of another version of this port (one that updates from another repository).

Disc images: `infamous-installer extract-iso --iso game.iso --out DIR [--dkey game.dkey]` is the
same extractor on the command line. RPCS3 (`rpcs3 --decrypt`) unlocks EBOOT.BIN; the setup finds
rpcs3.exe in the usual places or asks for it.

## RecompLauncher

`Restrike-<version>-Windows-x64.zip` is the same tree without Setup, plus `recomplauncher.json`, a Python with the packages
the build needs and `installer/release-files.txt`. That last file marks a folder as RecompLauncher's; `src/managed.rs` has
everything that is different there:

- `Restrike.exe --prepare --game=... [--unlock=...]` builds the game without a window and prints `progress` lines. It runs
  again after every release and stops at once if the release builds the same game. After an update, files that did not change
  get their old time back, so only the rest is compiled.
- `Restrike.exe --play` stays until the game is closed. Exit code 20 means the copy of the game is gone, 21 that there is no build.
- The game runs in `recompdata`, so saves, settings, caches and logs are there. The player's copy is never written to: an
  unlocked `EBOOT.elf` goes to `recompdata\eboot`, and what the game installs on the console's hard disk (1.3 GB on the first
  start) to `recompdata\gamedata\dev_hdd0` (`PS3_HDD0_ROOT`). A Setup install keeps that in the game folder.
- Restrike's own updates are off.

`recomplauncher.json` is written by `infamous-installer launcher-file` from `infamous.toml` and the settings in
`src/launch.rs`. A test fails if it is out of date. `tools/make_portable.py` packs the zip; it needs an installed Python 3.10
or newer and puts a copy of that into the zip. The format is described in
[RecompLauncher's docs](https://github.com/elripalda/RecompLauncher/blob/main/docs/ADD-SUPPORT.md).

## For the maintainer

The patch set has to be created once on the development tree, and again whenever the
maintained generated files change. Do it for the European version first, then for every other version in a tree whose
`recompiled` and `assets` folders are that version's:

```bat
infamous-installer make-patches --game "D:\Dumps\inFamous"
infamous-installer export --out D:\publish\infamous-port
```

* `make-patches` exports a clean tree to `.installer\fresh`, which is exactly what a player
  downloads. It runs the pipeline there, compares the output with your `infamous-recomp`, and
  writes `installer/generated.lock` and `installer/patches/`. It doesn't change any of your files.
* It refuses to finish if publishing a patch would amount to publishing generated content:
  * A binary file differs from the pipeline's output.
  * The pipeline doesn't produce a file at all.
  * A patch carries more than half of a file.

  Each of these means a pipeline step is missing or uses different arguments than you used.
  Fix that step in `infamous.toml` and run `make-patches` again. `--keep-fresh` skips the
  re-export and `--regen` re-runs every step.
* `export` copies the publishable tree: ps3recomp, infamous-recomp and the installer, without
  `[generated]` files and without anything in `[export].exclude` (backups, dumps, logs, the game
  folder).

Everything about the game and the port is in `infamous.toml`: pipeline steps, which files count
as generated, build commands, launcher switches and export rules. You can change it without
rebuilding the installer.

### Line endings

Python's text mode writes CRLF on Windows and LF elsewhere, and the tree mixes both: the lifted PPU
units are CRLF except `ppu_recomp_000.cpp`, and the SPU sources are LF while `spu_v200.py`,
`spu_lifter.py` and `plug_lift.py` write CRLF on Windows. When a pipeline file and the maintained
file use different endings throughout, the patch starts with `# eol lf` (or `# eol crlf`): the
installer converts the file's endings first and then applies the hunks, so the patch holds only the
real edits instead of every line. Run `make-patches` on Windows, because that is what players run.
