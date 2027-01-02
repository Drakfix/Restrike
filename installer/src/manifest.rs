//! `installer/infamous.toml`: everything game- and port-specific lives there, so the steps can be
//! changed without rebuilding the installer.

use crate::toml::{self, Table, Value};
use crate::util::{Ctx, Error, Result};
use std::path::Path;

#[derive(Debug, Clone)]
pub struct Step {
    pub id: String,
    pub title: String,
    /// Program + arguments (placeholders expanded). Mutually exclusive with `builtin`.
    pub run: Vec<String>,
    /// Built-in action implemented by the installer (see pipeline.rs).
    pub builtin: Option<String>,
    pub args: Vec<String>,
    /// Run once per file matching this glob (relative to the workspace); `{file}` is the match.
    pub for_each: Option<String>,
    pub cwd: Option<String>,
    pub env: Vec<(String, String)>,
    pub mkdirs: Vec<String>,
    /// A failing optional step is reported and skipped; anything that depends on its output
    /// will then show up as a hash mismatch (or a missing asset at run time).
    pub optional: bool,
    /// Files this step writes (globs, workspace-relative). If an optional step fails, the
    /// installer tolerates these being missing instead of failing the whole install.
    pub outputs: Vec<String>,
    pub note: Option<String>,
    /// Only for these versions of the game (`[[version]]` ids; "EU" = the main one). Empty = all.
    pub versions: Vec<String>,
    /// Also run right before every build: its result depends on the port's own source.
    pub before_build: bool,
    /// Raised when the step makes something else than it used to: an update then runs it again, also when the game
    /// code itself is up to date. For steps whose results are `loose`; the patch set notices the others.
    pub revision: u32,
}

/// `Step::revision` where it is not 1. Not a key in infamous.toml: installers before 1.2.4 stop at a key they don't
/// know, and one that was left behind by an interrupted update has to be able to finish it.
const REVISED: &[(&str, u32)] = &[
    ("pad-icons", 2), // 14 sets: with the shoulder buttons and triggers swapped too
    ("ui-font-cyrillic", 2), // new after 1.5.3: 2 so that an update makes it for those who have the game installed
];

impl Step {
    /// How the install state remembers this step as done.
    pub fn mark(&self) -> String {
        match self.revision {
            0 | 1 => self.id.clone(),
            n => format!("{}@{n}", self.id),
        }
    }
    /// Whether a line of the install state is about this step, in any revision.
    pub fn is_mark(&self, mark: &str) -> bool {
        mark.split('@').next() == Some(self.id.as_str())
    }
}

/// `[[addon]]`: files of another maker the player may add (addons.rs).
#[derive(Debug, Clone)]
pub struct Addon {
    pub id: String,
    pub name: String,
    pub about: String,
    pub maker: String,
    /// "owner/name" on GitHub, the release and its commit.
    pub repo: String,
    pub tag: String,
    pub commit: String,
    /// Folder in the checkout the files go to.
    pub dir: String,
    /// Which of the files is the license the player accepts.
    pub license: String,
    /// Only for graphics cards with this in their name ("" = any).
    pub card: String,
    pub files: Vec<AddonFile>,
}

#[derive(Debug, Clone)]
pub struct AddonFile {
    pub path: String,
    pub sha256: String,
    pub size: u64,
}

impl Addon {
    pub fn bytes(&self) -> u64 {
        self.files.iter().map(|f| f.size).sum()
    }
    pub fn license_url(&self) -> String {
        format!(
            "https://github.com/{}/blob/{}/{}",
            self.repo, self.commit, self.license
        )
    }
}

