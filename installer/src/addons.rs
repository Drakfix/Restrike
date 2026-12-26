//! NVIDIA DLSS and AMD FSR 3 / 4: `[[addon]]` in infamous.toml. The port may not carry these files, so
//! they come straight from the maker's own GitHub repository, at a fixed version and only the ones the
//! game needs. The build turns the feature on when its files are there (ps3recomp/CMakeLists.txt).

use crate::manifest::{Addon, Manifest};
use crate::util::{self, Ctx, Result};
use crate::{bail, hash, pipeline, update};
use std::fs;
use std::path::{Path, PathBuf};

fn marker(root: &Path, a: &Addon) -> PathBuf {
    root.join(".installer").join("addons").join(&a.id)
}

fn is_link(p: &Path) -> bool {
    fs::symlink_metadata(p).is_ok_and(|m| m.file_type().is_symlink())
}

/// Everything the build and the game need is there, whoever put it there.
pub fn present(root: &Path, a: &Addon) -> bool {
    let dir = root.join(&a.dir);
    a.files
        .iter()
        .filter(|f| f.path != a.license)
        .all(|f| util::join_slash(&dir, &f.path).is_file())
}

/// The files were downloaded by this program, so it may also replace and remove them.
pub fn ours(root: &Path, a: &Addon) -> bool {
    marker(root, a).is_file()
}

pub fn find<'a>(m: &'a Manifest, id: &str) -> Result<&'a Addon> {
    m.addons.iter().find(|a| a.id == id).ctx(|| {
        let ids: Vec<&str> = m.addons.iter().map(|a| a.id.as_str()).collect();
        format!("unknown add-on '{id}' (there are: {})", ids.join(", "))
    })
}

/// Download what is missing and put it in place. Every file is checked first, and nothing in the
/// folder changes before all of them are here.
pub fn add(root: &Path, a: &Addon) -> Result<()> {
    let dir = root.join(&a.dir);
    if present(root, a) && !ours(root, a) {
        util::info(&format!(
            "{} was already put in place by hand; using that.",
            a.name
        ));
        return Ok(());
    }
    let good = |p: &Path, want: &str| hash::sha256_file(p).is_ok_and(|h| h == want);
    let tmp = root.join(".installer").join(format!("addon-{}", a.id));
    let todo: Vec<_> = a
        .files
        .iter()
        .filter(|f| !good(&util::join_slash(&dir, &f.path), &f.sha256))
        .collect();
    let total: u64 = todo.iter().map(|f| f.size).sum();
    let (mut before, mut said) = (0u64, 0u64);
    for f in &todo {
        let p = util::join_slash(&tmp, &f.path);
        // a file from an attempt that was stopped later on
        if !good(&p, &f.sha256) {
            update::get_pinned(&a.repo, &a.commit, &f.path, &p, &mut |n| {
                let step = (before + n) * 20 / total.max(1);
                if step > said {
                    said = step;
                    println!(
                        "[{} of {} downloaded]",
                        util::human_bytes(before + n),
                        util::human_bytes(total)
                    );
                }
            })?;
            if !good(&p, &f.sha256) {
                let _ = fs::remove_file(&p);
                bail!(
                    "{} arrived damaged (its checksum is not the expected one); try again",
                    f.path
                );
            }
        }
        before += f.size;
    }
    if is_link(&dir) {
        // incomplete and somewhere else: that folder is not ours to change
        pipeline::remove_link(&dir)?;
    }
    for f in &todo {
        let to = util::join_slash(&dir, &f.path);
        util::ensure_parent(&to)?;
        let _ = fs::remove_file(&to);
        fs::rename(util::join_slash(&tmp, &f.path), &to)
            .ctx(|| format!("writing {} (is the game running?)", to.display()))?;
    }
    util::write_file(&marker(root, a), a.commit.as_bytes())?;
    let _ = fs::remove_dir_all(&tmp);
    util::info(&format!(
        "{} {} is in place ({} downloaded).",
        a.name,
        a.tag,
        util::human_bytes(total)
    ));
    Ok(())
}

/// Take the downloaded files away again. A folder the player filled stays as it is.
pub fn remove(root: &Path, a: &Addon) -> Result<()> {
    if !ours(root, a) {
        if present(root, a) {
            bail!(
                "{} was put in place by hand. Delete the folder {} yourself, then run Repair.",
                a.name,
                root.join(&a.dir).display()
            );
        }
        return Ok(());
    }
    let dir = root.join(&a.dir);
    for f in &a.files {
        let p = util::join_slash(&dir, &f.path);
        if p.is_file() {
            fs::remove_file(&p)
                .ctx(|| format!("removing {} (is the game running?)", p.display()))?;
        }
        // folders that are empty now
        let mut d = p.parent();
        while let Some(x) = d.filter(|x| x.starts_with(&dir)) {
            if fs::remove_dir(x).is_err() {
                break;
            }
            d = x.parent();
        }
    }
    let _ = fs::remove_file(marker(root, a));
    util::info(&format!("{} is removed.", a.name));
    Ok(())
}

