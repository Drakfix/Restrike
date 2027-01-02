//! The generation pipeline (game files -> lifted sources and assets), the patch set that turns
//! its output into the port's maintained sources, and the export of a clean source tree.

use crate::bail;
use crate::diff;
use crate::game;
use crate::hash;
use crate::lock::{Entry, Lock, State};
use crate::manifest::{Manifest, Step, MAIN_LOCK, MAIN_VERSION};
use crate::setup;
use crate::util::{self, Ctx, Result};
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};
use std::process::Command;

/// Directory names never walked into or exported.
pub const SKIP_DIRS: &[&str] = &[".installer", ".git", "__pycache__"];

// ---------------------------------------------------------------------------------------------
// Placeholders
// ---------------------------------------------------------------------------------------------

#[derive(Clone, Default)]
pub struct Vars(pub Vec<(String, String)>);

impl Vars {
    pub fn set(&mut self, k: &str, v: impl Into<String>) {
        let v = v.into();
        if let Some(e) = self.0.iter_mut().find(|(n, _)| n == k) {
            e.1 = v;
        } else {
            self.0.push((k.to_string(), v));
        }
    }
    pub fn set_path(&mut self, k: &str, p: &Path) {
        self.set(k, util::path_str(p));
    }
    /// `{name}` -> value; `{{` / `}}` -> literal braces; unknown names are an error.
    pub fn expand(&self, s: &str) -> Result<String> {
        let mut out = String::new();
        let mut rest = s;
        while let Some(i) = rest.find(['{', '}']) {
            out.push_str(&rest[..i]);
            let r = &rest[i..];
            if r.starts_with("{{") || r.starts_with("}}") {
                out.push_str(&r[..1]);
                rest = &r[2..];
                continue;
            }
            if r.starts_with('}') {
                bail!("unbalanced '}}' in \"{s}\"");
            }
            let end = r
                .find('}')
                .ctx(|| format!("unterminated placeholder in \"{s}\""))?;
            let name = &r[1..end];
            let v = self
                .0
                .iter()
                .find(|(n, _)| n == name)
                .map(|(_, v)| v.as_str());
            match v {
                Some(v) => out.push_str(v),
                None => bail!("unknown placeholder {{{name}}} in \"{s}\""),
            }
            rest = &r[end + 1..];
        }
        out.push_str(rest);
        Ok(out)
    }
    pub fn expand_all(&self, v: &[String]) -> Result<Vec<String>> {
        v.iter().map(|s| self.expand(s)).collect()
    }
}

pub fn workspace_vars(m: &Manifest, root: &Path, installer_dir: &Path) -> Vars {
    let mut v = Vars::default();
    v.set_path("root", root);
    v.set_path("port", &util::join_slash(root, &m.port));
    v.set_path("toolkit", &util::join_slash(root, &m.toolkit));
    v.set_path("work", &root.join(".installer").join("work"));
    v.set_path("installer", installer_dir);
    v
}

/// The player's files, and what the manifest sets for this version of the game (`[game] vars`; they may use every other
/// placeholder).
pub fn game_vars(v: &mut Vars, m: &Manifest, g: &game::Game, elf: &Path) -> Result<()> {
    v.set_path("game", &g.root);
    v.set_path("usrdir", &g.usrdir);
    v.set_path("elf", elf);
    for (k, x) in &m.game_vars {
        let x = v.expand(x)?;
        v.set(k, x);
    }
    Ok(())
}

// ---------------------------------------------------------------------------------------------
// The game folder link (tools in the port find the game at ../<link_name>)
// ---------------------------------------------------------------------------------------------

/// An installed PlayStation Store game has no PS3_GAME folder: its link is a real folder with a
/// `PS3_GAME` link in it, so everything finds the layout of a disc. Returns the game as seen there.
pub fn link_game(ws_root: &Path, link_name: &str, g: &game::Game) -> Result<Option<game::Game>> {
    let dst = ws_root.join(link_name);
    if cannot_link(&g.root, &dst) {
        copy_game(&dst, g)?;
        return Ok(Some(game::Game {
            usrdir: dst.join("PS3_GAME").join("USRDIR"),
            root: dst,
            installed: false,
            sfo: g.sfo.clone(),
        }));
    }
    if !g.installed {
        // The folder made for an installed game before.
        if util::absolute(&dst) != g.root && is_installed_link(&dst) {
            unlink_game(&dst)?;
        }
        link_dir(&dst, &g.root)?;
        return Ok(None);
    }
    if fs::symlink_metadata(&dst).is_ok_and(|md| md.file_type().is_symlink()) {
        remove_link(&dst)?;
    }
    fs::create_dir_all(&dst).ctx(|| format!("creating {}", dst.display()))?;
    let content = dst.join("PS3_GAME");
    link_dir(&content, &g.root)?;
    Ok(Some(game::Game {
        root: dst,
        installed: false,
        usrdir: content.join("USRDIR"),
        sfo: g.sfo.clone(),
    }))
}

/// A real folder holding nothing but a `PS3_GAME` link.
fn is_installed_link(dst: &Path) -> bool {
    let link = |p: &Path| fs::symlink_metadata(p).is_ok_and(|m| m.file_type().is_symlink());
    !link(dst)
        && link(&dst.join("PS3_GAME"))
        && fs::read_dir(dst).is_ok_and(|mut d| d.nth(1).is_none())
}