fn addon(t: &Table, sect: &str) -> Result<Addon> {
    let plain = |p: &str| {
        !p.is_empty()
            && !p.contains(['\\', ':'])
            && p.split('/').all(|x| !x.is_empty() && x != "." && x != "..")
    };
    let mut files = Vec::new();
    for l in list(t, sect, "files")? {
        let mut it = l.splitn(3, ' ');
        let (sha, size, path) = (it.next(), it.next(), it.next());
        match (sha, size.and_then(|x| x.parse().ok()), path) {
            (Some(sha), Some(size), Some(path)) if sha.len() == 64 && plain(path) => {
                files.push(AddonFile {
                    path: path.into(),
                    sha256: sha.to_ascii_lowercase(),
                    size,
                })
            }
            _ => crate::bail!("{sect}: '{l}' is not \"<sha256> <size> <path>\""),
        }
    }
    let dir = s(t, sect, "dir")?;
    if !plain(&dir) || dir.contains('/') || files.is_empty() {
        crate::bail!("{sect}: needs `files` and a plain folder name as `dir`");
    }
    Ok(Addon {
        id: s(t, sect, "id")?,
        name: s(t, sect, "name")?,
        about: s(t, sect, "about")?,
        maker: s(t, sect, "maker")?,
        repo: s(t, sect, "repo")?,
        tag: s(t, sect, "tag")?,
        commit: s(t, sect, "commit")?,
        dir,
        license: s(t, sect, "license")?,
        card: opt_s(t, sect, "card")?.unwrap_or_default(),
        files,
    })
}

/// The id of the version described by `[game]` itself.
pub const MAIN_VERSION: &str = "EU";
pub const MAIN_LOCK: &str = "generated.lock";

/// `[[version]]`: another release of the game with its own executable.
#[derive(Debug, Clone)]
pub struct Version {
    pub id: String,
    pub title_ids: Vec<String>,
    pub eboot_sha256: Vec<String>,
    /// Its folder in installer/: base.lock, hand.patch, generated.lock and patches.
    pub dir: String,
    /// Overrides for `[game] vars`.
    pub vars: Vec<(String, String)>,
    /// Generated files whose checksums are not checked on a fresh run (e.g. a lock that could not be renewed yet).
    pub unchecked: Vec<String>,
}

#[derive(Debug, Clone)]
pub struct Manifest {
    /// `[product]`: what the port itself is called and which version this tree is. The launcher,
    /// the setup program, the shortcuts and the updater all read it from here.
    pub product: String,
    pub version: String,

    pub game_title: String,
    /// Every title id the port accepts, all versions together.
    pub title_ids: Vec<String>,
    pub eboot_sha256: Vec<String>,
    /// Which version this manifest is set up for (see `for_title_id`), and its folder in installer/ ("" = the main one).
    pub version_id: String,
    pub version_dir: String,
    pub unchecked: Vec<String>,
    pub versions: Vec<Version>,
    /// Placeholders that differ between versions.
    pub game_vars: Vec<(String, String)>,
    pub link_name: Option<String>,

    pub port: String,
    pub toolkit: String,

    pub py_min: (u32, u32),
    pub py_requirements: Vec<String>,
    pub py_packages: Vec<String>,

    pub gen_include: Vec<String>,
    pub gen_exclude: Vec<String>,
    pub full_patch_ok: Vec<String>,
    /// Generated files whose bytes legitimately vary between machines (drawn with the system's
    /// fonts / image library). Never published, never patched, never hash-checked: the player
    /// keeps whatever their pipeline produced.
    pub gen_loose: Vec<String>,

    pub steps: Vec<Step>,

    pub build_configure: Vec<String>,
    pub build_compile: Vec<String>,
    pub build_configure_unix: Vec<String>,
    pub build_compile_unix: Vec<String>,
    pub build_exe: String,
    pub build_exe_unix: String,
    pub build_log: String,

    pub launch_name: String,
    pub launch_cwd: String,
    pub launch_env: Vec<(String, String)>,
    pub launch_stdout: Option<String>,
    pub launch_stderr: Option<String>,

    pub export_exclude: Vec<String>,
    pub export_keep: Vec<String>,
    /// `[export] forbid`: files that must never be published or packed into a setup (private
    /// mods, notes). `export` / `package` refuse to run while any of them would be included.
    pub export_forbid: Vec<String>,

    /// `[update]`: where `infamous-installer update` fetches new versions (a GitHub repository
    /// holding the `export` tree). `None` = updating is not configured.
    pub update_repo: Option<String>,
    pub update_branch: String,
    /// Folder inside the repository that holds the tree ("" = the repository root).
    pub update_path: String,
    /// `[update] obsolete`: files an older setup or update left behind that the repository no
    /// longer has; `update` deletes them wherever they still exist.
    pub update_obsolete: Vec<String>,
    pub addons: Vec<Addon>,
}

fn table<'a>(t: &'a Table, key: &str) -> Result<&'a Table> {
    match t.get(key) {
        Some(Value::Table(x)) => Ok(x),
        Some(_) => Err(Error(format!("[{key}] must be a table"))),
        None => Err(Error(format!("missing [{key}] section"))),
    }
}

