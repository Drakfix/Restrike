//! The setup program's engine: requirement checks and installs, game checks, and the install
//! worker. No GUI code here; `src/bin/infamous-launch.rs` draws the pages.

use crate::{game, iso, lock, manifest::Manifest, payload, pipeline, toolchain, util};
use std::io::{BufReader, Read};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{mpsc, Arc, Mutex};

pub const NO_WINDOW: u32 = 0x0800_0000;

pub fn hide(c: &mut Command) -> &mut Command {
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        c.creation_flags(NO_WINDOW);
    }
    c
}

// ---------------------------------------------------------------------------------------------
// Requirements
// ---------------------------------------------------------------------------------------------

/// Re-read PATH from the registry, so tools installed after this program started are found.
pub fn refresh_path() {
    #[cfg(windows)]
    {
        fn reg(key: &str) -> Option<String> {
            let out = hide(Command::new("reg").args(["query", key, "/v", "Path"]))
                .output()
                .ok()?;
            let s = String::from_utf8_lossy(&out.stdout).into_owned();
            let line = s
                .lines()
                .find(|l| l.trim_start().to_ascii_lowercase().starts_with("path"))?;
            let i = line.find("REG_")?;
            let rest = &line[i..];
            let v = rest.split_once(char::is_whitespace)?.1.trim();
            Some(expand(v))
        }
        fn expand(s: &str) -> String {
            let mut out = String::new();
            let mut rest = s;
            while let Some(a) = rest.find('%') {
                out.push_str(&rest[..a]);
                let r = &rest[a + 1..];
                match r.find('%') {
                    Some(b) => {
                        let name = &r[..b];
                        out.push_str(&std::env::var(name).unwrap_or_else(|_| format!("%{name}%")));
                        rest = &r[b + 1..];
                    }
                    None => {
                        out.push('%');
                        rest = r;
                    }
                }
            }
            out.push_str(rest);
            out
        }
        let m = reg(r"HKLM\SYSTEM\CurrentControlSet\Control\Session Manager\Environment");
        let u = reg(r"HKCU\Environment");
        if m.is_some() || u.is_some() {
            let joined = [m, u].into_iter().flatten().collect::<Vec<_>>().join(";");
            std::env::set_var("PATH", joined);
        }
        util::repair_path();
    }
}

#[derive(Clone, Debug, PartialEq)]
pub enum Check {
    Unknown,
    Checking,
    Ok(String),
    Missing(String),
    Installing(String),
}

pub fn check_python() -> Check {
    match toolchain::find_python(None, (3, 10)) {
        Ok((p, v)) => Check::Ok(format!("Python {}.{} ({})", v.0, v.1, p.prog.join(" "))),
        Err(e) => Check::Missing(e.to_string()),
    }
}

pub fn check_build_tools(root: &Path) -> Check {
    match toolchain::detect_build_env(root) {
        Ok(env) => Check::Ok(match env.vs_path {
            Some(p) => format!("Visual Studio Build Tools with Clang ({})", p.display()),
            None => format!("Clang ({})", env.cc.display()),
        }),
        Err(e) => Check::Missing(e.to_string()),
    }
}

pub fn has_winget() -> bool {
    util::find_in_path("winget", None).is_some()
}

/// Run a command, sending its output lines to `log`; Ok if it exits 0.
pub fn run_logged(cmd: &mut Command, log: &(dyn Fn(String) + Sync)) -> Result<(), String> {
    log(format!("> {}", util::show_cmd(cmd)));
    let mut child = hide(cmd)
        .stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .map_err(|e| e.to_string())?;
    let (tx, rx) = mpsc::channel::<String>();
    let pumps: Vec<_> = [
        child
            .stdout
            .take()
            .map(|p| Box::new(p) as Box<dyn Read + Send>),
        child
            .stderr
            .take()
            .map(|p| Box::new(p) as Box<dyn Read + Send>),
    ]
    .into_iter()
    .flatten()
    .map(|p| {
        let tx = tx.clone();
        std::thread::spawn(move || pump(p, &tx))
    })
    .collect();
    drop(tx);
    for l in rx {
        log(l);
    }
    for p in pumps {
        let _ = p.join();
    }
    let st = child.wait().map_err(|e| e.to_string())?;
    if st.success() {
        Ok(())
    } else {
        Err(format!("exit code {}", st.code().unwrap_or(-1)))
    }
}

/// Lines from a pipe; `\r` also ends a line (progress output), blank lines dropped.
fn pump(p: Box<dyn Read + Send>, tx: &mpsc::Sender<String>) {
    let mut r = BufReader::new(p);
    let mut buf = Vec::new();
    let mut byte = [0u8; 1];
    loop {
        match r.read(&mut byte) {
            Ok(0) | Err(_) => break,
            Ok(_) => {
                if byte[0] == b'\n' || byte[0] == b'\r' {
                    if !buf.is_empty() {
                        let s = String::from_utf8_lossy(&buf).trim_end().to_string();
                        if !s.trim().is_empty() && tx.send(s).is_err() {
                            return;
                        }
                        buf.clear();
                    }
                } else {
                    buf.push(byte[0]);
                }
            }
        }
    }
    if !buf.is_empty() {
        let _ = tx.send(String::from_utf8_lossy(&buf).trim_end().to_string());
    }
}

pub fn install_python(log: &(dyn Fn(String) + Sync)) -> Result<(), String> {
    if !has_winget() {
        return Err("winget is not available on this PC. Install Python 3.12 from python.org (tick \"Add python.exe to PATH\").".into());
    }
    let r = run_logged(
        Command::new("winget").args([
            "install",
            "-e",
            "--id",
            "Python.Python.3.12",
            "--scope",
            "user",
            "--silent",
            "--accept-package-agreements",
            "--accept-source-agreements",
            "--disable-interactivity",
            "--override",
            "/quiet InstallAllUsers=0 PrependPath=1 Include_launcher=1 Include_test=0",
        ]),
        log,
    );
    refresh_path();
    match (r, check_python()) {
        (_, Check::Ok(_)) => Ok(()),
        (Err(e), _) => Err(format!("the Python installer failed ({e})")),
        (Ok(()), c) => Err(format!(
            "Python was installed but can't be found yet: {c:?}"
        )),
    }
}

const VS_COMPONENTS: &[&str] = &[
    "Microsoft.VisualStudio.Workload.VCTools",
    "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
    "Microsoft.VisualStudio.Component.Windows11SDK.22621",
    "Microsoft.VisualStudio.Component.VC.CMake.Project",
    "Microsoft.VisualStudio.Component.VC.Llvm.Clang",
    "Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset",
];