/// After a power cut, files written shortly before can have the right size but hold only zeros, or end in them.
pub fn is_wiped(p: &Path) -> bool {
    use std::io::{Read, Seek, SeekFrom};
    let zeros = |b: &[u8]| b.iter().all(|x| *x == 0);
    let read = || -> std::io::Result<bool> {
        let mut f = fs::File::open(p)?;
        let len = f.metadata()?.len();
        let mut head = [0u8; 16];
        if len < 16 {
            return Ok(false);
        }
        f.read_exact(&mut head)?;
        if zeros(&head) {
            return Ok(true);
        }
        let object = p.extension().is_some_and(|x| x == "obj" || x == "o");
        if !object || len < 4096 {
            return Ok(false);
        }
        let mut tail = [0u8; 512];
        f.seek(SeekFrom::End(-512))?;
        f.read_exact(&mut tail)?;
        Ok(zeros(&tail))
    };
    read().unwrap_or(false)
}

/// Delete what a power cut wiped in a build folder: the build only looks at the times of these files, not into them.
pub fn drop_wiped(build: &Path) -> usize {
    let mut n = 0;
    let mut dirs = vec![build.to_path_buf()];
    while let Some(d) = dirs.pop() {
        for e in fs::read_dir(&d).into_iter().flatten().flatten() {
            let Ok(t) = e.file_type() else { continue };
            if t.is_dir() {
                dirs.push(e.path());
            } else if t.is_file() && is_wiped(&e.path()) && fs::remove_file(e.path()).is_ok() {
                n += 1;
            }
        }
    }
    n
}

/// The game at `game` would have to be linked to `link`, and that drive can't hold a link. A copy that is
/// already there (of a folder, or unpacked from a disc image) needs none.
pub fn cannot_link(game: &Path, link: &Path) -> bool {
    let there = match (game.canonicalize(), link.canonicalize()) {
        (Ok(g), Ok(l)) => g.starts_with(l),
        _ => false,
    };
    !there && !util::can_link(link)
}

/// What a copy of the folder `root` is marked with.
fn copy_stamp(root: &Path) -> String {
    format!("folder|{}", util::path_str(&util::absolute(root)))
}

/// `dst` holds a finished copy of the game folder `root`.
pub fn is_copy_of(dst: &Path, root: &Path) -> bool {
    fs::read_to_string(dst.join(setup::COPIED)).is_ok_and(|s| s == copy_stamp(root))
}

/// Every file under `dir`, with its size. Links are not followed.
fn files_in(dir: &Path) -> Result<Vec<(PathBuf, u64)>> {
    let mut files = Vec::new();
    let mut dirs = vec![dir.to_path_buf()];
    while let Some(d) = dirs.pop() {
        for e in fs::read_dir(&d).ctx(|| format!("reading {}", d.display()))? {
            let e = e.ctx(|| format!("reading {}", d.display()))?;
            let m = e
                .metadata()
                .ctx(|| format!("reading {}", e.path().display()))?;
            if m.is_dir() {
                dirs.push(e.path());
            } else if m.is_file() {
                files.push((e.path(), m.len()));
            }
        }
    }
    Ok(files)
}

/// The bytes a copy of this game takes.
pub fn copy_size(g: &game::Game) -> Result<u64> {
    Ok(files_in(&g.content_dir())?.iter().map(|f| f.1).sum())
}

/// For a drive that can't hold a link: `dst` becomes a copy of the game, laid out like a disc. Only a folder that
/// is empty or holds a copy made here is written to. A finished copy of the same folder only gets what is missing.
fn copy_game(dst: &Path, g: &game::Game) -> Result<()> {
    unlink_if_linked(dst)?;
    let stamp = copy_stamp(&g.root);
    let same = is_copy_of(dst, &g.root);
    let ours = dst.join(setup::COPIED).is_file() || dst.join(setup::COPYING).is_file();
    if ours && !same {
        fs::remove_dir_all(dst)
            .ctx(|| format!("removing the earlier copy in {}", dst.display()))?;
    } else if !ours && fs::read_dir(dst).is_ok_and(|mut d| d.next().is_some()) {
        bail!(
            "{} already exists and is not your game folder ({}).\n    Move it away or point --game at it.",
            dst.display(),
            g.root.display()
        );
    }
    let from = g.content_dir();
    let to = dst.join("PS3_GAME");
    let files = files_in(&from)?;
    let missing: Vec<_> = files
        .iter()
        .map(|(f, len)| (f, to.join(f.strip_prefix(&from).unwrap_or(f)), *len))
        .filter(|(_, t, len)| !fs::metadata(t).is_ok_and(|m| m.len() == *len))
        .collect();
    let total: u64 = missing.iter().map(|x| x.2).sum();
    if let Some(free) = util::free_space(dst) {
        if free < total {
            bail!(
                "not enough free space to copy the game: {} are needed and {} are free.",
                util::human_bytes(total),
                util::human_bytes(free)
            );
        }
    }
    if !missing.is_empty() {
        util::heading("Copying the game");
        util::info(
            "This drive can't hold a link to your game, so it is copied here (experimental).",
        );
        util::write_file(&dst.join(setup::COPYING), stamp.as_bytes())?;
        let (mut done, mut told) = (0u64, 0u64);
        for (f, t, len) in missing {
            util::copy_file(f, &t)?;
            done += len;
            if done - told >= 200 << 20 || done == total {
                told = done;
                println!(
                    "[{} of {} copied]",
                    util::human_bytes(done),
                    util::human_bytes(total)
                );
            }
        }
    }
    // a disc dump has this next to PS3_GAME
    let sfb = g.root.join("PS3_DISC.SFB");
    if !g.installed && sfb.is_file() {
        util::copy_file(&sfb, &dst.join("PS3_DISC.SFB"))?;
    }
    util::write_file(&dst.join(setup::COPIED), stamp.as_bytes())?;
    let _ = fs::remove_file(dst.join(setup::COPYING));
    Ok(())
}