fn opt_table<'a>(t: &'a Table, key: &str) -> Result<Option<&'a Table>> {
    match t.get(key) {
        None => Ok(None),
        Some(Value::Table(x)) => Ok(Some(x)),
        Some(_) => Err(Error(format!("[{key}] must be a table"))),
    }
}

fn s(t: &Table, sect: &str, key: &str) -> Result<String> {
    match t.get(key) {
        Some(Value::Str(v)) => Ok(v.clone()),
        Some(_) => Err(Error(format!("{sect}.{key} must be a string"))),
        None => Err(Error(format!("missing {sect}.{key}"))),
    }
}

fn opt_s(t: &Table, sect: &str, key: &str) -> Result<Option<String>> {
    match t.get(key) {
        None => Ok(None),
        Some(Value::Str(v)) => Ok(Some(v.clone())),
        Some(_) => Err(Error(format!("{sect}.{key} must be a string"))),
    }
}

fn list(t: &Table, sect: &str, key: &str) -> Result<Vec<String>> {
    match t.get(key) {
        None => Ok(Vec::new()),
        Some(Value::Arr(a)) => a
            .iter()
            .map(|v| match v {
                Value::Str(x) => Ok(x.clone()),
                Value::Int(i) => Ok(i.to_string()),
                _ => Err(Error(format!("{sect}.{key} must be a list of strings"))),
            })
            .collect(),
        Some(_) => Err(Error(format!("{sect}.{key} must be a list"))),
    }
}

fn env(t: &Table, sect: &str) -> Result<Vec<(String, String)>> {
    pairs(t, sect, "env")
}

fn pairs(t: &Table, sect: &str, key: &str) -> Result<Vec<(String, String)>> {
    match t.get(key) {
        None => Ok(Vec::new()),
        Some(Value::Table(e)) => {
            e.0.iter()
                .map(|(k, v)| match v {
                    Value::Str(x) => Ok((k.clone(), x.clone())),
                    Value::Int(i) => Ok((k.clone(), i.to_string())),
                    Value::Bool(b) => Ok((k.clone(), if *b { "1".into() } else { "0".into() })),
                    _ => Err(Error(format!("{sect}.{key}.{k} must be a string"))),
                })
                .collect()
        }
        Some(_) => Err(Error(format!("{sect}.{key} must be an inline table"))),
    }
}

fn boolean(t: &Table, sect: &str, key: &str) -> Result<bool> {
    match t.get(key) {
        None => Ok(false),
        Some(Value::Bool(b)) => Ok(*b),
        Some(_) => Err(Error(format!("{sect}.{key} must be true or false"))),
    }
}

impl Manifest {
    pub fn load(path: &Path) -> Result<Manifest> {
        let src = std::fs::read_to_string(path).ctx(|| format!("reading {}", path.display()))?;
        Self::parse(&src).map_err(|e| Error(format!("{}: {e}", path.display())))
    }