/// Any Visual Studio 2022 installation (with or without the C++ parts).
fn any_vs() -> Option<PathBuf> {
    let pf =
        std::env::var("ProgramFiles(x86)").unwrap_or_else(|_| r"C:\Program Files (x86)".into());
    let vswhere = Path::new(&pf).join(r"Microsoft Visual Studio\Installer\vswhere.exe");
    let out = util::capture(Command::new(vswhere).args([
        "-products",
        "*",
        "-version",
        "[17.0,18.0)",
        "-latest",
        "-property",
        "installationPath",
    ]))?;
    out.lines()
        .map(str::trim)
        .find(|l| !l.is_empty())
        .map(PathBuf::from)
}

/// Arguments for PowerShell's `Start-Process -ArgumentList`. It joins them with spaces and quotes
/// nothing itself, so an argument with a space needs its own double quotes: without them the Visual
/// Studio installer got `--installPath C:\Program` and stopped with exit code 1.
fn ps_argument_list(args: &[String]) -> String {
    args.iter()
        .map(|a| {
            let a = a.replace('\'', "''");
            if a.contains(' ') {
                format!("'\"{a}\"'")
            } else {
                format!("'{a}'")
            }
        })
        .collect::<Vec<_>>()
        .join(",")
}

/// What the player agrees to by letting Setup download the tools.
pub const TOOLS_LICENSE: &str =
    "https://visualstudio.microsoft.com/license-terms/vs2022-ga-diagnosticbuildtools/";

/// Download the compiler and what it needs into the installation in `root` (about 200 MB). Nothing is installed in Windows.
/// `python` runs the download.
pub(crate) fn get_build_tools(
    root: &Path,
    mut python: Command,
    child: &Arc<Mutex<Option<u32>>>,
    stopped: &dyn Fn() -> bool,
    set: &dyn Fn(&str),
    log: &(dyn Fn(String) + Sync),
) -> Result<(), String> {
    let dir = toolchain::own_tools_dir(root);
    let (script, list) = (
        dir.with_file_name("get_build_tools.py"),
        dir.with_file_name("build_tools.json"),
    );
    util::write_file(&script, include_bytes!("get_build_tools.py")).map_err(|e| e.to_string())?;
    util::write_file(&list, include_bytes!("build_tools.json")).map_err(|e| e.to_string())?;
    python.arg("-I").arg(&script).arg(&list).arg(&dir);
    let gone = std::cell::Cell::new(false);
    let r = run_cli(
        python,
        root,
        &Default::default(),
        child,
        stopped,
        &|_, _, _| {},
        &|l| {
            let mut w = l.split(' ');
            if let (Some("progress"), Some(a), Some(b)) = (w.next(), w.next(), w.next()) {
                if let (Ok(a), Ok(b)) = (a.parse(), b.parse()) {
                    set(&format!(
                        "{} of {} from Microsoft",
                        util::human_bytes(a),
                        util::human_bytes(b)
                    ));
                }
                return;
            }
            gone.set(gone.get() || l == "gone");
            log(l);
        },
    );
    if r.is_err() && gone.get() && !stopped() {
        log(
            "Microsoft no longer offers these files there. Installing its Build Tools instead."
                .into(),
        );
        set("a few GB from Microsoft; Windows may ask for permission");
        return install_build_tools(root, log);
    }
    r?;
    match check_build_tools(root) {
        Check::Ok(_) => Ok(()),
        _ => Err("The build tools were downloaded, but some of them are missing now. An antivirus program may have taken them away.".into()),
    }
}

/// The other way, with Visual Studio's own installer: only if the download above is not possible any more.
fn install_build_tools(root: &Path, log: &(dyn Fn(String) + Sync)) -> Result<(), String> {
    let mut adds = Vec::new();
    for c in VS_COMPONENTS {
        adds.push("--add".to_string());
        adds.push(c.to_string());
    }
    let r = if let Some(vs) = any_vs() {
        // Add the missing parts to the existing installation (asks for administrator rights).
        log(format!(
            "Adding the C++ and Clang components to {}",
            vs.display()
        ));
        let pf =
            std::env::var("ProgramFiles(x86)").unwrap_or_else(|_| r"C:\Program Files (x86)".into());
        let setup = Path::new(&pf).join(r"Microsoft Visual Studio\Installer\setup.exe");
        let mut args = vec![
            "modify".to_string(),
            "--installPath".into(),
            util::path_str(&vs),
        ];
        args.extend(adds);
        args.extend(["--includeRecommended", "--passive", "--norestart"].map(String::from));
        let ps = format!(
            "$p = Start-Process -FilePath '{}' -ArgumentList {} -Verb RunAs -Wait -PassThru; exit $p.ExitCode",
            util::path_str(&setup).replace('\'', "''"),
            ps_argument_list(&args)
        );
        run_logged(
            Command::new("powershell").args([
                "-NoProfile",
                "-ExecutionPolicy",
                "Bypass",
                "-Command",
                &ps,
            ]),
            log,
        )
    } else if has_winget() {
        let ov = format!(
            "--wait --passive --norestart --includeRecommended {}",
            adds.join(" ")
        );
        run_logged(
            Command::new("winget").args([
                "install",
                "-e",
                "--id",
                "Microsoft.VisualStudio.2022.BuildTools",
                "--accept-package-agreements",
                "--accept-source-agreements",
                "--disable-interactivity",
                "--override",
                &ov,
            ]),
            log,
        )
    } else {
        Err("winget is not available. Install \"Build Tools for Visual Studio 2022\" from visualstudio.microsoft.com with \"Desktop development with C++\" and \"C++ Clang tools for Windows\".".into())
    };
    refresh_path();
    match (r, check_build_tools(root)) {
        (_, Check::Ok(_)) => Ok(()),
        (Err(e), _) => Err(format!(
            "the Visual Studio installer did not finish ({e}). You can also add the parts yourself: open \"Visual Studio Installer\" from the Start menu, choose Modify, tick \"Desktop development with C++\" and, on the right, \"C++ Clang tools for Windows\", then run this step again."
        )),
        (Ok(()), Check::Missing(m)) => Err(m),
        (Ok(()), c) => Err(format!("{c:?}")),
    }
}

// ---------------------------------------------------------------------------------------------
// The game
// ---------------------------------------------------------------------------------------------

#[derive(Clone, Debug)]
pub enum GameSource {
    Iso { path: PathBuf, key: Option<PathBuf> },
    Folder(PathBuf),
}

#[derive(Clone, Debug)]
pub struct GameInfo {
    pub title: String,
    pub title_id: String,
    /// Bytes to copy (disc images) or 0 (folders are linked, not copied).
    pub copy_bytes: u64,
    /// What a copy of a game folder takes, on a drive that can't hold a link to it.
    pub folder_bytes: u64,
    pub encrypted: bool,
    /// The program file still has to be decrypted (by RPCS3).
    pub needs_rpcs3: bool,
}

#[derive(Clone, Debug)]
pub enum GameProblem {
    NeedsKey,
    BadKey,
    WrongGame { title: String, title_id: String },
    Other(String),
}

