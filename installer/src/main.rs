//! infamous-installer: builds the inFamous (BCES00220) PC recompilation from the player's own
//! copy of the game. The game code is regenerated here; the patches quote parts of it.
//!
//!   infamous-installer                       interactive install (double-click)
//!   infamous-installer install --game <dir>  regenerate, patch, build, create the launcher
//!   infamous-installer doctor                check Python / Visual Studio / clang-cl / CMake / Ninja
//!   infamous-installer update                install the newest release, rebuild what that needs
//!   infamous-installer make-patches --game <dir>   (maintainer) rebuild installer/patches + lock
//!   infamous-installer export --out <dir>    (maintainer) copy the publishable source tree

use infamous_installer::{
    addons, bail, game, hash, iso, lock, managed, manifest, payload, pipeline, toolchain, update,
    util,
};
use manifest::Manifest;
use pipeline::Vars;
use std::path::{Path, PathBuf};
use std::process::Command;
use util::{Ctx, Result};

const USAGE: &str = "\
infamous-installer -- build the inFamous PC port from your own game files

USAGE
  infamous-installer [install] [options]     regenerate the code from your game, build, make a launcher
  infamous-installer doctor  [options]       check that every tool the build needs is installed
  infamous-installer update  [options]       install the newest release from GitHub (only the files
                                             that changed), then rebuild what that needs
  infamous-installer make-patches --game DIR (maintainers) rebuild installer/patches from your tree
  infamous-installer export --out DIR        (maintainers) copy the publishable source tree to DIR
  infamous-installer package --out FILE.exe  (maintainers) build the one-file setup program
  infamous-installer portable --out DIR      (maintainers) the files of the RecompLauncher zip
  infamous-installer launcher-file           (maintainers) write recomplauncher.json from the settings
  infamous-installer extract-iso --iso FILE --out DIR [--dkey FILE | --key HEX]
                                             copy a PS3 disc image's files (decrypting 1:1 dumps)

OPTIONS
  --game DIR        your game dump: the folder that contains PS3_GAME
  --rpcs3 EXE       rpcs3.exe, used to decrypt EBOOT.BIN if there is no EBOOT.elf yet
  --eboot FILE      your decrypted EBOOT.elf, if it is not in the game's own folder
  --python EXE      Python 3.10+ to use (default: py launcher / python on PATH)
  --root DIR        the port checkout (default: found from the installer's location)
  --jobs N          worker processes for the lifters (default: CPU count)
  --build-jobs N    parallel compiler jobs (default: 4; each needs several GB of RAM)
  --add dlss|fsr    (install) also download NVIDIA DLSS / AMD FSR 3 from its maker and build it in;
                    that maker's license applies (see [[addon]] in infamous.toml)
  --remove dlss|fsr (install) take it away again and build without it
  --regen           redo every generation step instead of resuming
  --no-build        stop after generating and patching the sources
  --force           continue past the game-version and existing-files checks
  --allow-leaks     (make-patches) write the patch set even if it would carry generated content
  --keep-fresh      (make-patches) reuse .installer/fresh from the last run
  -y, --yes         don't ask questions; fail instead
  --check           (update) only report whether an update is available
  --repo OWNER/NAME (update) repository to update from (default: [update] in infamous.toml)
  --branch NAME     (update) take the port's files from this branch instead of the newest release
  --iso FILE        (extract-iso) the disc image
  --dkey FILE       (extract-iso) the image's disc key file; default: <image>.dkey next to it
  --key HEX         (extract-iso) the disc key as 32 hex digits
";

#[derive(Clone, Default)]
struct Opts {
    cmd: String,
    game: Option<PathBuf>,
    rpcs3: Option<PathBuf>,
    eboot: Option<PathBuf>,
    python: Option<PathBuf>,
    root: Option<PathBuf>,
    out: Option<PathBuf>,
    iso: Option<PathBuf>,
    dkey: Option<PathBuf>,
    key: Option<String>,
    jobs: Option<usize>,
    build_jobs: Option<usize>,
    regen: bool,
    no_build: bool,
    force: bool,
    allow_leaks: bool,
    keep_fresh: bool,
    yes: bool,
    interactive: bool,
    check: bool,
    repo: Option<String>,
    branch: Option<String>,
    /// (install) add-ons to download or take away before building.
    add: Vec<String>,
    remove: Vec<String>,
    /// (update, internal) the files are in place: only rebuild. An update that replaced this program
    /// hands over to the new one with it.
    finish: bool,
    /// (install, set by update) keep the timestamps of generated files whose content did not
    /// change, so regenerating does not force the compiler to rebuild everything.
    keep_mtimes: bool,
}

fn parse_args() -> Result<Opts> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    // Double-click (no args) or a folder dropped onto the exe: keep the window open at the end.
    let dropped = args.len() == 1 && !args[0].starts_with('-') && Path::new(&args[0]).exists();
    let mut o = Opts {
        interactive: args.is_empty() || dropped,
        ..Default::default()
    };
    let mut i = 0;
    let val = |i: &mut usize, name: &str| -> Result<String> {
        *i += 1;
        args.get(*i)
            .cloned()
            .ctx(|| format!("{name} needs a value"))
    };
    while i < args.len() {
        let a = args[i].clone();
        match a.as_str() {
            "install" | "doctor" | "update" | "make-patches" | "export" | "package"
            | "extract-iso" | "portable" | "launcher-file" | "help"
                if o.cmd.is_empty() =>
            {
                o.cmd = a
            }
            "-h" | "--help" => o.cmd = "help".into(),
            "--game" => o.game = Some(val(&mut i, &a)?.into()),
            "--rpcs3" => o.rpcs3 = Some(val(&mut i, &a)?.into()),
            "--eboot" => o.eboot = Some(val(&mut i, &a)?.into()),
            "--keep-times" => o.keep_mtimes = true,
            "--python" => o.python = Some(val(&mut i, &a)?.into()),
            "--root" => o.root = Some(val(&mut i, &a)?.into()),
            "--out" => o.out = Some(val(&mut i, &a)?.into()),
            "--iso" => o.iso = Some(val(&mut i, &a)?.into()),
            "--dkey" => o.dkey = Some(val(&mut i, &a)?.into()),
            "--key" => o.key = Some(val(&mut i, &a)?),
            "--jobs" => o.jobs = Some(val(&mut i, &a)?.parse().ctx(|| "--jobs needs a number")?),
            "--build-jobs" => {
                o.build_jobs = Some(
                    val(&mut i, &a)?
                        .parse()
                        .ctx(|| "--build-jobs needs a number")?,
                )
            }
            "--regen" => o.regen = true,
            "--no-build" => o.no_build = true,
            "--force" => o.force = true,
            "--allow-leaks" => o.allow_leaks = true,
            "--keep-fresh" => o.keep_fresh = true,
            "-y" | "--yes" => o.yes = true,
            "--check" => o.check = true,
            "--finish" => o.finish = true,
            "--add" => o.add.push(val(&mut i, &a)?),
            "--remove" => o.remove.push(val(&mut i, &a)?),
            "--repo" => o.repo = Some(val(&mut i, &a)?),
            "--branch" => o.branch = Some(val(&mut i, &a)?),
            _ if !a.starts_with('-') && o.game.is_none() && Path::new(&a).exists() => {
                o.game = Some(a.into())
            }
            _ => bail!("unknown argument '{a}' (try --help)"),
        }
        i += 1;
    }
    if o.cmd.is_empty() {
        o.cmd = "install".into();
    }
    Ok(o)
}