    pub fn parse(src: &str) -> Result<Manifest> {
        let root = toml::parse(src)?;

        let game = table(&root, "game")?;
        let layout = table(&root, "layout")?;
        let python = table(&root, "python")?;
        let generated = table(&root, "generated")?;
        let build = table(&root, "build")?;
        let launch = table(&root, "launch")?;
        let product = opt_table(&root, "product")?;
        let export = opt_table(&root, "export")?;
        let update = opt_table(&root, "update")?;

        let py_min_s = opt_s(python, "python", "min_version")?.unwrap_or_else(|| "3.10".into());
        let py_min = {
            let mut it = py_min_s.split('.').map(|x| x.parse::<u32>().unwrap_or(0));
            (it.next().unwrap_or(3), it.next().unwrap_or(10))
        };

        let mut steps = Vec::new();
        match root.get("step") {
            None => {}
            Some(Value::Arr(a)) => {
                for (i, v) in a.iter().enumerate() {
                    let Value::Table(t) = v else {
                        crate::bail!("[[step]] #{} is not a table", i + 1)
                    };
                    let sect = format!("step #{}", i + 1);
                    let id = s(t, &sect, "id")?;
                    let sect = format!("step '{id}'");
                    let run = list(t, &sect, "run")?;
                    let builtin = opt_s(t, &sect, "builtin")?;
                    if run.is_empty() == builtin.is_none() {
                        crate::bail!("{sect}: give exactly one of `run` or `builtin`");
                    }
                    for k in t.keys() {
                        if ![
                            "id",
                            "title",
                            "run",
                            "builtin",
                            "args",
                            "for_each",
                            "cwd",
                            "env",
                            "mkdirs",
                            "optional",
                            "outputs",
                            "note",
                            "versions",
                            "before_build",
                        ]
                        .contains(&k)
                        {
                            crate::bail!("{sect}: unknown key '{k}'");
                        }
                    }
                    if steps.iter().any(|x: &Step| x.id == id) {
                        crate::bail!("duplicate step id '{id}'");
                    }
                    steps.push(Step {
                        title: opt_s(t, &sect, "title")?.unwrap_or_else(|| id.clone()),
                        run,
                        builtin,
                        args: list(t, &sect, "args")?,
                        for_each: opt_s(t, &sect, "for_each")?,
                        cwd: opt_s(t, &sect, "cwd")?,
                        env: env(t, &sect)?,
                        mkdirs: list(t, &sect, "mkdirs")?,
                        optional: boolean(t, &sect, "optional")?,
                        outputs: list(t, &sect, "outputs")?,
                        note: opt_s(t, &sect, "note")?,
                        versions: list(t, &sect, "versions")?,
                        before_build: boolean(t, &sect, "before_build")?,
                        revision: REVISED
                            .iter()
                            .find(|(step, _)| *step == id)
                            .map_or(1, |(_, n)| *n),
                        id,
                    });
                }
            }
            Some(_) => crate::bail!("`step` must be written as [[step]] tables"),
        }

        let lower = |v: Vec<String>| -> Vec<String> {
            v.into_iter().map(|x| x.to_ascii_lowercase()).collect()
        };
        let mut title_ids = list(game, "game", "title_ids")?;
        let mut versions: Vec<Version> = Vec::new();
        match root.get("version") {
            None => {}
            Some(Value::Arr(a)) => {
                for (i, v) in a.iter().enumerate() {
                    let sect = format!("version #{}", i + 1);
                    let Value::Table(t) = v else {
                        crate::bail!("[[version]] #{} is not a table", i + 1)
                    };
                    let id = s(t, &sect, "id")?;
                    if id == MAIN_VERSION || versions.iter().any(|x| x.id == id) {
                        crate::bail!("duplicate version id '{id}'");
                    }
                    let ids = list(t, &sect, "title_ids")?;
                    if ids.is_empty() || ids.iter().any(|x| title_ids.contains(x)) {
                        crate::bail!("version '{id}' needs title_ids no other version has");
                    }
                    title_ids.extend(ids.iter().cloned());
                    versions.push(Version {
                        title_ids: ids,
                        eboot_sha256: lower(list(t, &sect, "eboot_sha256")?),
                        dir: s(t, &sect, "dir")?,
                        vars: pairs(t, &sect, "vars")?,
                        unchecked: list(t, &sect, "unchecked")?,
                        id,
                    });
                }
            }
            Some(_) => crate::bail!("`version` must be written as [[version]] tables"),
        }
        for st in &steps {
            for v in &st.versions {
                if v != MAIN_VERSION && !versions.iter().any(|x| x.id == *v) {
                    crate::bail!("step '{}': unknown version '{v}'", st.id);
                }
            }
        }

        let mut addons = Vec::new();
        match root.get("addon") {
            None => {}
            Some(Value::Arr(a)) => {
                for (i, v) in a.iter().enumerate() {
                    let Value::Table(t) = v else {
                        crate::bail!("[[addon]] #{} is not a table", i + 1)
                    };
                    addons.push(addon(t, &format!("addon #{}", i + 1))?);
                }
            }
            Some(_) => crate::bail!("`addon` must be written as [[addon]] tables"),
        }

        let empty = Table::default();
        let product = product.unwrap_or(&empty);
        let export = export.unwrap_or(&empty);
        let update = update.unwrap_or(&empty);
        Ok(Manifest {
            addons,
            product: match opt_s(product, "product", "name")? {
                Some(n) => n,
                None => s(game, "game", "title")?,
            },
            version: opt_s(product, "product", "version")?.unwrap_or_else(|| "0.0.0".into()),
            game_title: s(game, "game", "title")?,
            title_ids,
            eboot_sha256: lower(list(game, "game", "eboot_sha256")?),
            version_id: MAIN_VERSION.into(),
            version_dir: String::new(),
            unchecked: Vec::new(),
            versions,
            game_vars: pairs(game, "game", "vars")?,
            link_name: opt_s(game, "game", "link_name")?,
            port: s(layout, "layout", "port")?,
            toolkit: s(layout, "layout", "toolkit")?,
            py_min,
            py_requirements: list(python, "python", "requirements")?,
            py_packages: list(python, "python", "packages")?,
            gen_include: list(generated, "generated", "include")?,
            gen_exclude: list(generated, "generated", "exclude")?,
            full_patch_ok: list(generated, "generated", "full_patch_ok")?,
            gen_loose: list(generated, "generated", "loose")?,
            steps,
            build_configure: list(build, "build", "configure")?,
            build_compile: list(build, "build", "compile")?,
            build_configure_unix: list(build, "build", "configure_unix")?,
            build_compile_unix: list(build, "build", "compile_unix")?,
            build_exe: s(build, "build", "exe")?,
            build_exe_unix: opt_s(build, "build", "exe_unix")?
                .unwrap_or_else(|| s(build, "build", "exe").unwrap_or_default()),
            build_log: opt_s(build, "build", "log")?.unwrap_or_else(|| "{port}/build.log".into()),
            launch_name: s(launch, "launch", "name")?,
            launch_cwd: opt_s(launch, "launch", "cwd")?.unwrap_or_else(|| "{port}".into()),
            launch_env: env(launch, "launch")?,
            launch_stdout: opt_s(launch, "launch", "stdout")?,
            launch_stderr: opt_s(launch, "launch", "stderr")?,
            export_exclude: list(export, "export", "exclude")?,
            export_keep: list(export, "export", "keep")?,
            export_forbid: list(export, "export", "forbid")?,
            update_repo: opt_s(update, "update", "repo")?
                .map(|r| r.trim().trim_end_matches('/').to_string())
                .filter(|r| !r.is_empty()),
            update_branch: opt_s(update, "update", "branch")?
                .filter(|b| !b.trim().is_empty())
                .unwrap_or_else(|| "main".into()),
            update_path: opt_s(update, "update", "path")?
                .unwrap_or_default()
                .trim_matches('/')
                .to_string(),
            update_obsolete: list(update, "update", "obsolete")?,
        })
    }