/// Remove the link at `dst`, if there is one, so that writing there can't end up in the player's own folder.
pub fn unlink_if_linked(dst: &Path) -> Result<()> {
    let link = fs::symlink_metadata(dst).is_ok_and(|m| m.file_type().is_symlink());
    if link || is_installed_link(dst) {
        unlink_game(dst)?;
    }
    Ok(())
}

/// Remove what `link_game` made; never touches the game's own files.
pub fn unlink_game(dst: &Path) -> Result<()> {
    if is_installed_link(dst) {
        remove_link(&dst.join("PS3_GAME"))?;
        return fs::remove_dir(dst).ctx(|| format!("removing {}", dst.display()));
    }
    remove_link(dst)
}

pub fn link_dir(dst: &Path, target: &Path) -> Result<()> {
    let target = util::absolute(target);
    if let Ok(md) = fs::symlink_metadata(dst) {
        if util::absolute(dst) == target {
            return Ok(());
        }
        if md.file_type().is_symlink() {
            remove_link(dst)?;
        } else {
            bail!(
                "{} already exists and is not your game folder ({}).\n    Move it away or point --game at it.",
                dst.display(),
                target.display()
            );
        }
    }
    util::info(&format!(
        "Linking {} -> {}",
        dst.display(),
        target.display()
    ));
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        // Always in quotes: cmd takes `&`, `^`, `,` and `;` in a folder name for its own signs.
        let mut c = Command::new("cmd");
        c.raw_arg(format!(
            "/s /c \"mklink /J \"{}\" \"{}\"\"",
            dst.display(),
            target.display()
        ));
        c.stdout(std::process::Stdio::null());
        util::run(&mut c).ctx(|| "creating the game folder junction")?;
    }
    #[cfg(unix)]
    std::os::unix::fs::symlink(&target, dst).ctx(|| format!("linking {}", dst.display()))?;
    Ok(())
}

pub fn remove_link(p: &Path) -> Result<()> {
    // A junction/dir symlink is removed with remove_dir on Windows, remove_file elsewhere;
    // neither touches the target's contents.
    if fs::remove_dir(p).is_err() {
        fs::remove_file(p).ctx(|| format!("removing link {}", p.display()))?;
    }
    Ok(())
}

// ---------------------------------------------------------------------------------------------
// Steps
// ---------------------------------------------------------------------------------------------

fn run_builtin(name: &str, args: &[String]) -> Result<()> {
    match name {
        "extract-jobmods" => {
            let [elf, out] = args else {
                bail!("extract-jobmods takes [elf, out_dir]")
            };
            let names = game::extract_jobmods(Path::new(elf), Path::new(out))?;
            util::info(&format!("{} WWS job modules -> {out}", names.len()));
            Ok(())
        }
        "carve" => {
            let [src, off, len, dst] = args else {
                bail!("carve takes [src, offset, length, dst]")
            };
            let num = |s: &str| -> Result<u64> {
                let r = match s.strip_prefix("0x").or_else(|| s.strip_prefix("0X")) {
                    Some(h) => u64::from_str_radix(h, 16),
                    None => s.parse(),
                };
                r.ctx(|| format!("bad number '{s}'"))
            };
            game::carve(Path::new(src), num(off)?, num(len)?, Path::new(dst))
        }
        "copy" => {
            let [src, dst] = args else {
                bail!("copy takes [src, dst]")
            };
            util::copy_file(Path::new(src), Path::new(dst))
        }
        _ => bail!("unknown builtin '{name}' (known: extract-jobmods, carve, copy)"),
    }
}

fn run_one(step: &Step, vars: &Vars, root: &Path) -> Result<()> {
    for d in &step.mkdirs {
        let d = vars.expand(d)?;
        fs::create_dir_all(&d).ctx(|| format!("creating {d}"))?;
    }
    if let Some(b) = &step.builtin {
        return run_builtin(b, &vars.expand_all(&step.args)?);
    }
    let argv = vars.expand_all(&step.run)?;
    let mut cmd = Command::new(&argv[0]);
    cmd.args(&argv[1..]);
    cmd.current_dir(match &step.cwd {
        Some(c) => PathBuf::from(vars.expand(c)?),
        None => root.to_path_buf(),
    });
    // Python tools print non-ASCII; a cp1252 console must not turn that into a crash.
    cmd.env("PYTHONUTF8", "1")
        .env("PYTHONIOENCODING", "utf-8")
        .env("PYTHONDONTWRITEBYTECODE", "1");
    for (k, v) in &step.env {
        cmd.env(k, vars.expand(v)?);
    }
    util::run(&mut cmd)
}

/// The steps whose result depends on the port's own source: run before every build.
pub fn before_build(m: &Manifest, root: &Path, vars: &Vars) -> Result<()> {
    for step in m.steps.iter().filter(|s| s.before_build) {
        util::heading(&step.title);
        run_one(step, vars, root)
            .map_err(|e| util::Error(format!("step '{}' failed: {e}", step.id)))?;
    }
    Ok(())
}