/// The checkout root is the folder holding `installer/infamous.toml`.
fn find_root(explicit: Option<&Path>) -> Result<PathBuf> {
    let has = |d: &Path| d.join("installer").join("infamous.toml").is_file();
    if let Some(r) = explicit {
        if has(r) {
            return Ok(util::absolute(r));
        }
        bail!("{} has no installer/infamous.toml", r.display());
    }
    // The working directory first (running from inside a checkout), then the exe's location
    // (double-clicked from <root>\ or <root>\installer\).
    let mut starts = Vec::new();
    if let Ok(cwd) = std::env::current_dir() {
        starts.push(cwd);
    }
    if let Ok(exe) = std::env::current_exe() {
        starts.push(util::absolute(&exe));
    }
    for s in starts {
        let mut d: Option<&Path> = Some(&s);
        for _ in 0..8 {
            let Some(x) = d else { break };
            if has(x) {
                return Ok(util::absolute(x));
            }
            d = x.parent();
        }
    }
    bail!("could not find the port checkout (a folder with installer/infamous.toml). Run the installer from inside it, or pass --root.")
}

struct Session {
    o: Opts,
    root: PathBuf,
    installer_dir: PathBuf,
    m: Manifest,
}

impl Session {
    fn jobs(&self) -> usize {
        self.o.jobs.unwrap_or_else(|| {
            std::thread::available_parallelism()
                .map(|n| n.get())
                .unwrap_or(4)
        })
    }

    /// The game folder: --game, the existing link in the checkout, or ask.
    fn game(&self) -> Result<game::Game> {
        if let Some(g) = &self.o.game {
            return game::locate(g);
        }
        if let Some(l) = &self.m.link_name {
            let p = self.root.join(l);
            if p.join("PS3_GAME").is_dir() {
                return game::locate(&p);
            }
        }
        if self.o.yes {
            bail!("pass --game <folder that contains PS3_GAME>");
        }
        println!();
        println!(
            "Where is your {} game dump? (the folder that contains PS3_GAME; you can drag it here)",
            self.m.game_title
        );
        loop {
            let a = util::prompt("> ");
            if a.is_empty() {
                bail!("no game folder given");
            }
            match game::locate(Path::new(&a)) {
                Ok(g) => return Ok(g),
                Err(e) => println!("    {e}"),
            }
        }
    }

    /// This session with the manifest set up for the version of the game in `g`.
    fn for_game(&self, g: &game::Game) -> Session {
        let m = self.m.for_title_id(g.title_id());
        if !m.version_dir.is_empty() {
            util::info(&format!("Version of the game: {}", m.version_id));
        }
        Session {
            o: self.o.clone(),
            root: self.root.clone(),
            installer_dir: self.installer_dir.clone(),
            m,
        }
    }

    fn check_title(&self, g: &game::Game) -> Result<()> {
        util::info(&format!(
            "Game: {} [{}] at {}",
            g.title(),
            g.title_id(),
            g.root.display()
        ));
        if !self.m.title_ids.is_empty() && !self.m.title_ids.iter().any(|t| t == g.title_id()) {
            let msg = format!(
                "this port is for {} ({}), but the dump is {} [{}]",
                self.m.game_title,
                self.m.title_ids.join(", "),
                g.title(),
                g.title_id()
            );
            if !self.o.force {
                bail!("{msg}. (--force tries anyway; it will almost certainly fail.)");
            }
            util::warn(&msg);
        }
        Ok(())
    }

    /// A decrypted EBOOT.elf in USRDIR, creating it if needed.
    fn eboot(&self, g: &game::Game, py: Option<&Path>) -> Result<PathBuf> {
        let mut elf = g.eboot_elf();
        // RecompLauncher's players keep their copy as it is: the unlocked file goes to the data folder.
        // The same if the one in their copy belongs to another version of the game.
        let right = |p: &Path| {
            self.o.force || hash::sha256_file(p).is_ok_and(|h| self.m.is_eboot_of(g.title_id(), &h))
        };
        let own = managed::eboot_dir(&self.root, g.title_id())
            .filter(|_| !elf.is_file() || (!right(&elf) && g.eboot_bin().is_file()));
        if let Some(d) = &own {
            elf = d.join("EBOOT.elf");
            if let Some(e) = &self.o.eboot {
                util::copy_file(e, &elf)?;
            } else if elf.is_file() && !right(&elf) && g.eboot_bin().is_file() {
                util::info(
                    "The program file unlocked earlier is from another copy; it is made again.",
                );
                std::fs::remove_file(&elf)?;
            }
        }
        if elf.is_file() {
            match game::classify(&elf)? {
                game::Kind::Elf => return Ok(elf),
                k => bail!(
                    "{} exists but is not a decrypted PPU ELF ({k:?}); delete it and run again",
                    elf.display()
                ),
            }
        }
        let bin = g.eboot_bin();
        if !bin.is_file() {
            bail!(
                "neither EBOOT.elf nor EBOOT.BIN is in {}",
                g.usrdir.display()
            );
        }
        match game::classify(&bin)? {
            game::Kind::Elf => {
                util::copy_file(&bin, &elf)?;
            }
            game::Kind::DebugSelf => {
                let py = py.ctx(|| "internal: python not ready")?;
                let tool = util::join_slash(&self.root, &self.m.toolkit)
                    .join("tools")
                    .join("unfself.py");
                util::run(Command::new(py).arg(&tool).arg(&bin).arg("-o").arg(&elf))?;
            }
            game::Kind::RetailSelf => {
                let rpcs3 = self.o.rpcs3.clone().or_else(|| {
                    // A copy of RPCS3 that lives next to the checkout.
                    [self.root.join("tools").join("rpcs3").join("rpcs3.exe")]
                        .into_iter()
                        .find(|p| p.is_file())
                });
                let rpcs3 = match rpcs3 {
                    Some(r) => r,
                    None if !self.o.yes => {
                        println!("\n{}\n", game::manual_decrypt_help(&bin));
                        let a = util::prompt("Path to rpcs3.exe (or Enter to stop): ");
                        if a.is_empty() {
                            bail!("EBOOT.elf is needed; decrypt EBOOT.BIN and run the installer again");
                        }
                        PathBuf::from(a)
                    }
                    None => bail!("{}", game::manual_decrypt_help(&bin)),
                };
                if let Some(d) = &own {
                    // RPCS3 writes next to the file it is given.
                    let copy = d.join("EBOOT.BIN");
                    util::copy_file(&bin, &copy)?;
                    let r = game::decrypt_with_rpcs3(&rpcs3, &copy);
                    let _ = std::fs::remove_file(&copy);
                    r?;
                } else {
                    game::decrypt_with_rpcs3(&rpcs3, &bin)?;
                }
                if !elf.is_file() {
                    bail!(
                        "RPCS3 finished but {} was not created.\n    {}",
                        elf.display(),
                        game::manual_decrypt_help(&bin)
                    );
                }
            }
            game::Kind::Unknown => bail!("{} is not a PS3 executable", bin.display()),
        }
        match game::classify(&elf)? {
            game::Kind::Elf => Ok(elf),
            _ => bail!("{} is not a valid decrypted ELF", elf.display()),
        }
    }