impl std::fmt::Display for GameProblem {
    fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result {
        match self {
            GameProblem::NeedsKey => {
                f.write_str("This disc image is encrypted. Choose its disc key (.dkey) file.")
            }
            GameProblem::BadKey => f.write_str("That disc key doesn't belong to this disc image."),
            GameProblem::WrongGame { title, title_id } => write!(
                f,
                "This is {title} [{title_id}{}]. Restrike needs the European disc (BCES00220, BCES00591 or BCES00609), the USA disc (BCUS98119) or the USA PlayStation Store version (NPUA80480).",
                game::version_name(title_id)
                    .map(|n| format!(", {n}"))
                    .unwrap_or_default()
            ),
            GameProblem::Other(s) => f.write_str(s),
        }
    }
}

pub fn check_game(src: &GameSource, title_ids: &[String]) -> Result<GameInfo, GameProblem> {
    let other = |e: util::Error| GameProblem::Other(e.to_string());
    let mut folder_bytes = 0;
    let (sfo, copy_bytes, encrypted, needs_rpcs3) = match src {
        GameSource::Iso { path, .. }
            if path
                .extension()
                .is_some_and(|e| e.eq_ignore_ascii_case("pkg")) =>
        {
            return Err(GameProblem::Other(
                "Install this package and its license (.rap) in RPCS3 first, then choose the installed game's folder.".into(),
            ));
        }
        GameSource::Iso { path, key } => {
            let key = match key {
                Some(k) => Some(iso::read_key_file(k).map_err(other)?),
                None => None,
            };
            let mut img = match iso::open_ready(path, key) {
                Ok(i) => i,
                Err(e) if e.0.contains("needs its disc key") => return Err(GameProblem::NeedsKey),
                Err(e) if e.0.contains("does not fit") => return Err(GameProblem::BadKey),
                Err(e) => return Err(other(e)),
            };
            let e = img.find("PS3_GAME/PARAM.SFO").ok_or_else(|| {
                GameProblem::Other("This is not a PS3 game disc (no PS3_GAME/PARAM.SFO).".into())
            })?;
            let d = img.read_file(&e).map_err(other)?;
            let sfo = game::parse_sfo(&d)
                .ok_or_else(|| GameProblem::Other("The disc's PARAM.SFO is unreadable.".into()))?;
            let size = img
                .files
                .iter()
                .filter(|e| !e.path.to_ascii_uppercase().starts_with("PS3_UPDATE/"))
                .map(|e| e.size)
                .sum();
            (sfo, size, img.decrypting, true)
        }
        GameSource::Folder(p) => {
            let g = game::locate(p).map_err(other)?;
            let elf_ok = matches!(game::classify(&g.eboot_elf()), Ok(game::Kind::Elf));
            let bin_plain = matches!(
                game::classify(&g.eboot_bin()),
                Ok(game::Kind::Elf | game::Kind::DebugSelf)
            );
            folder_bytes = crate::pipeline::copy_size(&g).unwrap_or(0);
            (g.sfo, 0, false, !(elf_ok || bin_plain))
        }
    };
    let title = sfo.get("TITLE").cloned().unwrap_or_else(|| "?".into());
    let title_id = sfo.get("TITLE_ID").cloned().unwrap_or_else(|| "?".into());
    if !title_ids.is_empty() && !title_ids.contains(&title_id) {
        return Err(GameProblem::WrongGame { title, title_id });
    }
    Ok(GameInfo {
        title,
        title_id,
        copy_bytes,
        folder_bytes,
        encrypted,
        needs_rpcs3,
    })
}

/// rpcs3.exe in the usual places.
pub fn find_rpcs3() -> Option<PathBuf> {
    let mut roots: Vec<PathBuf> = Vec::new();
    for v in ["ProgramFiles", "ProgramW6432", "LOCALAPPDATA", "APPDATA"] {
        if let Ok(p) = std::env::var(v) {
            roots.push(PathBuf::from(p));
        }
    }
    if let Ok(h) = std::env::var("USERPROFILE") {
        let h = PathBuf::from(h);
        for s in [
            "Desktop",
            "Downloads",
            "Documents",
            "Games",
            "Emulators",
            "OneDrive\\Desktop",
            "OneDrive\\Documents",
        ] {
            roots.push(h.join(s));
        }
        roots.push(h);
    }
    for d in [
        "C:\\",
        "D:\\",
        "E:\\",
        "C:\\Games",
        "D:\\Games",
        "C:\\Emulators",
        "D:\\Emulators",
    ] {
        roots.push(PathBuf::from(d));
    }
    for r in roots {
        let direct = r.join("rpcs3.exe");
        if direct.is_file() {
            return Some(direct);
        }
        let Ok(rd) = std::fs::read_dir(&r) else {
            continue;
        };
        for e in rd.flatten() {
            if e.file_name()
                .to_string_lossy()
                .to_ascii_lowercase()
                .contains("rpcs3")
            {
                let p = e.path().join("rpcs3.exe");
                if p.is_file() {
                    return Some(p);
                }
            }
        }
    }
    None
}

/// Set when `dir` holds an installation of another version of the port (updates from another repository).
pub fn other_version(dir: &Path, repo: Option<&str>) -> Option<String> {
    let repo = repo?;
    let m = Manifest::load(&dir.join("installer").join("infamous.toml")).ok()?;
    let theirs = m.update_repo.unwrap_or_default();
    (!theirs.eq_ignore_ascii_case(repo)).then_some(theirs)
}

/// Why the game must not be installed into `dir`: its files would be overwritten.
pub fn location_problem(dir: &Path, repo: Option<&str>) -> Option<String> {
    if dir.join(".git").exists() {
        return Some("That folder is a git checkout. Choose another folder.".into());
    }
    other_version(dir, repo).map(|r| {
        format!("That folder holds another version of the game (from {r}). Choose another folder.")
    })
}

/// `Games\<product>`, or a second name if that folder is taken by something else.
pub fn default_location(product: &str, repo: Option<&str>) -> PathBuf {
    let d = games_folder().join(product);
    if location_problem(&d, repo).is_some() {
        return games_folder().join(format!("{product} PC"));
    }
    d
}

fn games_folder() -> PathBuf {
    let home = std::env::var("USERPROFILE")
        .or_else(|_| std::env::var("HOME"))
        .unwrap_or_else(|_| ".".into());
    PathBuf::from(home).join("Games")
}

fn location_file(product: &str) -> Option<PathBuf> {
    let base = std::env::var(if cfg!(windows) {
        "LOCALAPPDATA"
    } else {
        "HOME"
    })
    .ok()?;
    Some(PathBuf::from(base).join(product).join("location.txt"))
}

/// So that a later Setup finds the game again.
pub fn remember_location(product: &str, dir: &Path) {
    if let Some(p) = location_file(product) {
        let _ = util::write_file(&p, util::path_str(dir).as_bytes());
    }
}