/// The game code is up to date, but an update may have changed a step whose result the patch set doesn't cover
/// (`Step::revision`): run those again. One that fails leaves what the player had and is tried again next time.
pub fn run_revised(m: &Manifest, root: &Path, vars: &Vars) -> Result<()> {
    let state_path = root.join(".installer").join("state");
    let mut st = State::load(&state_path);
    if st.eboot.is_none() {
        return Ok(()); // not installed here: the maintainer's own tree
    }
    for step in &m.steps {
        if step.revision < 2 || st.done.contains(&step.mark()) {
            continue;
        }
        util::heading(&step.title);
        if let Some(note) = &step.note {
            util::info(note);
        }
        match run_one(step, vars, root) {
            Ok(()) => {
                st.done.retain(|d| !step.is_mark(d));
                st.done.push(step.mark());
                st.save(&state_path)?;
            }
            Err(e) => util::warn(&format!("step '{}' failed: {e}", step.id)),
        }
    }
    Ok(())
}

/// Run the manifest's steps in `root`. Steps already done for this EBOOT are skipped until one
/// has to run; from then on everything after it runs too. Returns the optional steps that failed.
pub fn run_steps(
    m: &Manifest,
    root: &Path,
    vars: &Vars,
    eboot_sha: &str,
    regen: bool,
) -> Result<Vec<String>> {
    let state_path = root.join(".installer").join("state");
    let mut st = State::load(&state_path);
    if regen || st.eboot.as_deref() != Some(eboot_sha) {
        st = State {
            eboot: Some(eboot_sha.to_string()),
            ..Default::default()
        };
        st.save(&state_path)?;
    }
    fs::create_dir_all(root.join(".installer").join("work"))?;
    let mut failed = Vec::new();
    let mut rerun_rest = false;
    let n = m.steps.len();
    for (i, step) in m.steps.iter().enumerate() {
        if !rerun_rest && st.done.contains(&step.mark()) {
            util::info(&format!("[{}/{n}] {} (already done)", i + 1, step.title));
            continue;
        }
        rerun_rest = true;
        st.applied = false;
        util::heading(&format!("[{}/{n}] {}", i + 1, step.title));
        if let Some(note) = &step.note {
            util::info(note);
        }
        let res = match &step.for_each {
            None => run_one(step, vars, root),
            Some(pat) => {
                let pat = vars.expand(pat)?;
                let rel = util::rel_slash(root, Path::new(&pat)).unwrap_or(pat.replace('\\', "/"));
                let files = util::select_files(root, std::slice::from_ref(&rel), &[], SKIP_DIRS)?;
                if files.is_empty() {
                    Err(util::Error(format!("no files match {rel}")))
                } else {
                    let mut r = Ok(());
                    for f in files {
                        let mut v = vars.clone();
                        v.set_path("file", &util::join_slash(root, &f));
                        if let Err(e) = run_one(step, &v, root) {
                            r = Err(e);
                            break;
                        }
                    }
                    r
                }
            }
        };
        match res {
            Ok(()) => {
                st.done.retain(|d| !step.is_mark(d));
                st.done.push(step.mark());
                st.save(&state_path)?;
            }
            Err(e) if step.optional => {
                util::warn(&format!("optional step '{}' failed: {e}", step.id));
                failed.push(step.id.clone());
            }
            Err(e) => bail!("step '{}' failed: {e}", step.id),
        }
    }
    Ok(failed)
}

// ---------------------------------------------------------------------------------------------
// Applying the patch set (install)
// ---------------------------------------------------------------------------------------------

fn accepted_path(root: &Path) -> PathBuf {
    root.join(".installer").join("accepted")
}

/// Files accepted without a matching checksum during the current version's fresh run.
fn load_accepted(root: &Path, version: &str) -> BTreeMap<String, String> {
    let mut map = BTreeMap::new();
    let Ok(text) = fs::read_to_string(accepted_path(root)) else {
        return map;
    };
    let mut lines = text.lines();
    if lines.next().map(str::trim) != Some(version) {
        return map;
    }
    for line in lines {
        if let Some((sha, path)) = line.split_once(' ') {
            map.insert(path.to_string(), sha.to_string());
        }
    }
    map
}

/// True when every file the lock describes is already in its final state (the patch set was
/// made from this tree, or a previous install finished). Loose files are not in the lock.
pub fn lock_satisfied(m: &Manifest, root: &Path, lock: &Lock) -> Result<bool> {
    if lock.files.is_empty() {
        return Ok(false);
    }
    let accepted = if m.unchecked.is_empty() {
        BTreeMap::new()
    } else {
        load_accepted(root, &m.version)
    };
    for e in &lock.files {
        let p = util::join_slash(root, &e.path);
        let ok = match &e.fin {
            None => !p.exists(),
            Some(fin) => {
                if !p.is_file() {
                    false
                } else {
                    let cur = hash::sha256_file(&p)?;
                    cur == *fin
                        || (m.is_unchecked(&e.path)
                            && accepted.get(&e.path).map(String::as_str) == Some(cur.as_str()))
                }
            }
        };
        if !ok {
            return Ok(false);
        }
    }
    Ok(true)
}

/// `home`: `Manifest::patch_home`.
pub fn patch_path(home: &Path, rel: &str) -> PathBuf {
    util::join_slash(&home.join("patches"), &format!("{rel}.patch"))
}