    fn python(&self) -> Result<PathBuf> {
        util::heading("Python");
        if let (None, Some(p)) = (&self.o.python, toolchain::bundled_python(&self.root)) {
            util::info("Using the Python that came with this download.");
            // Whatever is set up for another Python on this PC must not reach this one.
            std::env::remove_var("PYTHONHOME");
            std::env::remove_var("PYTHONPATH");
            std::env::set_var("PYTHONNOUSERSITE", "1");
            return Ok(p);
        }
        let (base, v) = toolchain::find_python(self.o.python.as_deref(), self.m.py_min)?;
        util::info(&format!(
            "Using Python {}.{} ({})",
            v.0,
            v.1,
            base.prog.join(" ")
        ));
        let reqs: Vec<PathBuf> = self
            .m
            .py_requirements
            .iter()
            .map(|r| util::join_slash(&self.root, r))
            .collect();
        for r in &reqs {
            if !r.is_file() {
                bail!("missing {}", r.display());
            }
        }
        toolchain::prepare_venv(
            &base,
            &self.root.join(".installer").join("venv"),
            &reqs,
            &self.m.py_packages,
        )
    }
}

fn eboot_hash_check(s: &Session, elf: &Path, lock: Option<&lock::Lock>) -> Result<String> {
    let sha = hash::sha256_file(elf)?;
    util::info(&format!("EBOOT.elf sha256 {sha}"));
    let mut expected: Vec<String> = s.m.eboot_sha256.clone();
    if let Some(e) = lock.and_then(|l| l.eboot.clone()) {
        expected.push(e);
    }
    if !expected.is_empty() && !expected.contains(&sha) {
        let msg = &match s.m.title_of_eboot(&sha) {
            Some(t) => format!(
                "{} is the program file of another version of the game ({t}{})",
                elf.display(),
                game::version_name(t)
                    .map(|n| format!(", {n}"))
                    .unwrap_or_default()
            ),
            None => format!(
                "this EBOOT.elf is not one of the versions the port was made from ({}, each as first released, without an update)",
                s.m.title_ids.join(", ")
            ),
        };
        if !s.o.force {
            bail!("{msg}.\n    --force tries anyway; expect the patch step to fail.");
        }
        util::warn(msg);
    }
    Ok(sha)
}

fn cmd_install(s: &Session) -> Result<()> {
    println!("{} {} installer", s.m.product, s.m.version);
    println!("Checkout: {}", s.root.display());
    for id in &s.o.remove {
        addons::remove(&s.root, addons::find(&s.m, id)?)?;
    }
    for id in &s.o.add {
        let a = addons::find(&s.m, id)?;
        util::heading(&format!("Downloading {}", a.name));
        addons::add(&s.root, a)?;
    }
    addons::refresh(&s.root, &s.m);
    util::heading("Game files");
    let mut g = s.game()?;
    s.check_title(&g)?;
    let s = &s.for_game(&g);
    let Some(lock) = s.m.load_lock(&s.installer_dir)? else {
        bail!(
            "{} is missing, so there is no patch set for this checkout.\n    \
             (Maintainers: run `infamous-installer make-patches --game <dir>` on the development tree.)",
            s.m.patch_home(&s.installer_dir).join("generated.lock").display()
        );
    };

    // A tree whose generated files are already final (the maintainer's own tree, or an earlier
    // install that finished) only needs building.
    util::heading("Checking the generated sources");
    let ready = !s.o.regen && pipeline::lock_satisfied(&s.m, &s.root, &lock)?;
    if ready {
        util::info(&format!(
            "All {} generated files already match the port's patch set.",
            lock.files.len()
        ));
    }

    // Refuse to overwrite a development tree's hand-maintained generated files.
    let state_path = s.root.join(".installer").join("state");
    let state = lock::State::load(&state_path);
    // An install was started here, even if a power cut left nothing readable in its state.
    let ours = state_path.exists() || managed::is(&s.root);
    if !ready && state.eboot.is_none() && !ours && !s.o.force {
        let existing = util::select_files(
            &s.root,
            &s.m.gen_include,
            &s.m.gen_exclude,
            pipeline::SKIP_DIRS,
        )?;
        let existing: Vec<String> = existing.into_iter().filter(|f| !s.m.is_loose(f)).collect();
        if !existing.is_empty() {
            bail!(
                "{} generated file(s) already exist here (e.g. {}) and do not match the port's patch set.\n    \
                 This looks like a development tree with unpublished edits; installing would overwrite them.\n    \
                 Run `make-patches` first, use a clean checkout (or `export`), or pass --force to replace them.",
                existing.len(),
                existing[0]
            );
        }
    }

    let py = s.python()?;
    util::heading("Executable");
    let mut elf = s.eboot(&g, Some(&py))?;
    let sha = eboot_hash_check(s, &elf, Some(&lock))?;

    if let Some(l) = &s.m.link_name {
        if let Some(linked) = pipeline::link_game(&s.root, l, &g)? {
            if elf == g.eboot_elf() {
                elf = linked.eboot_elf();
            }
            g = linked;
        }
    }

    let mut vars = pipeline::workspace_vars(&s.m, &s.root, &s.installer_dir);
    pipeline::game_vars(&mut vars, &s.m, &g, &elf)?;
    vars.set_path("python", &py);
    vars.set("jobs", s.jobs().to_string());

    if ready {
        util::info("Skipping regeneration (--regen redoes it).");
        pipeline::run_revised(&s.m, &s.root, &vars)?;
    } else {
        // An earlier run got all the way through, so files were lost or changed since. The finished
        // steps can't be skipped then; whatever comes out the same is not compiled again.
        let damaged = state.applied && !s.o.regen;
        if damaged {
            util::info("Some of the game code is missing or damaged, so it is made again.");
        }
        let before = snapshot_generated(s, &lock)?;
        let fresh = s.o.regen
            || damaged
            || state.done.is_empty()
            || state.eboot.as_deref() != Some(sha.as_str());
        if let Err(e) = generate(s, &vars, &sha, &lock, fresh) {
            // Continuing after a crash or a power cut: files of finished steps can be damaged.
            if fresh || state.done.is_empty() {
                return Err(e);
            }
            util::warn(&format!("continuing where it stopped did not work: {e}"));
            util::info("The game code is made again from the start.");
            generate(s, &vars, &sha, &lock, true)?;
        }
        if !before.is_empty() {
            let kept = restore_mtimes(&before);
            util::info(&format!(
                "{kept} of {} generated file(s) unchanged (they will not be recompiled)",
                before.len()
            ));
        }
    }

    if s.o.no_build {
        util::heading("Sources are ready (--no-build)");
        return Ok(());
    }
    pipeline::before_build(&s.m, &s.root, &vars)?;
    let exe = build(s, &mut vars)?;
    let launcher = write_launcher(s, &vars, &exe, &elf, &g)?;
    update::forget_rollback(&s.root);
    update::set_built_version(&s.root, &s.m.version)?;
    let _ = std::fs::remove_file(update::pending_path(&s.root));
    util::heading("Done");
    util::info(&format!("Start the game with: {}", launcher.display()));
    Ok(())
}