/// Where the last install went, if it is still there.
pub fn last_location(product: &str, repo: Option<&str>) -> Option<PathBuf> {
    let d = std::fs::read_to_string(location_file(product)?).ok()?;
    let d = PathBuf::from(d.trim());
    // Never a developer's git checkout or another version: installing would overwrite it.
    (is_installed(&d) && location_problem(&d, repo).is_none()).then_some(d)
}

/// Space the install needs: the port files, the game (if copied) and the generated code + build.
pub fn space_needed(payload_bytes: u64, game_bytes: u64) -> u64 {
    payload_bytes + game_bytes + 6 * (1 << 30)
}

// ---------------------------------------------------------------------------------------------
// Where the port's files come from
// ---------------------------------------------------------------------------------------------

/// The downloaded program carries the port inside the .exe; the copy in an install folder and the plain build
/// output (`installer/target/release/infamous-launch.exe`) use the folder they sit in.
#[derive(Clone, Debug)]
pub enum Source {
    Embedded(PathBuf),
    Checkout {
        root: PathBuf,
        files: Vec<String>,
        extra: Vec<(String, PathBuf)>,
    },
}

pub struct SourceInfo {
    pub source: Source,
    pub manifest: Manifest,
    pub bytes: u64,
}

pub fn find_source(exe: &Path) -> Result<SourceInfo, String> {
    if let Some(p) = payload::Payload::open(exe).map_err(|e| e.to_string())? {
        let d = p
            .read("installer/infamous.toml")
            .map_err(|e| e.to_string())?
            .ok_or("This setup program is damaged (no manifest inside).")?;
        let manifest = Manifest::parse(&String::from_utf8_lossy(&d)).map_err(|e| e.to_string())?;
        return Ok(SourceInfo {
            source: Source::Embedded(exe.to_path_buf()),
            manifest,
            bytes: p.bytes(),
        });
    }
    let dir = exe.parent().ok_or("no exe folder")?.to_path_buf();
    let root = dir
        .ancestors()
        .find(|d| d.join("installer").join("infamous.toml").is_file())
        .map(util::absolute)
        .ok_or("This setup program has no port files inside it, and it is not inside a port checkout.\nUse dist\\Restrike-Setup.exe, or build it with `infamous-installer package`.")?;
    let manifest =
        Manifest::load(&root.join("installer").join("infamous.toml")).map_err(|e| e.to_string())?;
    if lock::Lock::load(&root.join("installer").join("generated.lock"))
        .map_err(|e| e.to_string())?
        .is_none()
    {
        return Err("This checkout has no patch set yet (installer/generated.lock). Run `infamous-installer make-patches` first.".into());
    }
    let ext = if cfg!(windows) { ".exe" } else { "" };
    // Next to this program (cargo's output), or where an install has it.
    let cli = [dir.clone(), root.join("installer")]
        .iter()
        .map(|d| d.join(format!("infamous-installer{ext}")))
        .find(|p| p.is_file())
        .ok_or_else(|| format!("infamous-installer{ext} is missing. Build everything with `cargo build --release` in the installer folder."))?;
    let launcher = exe.to_path_buf();
    let skip: Vec<String> = manifest.link_name.iter().cloned().collect();
    let files = pipeline::export_files(&manifest, &root, &skip).map_err(|e| e.to_string())?;
    let bytes = files
        .iter()
        .filter_map(|f| std::fs::metadata(util::join_slash(&root, f)).ok())
        .map(|m| m.len())
        .sum();
    let extra = vec![
        (format!("installer/infamous-installer{ext}"), cli),
        (format!("{}{ext}", manifest.product), launcher),
    ];
    Ok(SourceInfo {
        source: Source::Checkout { root, files, extra },
        manifest,
        bytes,
    })
}

/// Put the port's files into `dest`; `progress(done, total)` in bytes. Returns their paths.
fn place_files(
    src: &Source,
    dest: &Path,
    progress: &mut dyn FnMut(u64, u64),
) -> Result<Vec<String>, String> {
    match src {
        Source::Embedded(exe) => {
            let pl = payload::Payload::open(exe)
                .map_err(|e| e.to_string())?
                .ok_or("this setup program carries no port files")?;
            let names = pl.names().map_err(|e| e.to_string())?;
            pl.extract(dest, progress).map_err(|e| e.to_string())?;
            Ok(names)
        }
        Source::Checkout { root, files, extra } => {
            let same = util::absolute(root) == util::absolute(dest);
            let mut list: Vec<(String, PathBuf)> = Vec::new();
            if !same {
                list.extend(files.iter().map(|f| (f.clone(), util::join_slash(root, f))));
            }
            list.extend(extra.iter().cloned());
            let total: u64 = list
                .iter()
                .filter_map(|(_, p)| std::fs::metadata(p).ok())
                .map(|m| m.len())
                .sum();
            let mut done = 0u64;
            for (rel, from) in &list {
                let to = util::join_slash(dest, rel);
                if util::absolute(from) != util::absolute(&to) {
                    util::copy_file(from, &to).map_err(|e| e.to_string())?;
                }
                done += std::fs::metadata(from).map(|m| m.len()).unwrap_or(0);
                progress(done, total);
            }
            Ok(list.into_iter().map(|(rel, _)| rel).collect())
        }
    }
}

// ---------------------------------------------------------------------------------------------
// Installing
// ---------------------------------------------------------------------------------------------

#[derive(Clone)]
pub struct InstallOpts {
    pub source: Source,
    pub location: PathBuf,
    pub game: GameSource,
    pub rpcs3: Option<PathBuf>,
    pub desktop_shortcut: bool,
    pub start_menu: bool,
    pub product: String,
    pub link_name: String,
    /// Install these first, if they are still missing.
    pub need_python: bool,
    pub need_tools: bool,
    /// Ids of the add-ons to download and build in.
    pub addons: Vec<String>,
}

#[derive(Default)]
pub struct Progress {
    pub fraction: f32,
    pub phase: String,
    pub detail: String,
    pub log: Vec<String>,
    pub done: Option<Result<(), String>>,
    pub started: Option<std::time::Instant>,
}

impl Progress {
    fn push(&mut self, l: String) {
        if self.log.len() > 20_000 {
            self.log.drain(..5_000);
        }
        self.log.push(l);
    }
}

pub struct Installer {
    pub progress: Arc<Mutex<Progress>>,
    pub cancel: Arc<AtomicBool>,
    child: Arc<Mutex<Option<u32>>>,
}

impl Installer {
    pub fn start(opts: InstallOpts, repaint: Arc<dyn Fn() + Send + Sync>) -> Installer {
        let progress = Arc::new(Mutex::new(Progress {
            started: Some(std::time::Instant::now()),
            ..Default::default()
        }));
        let cancel = Arc::new(AtomicBool::new(false));
        let child = Arc::new(Mutex::new(None));
        let (p, c, ch) = (progress.clone(), cancel.clone(), child.clone());
        std::thread::spawn(move || {
            let r = install(&opts, &p, &c, &ch, &*repaint);
            let mut g = p.lock().unwrap();
            if let Err(e) = &r {
                g.push(format!("ERROR: {e}"));
            } else {
                g.fraction = 1.0;
                g.phase = "Finished".into();
            }
            g.done = Some(r);
            drop(g);
            repaint();
        });
        Installer {
            progress,
            cancel,
            child,
        }
    }

