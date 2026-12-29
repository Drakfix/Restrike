//! The player's own DLC file. The game asks for it by name in its folder on the console's hard disk, so adding it
//! is one copy. Nothing here makes such a file, and only a real one (an EDAT) is taken.

use std::fs;
use std::io::Read;
use std::path::{Path, PathBuf};

/// The Gigawatt Blades.
pub const BLADES: &str = "super_melee_sentinel.edat";
/// A removed file is renamed, not deleted: it can be the player's only copy.
const REMOVED: &str = "super_melee_sentinel.edat.removed";
/// Such a file only says that the content is owned, so it is tiny.
const MAX_SIZE: u64 = 1 << 20;

/// The game's own folders under `<hard disk>/game`: it makes one on its first start.
fn folders(games: &Path) -> Vec<PathBuf> {
    let Ok(dir) = fs::read_dir(games) else {
        return Vec::new();
    };
    dir.flatten()
        .map(|e| e.path().join("USRDIR"))
        .filter(|p| p.is_dir())
        .collect()
}

pub fn installed(games: &Path) -> bool {
    folders(games).iter().any(|d| d.join(BLADES).is_file())
}

/// A file meant for this module rather than the mods folder.
pub fn is_dlc(file: &Path) -> bool {
    file.extension()
        .is_some_and(|e| e.eq_ignore_ascii_case("edat"))
}

/// Is this the Blades file? Downloads can be renamed "super_melee_sentinel (1).edat".
fn check(file: &Path) -> Result<(), String> {
    let name = file
        .file_name()
        .unwrap_or_default()
        .to_string_lossy()
        .to_lowercase();
    if !(name.starts_with("super_melee_sentinel") && is_dlc(file)) {
        return Err(format!(
            "That is not the Gigawatt Blades file. It is called {BLADES}."
        ));
    }
    let read = || -> std::io::Result<bool> {
        let mut magic = [0u8; 4];
        fs::File::open(file)?.read_exact(&mut magic)?;
        Ok(&magic == b"NPD\0" && fs::metadata(file)?.len() <= MAX_SIZE)
    };
    match read() {
        Ok(true) => Ok(()),
        _ => Err("That file is damaged or is not a DLC file.".into()),
    }
}

pub fn add(games: &Path, file: &Path) -> Result<(), String> {
    check(file)?;
    let folders = folders(games);
    if folders.is_empty() {
        return Err("Start the game once first, then add the file.".into());
    }
    let data = fs::read(file).map_err(|e| format!("Could not read the file: {e}"))?;
    for d in folders {
        fs::write(d.join(BLADES), &data).map_err(|e| format!("Could not add the file: {e}"))?;
    }
    Ok(())
}

pub fn remove(games: &Path) -> Result<(), String> {
    for d in folders(games) {
        let file = d.join(BLADES);
        if file.is_file() {
            fs::rename(&file, d.join(REMOVED))
                .map_err(|e| format!("Could not remove the file: {e}"))?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("restrike-dlc-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn adds_and_removes_the_players_file() {
        let t = temp("add");
        let games = t.join("game");
        let file = t.join("super_melee_sentinel (1).edat");
        fs::write(&file, b"NPD\0 test").unwrap();
        assert!(add(&games, &file).unwrap_err().contains("Start the game"));

        let usrdir = games.join("BLES00000").join("USRDIR");
        fs::create_dir_all(&usrdir).unwrap();
        assert!(!installed(&games));
        add(&games, &file).unwrap();
        assert!(installed(&games));
        assert_eq!(fs::read(usrdir.join(BLADES)).unwrap(), b"NPD\0 test");

        remove(&games).unwrap();
        assert!(!installed(&games));
        assert!(usrdir.join(REMOVED).is_file());
        assert!(file.is_file());
        add(&games, &file).unwrap();
        remove(&games).unwrap(); // over the one removed before
        let _ = fs::remove_dir_all(&t);
    }

    #[test]
    fn takes_only_a_real_blades_file() {
        let t = temp("check");
        let games = t.join("game");
        fs::create_dir_all(games.join("NPUA80480").join("USRDIR")).unwrap();
        for (name, data) in [
            ("other.edat", &b"NPD\0 test"[..]),
            (BLADES, &b""[..]),
            (BLADES, &b"not one"[..]),
        ] {
            let file = t.join(name);
            fs::write(&file, data).unwrap();
            assert!(add(&games, &file).is_err(), "{name}");
        }
        assert!(!installed(&games));
        let _ = fs::remove_dir_all(&t);
    }
}