/// `tolerate`: globs of outputs of optional steps that failed; those files may be missing.
/// `fresh`: true when the pipeline just made every generated file from the start.
pub fn apply_lock(
    m: &Manifest,
    root: &Path,
    installer_dir: &Path,
    lock: &Lock,
    tolerate: &[String],
    fresh: bool,
) -> Result<()> {
    let present: BTreeSet<String> =
        util::select_files(root, &m.gen_include, &m.gen_exclude, SKIP_DIRS)?
            .into_iter()
            .collect();
    let known: BTreeSet<&str> = lock.files.iter().map(|e| e.path.as_str()).collect();
    let mut problems: Vec<String> = Vec::new();
    let mut accepted: Vec<(String, String)> = Vec::new();
    let (mut patched, mut created, mut removed, mut same) = (0, 0, 0, 0);
    for e in &lock.files {
        let p = util::join_slash(root, &e.path);
        let cur = if p.is_file() {
            Some(hash::sha256_file(&p)?)
        } else {
            None
        };
        match (&e.base, &e.fin) {
            (_, None) => {
                if cur.is_some() {
                    fs::remove_file(&p).ctx(|| format!("removing {}", p.display()))?;
                    removed += 1;
                }
            }
            (base, Some(fin)) => {
                if cur.as_deref() == Some(fin.as_str()) {
                    same += 1;
                    continue; // already final (identical output, or patched earlier)
                }
                if cur.is_none() && base.is_some() && util::any_match(tolerate, &e.path) {
                    util::warn(&format!("skipping {} (its optional step failed)", e.path));
                    continue;
                }
                if cur != *base {
                    if let Some(ref cur_sha) = cur {
                        if fresh
                            && base.as_deref() == Some(fin.as_str())
                            && m.is_unchecked(&e.path)
                        {
                            util::info(&format!("not checked (USA disc): {}", e.path));
                            accepted.push((cur_sha.clone(), e.path.clone()));
                            continue;
                        }
                    }
                    problems.push(match (&cur, base) {
                        (None, _) => format!("missing      {}", e.path),
                        (Some(_), None) => format!("unexpected   {}", e.path),
                        (Some(_), Some(_)) => format!("differs      {}", e.path),
                    });
                    continue;
                }
                let old = if base.is_some() {
                    fs::read(&p)?
                } else {
                    Vec::new()
                };
                let pp = patch_path(&m.patch_home(installer_dir), &e.path);
                let patch = fs::read(&pp).ctx(|| format!("reading {}", pp.display()))?;
                let new = diff::apply_patch(&old, &patch)
                    .map_err(|x| util::Error(format!("{}: {x}", pp.display())))?;
                if hash::sha256_hex(&new) != *fin {
                    bail!(
                        "{} applied but the result has the wrong hash -- the patch set is damaged",
                        pp.display()
                    );
                }
                util::write_file(&p, &new)?;
                if base.is_some() {
                    patched += 1
                } else {
                    created += 1
                }
            }
        }
    }
    let extra: Vec<&String> = present
        .iter()
        .filter(|p| !known.contains(p.as_str()) && !m.is_loose(p))
        .collect();
    for x in &extra {
        let _ = fs::remove_file(util::join_slash(root, x));
    }
    if !problems.is_empty() {
        let shown: Vec<String> = problems.iter().take(25).cloned().collect();
        bail!(
            "{} generated file(s) do not match what the port's patches were made from:\n      {}{}\n\n    \
             This usually means a different game version/region, or different Python package versions\n    \
             (delete the .installer folder and run again to start clean).",
            problems.len(),
            shown.join("\n      "),
            if problems.len() > 25 { "\n      ..." } else { "" }
        );
    }
    let acc_path = accepted_path(root);
    if !accepted.is_empty() {
        let mut text = format!("{}\n", m.version);
        for (sha, path) in &accepted {
            text.push_str(&format!("{sha} {path}\n"));
        }
        util::write_file(&acc_path, text.as_bytes())?;
    } else {
        let _ = fs::remove_file(&acc_path);
    }
    util::info(&format!(
        "{same} file(s) already right, {patched} patched, {created} created, {removed} removed{}",
        if extra.is_empty() {
            String::new()
        } else {
            format!(", {} stray removed", extra.len())
        }
    ));
    Ok(())
}

// ---------------------------------------------------------------------------------------------
// Building the patch set (maintainer)
// ---------------------------------------------------------------------------------------------

pub struct Finding {
    pub path: String,
    pub why: String,
}