    /// This manifest set up for the version of the game with this title id (an unknown id = the main version).
    pub fn for_title_id(&self, title_id: &str) -> Manifest {
        self.for_version(|v| v.title_ids.iter().any(|t| t == title_id))
    }

    /// The same, by the hash of the decrypted executable.
    pub fn for_eboot(&self, sha256: &str) -> Manifest {
        self.for_version(|v| v.eboot_sha256.iter().any(|h| h == sha256))
    }

    /// Whether this is the decrypted executable of the version with this title id.
    pub fn is_eboot_of(&self, title_id: &str, sha256: &str) -> bool {
        let m = self.for_title_id(title_id);
        m.eboot_sha256.is_empty() || m.eboot_sha256.iter().any(|h| h == sha256)
    }

    /// The title id of the version with this decrypted executable.
    pub fn title_of_eboot(&self, sha256: &str) -> Option<&str> {
        self.title_ids
            .iter()
            .find(|t| {
                let m = self.for_title_id(t);
                m.eboot_sha256.iter().any(|h| h == sha256)
            })
            .map(String::as_str)
    }

    fn for_version(&self, which: impl Fn(&Version) -> bool) -> Manifest {
        let mut m = self.clone();
        if let Some(v) = self.versions.iter().find(|v| which(v)) {
            m.version_id = v.id.clone();
            m.version_dir = v.dir.clone();
            m.eboot_sha256 = v.eboot_sha256.clone();
            m.unchecked = v.unchecked.clone();
            for (k, x) in &v.vars {
                match m.game_vars.iter_mut().find(|(n, _)| n == k) {
                    Some(e) => e.1 = x.clone(),
                    None => m.game_vars.push((k.clone(), x.clone())),
                }
            }
        }
        let id = m.version_id.clone();
        m.steps
            .retain(|s| s.versions.is_empty() || s.versions.contains(&id));
        m
    }