    /// Run the installation's own command-line installer (`update`, or `install -y` to repair).
    pub fn start_cli(
        root: PathBuf,
        args: Vec<String>,
        repaint: Arc<dyn Fn() + Send + Sync>,
    ) -> Installer {
        let progress = Arc::new(Mutex::new(Progress {
            started: Some(std::time::Instant::now()),
            ..Default::default()
        }));
        let cancel = Arc::new(AtomicBool::new(false));
        let child = Arc::new(Mutex::new(None));
        let (p, c, ch) = (progress.clone(), cancel.clone(), child.clone());
        std::thread::spawn(move || {
            let r = {
                let set = |f: f32, phase: &str, detail: &str| {
                    let mut g = p.lock().unwrap();
                    g.fraction = f;
                    if !phase.is_empty() {
                        g.phase = phase.to_string();
                    }
                    g.detail = detail.to_string();
                    drop(g);
                    repaint();
                };
                let log = |l: String| {
                    p.lock().unwrap().push(l);
                    repaint();
                };
                let mut cmd = Command::new(cli_path(&root));
                cmd.args(&args).arg("--root").arg(&root);
                run_cli(
                    cmd,
                    &root,
                    &p,
                    &ch,
                    &|| c.load(Ordering::SeqCst),
                    &set,
                    &log,
                )
            };
            let mut g = p.lock().unwrap();
            if let Err(e) = &r {
                g.push(format!("ERROR: {e}"));
            } else {
                g.fraction = 1.0;
                g.phase = "Finished".into();
            }
            g.done = Some(r);
            drop(g);
            repaint();
        });
        Installer {
            progress,
            cancel,
            child,
        }
    }

    /// A made-up state, for pictures of the window.
    #[cfg(feature = "shots")]
    pub fn posed(
        fraction: f32,
        phase: &str,
        detail: &str,
        done: Option<Result<(), String>>,
    ) -> Installer {
        Installer {
            progress: Arc::new(Mutex::new(Progress {
                fraction,
                phase: phase.into(),
                detail: detail.into(),
                done,
                started: Some(std::time::Instant::now()),
                ..Default::default()
            })),
            cancel: Default::default(),
            child: Default::default(),
        }
    }

    pub fn stop(&self) {
        self.cancel.store(true, Ordering::SeqCst);
        if let Some(pid) = *self.child.lock().unwrap() {
            kill_tree(pid);
        }
    }
}

/// The command-line installer inside an installation.
pub fn cli_path(root: &Path) -> PathBuf {
    let ext = if cfg!(windows) { ".exe" } else { "" };
    root.join("installer")
        .join(format!("infamous-installer{ext}"))
}

/// A folder holding a finished installation (the setup's files plus the installer's state).
pub fn is_installed(dir: &Path) -> bool {
    cli_path(dir).is_file() && dir.join(".installer").join("state").is_file()
}

fn kill_tree(pid: u32) {
    #[cfg(windows)]
    let _ = hide(Command::new("taskkill").args(["/T", "/F", "/PID", &pid.to_string()])).output();
    #[cfg(not(windows))]
    let _ = Command::new("kill").arg(pid.to_string()).output();
}

fn install(
    o: &InstallOpts,
    p: &Arc<Mutex<Progress>>,
    cancel: &AtomicBool,
    child: &Arc<Mutex<Option<u32>>>,
    repaint: &(dyn Fn() + Send + Sync),
) -> Result<(), String> {
    let set = |f: f32, phase: &str, detail: &str| {
        let mut g = p.lock().unwrap();
        g.fraction = f;
        if !phase.is_empty() {
            g.phase = phase.to_string();
        }
        g.detail = detail.to_string();
        drop(g);
        repaint();
    };
    let log = |l: String| {
        p.lock().unwrap().push(l);
        repaint();
    };
    let stopped = || cancel.load(Ordering::SeqCst);

    // A development folder's edits must never be overwritten by the packaged files.
    if crate::update::is_dev_checkout(&o.location) {
        return Err(format!(
            "{} is a git working copy; installing there would overwrite the work in it. Choose another folder.",
            o.location.display()
        ));
    }

    // 0. Python, if it is missing.
    refresh_path();
    if o.need_python && !matches!(check_python(), Check::Ok(_)) {
        set(0.0, "Installing Python", "A small download from python.org");
        install_python(&log)?;
    }
    if stopped() {
        return Err("cancelled".into());
    }
    // 1. The port's files.
    std::fs::create_dir_all(&o.location)
        .map_err(|e| format!("can't create {}: {e}", o.location.display()))?;
    remove_internal_documents(&o.location, &log);
    set(0.0, "Copying the PC port's files", "");
    let placed = place_files(&o.source, &o.location, &mut |d, t| {
        set(0.03 * d as f32 / t.max(1) as f32, "", "")
    })?;
    let n = placed.len();
    log(format!("Copied {n} files to {}", o.location.display()));
    // Remember what the setup put here, so `update` can remove files the repository drops
    // (without this, an older setup's leftovers stayed forever and broke the first update's build).
    if let Err(e) = crate::update::record_installed(&o.location, &placed) {
        log(format!(
            "note: could not record the installed file list: {e}"
        ));
    }
    if stopped() {
        return Err("cancelled".into());
    }

    // 2. The compiler, if it is missing.
    if o.need_tools && !matches!(check_build_tools(&o.location), Check::Ok(_)) {
        set(0.03, "Downloading the build tools", "");
        let (py, _) = toolchain::find_python(None, (3, 10)).map_err(|e| e.to_string())?;
        get_build_tools(
            &o.location,
            py.cmd(),
            child,
            &stopped,
            &|d| set(0.03, "", d),
            &log,
        )?;
    }

    // 3. The game files.
    let game_dir = match &o.game {
        GameSource::Folder(f) => f.clone(),
        GameSource::Iso { path, key } => {
            let dest = o.location.join(&o.link_name);
            set(0.03, "Copying the game from your disc image", "");
            let copied = |f: f32, d: &str| set(0.03 + 0.22 * f, "", d);
            copy_disc(path, key.as_deref(), &dest, &copied, &stopped, &log)?;
            dest
        }
    };
    if stopped() {
        return Err("cancelled".into());
    }

    // 4. Regenerate, patch and build (the command-line installer).
    let ext = if cfg!(windows) { ".exe" } else { "" };
    let cli = o
        .location
        .join("installer")
        .join(format!("infamous-installer{ext}"));
    let mut cmd = Command::new(&cli);
    cmd.arg("install")
        .arg("--root")
        .arg(&o.location)
        .arg("--game")
        .arg(&game_dir)
        .arg("-y");
    if let Some(r) = &o.rpcs3 {
        cmd.arg("--rpcs3").arg(r);
    }
    for a in &o.addons {
        cmd.arg("--add").arg(a);
    }
    run_cli(cmd, &o.location, p, child, &stopped, &set, &log)?;

    if o.desktop_shortcut || o.start_menu {
        remember_location(&o.product, &o.location);
    }

    // 5. Shortcuts.
    set(0.995, "Creating shortcuts", "");
    let launcher = o.location.join(format!("{}{ext}", o.product));
    let mut links = Vec::new();
    if o.desktop_shortcut {
        if let Some(d) = shell_folder("Desktop") {
            links.push(d.join(format!("{}.lnk", o.product)));
        }
    }
    if o.start_menu {
        if let Some(d) = shell_folder("Programs") {
            links.push(d.join(format!("{}.lnk", o.product)));
        }
    }
    for l in links {
        match make_shortcut(&l, &launcher, &o.location) {
            Ok(()) => log(format!("Shortcut: {}", l.display())),
            Err(e) => log(format!("Could not create {}: {e}", l.display())),
        }
    }
    Ok(())
}