/// The generation steps, then the port's patches. `fresh`: also the steps that are done already.
fn generate(s: &Session, vars: &Vars, sha: &str, lock: &lock::Lock, fresh: bool) -> Result<()> {
    util::heading("Regenerating the game code from your files");
    let failed = pipeline::run_steps(&s.m, &s.root, vars, sha, fresh)?;
    if !failed.is_empty() {
        util::warn(&format!(
            "optional steps failed: {} (the matching features stay off)",
            failed.join(", ")
        ));
    }

    util::heading("Applying the port's patches");
    let tolerate: Vec<String> =
        s.m.steps
            .iter()
            .filter(|st| failed.contains(&st.id))
            .flat_map(|st| st.outputs.clone())
            .collect();
    pipeline::apply_lock(&s.m, &s.root, &s.installer_dir, lock, &tolerate, fresh)?;
    let state_path = s.root.join(".installer").join("state");
    let mut st = lock::State::load(&state_path);
    st.applied = true;
    st.save(&state_path)?;
    Ok(())
}

fn build(s: &Session, vars: &mut Vars) -> Result<PathBuf> {
    util::heading("Compiler");
    let env = toolchain::detect_build_env(&s.root)?;
    if let Some(vs) = &env.vs_path {
        util::info(&format!("Visual Studio: {}", vs.display()));
    }
    util::info(&format!("clang-cl/clang: {}", env.cc.display()));
    util::info(&format!(
        "CMake: {}  Ninja: {}",
        env.cmake.display(),
        env.ninja.display()
    ));
    vars.set_path("cmake", &env.cmake);
    vars.set_path("ninja", &env.ninja);
    vars.set_path("cc", &env.cc);
    vars.set_path("cxx", &env.cxx);
    let bj = s.o.build_jobs.unwrap_or_else(default_build_jobs);
    util::info(&format!("Compiling with {bj} parallel job(s)"));
    vars.set("build_jobs", bj.to_string());

    let (configure, compile, exe) = if cfg!(windows) {
        (&s.m.build_configure, &s.m.build_compile, &s.m.build_exe)
    } else {
        (
            &s.m.build_configure_unix,
            &s.m.build_compile_unix,
            &s.m.build_exe_unix,
        )
    };
    if configure.is_empty() || compile.is_empty() {
        bail!("the manifest has no build commands for this platform");
    }
    // CMake reads backslashes in -D values as escapes; give it forward slashes.
    let mut bvars = vars.clone();
    if cfg!(windows) {
        for (_, v) in bvars.0.iter_mut() {
            *v = v.replace('\\', "/");
        }
    }
    let mk = |argv: &[String]| -> Result<Command> {
        let argv = bvars.expand_all(argv)?;
        let mut c = Command::new(&argv[0]);
        c.args(&argv[1..])
            .current_dir(&s.root)
            .envs(env.env.iter().map(|(k, v)| (k.as_str(), v.as_str())));
        Ok(c)
    };
    util::heading("Configuring (CMake)");
    let configure = bvars.expand_all(configure)?;
    forget_other_source(&configure)?;
    if let Some(i) = configure.iter().position(|a| a == "-B") {
        let n = pipeline::drop_wiped(Path::new(&configure[i + 1]));
        if n > 0 {
            util::info(&format!(
                "{n} file(s) of an interrupted build are damaged; they are made again."
            ));
        }
    }
    util::run(&mut mk(&configure)?)?;
    util::heading("Compiling -- the lifted code is huge; expect a long first build");
    let log = PathBuf::from(vars.expand(&s.m.build_log)?);
    toolchain::run_logged(&mut mk(compile)?, &log)?;
    let exe = PathBuf::from(vars.expand(exe)?);
    if !exe.is_file() {
        bail!("the build finished but {} is missing", exe.display());
    }
    util::info(&format!("Built {}", exe.display()));
    Ok(exe)
}

/// Each version of the game is built from its own source folder, and CMake refuses a build folder that was set up for
/// another one: after a change of version, forget the old setup. The game built before stays until the new one is done.
fn forget_other_source(configure: &[String]) -> Result<()> {
    let after = |k: &str| {
        let i = configure.iter().position(|a| a == k)?;
        configure.get(i + 1).map(PathBuf::from)
    };
    let (Some(source), Some(build)) = (after("-S"), after("-B")) else {
        return Ok(());
    };
    let cache = build.join("CMakeCache.txt");
    let Ok(text) = std::fs::read_to_string(&cache) else {
        return Ok(());
    };
    let was = text
        .lines()
        .find_map(|l| l.strip_prefix("CMAKE_HOME_DIRECTORY:INTERNAL="));
    if was.is_none_or(|w| util::absolute(Path::new(w)) == util::absolute(&source)) {
        return Ok(());
    }
    util::info("The build folder belongs to another version of the game; it is set up again.");
    std::fs::remove_file(&cache).ctx(|| format!("removing {}", cache.display()))?;
    let files = build.join("CMakeFiles");
    if files.is_dir() {
        std::fs::remove_dir_all(&files).ctx(|| format!("removing {}", files.display()))?;
    }
    Ok(())
}

/// (path, sha256, modified time) of every generated file present before regeneration.
fn snapshot_generated(
    s: &Session,
    lock: &lock::Lock,
) -> Result<Vec<(PathBuf, String, std::time::SystemTime)>> {
    let mut v = Vec::new();
    for e in &lock.files {
        let p = util::join_slash(&s.root, &e.path);
        if let Ok(md) = std::fs::metadata(&p) {
            if let (true, Ok(t)) = (md.is_file(), md.modified()) {
                v.push((p.clone(), hash::sha256_file(&p)?, t));
            }
        }
    }
    Ok(v)
}

/// Put back the old timestamp of every file whose content came out identical.
fn restore_mtimes(before: &[(PathBuf, String, std::time::SystemTime)]) -> usize {
    let mut n = 0;
    for (p, h, t) in before {
        if hash::sha256_file(p).map(|x| x == *h).unwrap_or(false) {
            if let Ok(f) = std::fs::OpenOptions::new().write(true).open(p) {
                if f.set_modified(*t).is_ok() {
                    n += 1;
                }
            }
        }
    }
    n
}

