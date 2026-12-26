//! `installer/generated.lock`: what the maintainer's pipeline produced from their EBOOT, and what
//! each generated file must look like after patching. Written by `make-patches`, read by `install`.
//!
//!   eboot <sha256 of EBOOT.elf>
//!   file <pipeline sha256 | -> <final sha256 | -> <path>
//!
//! pipeline `-` = the file is not produced by the pipeline (its patch creates it from nothing);
//! final `-`    = the pipeline produces it but the port does not use it (it is deleted).
//! Each file whose two hashes differ has `installer/patches/<path>.patch`.
//!
//! The lock of another version of the game (`[[version]]` in the manifest) lists only the files that differ from the
//! main lock, which it is read on top of.

use crate::bail;
use crate::util::{Ctx, Result};
use std::path::Path;

#[derive(Debug, Clone, PartialEq)]
pub struct Entry {
    pub path: String,
    pub base: Option<String>,
    pub fin: Option<String>,
}

#[derive(Debug, Default)]
pub struct Lock {
    pub eboot: Option<String>,
    pub files: Vec<Entry>,
}

fn opt(s: &str) -> Option<String> {
    if s == "-" {
        None
    } else {
        Some(s.to_string())
    }
}

impl Lock {
    pub fn load(path: &Path) -> Result<Option<Lock>> {
        if !path.exists() {
            return Ok(None);
        }
        let txt = std::fs::read_to_string(path).ctx(|| format!("reading {}", path.display()))?;
        let mut lock = Lock::default();
        for (n, line) in txt.lines().enumerate() {
            let line = line.trim_end();
            if line.is_empty() || line.starts_with('#') {
                continue;
            }
            if let Some(rest) = line.strip_prefix("eboot ") {
                lock.eboot = Some(rest.trim().to_ascii_lowercase());
            } else if let Some(rest) = line.strip_prefix("file ") {
                let mut it = rest.splitn(3, ' ');
                let (Some(b), Some(f), Some(p)) = (it.next(), it.next(), it.next()) else {
                    bail!(
                        "{} line {}: expected `file <base> <final> <path>`",
                        path.display(),
                        n + 1
                    );
                };
                lock.files.push(Entry {
                    path: p.to_string(),
                    base: opt(b),
                    fin: opt(f),
                });
            } else {
                bail!("{} line {}: unknown entry", path.display(), n + 1);
            }
        }
        Ok(Some(lock))
    }

    /// The lock at `path`, read on top of `main` unless it is the main one itself.
    pub fn load_over(main: &Path, path: &Path) -> Result<Option<Lock>> {
        let own = Lock::load(path)?;
        if path == main {
            return Ok(own);
        }
        let (Some(own), Some(mut lock)) = (own, Lock::load(main)?) else {
            return Ok(None);
        };
        lock.eboot = own.eboot;
        for f in own.files {
            match lock.files.iter_mut().find(|e| e.path == f.path) {
                Some(e) => *e = f,
                None => lock.files.push(f),
            }
        }
        Ok(Some(lock))
    }

    /// Only what `load_over` needs to get this lock back from `main`.
    pub fn difference(mut self, main: &Lock) -> Lock {
        // A file only the main version has: neither produced nor kept here.
        let gone = main
            .files
            .iter()
            .filter(|m| !self.files.iter().any(|f| f.path == m.path))
            .map(|m| Entry {
                path: m.path.clone(),
                base: None,
                fin: None,
            })
            .collect::<Vec<_>>();
        self.files.retain(|f| !main.files.contains(f));
        self.files.extend(gone);
        self
    }

    pub fn save(&self, path: &Path) -> Result<()> {
        let mut s = String::new();
        s.push_str("# Written by `infamous-installer make-patches`. Do not edit by hand.\n");
        s.push_str("# file <hash the pipeline produces> <hash after the port's patches> <path>\n");
        if let Some(e) = &self.eboot {
            s.push_str(&format!("eboot {e}\n"));
        }
        for f in &self.files {
            s.push_str(&format!(
                "file {} {} {}\n",
                f.base.as_deref().unwrap_or("-"),
                f.fin.as_deref().unwrap_or("-"),
                f.path
            ));
        }
        crate::util::write_file(path, s.as_bytes())
    }
}