/// Copy the game's files out of a disc image to `dest`, unless that was done before. `set` gets how much is done
/// (0 to 1) and what is being copied.
pub(crate) fn copy_disc(
    path: &Path,
    key: Option<&Path>,
    dest: &Path,
    set: &dyn Fn(f32, &str),
    stopped: &dyn Fn() -> bool,
    log: &dyn Fn(String),
) -> Result<(), String> {
    let estr = |e: util::Error| e.to_string();
    let meta = std::fs::metadata(path).map_err(|e| e.to_string())?;
    let stamp = format!("{}|{}", path.display(), meta.len());
    let marker = dest.join(COPIED);
    if std::fs::read_to_string(&marker).is_ok_and(|s| s == stamp) {
        log("The game files were already copied from this disc image.".into());
        return Ok(());
    }
    let key = match key {
        Some(k) => Some(iso::read_key_file(k).map_err(estr)?),
        None => None,
    };
    let mut img = iso::open_ready(path, key).map_err(estr)?;
    img.files
        .retain(|e| !e.path.to_ascii_uppercase().starts_with("PS3_UPDATE/"));
    // An earlier install from a folder left a link to it here.
    crate::pipeline::unlink_if_linked(dest).map_err(estr)?;
    // The unlocked program file of another version, from an earlier copy, does not belong to this one.
    if marker.is_file() || dest.join(COPYING).is_file() {
        let new = img
            .find("PS3_GAME/PARAM.SFO")
            .and_then(|e| game::parse_sfo(&img.read_file(&e).ok()?))
            .and_then(|s| s.get("TITLE_ID").cloned());
        let old = game::locate(dest).ok().map(|g| g.title_id().to_string());
        let elf = util::join_slash(dest, "PS3_GAME/USRDIR/EBOOT.elf");
        if old != new && elf.is_file() {
            std::fs::remove_file(&elf).map_err(|e| e.to_string())?;
        }
    }
    // Says that this folder is a copy made here, also if it never gets finished.
    util::write_file(&dest.join(COPYING), stamp.as_bytes()).map_err(estr)?;
    let mut last = 0f32;
    let mut cancelled = false;
    img.extract(dest, &mut |d, t, file| {
        let f = d as f32 / t.max(1) as f32;
        if f - last > 0.002 || d == t {
            last = f;
            set(
                f,
                &format!(
                    "{} of {}  ·  {}",
                    util::human_bytes(d),
                    util::human_bytes(t),
                    file
                ),
            );
        }
        cancelled |= stopped();
    })
    .map_err(estr)?;
    if cancelled {
        return Err("cancelled".into());
    }
    std::fs::write(&marker, stamp).map_err(|e| e.to_string())?;
    let _ = std::fs::remove_file(dest.join(COPYING));
    log(format!("Game files copied to {}", dest.display()));
    Ok(())
}

pub(crate) const COPIED: &str = ".copied-from-disc-image";
pub(crate) const COPYING: &str = ".copying-from-disc-image";

/// Delete a copy `copy_disc` made, for RecompLauncher installs only: nobody else keeps files there. Anything else at
/// `dest`, such as the link to a player's own folder, stays.
pub(crate) fn forget_copied_disc(dest: &Path) -> Result<(), String> {
    let real = std::fs::symlink_metadata(dest).is_ok_and(|m| m.file_type().is_dir());
    if real && (dest.join(COPIED).is_file() || dest.join(COPYING).is_file()) {
        std::fs::remove_dir_all(dest)
            .map_err(|e| format!("can't remove the earlier copy in {}: {e}", dest.display()))?;
    }
    Ok(())
}

/// Remove maintainer-only coordination documents left by older packages. These are never player
/// files and must not survive a repair/update just because an old setup placed them first.
fn remove_internal_documents(root: &Path, log: &dyn Fn(String)) {
    fn visit(dir: &Path, removed: &mut Vec<PathBuf>) {
        let Ok(entries) = std::fs::read_dir(dir) else {
            return;
        };
        for entry in entries.flatten() {
            let path = entry.path();
            let Ok(kind) = entry.file_type() else {
                continue;
            };
            if kind.is_dir() {
                visit(&path, removed);
                continue;
            }
            if !kind.is_file() {
                continue;
            }
            let name = entry.file_name().to_string_lossy().to_ascii_lowercase();
            let private = name.contains("handoff")
                || name.starts_with("agents_")
                || name.starts_with("coord_")
                || name.starts_with("thread_perf");
            if private && std::fs::remove_file(&path).is_ok() {
                removed.push(path);
            }
        }
    }

    let mut removed = Vec::new();
    for dir in [root.join("infamous-recomp"), root.join(".installer")] {
        visit(&dir, &mut removed);
    }
    for path in removed {
        log(format!("Removed internal document: {}", path.display()));
    }
}