fn cmd_update(s: &Session) -> Result<()> {
    println!("{} {}: update", s.m.product, s.m.version);
    println!("Folder: {}", s.root.display());
    if managed::is(&s.root) {
        bail!("RecompLauncher keeps this copy up to date. Update it there.");
    }
    let pending_marker = update::pending_path(&s.root);
    if s.o.finish {
        return finish_update(s);
    }
    if update::is_dev_checkout(&s.root) && !s.o.check && !s.o.force {
        bail!(
            "this folder is a git working copy (it has a .git), and an update would overwrite the edits in it.\n    \
             Use git here instead. (--force updates anyway.)"
        );
    }
    let st = lock::State::load(&s.root.join(".installer").join("state"));
    if st.eboot.is_none() && !s.o.check && !s.o.force {
        bail!(
            "this folder has not been installed yet (no .installer/state), so it may be a development tree whose\n    \
             edits an update would overwrite. Run the installer first, or pass --force to update anyway."
        );
    }

    util::heading("Checking for updates");
    let pending = pending_marker.is_file();
    // Stopped while the files were being replaced: the folder is a mix of two versions, so compare
    // everything again instead of building it.
    let half_done = std::fs::read_to_string(&pending_marker)
        .map(|t| t.starts_with("applying"))
        .unwrap_or(false);
    let mut remote = update::Remote::new(&s.m, s.o.repo.as_deref(), s.o.branch.as_deref())?;
    // The newest release, unless a branch was asked for (testing).
    let release = if s.o.branch.is_some() {
        util::info(&format!(
            "github.com/{}  (branch {})",
            remote.repo, remote.branch
        ));
        None
    } else {
        util::info(&format!("github.com/{}", remote.repo));
        let r = update::latest_release(&remote)?;
        let newer = r
            .as_ref()
            .is_some_and(|r| half_done || update::is_newer(&r.version, &s.m.version));
        if s.o.check {
            println!(
                "UPDATE-CHECK {} {}",
                if newer || pending {
                    "available"
                } else {
                    "current"
                },
                r.as_ref().map(|r| r.version.as_str()).unwrap_or("-")
            );
            return Ok(());
        }
        if !newer {
            match &r {
                Some(_) => util::info(&format!("You have the newest version ({}).", s.m.version)),
                None => util::info("No release has been published yet."),
            }
            if pending {
                util::info("The last update did not finish building; building now.");
                return finish_update(s);
            }
            util::heading("Up to date");
            return Ok(());
        }
        let r = r.unwrap();
        remote.branch = r.tag.clone();
        util::info(&format!("{} -> {}", s.m.version, r.version));
        Some(r)
    };

    let plan = update::plan(&s.root, &s.m, &remote)?;
    util::info(&format!(
        "{} file(s) to download ({}), {} to remove [{}]",
        plan.fetch.len(),
        util::human_bytes(plan.download_bytes()),
        plan.delete.len(),
        update::summary(&plan)
    ));
    if s.o.check {
        return Ok(());
    }
    if plan.is_empty() && release.is_none() && !pending {
        util::heading("Up to date");
        return Ok(());
    }
    util::info(update::effort(&plan).text());

    util::heading("Downloading the update");
    let programs = match &release {
        Some(r) => update::fetch_programs(&s.root, &s.m, &remote, r, &mut |l| util::info(&l))?,
        None => Vec::new(),
    };
    // Until the new game is built the old one stays playable, and afterwards it can be brought back.
    let playable = update::built_version(&s.root).unwrap_or_else(|| s.m.version.clone());
    if update::keep_previous(&s.root, &playable)? {
        util::info(&format!(
            "Kept a copy of version {playable}, so this update can be undone."
        ));
    }
    if update::built_version(&s.root).is_none() {
        update::set_built_version(&s.root, &playable)?;
    }
    util::write_file(&pending_marker, b"applying")?;
    update::apply(&s.root, &remote, &plan, &programs, &mut |l| util::info(&l))?;
    util::write_file(&pending_marker, plan.commit.as_bytes())?;
    let _ = std::fs::remove_dir_all(s.root.join(".installer").join("update-programs"));

    // A new installer finishes its own version's update: this one may not know the new steps.
    let me = util::join_slash(&s.root, "installer/infamous-installer.exe");
    if programs.iter().any(|(_, to)| to == &me) {
        util::info("The installer was updated too; continuing with the new one.");
        let mut c = Command::new(&me);
        c.arg("update").arg("--finish").arg("--root").arg(&s.root);
        if let Some(n) = s.o.jobs {
            c.arg("--jobs").arg(n.to_string());
        }
        if let Some(n) = s.o.build_jobs {
            c.arg("--build-jobs").arg(n.to_string());
        }
        let st = c.status().ctx(|| "starting the updated installer")?;
        if !st.success() {
            // It has already said what went wrong.
            std::process::exit(st.code().unwrap_or(1));
        }
        return Ok(());
    }
    finish_update(s)
}

/// Rebuild with the (possibly new) manifest and patch set. Regenerate only if the patch set's
/// results are no longer what is on disk; files that come out identical keep their timestamps.
fn finish_update(s: &Session) -> Result<()> {
    let m = Manifest::load(&s.installer_dir.join("infamous.toml"))?;
    let st = lock::State::load(&s.root.join(".installer").join("state"));
    let installed = m.for_eboot(st.eboot.as_deref().unwrap_or_default());
    let lock = installed
        .load_lock(&s.installer_dir)?
        .ctx(|| "the update has no patch set for the installed version of the game")?;
    let regen = !pipeline::lock_satisfied(&installed, &s.root, &lock)?;
    if regen {
        util::info("The port's patches changed: the game code is regenerated from your files (a few minutes).");
    }
    let version = m.version.clone();
    let o = Opts {
        cmd: "install".into(),
        root: Some(s.root.clone()),
        python: s.o.python.clone(),
        jobs: s.o.jobs,
        build_jobs: s.o.build_jobs,
        rpcs3: s.o.rpcs3.clone(),
        yes: true,
        regen,
        keep_mtimes: true,
        force: s.o.force,
        ..Default::default()
    };
    let s2 = Session {
        o,
        root: s.root.clone(),
        installer_dir: s.installer_dir.clone(),
        m,
    };
    cmd_install(&s2)?;
    util::info(&format!("Updated to version {version}."));
    Ok(())
}

/// `Update <product>.cmd`: the same update as the launcher's button, for when the launcher can't start.
fn write_update_script(s: &Session) -> Result<()> {
    if !cfg!(windows) || s.m.update_repo.is_none() {
        return Ok(());
    }
    let t = "@echo off\r\nrem Created by infamous-installer: installs the newest release, like the Update page in the launcher.\r\n\
             cd /d \"%~dp0\"\r\n\"installer\\infamous-installer.exe\" update\r\necho.\r\npause\r\n";
    util::write_file(
        &s.root.join(format!("Update {}.cmd", s.m.product)),
        t.as_bytes(),
    )
}

/// A path for a .cmd file: from the file's own folder where possible (then the folder can be moved);
/// `%` has a meaning there.
fn cmd_path(root: &Path, p: &Path) -> String {
    match util::rel_slash(&util::absolute(root), &util::absolute(p)) {
        Some(r) => format!("%~dp0{}", r.replace('/', "\\").replace('%', "%%")),
        None => util::path_str(p).replace('%', "%%"),
    }
}

