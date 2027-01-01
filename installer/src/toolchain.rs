//! Finding and preparing the tools the build needs: Python (in a private venv), Visual Studio's
//! developer environment with clang-cl, CMake and Ninja.

use crate::bail;
use crate::util::{self, Ctx, Result};
use std::fs;
use std::io::{BufRead, BufReader, Write};
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::{Arc, Mutex};

// ---------------------------------------------------------------------------------------------
// Python
// ---------------------------------------------------------------------------------------------

/// A Python interpreter: program plus leading args (`py -3`).
#[derive(Clone, Debug)]
pub struct Py {
    pub prog: Vec<String>,
}

impl Py {
    pub fn cmd(&self) -> Command {
        let mut c = Command::new(&self.prog[0]);
        c.args(&self.prog[1..]);
        c
    }
    fn version(&self) -> Option<(u32, u32)> {
        let out = util::capture(
            self.cmd()
                .args(["-c", "import sys;print('%d.%d'%sys.version_info[:2])"]),
        )?;
        let mut it = out.trim().split('.').map(|x| x.parse::<u32>().ok());
        Some((it.next()??, it.next()??))
    }
}

pub fn find_python(explicit: Option<&Path>, min: (u32, u32)) -> Result<(Py, (u32, u32))> {
    let mut cands: Vec<Vec<String>> = Vec::new();
    if let Some(p) = explicit {
        cands.push(vec![util::path_str(p)]);
    } else {
        if cfg!(windows) {
            for v in ["-3.12", "-3.13", "-3.11", "-3.10", "-3"] {
                cands.push(vec!["py".into(), v.into()]);
            }
        }
        cands.push(vec!["python3".into()]);
        cands.push(vec!["python".into()]);
        // Installed without "Add to PATH" (or PATH not refreshed since the install).
        for p in python_install_dirs() {
            cands.push(vec![util::path_str(&p)]);
        }
    }
    let mut seen_old = None;
    for c in cands {
        let py = Py { prog: c };
        if let Some(v) = py.version() {
            if v >= min {
                return Ok((py, v));
            }
            seen_old = Some(v);
        }
    }
    match (explicit, seen_old) {
        (Some(p), _) => bail!("{} is not a working Python {}.{}+", p.display(), min.0, min.1),
        (None, Some(v)) => bail!(
            "found Python {}.{}, but {}.{} or newer is needed. Install it from https://www.python.org/downloads/ \
             (tick \"Add python.exe to PATH\"), or pass --python <path>.",
            v.0, v.1, min.0, min.1
        ),
        (None, None) => bail!(
            "Python {}.{}+ was not found. Install it from https://www.python.org/downloads/ \
             (tick \"Add python.exe to PATH\"), or pass --python <path>.",
            min.0, min.1
        ),
    }
}