/// Compare the fresh pipeline output in `fresh` with the maintained files in `root`, write
/// patches + lock into `installer_dir`. Returns files that must not be published as patches
/// (binary differences, or patches that are mostly the generated content itself).
pub fn build_patch_set(
    m: &Manifest,
    fresh: &Path,
    root: &Path,
    installer_dir: &Path,
    eboot_sha: &str,
) -> Result<Vec<Finding>> {
    let mut base_files = util::select_files(fresh, &m.gen_include, &m.gen_exclude, SKIP_DIRS)?;
    let mut fin_files = util::select_files(root, &m.gen_include, &m.gen_exclude, SKIP_DIRS)?;
    // Machine-dependent assets: not part of the patch set; just say how they compare.
    for rel in fin_files.iter().filter(|f| m.is_loose(f)) {
        let fresh_p = util::join_slash(fresh, rel);
        let note = if !fresh_p.is_file() {
            "the pipeline did not produce it (its optional step failed?)"
        } else if hash::sha256_file(&fresh_p)? == hash::sha256_file(&util::join_slash(root, rel))? {
            "identical"
        } else {
            "differs (expected: drawn with this machine's fonts)"
        };
        util::info(&format!("loose {rel}: {note}"));
    }
    base_files.retain(|f| !m.is_loose(f));
    fin_files.retain(|f| !m.is_loose(f));
    let all: BTreeSet<&String> = base_files.iter().chain(fin_files.iter()).collect();
    let bset: BTreeSet<&String> = base_files.iter().collect();
    let fset: BTreeSet<&String> = fin_files.iter().collect();

    let pdir = m.patch_home(installer_dir).join("patches");
    if pdir.exists() {
        fs::remove_dir_all(&pdir).ctx(|| format!("clearing {}", pdir.display()))?;
    }
    let mut lock = Lock {
        eboot: Some(eboot_sha.to_string()),
        files: Vec::new(),
    };
    let mut findings = Vec::new();
    let (mut same, mut patched, mut created, mut removed) = (0, 0, 0, 0);
    let (mut patch_bytes, mut gen_bytes) = (0u64, 0u64);
    for rel in all {
        let base = if bset.contains(rel) {
            Some(fs::read(util::join_slash(fresh, rel))?)
        } else {
            None
        };
        let fin = if fset.contains(rel) {
            Some(fs::read(util::join_slash(root, rel))?)
        } else {
            None
        };
        let bh = base.as_ref().map(|d| hash::sha256_hex(d));
        let fh = fin.as_ref().map(|d| hash::sha256_hex(d));
        gen_bytes += fin.as_ref().map(|d| d.len() as u64).unwrap_or(0);
        lock.files.push(Entry {
            path: rel.clone(),
            base: bh.clone(),
            fin: fh.clone(),
        });
        let Some(fin) = fin else {
            removed += 1;
            continue;
        };
        if bh == fh {
            same += 1;
            continue;
        }
        let old = base.as_deref().unwrap_or(&[]);
        if diff::is_binary(old) || diff::is_binary(&fin) {
            findings.push(Finding {
                path: rel.clone(),
                why: if base.is_none() {
                    "binary file the pipeline does not produce -- add a step that generates it".into()
                } else {
                    "binary file differs from the pipeline's output -- fix the step that generates it".into()
                },
            });
            continue;
        }
        util::info(&format!(
            "diffing {rel} ({})",
            util::human_bytes(fin.len() as u64)
        ));
        let (patch, st) = diff::make_patch(old, &fin, rel, 3);
        // Self-check before anything is written.
        match diff::apply_patch(old, &patch) {
            Ok(r) if r == fin => {}
            _ => bail!("internal error: the patch for {rel} does not reproduce the file"),
        }
        let pp = patch_path(&m.patch_home(installer_dir), rel);
        util::write_file(&pp, &patch)?;
        patch_bytes += patch.len() as u64;
        if base.is_none() {
            created += 1;
        } else {
            patched += 1;
        }
        let ratio = st.added_bytes as f64 / fin.len().max(1) as f64;
        if !util::any_match(&m.full_patch_ok, rel)
            && fin.len() > 4096
            && (base.is_none() || ratio > 0.5)
        {
            findings.push(Finding {
                path: rel.clone(),
                why: format!(
                    "patch carries {:.0}% of the file ({} added) -- likely generated content; add/fix a step, or list it in generated.full_patch_ok if it is hand-written",
                    ratio * 100.0,
                    util::human_bytes(st.added_bytes as u64)
                ),
            });
        }
    }
    if m.version_id != MAIN_VERSION {
        let main = Lock::load(&installer_dir.join(MAIN_LOCK))?.ctx(|| {
            "installer/generated.lock is missing: run make-patches for the main version first"
        })?;
        lock = lock.difference(&main);
    }
    lock.save(&m.patch_home(installer_dir).join(MAIN_LOCK))?;
    util::heading("Patch set written");
    util::info(&format!(
        "{same} identical, {patched} patched, {created} created by patch, {removed} removed"
    ));
    util::info(&format!(
        "patches: {} for {} of generated files ({}/patches)",
        util::human_bytes(patch_bytes),
        util::human_bytes(gen_bytes),
        m.patch_home(installer_dir).display()
    ));
    Ok(findings)
}

// ---------------------------------------------------------------------------------------------
// Export: the tree that goes on GitHub -- the port, the toolkit, the installer, and nothing that
// came out of the game.
// ---------------------------------------------------------------------------------------------

pub fn export_files(m: &Manifest, root: &Path, skip_extra: &[String]) -> Result<Vec<String>> {
    let dir_pruned = |dir: &str| -> bool {
        let probe = format!("{dir}/\u{1}");
        let excl = m
            .export_exclude
            .iter()
            .any(|p| (p.ends_with('/') || p.ends_with("/**")) && util::glob_match(p, &probe));
        let kept = m.export_keep.iter().any(|p| util::may_match_below(p, dir));
        let skip = skip_extra.iter().any(|s| {
            dir.eq_ignore_ascii_case(s)
                || dir
                    .to_ascii_lowercase()
                    .starts_with(&format!("{}/", s.to_ascii_lowercase()))
        });
        skip || (excl && !kept)
    };
    let files = util::walk_files(root, SKIP_DIRS, &|d| !dir_pruned(d))?;
    let files: Vec<String> = files
        .into_iter()
        .filter(|f| {
            // In a git worktree or submodule .git is a file, which SKIP_DIRS does not cover.
            if m.is_generated(f) || f == ".git" || f.ends_with("/.git") {
                return false;
            }
            util::any_match(&m.export_keep, f) || !util::any_match(&m.export_exclude, f)
        })
        .collect();
    let bad = forbidden(m, &files);
    if !bad.is_empty() {
        crate::bail!(
            "the export would include {} file(s) listed in [export] forbid (private, never published):\n  {}\nAdd them to [export] exclude.",
            bad.len(),
            bad.join("\n  ")
        );
    }
    Ok(files)
}