/// Run the command-line installer, mapping its output to the progress bar and log.
pub(crate) fn run_cli(
    mut cmd: Command,
    dir: &Path,
    p: &Arc<Mutex<Progress>>,
    child: &Arc<Mutex<Option<u32>>>,
    stopped: &dyn Fn() -> bool,
    set: &dyn Fn(f32, &str, &str),
    log: &dyn Fn(String),
) -> Result<(), String> {
    cmd.current_dir(dir)
        .env("PYTHONUNBUFFERED", "1")
        .env("PYTHONUTF8", "1");
    cmd.stdin(Stdio::null())
        .stdout(Stdio::piped())
        .stderr(Stdio::piped());
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        // No console, and below-normal priority (its compilers inherit it), so the PC stays usable.
        cmd.creation_flags(0x0800_0000 | 0x0000_4000);
    }
    log(format!("> {}", util::show_cmd(&cmd)));
    let mut ch = cmd
        .spawn()
        .map_err(|e| format!("could not start {}: {e}", util::show_cmd(&cmd)))?;
    *child.lock().unwrap() = Some(ch.id());
    let (tx, rx) = mpsc::channel::<String>();
    for pipe in [
        ch.stdout
            .take()
            .map(|x| Box::new(x) as Box<dyn Read + Send>),
        ch.stderr
            .take()
            .map(|x| Box::new(x) as Box<dyn Read + Send>),
    ]
    .into_iter()
    .flatten()
    {
        let tx = tx.clone();
        std::thread::spawn(move || pump(pipe, &tx));
    }
    drop(tx);
    let mut error: Vec<String> = Vec::new();
    let mut in_error = false;
    let mut base = 0.25f32;
    for line in rx {
        let t = line.trim();
        if in_error {
            error.push(t.to_string());
        } else if let Some(e) = t.strip_prefix("ERROR:") {
            in_error = true;
            error.push(e.trim().to_string());
        } else if let Some(h) = t.strip_prefix("==> ") {
            if let Some((frac, phase)) = phase_for(h) {
                // steps that run after the patches come late in the list's order, not in time
                base = base.max(frac);
                set(base, &phase, "");
            }
        } else if let Some(d) = t.strip_prefix('[').and_then(|x| {
            x.strip_suffix(" downloaded]")
                .or(x.strip_suffix(" copied]"))
        }) {
            set(base, "", d);
        } else if t.starts_with('[') && base < 0.25 {
            let mut g = p.lock().unwrap();
            g.detail = t.chars().take(110).collect();
        } else if t.starts_with('[') {
            // ninja: [n/m] ...
            if let Some((n, m)) = t[1..].split_once(']').and_then(|(a, _)| a.split_once('/')) {
                if let (Ok(n), Ok(m)) = (n.trim().parse::<f32>(), m.trim().parse::<f32>()) {
                    if base >= 0.58 && m > 0.0 {
                        let rest: String = t
                            .split_once(']')
                            .map(|x| x.1.trim())
                            .unwrap_or("")
                            .chars()
                            .take(90)
                            .collect();
                        set(
                            0.58 + 0.40 * n / m,
                            "",
                            &format!("{} of {} parts  ·  {rest}", n as u64, m as u64),
                        );
                    }
                }
            }
        } else if t.starts_with("Lifting") || t.contains("lifted ") || t.starts_with("Writing") {
            let mut g = p.lock().unwrap();
            g.detail = t.chars().take(110).collect();
        }
        log(line);
    }
    let st = ch.wait().map_err(|e| e.to_string())?;
    *child.lock().unwrap() = None;
    if stopped() {
        return Err("cancelled".into());
    }
    if !st.success() {
        let msg = if error.is_empty() {
            format!(
                "the installer stopped (exit code {})",
                st.code().unwrap_or(-1)
            )
        } else {
            error.join("\n")
        };
        return Err(msg);
    }
    Ok(())
}

/// The installer's `==> ` headings -> (progress, friendly phase).
fn phase_for(h: &str) -> Option<(f32, String)> {
    if let Some(r) = h.strip_prefix('[') {
        let (nm, title) = r.split_once(']')?;
        let (n, m) = nm.split_once('/')?;
        let (n, m): (f32, f32) = (n.trim().parse().ok()?, m.trim().parse().ok()?);
        return Some((
            0.27 + 0.26 * (n - 1.0) / m.max(1.0),
            format!("Rebuilding the game code: {}", title.trim()),
        ));
    }
    let x = match h {
        "Python" => (
            0.25,
            "Setting up Python (the first time downloads a few packages)",
        ),
        "Game files" => (0.25, "Checking your game"),
        "Checking the generated sources" => (0.26, "Checking for an earlier installation"),
        "Executable" => (0.26, "Unlocking the game's program file"),
        "Copying the game" => (0.26, "Copying the game to this drive (experimental)"),
        "Regenerating the game code from your files" => (0.27, "Rebuilding the game code"),
        "Applying the port's patches" => (0.53, "Applying the PC port's changes"),
        "Compiler" => (0.55, "Preparing the compiler"),
        "Configuring (CMake)" => (0.57, "Preparing the build"),
        "Done" => (0.99, "Finishing"),
        "Checking for updates" => (0.02, "Checking GitHub for a new version"),
        "Downloading the update" => (0.05, "Downloading the changed files"),
        "Up to date" => (0.99, "Already up to date"),
        _ if h.starts_with("Downloading ") => return Some((0.24, h.to_string())),
        _ if h.starts_with("Compiling") => (0.58, "Compiling the game (the long part)"),
        _ => return None,
    };
    Some((x.0, x.1.to_string()))
}

fn shell_folder(name: &str) -> Option<PathBuf> {
    #[cfg(windows)]
    {
        let ps = format!("[Environment]::GetFolderPath('{name}')");
        let out = util::capture(Command::new("powershell").args(["-NoProfile", "-Command", &ps]))?;
        let s = out.trim();
        if s.is_empty() {
            None
        } else {
            Some(PathBuf::from(s))
        }
    }
    #[cfg(not(windows))]
    {
        let _ = name;
        None
    }
}

fn make_shortcut(lnk: &Path, target: &Path, cwd: &Path) -> Result<(), String> {
    let q = |p: &Path| util::path_str(p).replace('\'', "''");
    let ps = format!(
        "$s = (New-Object -ComObject WScript.Shell).CreateShortcut('{}'); $s.TargetPath = '{}'; $s.WorkingDirectory = '{}'; $s.IconLocation = '{},0'; $s.Save()",
        q(lnk), q(target), q(cwd), q(target)
    );
    let st = hide(Command::new("powershell").args([
        "-NoProfile",
        "-ExecutionPolicy",
        "Bypass",
        "-Command",
        &ps,
    ]))
    .stdout(Stdio::null())
    .stderr(Stdio::null())
    .status()
    .map_err(|e| e.to_string())?;
    if st.success() {
        Ok(())
    } else {
        Err("PowerShell could not create it".into())
    }
}

/// The full path as Explorer needs it: with a `/` in it, Explorer opens the Documents folder instead.
fn shown_path(p: &Path) -> PathBuf {
    std::path::absolute(p).unwrap_or_else(|_| p.to_path_buf())
}

pub fn open_folder(p: &Path) {
    #[cfg(windows)]
    let _ = Command::new("explorer").arg(shown_path(p)).spawn();
    #[cfg(not(windows))]
    let _ = Command::new("xdg-open").arg(p).spawn();
}