/// A new version of the port may want a newer version of what the player added.
pub fn refresh(root: &Path, m: &Manifest) {
    for a in &m.addons {
        let old = fs::read_to_string(marker(root, a)).unwrap_or_default();
        if old.is_empty() || old.trim() == a.commit {
            continue;
        }
        util::heading(&format!("Downloading {}", a.name));
        if let Err(e) = add(root, a) {
            util::warn(&format!("keeping the earlier {}: {e}", a.name));
        }
    }
}

/// Names of this PC's graphics cards; empty if Windows doesn't tell.
pub fn graphics_cards() -> Vec<String> {
    let mut out: Vec<String> = Vec::new();
    #[cfg(windows)]
    {
        use windows_sys::Win32::Graphics::Gdi::{EnumDisplayDevicesW, DISPLAY_DEVICEW};
        for i in 0..64 {
            // SAFETY: a plain struct of integers and arrays, with its size filled in as documented.
            let mut d: DISPLAY_DEVICEW = unsafe { std::mem::zeroed() };
            d.cb = std::mem::size_of::<DISPLAY_DEVICEW>() as u32;
            if unsafe { EnumDisplayDevicesW(std::ptr::null(), i, &mut d, 0) } == 0 {
                break;
            }
            let n = d.DeviceString.iter().position(|c| *c == 0).unwrap_or(0);
            let s = String::from_utf16_lossy(&d.DeviceString[..n]);
            if !s.is_empty() && !out.contains(&s) {
                out.push(s);
            }
        }
    }
    out
}

/// Worth offering on a PC with these graphics cards?
pub fn suits(a: &Addon, cards: &[String]) -> bool {
    a.card.is_empty() || cards.is_empty() || cards.iter().any(|c| c.contains(&a.card))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::manifest::AddonFile;

    fn sample() -> Addon {
        let file = |path: &str, data: &[u8]| AddonFile {
            path: path.into(),
            sha256: hash::sha256_hex(data),
            size: data.len() as u64,
        };
        Addon {
            id: "x".into(),
            name: "X".into(),
            about: String::new(),
            maker: "M".into(),
            repo: "a/b".into(),
            tag: "v1".into(),
            commit: "c".repeat(40),
            dir: "x-sdk".into(),
            license: "LICENSE.txt".into(),
            card: "RTX".into(),
            files: vec![
                file("LICENSE.txt", b"terms"),
                file("lib/deep/a.dll", b"program"),
            ],
        }
    }

    #[test]
    fn stopped_downloads_continue_and_only_our_files_go() {
        let root = std::env::temp_dir().join(format!("restrike-addon-{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        let a = sample();
        let dir = root.join("x-sdk");
        // both files are already downloaded, so nothing has to come from the network
        let tmp = root.join(".installer").join("addon-x");
        util::write_file(&tmp.join("LICENSE.txt"), b"terms").unwrap();
        util::write_file(&tmp.join("lib/deep/a.dll"), b"program").unwrap();
        assert!(!present(&root, &a));
        add(&root, &a).unwrap();
        assert!(present(&root, &a) && ours(&root, &a) && !tmp.exists());

        util::write_file(&dir.join("notes.txt"), b"mine").unwrap();
        remove(&root, &a).unwrap();
        assert!(!present(&root, &a) && !ours(&root, &a) && !dir.join("lib").exists());
        assert!(dir.join("notes.txt").is_file());

        // put there by hand: used, and never removed
        util::write_file(&dir.join("lib/deep/a.dll"), b"another version").unwrap();
        add(&root, &a).unwrap();
        assert!(!ours(&root, &a) && remove(&root, &a).is_err());
        assert_eq!(
            fs::read(dir.join("lib/deep/a.dll")).unwrap(),
            b"another version"
        );
        fs::remove_dir_all(&root).unwrap();
    }

    #[test]
    fn offered_only_where_it_can_work() {
        let a = sample();
        let c = |s: &str| vec![s.to_string()];
        assert!(suits(&a, &c("NVIDIA GeForce RTX 4060")));
        assert!(!suits(&a, &c("NVIDIA GeForce GTX 1060 6GB")));
        assert!(!suits(&a, &c("AMD Radeon RX 6600")));
        assert!(suits(&a, &[]));
    }

    #[test]
    fn the_real_manifest_lists_both() {
        let m =
            Manifest::load(&Path::new(env!("CARGO_MANIFEST_DIR")).join("infamous.toml")).unwrap();
        for id in ["dlss", "fsr"] {
            let a = find(&m, id).unwrap();
            assert!(a.commit.len() == 40 && a.files.iter().any(|f| f.path == a.license));
        }
        assert!(find(&m, "other").is_err());
    }
}
