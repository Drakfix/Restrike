//! Shared by the command-line installer and the launcher (which also installs the game).

pub mod addons;
#[cfg(feature = "gui")]
pub mod city;
pub mod diff;
pub mod dlc;
pub mod game;
pub mod hash;
pub mod iso;
pub mod launch;
pub mod lock;
pub mod managed;
pub mod manifest;
pub mod mods;
pub mod payload;
pub mod pipeline;
pub mod saves;
pub mod setup;
pub mod toml;
pub mod toolchain;
#[cfg(feature = "gui")]
pub mod ui;
pub mod update;
pub mod util;