    /// The folder with this version's lock and patches.
    pub fn patch_home(&self, installer_dir: &Path) -> std::path::PathBuf {
        crate::util::join_slash(installer_dir, &self.version_dir)
    }

    /// This version's complete lock (`None` = there is no patch set).
    pub fn load_lock(&self, installer_dir: &Path) -> Result<Option<crate::lock::Lock>> {
        crate::lock::Lock::load_over(
            &installer_dir.join(MAIN_LOCK),
            &self.patch_home(installer_dir).join(MAIN_LOCK),
        )
    }

    /// Is this (workspace-relative) file produced from the user's game files?
    pub fn is_loose(&self, rel: &str) -> bool {
        crate::util::any_match(&self.gen_loose, rel)
    }

    pub fn is_unchecked(&self, rel: &str) -> bool {
        crate::util::any_match(&self.unchecked, rel)
    }

    pub fn is_generated(&self, rel: &str) -> bool {
        crate::util::any_match(&self.gen_include, rel)
            && !crate::util::any_match(&self.gen_exclude, rel)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn shipped() -> Manifest {
        Manifest::parse(include_str!("../infamous.toml")).unwrap()
    }
    fn var<'a>(m: &'a Manifest, k: &str) -> &'a str {
        &m.game_vars.iter().find(|(n, _)| n == k).unwrap().1
    }

    #[test]
    fn main_version_is_unchanged_by_the_others() {
        let m = shipped();
        assert!(m.title_ids.iter().any(|t| t == "NPUA80480"));
        let eu = m.for_title_id("BCES00220");
        assert_eq!(eu.version_id, MAIN_VERSION);
        assert_eq!(eu.patch_home(Path::new("i")), Path::new("i"));
        assert_eq!(var(&eu, "code"), "{root}");
        assert!(!eu
            .steps
            .iter()
            .any(|s| s.id == "region-code" || s.id == "spu-data"));
        assert_eq!(eu.eboot_sha256, m.eboot_sha256);
        // the other European disc is the same version
        for id in ["BCES00591", "BCES00609"] {
            assert!(m.title_ids.iter().any(|t| t == id));
            assert_eq!(m.for_title_id(id).version_id, MAIN_VERSION);
            assert_eq!(m.for_title_id(id).eboot_sha256, m.eboot_sha256);
        }
    }

    #[test]
    fn store_version_overrides_what_differs() {
        let m = shipped();
        let us = m.for_title_id("NPUA80480");
        assert_ne!(var(&us, "code"), "{root}");
        assert!(us
            .steps
            .iter()
            .any(|s| s.id == "region-code" && s.before_build));
        assert_ne!(us.eboot_sha256, m.eboot_sha256);
        assert_eq!(m.for_eboot(&us.eboot_sha256[0]).version_dir, us.version_dir);
        assert_eq!(m.for_eboot("").version_id, MAIN_VERSION);
        // Every version runs one performance step, each with its own patches.
        for v in [
            &us,
            &m.for_title_id("BCES00220"),
            &m.for_title_id("BCUS98119"),
        ] {
            assert_eq!(
                v.steps
                    .iter()
                    .filter(|s| s.id.starts_with("performance"))
                    .count(),
                1
            );
        }
    }

    #[test]
    fn usa_disc_builds_from_the_same_source() {
        let m = shipped();
        let us = m.for_title_id("BCUS98119");
        assert_eq!(var(&us, "code"), "{root}");
        assert_eq!(var(&us, "disc"), "US");
        assert_eq!(
            us.unchecked,
            vec!["infamous-recomp/recompiled/ppu_recomp_*.cpp"]
        );
        assert_eq!(m.for_eboot(&us.eboot_sha256[0]).unchecked, us.unchecked);
        assert!(m.for_title_id("BCES00220").unchecked.is_empty());
        assert!(m.for_title_id("NPUA80480").unchecked.is_empty());
        assert_eq!(var(&m.for_title_id("BCES00220"), "disc"), "EU");
        assert_eq!(var(&m.for_title_id("NPUA80480"), "disc"), "EU");
        for v in ["BCES00220", "NPUA80480", "BCUS98119"] {
            let v = m.for_title_id(v);
            let one = |id: &str| v.steps.iter().filter(|s| s.id.starts_with(id)).count();
            assert_eq!(one("spu-images"), 1);
        }
    }
}