/// Resume bookkeeping in `<workspace>/.installer/state`.
#[derive(Debug, Default)]
pub struct State {
    pub eboot: Option<String>,
    pub done: Vec<String>,
    pub applied: bool,
}

impl State {
    pub fn load(path: &Path) -> State {
        let mut st = State::default();
        let Ok(txt) = std::fs::read_to_string(path) else {
            return st;
        };
        for line in txt.lines() {
            if let Some(r) = line.strip_prefix("eboot ") {
                st.eboot = Some(r.trim().to_string());
            } else if let Some(r) = line.strip_prefix("done ") {
                st.done.push(r.trim().to_string());
            } else if line.trim() == "applied" {
                st.applied = true;
            }
        }
        st
    }
    pub fn save(&self, path: &Path) -> Result<()> {
        let mut s = String::new();
        if let Some(e) = &self.eboot {
            s.push_str(&format!("eboot {e}\n"));
        }
        for d in &self.done {
            s.push_str(&format!("done {d}\n"));
        }
        if self.applied {
            s.push_str("applied\n");
        }
        crate::util::ensure_parent(path)?;
        let tmp = path.with_extension("installer-tmp");
        let mut f = std::fs::File::create(&tmp)?;
        std::io::Write::write_all(&mut f, s.as_bytes())?;
        // On the disk before it replaces the old one: a power cut then leaves one of the two.
        f.sync_all()?;
        drop(f);
        std::fs::rename(&tmp, path)?;
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_versions_lock_holds_only_the_differences() {
        let e = |p: &str, b: &str, f: &str| Entry {
            path: p.into(),
            base: opt(b),
            fin: opt(f),
        };
        let dir = std::env::temp_dir().join(format!("inf-lock-over-{}", std::process::id()));
        let (mp, vp) = (dir.join("generated.lock"), dir.join("generated-X.lock"));
        let main = Lock {
            eboot: Some("aa".into()),
            files: vec![
                e("same", "1", "1"),
                e("other", "2", "3"),
                e("gone", "4", "4"),
            ],
        };
        let full = vec![
            e("same", "1", "1"),
            e("other", "5", "6"),
            e("new", "7", "7"),
        ];
        main.save(&mp).unwrap();
        let own = Lock {
            eboot: Some("bb".into()),
            files: full.clone(),
        }
        .difference(&main);
        assert_eq!(own.files.len(), 3); // other, new, gone
        own.save(&vp).unwrap();
        let back = Lock::load_over(&mp, &vp).unwrap().unwrap();
        assert_eq!(back.eboot.as_deref(), Some("bb"));
        for f in &full {
            assert!(back.files.contains(f));
        }
        assert!(back.files.contains(&e("gone", "-", "-")));
        assert_eq!(back.files.len(), 4);
        assert_eq!(
            Lock::load_over(&mp, &mp).unwrap().unwrap().files,
            main.files
        );
        std::fs::remove_dir_all(&dir).unwrap();
    }

    #[test]
    fn lock_roundtrip() {
        let dir = std::env::temp_dir().join(format!("lock-test-{}", std::process::id()));
        let p = dir.join("generated.lock");
        let l = Lock {
            eboot: Some("ab".into()),
            files: vec![
                Entry {
                    path: "a/b c.cpp".into(),
                    base: Some("1".into()),
                    fin: Some("2".into()),
                },
                Entry {
                    path: "x".into(),
                    base: None,
                    fin: Some("3".into()),
                },
                Entry {
                    path: "y".into(),
                    base: Some("4".into()),
                    fin: None,
                },
            ],
        };
        l.save(&p).unwrap();
        let r = Lock::load(&p).unwrap().unwrap();
        assert_eq!(r.eboot, l.eboot);
        assert_eq!(r.files, l.files);
        let _ = std::fs::remove_dir_all(dir);
    }
}