/// python.exe / py.exe in the standard python.org install locations, newest first.
pub fn python_install_dirs() -> Vec<PathBuf> {
    let mut out = Vec::new();
    if !cfg!(windows) {
        return out;
    }
    let mut roots = Vec::new();
    if let Ok(l) = std::env::var("LOCALAPPDATA") {
        roots.push(Path::new(&l).join("Programs").join("Python"));
    }
    for v in ["ProgramFiles", "ProgramW6432", "ProgramFiles(x86)"] {
        if let Ok(p) = std::env::var(v) {
            roots.push(PathBuf::from(p));
        }
    }
    roots.push(PathBuf::from(r"C:\"));
    let mut found: Vec<(u32, PathBuf)> = Vec::new();
    for r in roots {
        let Ok(rd) = fs::read_dir(&r) else { continue };
        for e in rd.flatten() {
            let n = e.file_name().to_string_lossy().to_ascii_lowercase();
            if let Some(v) = n
                .strip_prefix("python3")
                .and_then(|x| x.split(['-', '.', '_']).next())
                .and_then(|x| x.parse::<u32>().ok())
            {
                let exe = e.path().join("python.exe");
                if exe.is_file() {
                    found.push((v, exe));
                }
            }
        }
    }
    found.sort_by(|a, b| b.0.cmp(&a.0));
    out.extend(found.into_iter().map(|x| x.1));
    out
}

/// The Python that comes with the RecompLauncher download, packages included.
pub fn bundled_python(root: &Path) -> Option<PathBuf> {
    let p = root.join("python").join("python.exe");
    p.is_file().then_some(p)
}

/// Create (once) `<dir>` as a venv and install the port's Python requirements into it.
pub fn prepare_venv(
    base: &Py,
    dir: &Path,
    requirements: &[PathBuf],
    packages: &[String],
) -> Result<PathBuf> {
    let vpy = if cfg!(windows) {
        dir.join("Scripts").join("python.exe")
    } else {
        dir.join("bin").join("python")
    };
    if !vpy.exists() {
        util::info(&format!(
            "Creating a private Python environment in {}",
            dir.display()
        ));
        util::run(base.cmd().args(["-m", "venv"]).arg(dir))?;
    }
    // Re-install only when the requirement set changes.
    let mut key = String::new();
    for r in requirements {
        key.push_str(&fs::read_to_string(r).unwrap_or_default());
    }
    key.push_str(&packages.join(" "));
    let key = crate::hash::sha256_hex(key.as_bytes());
    let stamp = dir.join(".installer-deps");
    if fs::read_to_string(&stamp)
        .map(|s| s.trim() == key)
        .unwrap_or(false)
    {
        return Ok(vpy);
    }
    if requirements.is_empty() && packages.is_empty() {
        fs::write(&stamp, key)?;
        return Ok(vpy);
    }
    util::info("Installing Python packages (needs internet the first time) ...");
    let mut cmd = Command::new(&vpy);
    cmd.args(["-m", "pip", "install", "--disable-pip-version-check"]);
    for r in requirements {
        cmd.arg("-r").arg(r);
    }
    cmd.args(packages);
    util::run(&mut cmd)?;
    fs::write(&stamp, key)?;
    Ok(vpy)
}

// ---------------------------------------------------------------------------------------------
// Compiler environment
// ---------------------------------------------------------------------------------------------

pub struct BuildEnv {
    /// Variables to set on every build command (Visual Studio's developer environment).
    pub env: Vec<(String, String)>,
    pub cmake: PathBuf,
    pub ninja: PathBuf,
    pub cc: PathBuf,
    pub cxx: PathBuf,
    pub vs_path: Option<PathBuf>,
}

#[cfg(windows)]
fn env_path(env: &[(String, String)]) -> Option<String> {
    env.iter()
        .find(|(k, _)| k.eq_ignore_ascii_case("PATH"))
        .map(|(_, v)| v.clone())
}

#[cfg(windows)]
fn vs_installation() -> Option<PathBuf> {
    let pf =
        std::env::var("ProgramFiles(x86)").unwrap_or_else(|_| r"C:\Program Files (x86)".into());
    let vswhere = Path::new(&pf).join(r"Microsoft Visual Studio\Installer\vswhere.exe");
    if !vswhere.is_file() {
        return None;
    }
    let base = [
        "-latest",
        "-products",
        "*",
        "-property",
        "installationPath",
        "-requires",
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
    ];
    // Prefer an installation that also has "C++ Clang tools for Windows".
    for extra in [Some("Microsoft.VisualStudio.Component.VC.Llvm.Clang"), None] {
        let mut c = Command::new(&vswhere);
        c.args(base);
        if let Some(e) = extra {
            c.arg(e);
        }
        if let Some(out) = util::capture(&mut c) {
            if let Some(line) = out.lines().map(str::trim).find(|l| !l.is_empty()) {
                return Some(PathBuf::from(line));
            }
        }
    }
    None
}

#[cfg(windows)]
fn vs_dev_env(vs: &Path) -> Result<Vec<(String, String)>> {
    let path = std::env::var_os("PATH").unwrap_or_default();
    vs_dev_env_from(vs, &path.to_string_lossy())
}

/// Visual Studio's developer environment, with the folders of `path` after its own. Its script never sees `path`:
/// a quote in there, or too many folders, makes it stop.
#[cfg(windows)]
fn vs_dev_env_from(vs: &Path, path: &str) -> Result<Vec<(String, String)>> {
    use std::os::windows::process::CommandExt;
    let bat = vs.join(r"Common7\Tools\VsDevCmd.bat");
    if !bat.is_file() {
        bail!("{} is missing", bat.display());
    }
    let system = util::system_dirs();
    let mut c = Command::new(Path::new(&system[0]).join("cmd.exe"));
    // What another developer prompt left behind would be mixed into this one.
    for (k, _) in std::env::vars_os() {
        let n = k.to_string_lossy().to_ascii_uppercase();
        if ["VSCMD_", "__VSCMD", "VCTOOLS", "WINDOWSSDK", "__VCVARS"]
            .iter()
            .any(|p| n.starts_with(p))
            || [
                "INCLUDE",
                "EXTERNAL_INCLUDE",
                "LIB",
                "LIBPATH",
                "VSINSTALLDIR",
                "VCINSTALLDIR",
                "DEVENVDIR",
                "UCRTVERSION",
                "UNIVERSALCRTSDKDIR",
            ]
            .contains(&n.as_str())
        {
            c.env_remove(&k);
        }
    }
    // /d: no AutoRun commands. A part of Visual Studio that isn't needed here can fail without harm, so what
    // counts is whether the compiler's variables are there, not the exit code.
    c.env("PATH", system.join(";"))
        .raw_arg(format!(
            "/d /s /c \"\"{}\" -arch=x64 -host_arch=x64 >nul & set\"",
            bat.display()
        ))
        .creation_flags(0x0800_0000)
        .stdin(Stdio::null());
    let out = c
        .output()
        .ctx(|| format!("could not start {}", bat.display()))?;
    let mut env: Vec<(String, String)> = String::from_utf8_lossy(&out.stdout)
        .lines()
        .filter_map(|l| l.split_once('='))
        .filter(|(k, _)| !k.is_empty())
        .map(|(k, v)| (k.to_string(), v.to_string()))
        .collect();
    let has = |n: &str| env.iter().any(|(k, _)| k.eq_ignore_ascii_case(n));
    if !has("PATH") || !has("VCToolsInstallDir") {
        let err = String::from_utf8_lossy(&out.stderr);
        let mut why: Vec<&str> = err
            .lines()
            .map(str::trim)
            .filter(|l| !l.is_empty())
            .collect();
        why.drain(..why.len().saturating_sub(4));
        bail!(
            "Visual Studio is installed, but its {} did not work (exit code {}{}{}). Open \"Visual Studio Installer\", choose More > Repair, then try again",
            bat.display(),
            out.status.code().unwrap_or(-1),
            if why.is_empty() { "" } else { ": " },
            why.join(" / ")
        );
    }
    if let Some((_, v)) = env.iter_mut().find(|(k, _)| k.eq_ignore_ascii_case("PATH")) {
        *v = util::clean_path(&format!("{v};{path}"), &[]);
    }
    Ok(env)
}

/// Where Setup puts the tools it downloads for the installation in `root`.
pub fn own_tools_dir(root: &Path) -> PathBuf {
    root.join(".installer").join("build-tools")
}

/// The downloaded tools (get_build_tools.py), if they are complete: the same clang-cl as in Visual Studio 2022, told where
/// everything is by the variables Visual Studio's script would set.
#[cfg(windows)]
fn own_build_env(dir: &Path) -> Option<BuildEnv> {
    let only = |d: PathBuf| -> Option<PathBuf> {
        let mut dirs = fs::read_dir(d)
            .ok()?
            .flatten()
            .filter(|e| e.path().is_dir());
        dirs.next().map(|e| e.path())
    };
    if !dir.join(".ready").is_file() {
        return None;
    }
    let vc = only(dir.join("msvc"))?;
    let (inc, lib) = (
        only(dir.join("sdk").join("Include"))?,
        only(dir.join("sdk").join("Lib"))?,
    );
    let rc = only(dir.join("sdk").join("bin"))?.join("x64");
    let (llvm, cmake, ninja) = (
        dir.join("llvm").join("bin"),
        dir.join("cmake").join("bin"),
        dir.join("ninja"),
    );
    let list = |v: Vec<PathBuf>| {
        v.iter()
            .map(|p| util::path_str(p))
            .collect::<Vec<_>>()
            .join(";")
    };
    let include = list(vec![
        vc.join("include"),
        inc.join("ucrt"),
        inc.join("um"),
        inc.join("shared"),
        inc.join("winrt"),
        inc.join("cppwinrt"),
    ]);
    let libs = list(vec![
        vc.join("lib").join("x64"),
        lib.join("ucrt").join("x64"),
        lib.join("um").join("x64"),
    ]);
    let path = format!(
        "{};{}",
        list(vec![llvm.clone(), cmake.clone(), ninja.clone(), rc.clone()]),
        util::system_dirs().join(";")
    );
    let cc = llvm.join("clang-cl.exe");
    let env = BuildEnv {
        env: [
            ("PATH", path),
            ("INCLUDE", include),
            ("LIB", libs),
            ("LIBPATH", String::new()),
            ("VCToolsInstallDir", format!("{}\\", util::path_str(&vc))),
        ]
        .map(|(k, v)| (k.to_string(), v))
        .into(),
        cmake: cmake.join("cmake.exe"),
        ninja: ninja.join("ninja.exe"),
        cxx: cc.clone(),
        cc,
        vs_path: None,
    };
    // an antivirus program may have taken one away since
    [&env.cc, &env.cmake, &env.ninja, &rc.join("rc.exe")]
        .iter()
        .all(|p| p.is_file())
        .then_some(env)
}

/// Visual Studio if this PC has one with Clang, else the tools Setup downloaded for the installation in `root`.
/// INFAMOUS_OWN_TOOLS=1 never uses Visual Studio.
pub fn detect_build_env(root: &Path) -> Result<BuildEnv> {
    #[cfg(windows)]
    {
        let own = || own_build_env(&own_tools_dir(root));
        if std::env::var("INFAMOUS_OWN_TOOLS").is_ok_and(|v| v == "1") {
            return own().ctx(|| "the build tools are not downloaded yet");
        }
        visual_studio_env().or_else(|e| own().ok_or(e))
    }
    #[cfg(not(windows))]
    {
        let _ = root;
        visual_studio_env()
    }
}

fn visual_studio_env() -> Result<BuildEnv> {
    #[cfg(windows)]
    {
        let vs = vs_installation().ctx(|| {
            "The compiler was not found. Start Restrike-Setup.exe for this folder again: it downloads what is missing.\n    \
             Or install Visual Studio's Build Tools from https://visualstudio.microsoft.com/downloads/ and select the workload\n    \
             \"Desktop development with C++\" plus the component \"C++ Clang Compiler for Windows\"."
        })?;
        let env = vs_dev_env(&vs)?;
        let path = env_path(&env);
        let ide = vs.join(r"Common7\IDE\CommonExtensions\Microsoft\CMake");
        let find = |name: &str, fallback: PathBuf| -> Option<PathBuf> {
            util::find_in_path(name, path.as_deref()).or(if fallback.is_file() {
                Some(fallback)
            } else {
                None
            })
        };
        let cc = find("clang-cl", vs.join(r"VC\Tools\Llvm\x64\bin\clang-cl.exe")).ctx(|| {
            "clang-cl was not found. In the Visual Studio Installer, modify your installation and add\n    \
             \"C++ Clang Compiler for Windows\" (Individual components)."
        })?;
        let cmake = find("cmake", ide.join(r"CMake\bin\cmake.exe"))
            .ctx(|| "CMake was not found (add \"C++ CMake tools for Windows\" in the Visual Studio Installer)")?;
        let ninja = find("ninja", ide.join(r"Ninja\ninja.exe"))
            .ctx(|| "Ninja was not found (add \"C++ CMake tools for Windows\" in the Visual Studio Installer)")?;
        Ok(BuildEnv {
            env,
            cmake,
            ninja,
            cxx: cc.clone(),
            cc,
            vs_path: Some(vs),
        })
    }
    #[cfg(not(windows))]
    {
        let cmake = util::find_in_path("cmake", None).ctx(|| "cmake was not found on PATH")?;
        let ninja = util::find_in_path("ninja", None).ctx(|| "ninja was not found on PATH")?;
        let cc = util::find_in_path("clang", None).ctx(|| "clang was not found on PATH")?;
        let cxx = util::find_in_path("clang++", None).ctx(|| "clang++ was not found on PATH")?;
        Ok(BuildEnv {
            env: Vec::new(),
            cmake,
            ninja,
            cc,
            cxx,
            vs_path: None,
        })
    }
}

/// Run a long build command: full output to `log`, ninja's `[n/m]` progress on one console line,
/// error lines echoed as they happen.
pub fn run_logged(cmd: &mut Command, log: &Path) -> Result<()> {
    let shown = util::show_cmd(cmd);
    util::ensure_parent(log)?;
    let file = Arc::new(Mutex::new(
        fs::File::create(log).ctx(|| format!("creating {}", log.display()))?,
    ));
    writeln!(file.lock().unwrap(), "$ {shown}")?;
    let mut child = cmd
        .stdout(Stdio::piped())
        .stderr(Stdio::piped())
        .spawn()
        .ctx(|| format!("could not start: {shown}"))?;
    let errors = Arc::new(Mutex::new(Vec::<String>::new()));
    let mut threads = Vec::new();
    for pipe in [
        child
            .stdout
            .take()
            .map(|p| Box::new(p) as Box<dyn std::io::Read + Send>),
        child
            .stderr
            .take()
            .map(|p| Box::new(p) as Box<dyn std::io::Read + Send>),
    ]
    .into_iter()
    .flatten()
    {
        let file = file.clone();
        let errors = errors.clone();
        threads.push(std::thread::spawn(move || {
            let rd = BufReader::new(pipe);
            for line in rd.split(b'\n').map_while(|l| l.ok()) {
                let line = String::from_utf8_lossy(&line).trim_end().to_string();
                let _ = writeln!(file.lock().unwrap(), "{line}");
                let t = line.trim_start();
                if t.starts_with('[') && t.contains('/') && t.find(']').is_some() {
                    let prog = &t[..=t.find(']').unwrap()];
                    let mut tail: String = t[prog.len()..].trim().chars().take(70).collect();
                    if tail.len() == 70 {
                        tail.push_str("...");
                    }
                    print!("\r    {prog} {tail:<75}");
                    let _ = std::io::stdout().flush();
                } else if t.contains("error:")
                    || t.starts_with("FAILED:")
                    || t.contains("LNK1")
                    || t.contains("fatal error")
                {
                    println!("\n    {t}");
                    errors.lock().unwrap().push(t.to_string());
                }
            }
        }));
    }
    for t in threads {
        let _ = t.join();
    }
    let status = child.wait()?;
    println!();
    if !status.success() {
        let n = errors.lock().unwrap().len();
        let lnk = errors.lock().unwrap().iter().any(|e| e.contains("LNK1104"));
        let mut msg = format!(
            "build failed ({n} error line(s)); full log: {}",
            log.display()
        );
        if lnk {
            msg.push_str("\n    LNK1104 usually means the game is still running -- close it and run the installer again.");
        }
        bail!("{msg}");
    }
    Ok(())
}

#[cfg(all(test, windows))]
mod tests {
    use super::*;

    #[test]
    fn downloaded_tools_count_only_when_complete() {
        let root = Path::new(env!("CARGO_MANIFEST_DIR"))
            .join("target")
            .join(format!("own-tools-{}", std::process::id()));
        let dir = own_tools_dir(&root);
        let _ = fs::remove_dir_all(&root);
        for f in [
            "msvc/14.1/include/vector",
            "sdk/Include/10.1/um/windows.h",
            "sdk/Lib/10.1/um/x64/kernel32.Lib",
            "sdk/bin/10.1/x64/rc.exe",
            "llvm/bin/clang-cl.exe",
            "cmake/bin/cmake.exe",
            "ninja/ninja.exe",
        ] {
            util::write_file(&util::join_slash(&dir, f), b"x").unwrap();
        }
        assert!(own_build_env(&dir).is_none());
        fs::write(dir.join(".ready"), "x").unwrap();
        let env = own_build_env(&dir).unwrap();
        let get = |k: &str| env.env.iter().find(|(n, _)| n == k).unwrap().1.clone();
        assert!(get("INCLUDE").contains(r"msvc\14.1\include;"));
        assert!(get("LIB").ends_with(r"sdk\Lib\10.1\um\x64"));
        assert!(util::find_in_path("rc", Some(&get("PATH"))).is_some());
        fs::remove_file(dir.join("llvm/bin/clang-cl.exe")).unwrap();
        assert!(own_build_env(&dir).is_none());
        let _ = fs::remove_dir_all(root);
    }

    /// Issues 28 and 29: Visual Studio was installed, but its script stopped at the PC's PATH.
    #[test]
    fn a_damaged_path_does_not_stop_visual_studio() {
        let Some(vs) = vs_installation() else {
            return;
        };
        let long: String = (0..220).map(|i| format!(r"C:\pad\directory{i};")).collect();
        for path in [
            r#""C:\Program Files (x86)\A\bin;C:\B"#,
            r#"C:\B;C:\Program Files (x86)\A\bin""#,
            r#"C:\B;"C:\A & B (x86)""#,
            &long,
        ] {
            let env = vs_dev_env_from(&vs, path).unwrap();
            let p = env_path(&env).unwrap();
            assert!(!p.contains('"'));
            assert!(util::find_in_path("cl", Some(&p)).is_some());
        }
    }
}