fn write_launcher(
    s: &Session,
    vars: &Vars,
    exe: &Path,
    elf: &Path,
    g: &game::Game,
) -> Result<PathBuf> {
    if let Some(data) = managed::data_dir(&s.root) {
        managed::fill_data_dir(Path::new(&vars.expand("{port}")?), &data)?;
        let (out, err) = ("logs/play.out.log", "logs/play.err.log");
        write_launch_file(s, vars, exe, elf, &util::path_str(&data), out, err)?;
        if !elf.starts_with(&g.usrdir) {
            // The game looks for its files around its program file, unless it is told where they are.
            let dir = match &s.m.link_name {
                Some(l) => l.clone(),
                None => util::path_str(&g.root),
            };
            let f = s.installer_dir.join("launch.txt");
            let t = std::fs::read_to_string(&f)? + &format!("envpath=PS3_VFS_ROOT={dir}\n");
            util::write_file(&f, t.as_bytes())?;
        }
        return Ok(s.root.join(format!("{}.exe", s.m.product)));
    }
    write_update_script(s)?;
    let cwd = vars.expand(&s.m.launch_cwd)?;
    let out = vars.expand(s.m.launch_stdout.as_deref().unwrap_or(""))?;
    let err = vars.expand(s.m.launch_stderr.as_deref().unwrap_or(""))?;
    write_launch_file(s, vars, exe, elf, &cwd, &out, &err)?;
    if cfg!(windows) {
        let mut t = String::from("@echo off\r\nrem Created by infamous-installer. Re-run the installer to regenerate.\r\nchcp 65001 >nul\r\nsetlocal\r\n");
        t.push_str(&format!(
            "cd /d \"{}\"\r\n",
            cmd_path(&s.root, Path::new(&cwd))
        ));
        for (k, v) in &s.m.launch_env {
            t.push_str(&format!("set \"{k}={}\"\r\n", vars.expand(v)?));
        }
        let mut redir = String::new();
        if !out.is_empty() {
            redir.push_str(&format!(" > \"{out}\""));
        }
        if !err.is_empty() {
            redir.push_str(&format!(" 2> \"{err}\""));
        }
        t.push_str(&format!(
            "\"{}\" \"{}\"{redir}\r\n",
            cmd_path(&s.root, exe),
            cmd_path(&s.root, elf)
        ));
        t.push_str("if errorlevel 1 (\r\n  echo The game exited with an error. Logs are in the folder above.\r\n  pause\r\n)\r\n");
        let p = s.root.join(format!("{}.cmd", s.m.launch_name));
        util::write_file(&p, t.as_bytes())?;
        Ok(p)
    } else {
        let mut t = String::from("#!/bin/sh\n# Created by infamous-installer.\n");
        t.push_str(&format!("cd \"{cwd}\" || exit 1\n"));
        for (k, v) in &s.m.launch_env {
            t.push_str(&format!("export {k}=\"{}\"\n", vars.expand(v)?));
        }
        let mut redir = String::new();
        if !out.is_empty() {
            redir.push_str(&format!(" > \"{out}\""));
        }
        if !err.is_empty() {
            redir.push_str(&format!(" 2> \"{err}\""));
        }
        t.push_str(&format!(
            "exec \"{}\" \"{}\"{redir}\n",
            exe.display(),
            elf.display()
        ));
        let p = s.root.join(format!(
            "{}.sh",
            s.m.launch_name.replace(' ', "-").to_lowercase()
        ));
        util::write_file(&p, t.as_bytes())?;
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            let _ = std::fs::set_permissions(&p, std::fs::Permissions::from_mode(0o755));
        }
        Ok(p)
    }
}

/// `installer/launch.txt`: what the launcher starts. Paths inside the
/// checkout are stored relative to it, so the folder can be moved.
fn write_launch_file(
    s: &Session,
    vars: &Vars,
    exe: &Path,
    elf: &Path,
    cwd: &str,
    out: &str,
    err: &str,
) -> Result<()> {
    let rel = |p: &Path| {
        util::rel_slash(&util::absolute(&s.root), &util::absolute(p))
            .unwrap_or_else(|| util::path_str(p))
    };
    let mut t = String::from("# Written by infamous-installer; read by the launcher. Paths are relative to this checkout.\n");
    t.push_str(&format!("exe={}\n", rel(exe)));
    t.push_str(&format!("cwd={}\n", rel(Path::new(cwd))));
    t.push_str(&format!("arg={}\n", rel(elf)));
    if !out.is_empty() {
        t.push_str(&format!("stdout={out}\n"));
    }
    if !err.is_empty() {
        t.push_str(&format!("stderr={err}\n"));
    }
    for (k, v) in &s.m.launch_env {
        t.push_str(&format!("env={k}={}\n", vars.expand(v)?));
    }
    util::write_file(&s.installer_dir.join("launch.txt"), t.as_bytes())
}

/// Parallel compile jobs: the lifted translation units are huge, so roughly one job per 4 GB of RAM.
fn default_build_jobs() -> usize {
    let cpus = std::thread::available_parallelism()
        .map(|n| n.get())
        .unwrap_or(4);
    match util::total_ram_bytes() {
        Some(r) => ((r / (4 << 30)) as usize).clamp(1, cpus.min(8)),
        None => 4.min(cpus),
    }
}

fn cmd_extract_iso(o: &Opts) -> Result<()> {
    let isop = o.iso.clone().ctx(|| "extract-iso needs --iso <file.iso>")?;
    let out = o.out.clone().ctx(|| "extract-iso needs --out <folder>")?;
    let key = match (&o.key, &o.dkey) {
        (Some(k), _) => Some(iso::parse_key(k.as_bytes())?),
        (None, Some(f)) => Some(iso::read_key_file(f)?),
        _ => None,
    };
    let mut img = iso::open_ready(&isop, key)?;
    let sfo = img
        .find("PS3_GAME/PARAM.SFO")
        .ctx(|| "this disc image has no PS3_GAME/PARAM.SFO; it is not a PS3 game disc")?;
    let sfo = img.read_file(&sfo)?;
    let sfo = game::parse_sfo(&sfo).ctx(|| "PARAM.SFO could not be read (wrong disc key?)")?;
    util::info(&format!(
        "Disc: {} [{}], {} files, {}{}",
        sfo.get("TITLE").map(|s| s.as_str()).unwrap_or("?"),
        sfo.get("TITLE_ID").map(|s| s.as_str()).unwrap_or("?"),
        img.files.len(),
        util::human_bytes(img.total_size()),
        if img.decrypting {
            ", encrypted (decrypting with the disc key)"
        } else {
            ""
        }
    ));
    // The firmware update on the disc is not needed.
    img.files
        .retain(|e| !e.path.to_ascii_uppercase().starts_with("PS3_UPDATE/"));
    let mut last = u64::MAX;
    img.extract(&out, &mut |done, total, path| {
        let pct = if total == 0 { 100 } else { done * 100 / total };
        if pct != last {
            last = pct;
            println!("    extracting {pct}% {path}");
        }
    })?;
    util::info(&format!("Extracted to {}", out.display()));
    Ok(())
}