/// The files of `files` that `[export] forbid` names.
pub fn forbidden(m: &Manifest, files: &[String]) -> Vec<String> {
    files
        .iter()
        .filter(|f| util::any_match(&m.export_forbid, f))
        .cloned()
        .collect()
}

pub fn export_tree(m: &Manifest, root: &Path, out: &Path) -> Result<(usize, u64)> {
    let mut skip = Vec::new();
    if let Some(l) = &m.link_name {
        skip.push(l.clone());
    }
    if let Some(r) = util::rel_slash(&util::absolute(root), &util::absolute(out)) {
        skip.push(r);
    }
    let files = export_files(m, root, &skip)?;
    let mut bytes = 0;
    for f in &files {
        let src = util::join_slash(root, f);
        let dst = util::join_slash(out, f);
        util::copy_file(&src, &dst)?;
        bytes += fs::metadata(&dst).map(|x| x.len()).unwrap_or(0);
    }
    Ok((files.len(), bytes))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wiped_build_files_are_dropped() {
        let d = std::env::temp_dir().join(format!("inf-wiped-{}", std::process::id()));
        let sub = d.join("CMakeFiles");
        fs::create_dir_all(&sub).unwrap();
        let good = [vec![0x64u8; 5000], vec![0u8; 3000], vec![1u8; 5000]].concat();
        let half = [vec![0x64u8; 5000], vec![0u8; 5000]].concat();
        fs::write(sub.join("good.obj"), &good).unwrap();
        fs::write(sub.join("half.obj"), &half).unwrap();
        fs::write(sub.join("all.obj"), vec![0u8; 300]).unwrap();
        fs::write(d.join("CMakeCache.txt"), vec![0u8; 300]).unwrap();
        // programs are padded with zeros at the end
        fs::write(d.join("game.exe"), &half).unwrap();
        fs::write(d.join("empty.log"), b"").unwrap();
        assert_eq!(drop_wiped(&d), 3);
        for (p, there) in [
            (sub.join("good.obj"), true),
            (sub.join("half.obj"), false),
            (sub.join("all.obj"), false),
        ] {
            assert_eq!(p.exists(), there, "{}", p.display());
        }
        assert!(
            d.join("game.exe").exists()
                && d.join("empty.log").exists()
                && !d.join("CMakeCache.txt").exists()
        );
        assert_eq!(drop_wiped(&d.join("missing")), 0);
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn a_revised_step_runs_again_once() {
        let m =
            Manifest::load(&Path::new(env!("CARGO_MANIFEST_DIR")).join("infamous.toml")).unwrap();
        let icons = m.steps.iter().find(|s| s.id == "pad-icons").unwrap();
        assert_eq!(icons.mark(), "pad-icons@2");
        assert!(icons.is_mark("pad-icons") && icons.is_mark("pad-icons@2"));
        assert!(!icons.is_mark("pad-icons-more"));

        let d = std::env::temp_dir().join(format!("inf-revised-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        fs::write(d.join("new.bin"), b"14 sets").unwrap();
        let mut m = m.clone();
        m.steps.retain(|s| s.id == "pad-icons" || s.id == "ui-font");
        for s in &mut m.steps {
            s.run.clear();
            s.builtin = Some("copy".into());
            s.args = vec![
                util::path_str(&d.join("new.bin")),
                util::path_str(&d.join(format!("{}.bin", s.id))),
            ];
        }
        let out = d.join("pad-icons.bin");
        let vars = Vars::default();
        // not installed here: nothing is drawn
        run_revised(&m, &d, &vars).unwrap();
        assert!(!out.exists());
        // installed by an older version
        let sp = d.join(".installer").join("state");
        let mut st = State {
            eboot: Some("aa".into()),
            done: vec!["pad-icons".into(), "other".into()],
            applied: true,
        };
        st.save(&sp).unwrap();
        fs::write(&out, b"7 sets").unwrap();
        run_revised(&m, &d, &vars).unwrap();
        assert_eq!(fs::read(&out).unwrap(), b"14 sets");
        st = State::load(&sp);
        assert_eq!(st.done, ["other", "pad-icons@2"]);
        assert!(st.applied && st.eboot.as_deref() == Some("aa"));
        // only once
        fs::write(&out, b"kept").unwrap();
        run_revised(&m, &d, &vars).unwrap();
        assert_eq!(fs::read(&out).unwrap(), b"kept");
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn a_worktrees_git_file_is_never_exported() {
        let d = std::env::temp_dir().join(format!("restrike-export-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("sub")).unwrap();
        std::fs::create_dir_all(d.join(".github")).unwrap();
        for f in [".git", "sub/.git", ".github/x.yml", ".gitignore", "a.txt"] {
            std::fs::write(d.join(f), "x").unwrap();
        }
        let m = Manifest::parse(include_str!("../infamous.toml")).unwrap();
        let mut files = export_files(&m, &d, &[]).unwrap();
        files.sort();
        assert_eq!(files, [".github/x.yml", ".gitignore", "a.txt"]);
        let _ = std::fs::remove_dir_all(&d);
    }

    #[test]
    fn a_drive_without_links_gets_a_copy() {
        let d = std::env::temp_dir().join(format!("restrike-copy-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        // an installed PlayStation Store game
        let theirs = d.join("NPUA80480");
        fs::create_dir_all(theirs.join("USRDIR")).unwrap();
        fs::write(theirs.join("USRDIR").join("EBOOT.BIN"), b"program").unwrap();
        let g = game::Game {
            root: theirs.clone(),
            installed: true,
            usrdir: theirs.join("USRDIR"),
            sfo: Default::default(),
        };
        let dst = d.join("install").join("link");
        fs::create_dir_all(&dst).unwrap();
        copy_game(&dst, &g).unwrap();
        let copy = dst.join("PS3_GAME").join("USRDIR").join("EBOOT.BIN");
        assert_eq!(fs::read(&copy).unwrap(), b"program");
        assert!(is_copy_of(&dst, &theirs) && !dst.join(setup::COPYING).exists());
        // again: only what is missing
        fs::remove_file(&copy).unwrap();
        copy_game(&dst, &g).unwrap();
        assert_eq!(fs::read(&copy).unwrap(), b"program");
        // another folder replaces the copy
        let other = game::Game {
            root: d.join("disc"),
            installed: false,
            usrdir: d.join("disc").join("PS3_GAME").join("USRDIR"),
            sfo: Default::default(),
        };
        fs::create_dir_all(&other.usrdir).unwrap();
        fs::write(other.usrdir.join("DATA"), b"disc").unwrap();
        copy_game(&dst, &other).unwrap();
        assert!(!copy.exists() && dst.join("PS3_GAME").join("USRDIR").join("DATA").is_file());
        // a folder that is not a copy made here is left alone
        let full = d.join("full");
        fs::create_dir_all(&full).unwrap();
        fs::write(full.join("mine"), b"x").unwrap();
        assert!(copy_game(&full, &g).is_err());
        assert!(full.join("mine").is_file() && theirs.join("USRDIR").is_dir());
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn unchecked_files_are_accepted_only_when_fresh_and_remembered_per_version() {
        let d = std::env::temp_dir().join(format!("restrike-unchecked-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        let inst = d.join("installer");
        fs::create_dir_all(&inst).unwrap();

        let rel = "infamous-recomp/recompiled/ppu_recomp_000.cpp";
        let other = "infamous-recomp/recompiled/ppu_recomp.h";
        let p = util::join_slash(&d, rel);
        let p_other = util::join_slash(&d, other);
        util::write_file(&p, b"new generated code").unwrap();
        util::write_file(&p_other, b"header").unwrap();

        let old_h = hash::sha256_hex(b"old generated code");
        let hdr_h = hash::sha256_hex(b"header");
        let lock = Lock {
            eboot: None,
            files: vec![
                Entry {
                    path: rel.into(),
                    base: Some(old_h.clone()),
                    fin: Some(old_h.clone()),
                },
                Entry {
                    path: other.into(),
                    base: Some(hdr_h.clone()),
                    fin: Some(hdr_h.clone()),
                },
            ],
        };

        let base_m = Manifest::parse(include_str!("../infamous.toml")).unwrap();
        let us = base_m.for_title_id("BCUS98119");
        let eu = base_m.for_title_id("BCES00220");

        // Refused when not fresh.
        assert!(apply_lock(&us, &d, &inst, &lock, &[], false).is_err());
        assert!(!accepted_path(&d).exists());

        // Refused when the version has no `unchecked`.
        assert!(apply_lock(&eu, &d, &inst, &lock, &[], true).is_err());
        assert!(!accepted_path(&d).exists());

        // Refused when a differing file's path is not in `unchecked`.
        let bad_other = Lock {
            eboot: None,
            files: vec![
                Entry {
                    path: rel.into(),
                    base: Some(old_h.clone()),
                    fin: Some(old_h.clone()),
                },
                Entry {
                    path: other.into(),
                    base: Some(old_h.clone()),
                    fin: Some(old_h.clone()),
                },
            ],
        };
        assert!(apply_lock(&us, &d, &inst, &bad_other, &[], true).is_err());

        // Refused when base != fin (file has a patch in the lock).
        let patched_lock = Lock {
            eboot: None,
            files: vec![
                Entry {
                    path: rel.into(),
                    base: Some(old_h.clone()),
                    fin: Some(hdr_h.clone()),
                },
                Entry {
                    path: other.into(),
                    base: Some(hdr_h.clone()),
                    fin: Some(hdr_h.clone()),
                },
            ],
        };
        assert!(apply_lock(&us, &d, &inst, &patched_lock, &[], true).is_err());

        // Accepted when fresh, exists, base == fin, and matches `unchecked`.
        apply_lock(&us, &d, &inst, &lock, &[], true).unwrap();
        assert!(accepted_path(&d).is_file());
        assert!(lock_satisfied(&us, &d, &lock).unwrap());
        assert!(!lock_satisfied(&eu, &d, &lock).unwrap());

        // False after the version changes.
        let mut newer = us.clone();
        newer.version = "9.9.9".into();
        assert!(!lock_satisfied(&newer, &d, &lock).unwrap());

        // False after the file changes.
        util::write_file(&p, b"changed after accept").unwrap();
        assert!(!lock_satisfied(&us, &d, &lock).unwrap());

        // Nothing accepted deletes an old `.installer/accepted`.
        util::write_file(&p, b"old generated code").unwrap();
        apply_lock(&us, &d, &inst, &lock, &[], true).unwrap();
        assert!(!accepted_path(&d).exists());
        assert!(lock_satisfied(&us, &d, &lock).unwrap());

        let _ = fs::remove_dir_all(&d);
    }
}