pub fn open_url(u: &str) {
    #[cfg(windows)]
    let _ = hide(Command::new("cmd").args(["/c", "start", "", u])).spawn();
    #[cfg(not(windows))]
    let _ = Command::new("xdg-open").arg(u).spawn();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[cfg(windows)]
    #[test]
    fn folder_paths_for_explorer_have_no_slashes() {
        let saves = crate::saves::Folders::new(Path::new(r"C:\Games\in Famous"), None, None).saves;
        let want = r"C:\Games\in Famous\gamedata\dev_hdd0\home\00000001\savedata";
        assert_eq!(shown_path(&saves).to_str(), Some(want));
        let got = shown_path(Path::new("C:/Games/x/infamous-recomp"));
        assert_eq!(got.to_str(), Some(r"C:\Games\x\infamous-recomp"));
    }

    #[test]
    fn folders_that_must_not_be_overwritten() {
        let root = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join(format!("location-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        std::fs::create_dir_all(root.join("installer")).unwrap();
        assert!(location_problem(&root, Some("a/b")).is_none());
        let ours =
            std::fs::read_to_string(Path::new(env!("CARGO_MANIFEST_DIR")).join("infamous.toml"))
                .unwrap();
        std::fs::write(root.join("installer/infamous.toml"), ours).unwrap();
        let repo = Manifest::load(&root.join("installer/infamous.toml"))
            .unwrap()
            .update_repo
            .unwrap();
        assert!(location_problem(&root, Some(&repo)).is_none());
        assert!(location_problem(&root, Some("someone/else")).is_some());
        std::fs::create_dir_all(root.join(".git")).unwrap();
        assert!(location_problem(&root, Some(&repo)).is_some());
        let _ = std::fs::remove_dir_all(root);
    }

    /// A PARAM.SFO with just the title id.
    fn sfo(id: &str) -> Vec<u8> {
        let mut d = b"\0PSF".to_vec();
        for v in [0x0101u32, 36, 48, 1] {
            d.extend_from_slice(&v.to_le_bytes());
        }
        d.extend_from_slice(&[0, 0, 4, 2, 10, 0, 0, 0, 16, 0, 0, 0, 0, 0, 0, 0]);
        d.extend_from_slice(b"TITLE_ID\0\0\0\0");
        d.extend_from_slice(id.as_bytes());
        d.resize(48 + 16, 0);
        d
    }

    #[test]
    fn discs_the_setup_accepts() {
        let d = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join(format!("discs-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("PS3_GAME/USRDIR")).unwrap();
        let ids = Manifest::parse(include_str!("../infamous.toml"))
            .unwrap()
            .title_ids;
        let check = |id: &str| {
            std::fs::write(d.join("PS3_GAME/PARAM.SFO"), sfo(id)).unwrap();
            check_game(&GameSource::Folder(d.clone()), &ids)
        };
        for id in ["BCES00220", "BCES00591", "BCES00609", "BCUS98119"] {
            assert_eq!(check(id).ok().map(|i| i.title_id).as_deref(), Some(id));
        }
        assert!(matches!(
            check("BCES01143"),
            Err(GameProblem::WrongGame { .. })
        ));
        let _ = std::fs::remove_dir_all(d);
    }

    #[test]
    fn installer_arguments_keep_their_spaces() {
        let args = ["modify", "--installPath", r"C:\Program Files (x86)\It's VS"].map(String::from);
        assert_eq!(
            ps_argument_list(&args),
            r#"'modify','--installPath','"C:\Program Files (x86)\It''s VS"'"#
        );
    }

    #[test]
    fn phases() {
        assert_eq!(phase_for("Python").unwrap().0, 0.25);
        let (f, s) = phase_for("[2/19] Lift the PPU code to C++ (the long one)").unwrap();
        assert!(f > 0.27 && f < 0.3, "{f}");
        assert!(s.contains("Lift the PPU"));
        assert!(
            phase_for("Compiling -- the lifted code is huge; expect a long first build").is_some()
        );
        assert!(phase_for("something else").is_none());
    }

    #[test]
    fn repair_removes_internal_documents() {
        let root = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join(format!("internal-doc-cleanup-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&root);
        std::fs::create_dir_all(root.join("infamous-recomp/notes")).unwrap();
        std::fs::create_dir_all(root.join(".installer/old")).unwrap();
        std::fs::write(root.join("infamous-recomp/HANDOFF_old.md"), b"private").unwrap();
        std::fs::write(
            root.join("infamous-recomp/notes/coord_session.txt"),
            b"private",
        )
        .unwrap();
        std::fs::write(root.join(".installer/old/AGENTS_notes.md"), b"private").unwrap();
        std::fs::write(root.join("infamous-recomp/README.md"), b"public").unwrap();
        let lines = Mutex::new(Vec::new());

        remove_internal_documents(&root, &|line| lines.lock().unwrap().push(line));

        assert!(!root.join("infamous-recomp/HANDOFF_old.md").exists());
        assert!(!root
            .join("infamous-recomp/notes/coord_session.txt")
            .exists());
        assert!(!root.join(".installer/old/AGENTS_notes.md").exists());
        assert!(root.join("infamous-recomp/README.md").exists());
        assert_eq!(lines.lock().unwrap().len(), 3);
        let _ = std::fs::remove_dir_all(root);
    }

    /// The whole installation, with the engine the window uses. Needs a packed setup and a game:
    /// `RESTRIKE_SETUP=<exe> RESTRIKE_GAME=<folder> RESTRIKE_TO=<folder> cargo test real_install -- --ignored`
    #[test]
    #[ignore]
    fn real_install() {
        let v = |k: &str| PathBuf::from(std::env::var(k).expect(k));
        let info = find_source(&v("RESTRIKE_SETUP")).unwrap();
        assert!(matches!(info.source, Source::Embedded(_)));
        let game = GameSource::Folder(v("RESTRIKE_GAME"));
        check_game(&game, &info.manifest.title_ids).unwrap();
        let inst = Installer::start(
            InstallOpts {
                source: info.source,
                location: v("RESTRIKE_TO"),
                game,
                rpcs3: None,
                desktop_shortcut: false,
                start_menu: false,
                product: info.manifest.product.clone(),
                link_name: info.manifest.link_name.clone().unwrap(),
                need_python: false,
                need_tools: true,
                addons: Vec::new(),
            },
            Arc::new(|| {}),
        );
        let mut last = String::new();
        loop {
            std::thread::sleep(std::time::Duration::from_millis(500));
            let p = inst.progress.lock().unwrap();
            let secs = p.started.unwrap().elapsed().as_secs();
            if p.phase != last || p.done.is_some() {
                last = p.phase.clone();
                println!(
                    "{secs:5} s  {:3.0}%  {last}  {}",
                    p.fraction * 100.0,
                    p.detail
                );
            }
            if let Some(r) = &p.done {
                if r.is_err() {
                    println!("{}", p.log[p.log.len().saturating_sub(40)..].join("\n"));
                }
                r.clone().unwrap();
                break;
            }
        }
        assert!(is_installed(&v("RESTRIKE_TO")));
    }
}