/// Everything a player gets, and the launcher program among it.
fn player_files(s: &Session, out: &Path) -> Result<(Vec<(String, PathBuf)>, PathBuf)> {
    if lock::Lock::load(&s.installer_dir.join("generated.lock"))?.is_none() {
        bail!("installer/generated.lock is missing; run make-patches first");
    }
    let me = std::env::current_exe()?;
    let dir = me.parent().ctx(|| "no exe folder")?.to_path_buf();
    let ext = if cfg!(windows) { ".exe" } else { "" };
    let launcher = dir.join(format!("infamous-launch{ext}"));
    if !launcher.is_file() {
        bail!(
            "{} is missing; build everything first: cargo build --release",
            launcher.display()
        );
    }
    let mut skip = Vec::new();
    if let Some(l) = &s.m.link_name {
        skip.push(l.clone());
    }
    if let Some(r) = util::rel_slash(&util::absolute(&s.root), &util::absolute(out)) {
        if let Some((d, _)) = r.rsplit_once('/') {
            skip.push(d.to_string());
        }
    }
    let files = pipeline::export_files(&s.m, &s.root, &skip)?;
    let mut list: Vec<(String, PathBuf)> = files
        .iter()
        .map(|f| (f.clone(), util::join_slash(&s.root, f)))
        .collect();
    list.push((format!("installer/infamous-installer{ext}"), me));
    list.push((format!("{}{ext}", s.m.product), launcher.clone()));
    no_personal_paths(&list)?;
    Ok((list, launcher))
}

/// Library sources leave their paths in the programs, and with them the name of whoever built them.
fn no_personal_paths(list: &[(String, PathBuf)]) -> Result<()> {
    if let Ok(home) = std::env::var("USERPROFILE").or_else(|_| std::env::var("HOME")) {
        for (rel, p) in list {
            if util::contains_path(&std::fs::read(p)?, &home) {
                bail!("{rel} contains the path of your user folder. Build the programs with `cargo build --release` in the installer folder.");
            }
        }
    }
    Ok(())
}

/// The folder that becomes the RecompLauncher zip (tools/make_portable.py adds Python and packs it).
fn cmd_portable(s: &Session) -> Result<()> {
    let out =
        s.o.out
            .clone()
            .ctx(|| "portable needs --out <new folder>")?;
    if out.exists() {
        bail!("{} exists already; choose a new folder", out.display());
    }
    let (mut list, _) = player_files(s, &out)?;
    let json = s.root.join(managed::JSON);
    let want = managed::manifest_json(&s.m);
    if std::fs::read_to_string(&json)?.replace("\r\n", "\n") != want {
        bail!("recomplauncher.json is out of date; run launcher-file first");
    }
    let files = managed::file_list(&list)?;
    list.push((managed::JSON.to_string(), json));
    for (rel, from) in &list {
        util::copy_file(from, &util::join_slash(&out, rel))?;
    }
    util::write_file(&util::join_slash(&out, managed::FILES), files.as_bytes())?;
    util::info(&format!("{} files -> {}", list.len() + 1, out.display()));
    Ok(())
}

fn cmd_launcher_file(s: &Session) -> Result<()> {
    let p = s.root.join(managed::JSON);
    util::write_file(&p, managed::manifest_json(&s.m).as_bytes())?;
    util::info(&format!("Wrote {}", p.display()));
    Ok(())
}

fn cmd_package(s: &Session) -> Result<()> {
    let out = s.o.out.clone().ctx(|| "package needs --out <setup.exe>")?;
    let me = std::env::current_exe()?;
    let ext = if cfg!(windows) { ".exe" } else { "" };
    let stub = me
        .parent()
        .ctx(|| "no exe folder")?
        .join(format!("infamous-setup{ext}"));
    if !stub.is_file() {
        bail!(
            "{} is missing; build everything first: cargo build --release",
            stub.display()
        );
    }
    no_personal_paths(&[("the setup program".to_string(), stub.clone())])?;
    let (list, launcher) = player_files(s, &out)?;
    let size = payload::write(&stub, &list, &out)?;
    util::info(&format!(
        "{} files -> {} ({})",
        list.len(),
        out.display(),
        util::human_bytes(size)
    ));
    util::info("Players need only this file and their disc.");

    // What a GitHub release carries besides the setup: the programs an update replaces, and the
    // checksums the updater insists on.
    let dir = util::absolute(&out)
        .parent()
        .ctx(|| "no output folder")?
        .to_path_buf();
    let mut sums = String::new();
    for (name, _) in update::programs(&s.m) {
        let from = if name == "infamous-installer.exe" {
            &me
        } else {
            &launcher
        };
        util::copy_file(from, &dir.join(&name))?;
        sums.push_str(&format!(
            "{}  {name}\n",
            hash::sha256_file(&dir.join(&name))?
        ));
    }
    let setup_name = out.file_name().ctx(|| "no file name")?.to_string_lossy();
    sums.push_str(&format!("{}  {setup_name}\n", hash::sha256_file(&out)?));
    util::write_file(&dir.join(update::SUMS), sums.as_bytes())?;
    util::info(&format!(
        "Attach everything in {} to the GitHub release v{}.",
        dir.display(),
        s.m.version
    ));
    Ok(())
}

fn cmd_doctor(s: &Session) -> Result<()> {
    let mut ok = true;
    util::heading("Python");
    match toolchain::find_python(s.o.python.as_deref(), s.m.py_min) {
        Ok((p, v)) => util::info(&format!(
            "OK  Python {}.{} ({})",
            v.0,
            v.1,
            p.prog.join(" ")
        )),
        Err(e) => {
            ok = false;
            util::info(&format!("MISSING  {e}"));
        }
    }
    util::heading("Compiler");
    match toolchain::detect_build_env(&s.root) {
        Ok(env) => {
            if let Some(vs) = env.vs_path {
                util::info(&format!("OK  Visual Studio {}", vs.display()));
            }
            util::info(&format!("OK  {}", env.cc.display()));
            util::info(&format!("OK  {}", env.cmake.display()));
            util::info(&format!("OK  {}", env.ninja.display()));
        }
        Err(e) => {
            ok = false;
            util::info(&format!("MISSING  {e}"));
        }
    }
    util::heading("Patch set");
    match lock::Lock::load(&s.installer_dir.join("generated.lock"))? {
        Some(l) => util::info(&format!("OK  {} generated files described", l.files.len())),
        None => {
            ok = false;
            util::info("MISSING  installer/generated.lock (maintainer: run make-patches)");
        }
    }
    if s.o.game.is_some() {
        util::heading("Game");
        let g = s.game()?;
        s.check_title(&g)?;
        match (g.eboot_elf().is_file(), game::classify(&g.eboot_bin()).ok()) {
            (true, _) => util::info("OK  EBOOT.elf present"),
            (false, Some(game::Kind::RetailSelf)) => util::info("NOTE  EBOOT.BIN is encrypted; the installer will decrypt it with RPCS3 (--rpcs3 <rpcs3.exe>)"),
            (false, k) => util::info(&format!("??  EBOOT.BIN: {k:?}")),
        }
    }
    println!();
    if ok {
        println!("Everything needed is installed.");
        Ok(())
    } else {
        bail!("some requirements are missing (see above)")
    }
}

fn cmd_make_patches(s: &Session) -> Result<()> {
    println!(
        "make-patches: rebuild installer/patches from the development tree at {}",
        s.root.display()
    );
    util::heading("Game files");
    let mut g = s.game()?;
    s.check_title(&g)?;
    let s = &s.for_game(&g);
    let py = s.python()?;
    let mut elf = s.eboot(&g, Some(&py))?;
    let sha = hash::sha256_file(&elf)?;
    util::info(&format!("EBOOT.elf sha256 {sha}"));

    let fresh = s.root.join(".installer").join("fresh");
    if fresh.exists() && !s.o.keep_fresh {
        util::info(&format!("Removing the previous {}", fresh.display()));
        if let Some(l) = &s.m.link_name {
            let link = fresh.join(l);
            if std::fs::symlink_metadata(&link).is_ok() {
                pipeline::unlink_game(&link)?;
            }
        }
        std::fs::remove_dir_all(&fresh).ctx(|| format!("removing {}", fresh.display()))?;
    }
    if !fresh.exists() {
        util::heading("Exporting a clean tree (what a player downloads)");
        let (n, b) = pipeline::export_tree(&s.m, &s.root, &fresh)?;
        util::info(&format!(
            "{n} files, {} -> {}",
            util::human_bytes(b),
            fresh.display()
        ));
    }
    if let Some(l) = &s.m.link_name {
        if let Some(linked) = pipeline::link_game(&fresh, l, &g)? {
            g = linked;
            elf = g.eboot_elf();
        }
    }
    let mut vars = pipeline::workspace_vars(&s.m, &fresh, &s.installer_dir);
    pipeline::game_vars(&mut vars, &s.m, &g, &elf)?;
    vars.set_path("python", &py);
    vars.set("jobs", s.jobs().to_string());

    util::heading("Running the pipeline on the clean tree");
    let failed = pipeline::run_steps(&s.m, &fresh, &vars, &sha, s.o.regen)?;
    if !failed.is_empty() {
        util::warn(&format!("optional steps failed: {}", failed.join(", ")));
    }
    util::heading("Diffing the pipeline's output against your tree");
    let findings = pipeline::build_patch_set(&s.m, &fresh, &s.root, &s.installer_dir, &sha)?;
    if !findings.is_empty() {
        util::heading(&format!(
            "{} file(s) need attention before this patch set can be published",
            findings.len()
        ));
        for f in &findings {
            util::info(&format!("{}\n        {}", f.path, f.why));
        }
        if !s.o.allow_leaks {
            bail!("fix the steps above (or pass --allow-leaks to accept them knowingly)");
        }
    }
    util::heading("Done");
    util::info(&format!(
        "Commit generated.lock and patches/ in {} with the port.",
        s.m.patch_home(&s.installer_dir).display()
    ));
    Ok(())
}

fn cmd_export(s: &Session) -> Result<()> {
    let out = s.o.out.clone().ctx(|| "export needs --out <dir>")?;
    if out.exists()
        && std::fs::read_dir(&out)
            .map(|mut d| d.next().is_some())
            .unwrap_or(false)
    {
        bail!("{} is not empty", out.display());
    }
    let (n, b) = pipeline::export_tree(&s.m, &s.root, &out)?;
    util::info(&format!(
        "Exported {n} files ({}) to {}",
        util::human_bytes(b),
        out.display()
    ));
    util::info("Nothing matching [generated] or [export].exclude was copied. Review the tree before publishing.");
    Ok(())
}

fn real_main(o: Opts) -> Result<()> {
    if o.cmd == "help" {
        print!("{USAGE}");
        return Ok(());
    }
    if o.cmd == "extract-iso" {
        return cmd_extract_iso(&o);
    }
    let root = find_root(o.root.as_deref())?;
    let installer_dir = root.join("installer");
    let m = Manifest::load(&installer_dir.join("infamous.toml"))?;
    let s = Session {
        o,
        root,
        installer_dir,
        m,
    };
    match s.o.cmd.as_str() {
        "install" => cmd_install(&s),
        "doctor" => cmd_doctor(&s),
        "update" => cmd_update(&s),
        "make-patches" => cmd_make_patches(&s),
        "export" => cmd_export(&s),
        "package" => cmd_package(&s),
        "portable" => cmd_portable(&s),
        "launcher-file" => cmd_launcher_file(&s),
        _ => unreachable!(),
    }
}

fn main() {
    util::repair_path();
    let o = match parse_args() {
        Ok(o) => o,
        Err(e) => {
            eprintln!("error: {e}");
            std::process::exit(2);
        }
    };
    let pause = o.interactive && cfg!(windows);
    let code = match real_main(o) {
        Ok(()) => 0,
        Err(e) => {
            eprintln!();
            eprintln!("ERROR: {e}");
            1
        }
    };
    if pause {
        util::prompt("\nPress Enter to close this window.");
    }
    std::process::exit(code);
}

#[cfg(all(test, windows))]
mod tests {
    use super::*;

    #[test]
    fn unusual_folder_names() {
        let base = std::env::temp_dir().join(format!("infamous-names-{}", std::process::id()));
        for n in [
            "plain",
            "with space",
            "R&D",
            "a^b",
            "a,b=c;d",
            "100%",
            "J\u{e9}r\u{f4}me",
            "Tom's (x86) & co",
        ] {
            let (root, game) = (base.join("i").join(n), base.join("g").join(n));
            std::fs::create_dir_all(root.join("port")).unwrap();
            std::fs::create_dir_all(&game).unwrap();
            std::fs::write(game.join("f.txt"), "x").unwrap();
            std::fs::write(root.join("port").join("p.txt"), "x").unwrap();
            pipeline::link_dir(&root.join("Game"), &game).unwrap();
            assert!(root.join("Game").join("f.txt").is_file(), "link: {n}");
            // The same way write_launcher makes its file.
            let t = format!(
                "@echo off\r\nchcp 65001 >nul\r\ncd /d \"{}\"\r\nif not exist p.txt exit 3\r\nif not exist \"{}\" exit 4\r\nexit 0\r\n",
                cmd_path(&root, &root.join("port")),
                cmd_path(&root, &game.join("f.txt"))
            );
            std::fs::write(root.join("t.cmd"), t).unwrap();
            // Newer Rust versions refuse to start a .cmd with such a name directly.
            use std::os::windows::process::CommandExt;
            let st = std::process::Command::new("cmd")
                .raw_arg(format!("/s /c \"\"{}\"\"", root.join("t.cmd").display()))
                .status()
                .unwrap();
            assert_eq!(st.code(), Some(0), "cmd file: {n}");
            pipeline::remove_link(&root.join("Game")).unwrap();
            assert!(game.join("f.txt").is_file(), "game kept: {n}");
        }
        let _ = std::fs::remove_dir_all(base);
    }
}
