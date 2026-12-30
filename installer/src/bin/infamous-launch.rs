//! `Restrike.exe`: the launcher. Play, settings (the same ones as the in-game Settings menu), picture mods,
//! the DLC file, saves, updates from the project's releases and repair. It starts the game the way `installer/launch.txt`
//! says, without a console window.
//!
//! `Restrike.exe --play` skips the window and starts the game straight away.
//!
//! Dev builds (infamous-recomp/play_pgo.cmd): `infamous-launch.exe --settings-only --cwd <dir> --exe <game exe>`
//! shows only the settings, saves `<dir>/settings.ini` and exits 0 on Play (the script then starts the
//! game itself), or exits 1 when the window is closed. Defaults come from the calling script's environment.
#![cfg_attr(windows, windows_subsystem = "windows")]

use eframe::egui::{self, pos2, vec2, Color32, Id, Key, Rect, RichText, Ui, ViewportCommand};
use infamous_installer::launch::{self, Launch, State};
use infamous_installer::manifest::{Addon, Manifest};
use infamous_installer::setup::{self, Installer};
use infamous_installer::ui::{self, Karma, Sign, BAD, MARGIN, MUTED, TEXT};
use infamous_installer::{addons, dlc, managed, mods, saves, update, util};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::Duration;

const TUNED: &str = "https://github.com/dombom645/inFAMOUSreborn-tuned";
const UPSTREAM: &str = "https://github.com/whompay/inFAMOUSreborn";
const PS3RECOMP: &str = "https://github.com/sp00nznet/ps3recomp";

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Page {
    Home,
    Settings,
    Mods,
    Saves,
    Updates,
    About,
}

const PAGES: [(Page, &str); 6] = [
    (Page::Home, "Home"),
    (Page::Settings, "Settings"),
    (Page::Mods, "Mods & DLC"),
    (Page::Saves, "Saves"),
    (Page::Updates, "Updates and repair"),
    (Page::About, "About"),
];

/// `installer/launcher.ini`: what the launcher itself remembers.
struct Prefs {
    path: PathBuf,
    karma: Karma,
    check_updates: bool,
}

impl Prefs {
    fn load(root: &Path) -> Prefs {
        let mut p = Prefs {
            path: root.join("installer").join("launcher.ini"),
            karma: Karma::default(),
            check_updates: true,
        };
        for l in std::fs::read_to_string(&p.path).unwrap_or_default().lines() {
            match l.split_once('=') {
                Some(("karma", v)) => p.karma = Karma::from_key(v),
                Some(("check_updates", v)) => p.check_updates = v.trim() != "0",
                _ => {}
            }
        }
        p
    }
    fn save(&self) {
        let _ = std::fs::write(
            &self.path,
            format!(
                "karma={}\ncheck_updates={}\n",
                self.karma.key(),
                self.check_updates as u8
            ),
        );
    }
}

#[derive(Clone, Default)]
enum Upd {
    #[default]
    Idle,
    Checking,
    /// The project has not published a release yet.
    None,
    Current,
    Newer {
        release: update::Release,
        /// What it means for this PC, once the file lists were compared.
        work: Option<(usize, u64, update::Effort)>,
    },
    Failed(String),
}

#[derive(Clone, PartialEq, Eq)]
enum Job {
    Update,
    Repair,
    /// Download an add-on (its id) and build it in, or take it out again.
    Add(String),
    Remove(String),
}

/// Result of a small action, for `App::note`.
type Note = (bool, String);

/// What the Saves page shows, read once.
struct SavesPage {
    saves: Vec<saves::Save>,
    backups: Vec<saves::Backup>,
    /// Asking: put the saves of this folder in place? With its description.
    confirm: Option<(PathBuf, String)>,
}

/// Mods being unpacked on their own thread.
#[derive(Default)]
enum ModsJob {
    #[default]
    Idle,
    Busy,
    Done(Note),
}

struct App {
    root: PathBuf,
    state: State,
    manifest: Option<Manifest>,
    /// The version that starts when Play is pressed.
    version: String,
    prefs: Prefs,
    page: Page,
    tab: usize,
    art: ui::Art,
    strike: ui::Strike,
    pad: ui::Pad,
    upd: Arc<Mutex<Upd>>,
    dev: bool,
    /// Installed by RecompLauncher, which also updates it.
    managed: bool,
    pending: bool,
    previous: Option<update::Previous>,
    job: Option<(Job, Installer)>,
    /// The finished job's result was taken over (launch.txt, version, features).
    settled: bool,
    show_log: bool,
    ask_close: bool,
    /// Result of the last small action (saved, copied, failed), shown where it happened.
    note: Option<Note>,
    mods: Option<mods::Found>,
    mods_job: Arc<Mutex<ModsJob>>,
    saves: Option<SavesPage>,
    features: Arc<Mutex<Option<launch::Features>>>,
    /// Settings asks: add this (its id)?
    adding: Option<String>,
    cards: Vec<String>,
    /// `--settings-only`: Play was pressed.
    accepted: Arc<Mutex<bool>>,
    focus_big: bool,
    #[cfg(feature = "shots")]
    frames: u32,
}

impl App {
    fn new(cc: &eframe::CreationContext<'_>, state: State, accepted: Arc<Mutex<bool>>) -> App {
        let ctx = &cc.egui_ctx;
        ui::install(ctx);
        let root = state.launch.root.clone();
        let manifest = Manifest::load(&root.join("installer").join("infamous.toml")).ok();
        let settings_only = state.launch.settings_only;
        let mut art = ui::Art::default();
        if let Some(p) = state.launch.disc_art() {
            art.load(ctx, move || std::fs::read(p).ok());
        }
        let mut strike = ui::Strike::default();
        strike.fire();

        let mut app = App {
            prefs: Prefs::load(&root),
            dev: update::is_dev_checkout(&root),
            managed: managed::is(&root),
            pending: update::pending_path(&root).is_file(),
            previous: update::previous(&root),
            version: String::new(),
            page: if settings_only {
                Page::Settings
            } else {
                Page::Home
            },
            tab: 0,
            art,
            strike,
            pad: ui::Pad::start(ctx),
            upd: Default::default(),
            job: None,
            settled: true,
            show_log: false,
            ask_close: false,
            note: None,
            mods: None,
            mods_job: Default::default(),
            saves: None,
            features: Default::default(),
            adding: None,
            cards: addons::graphics_cards(),
            accepted,
            focus_big: true,
            root,
            state,
            manifest,
            #[cfg(feature = "shots")]
            frames: 0,
        };
        if app.state.features.is_none() {
            app.scan_features(ctx);
        }
        app.refresh_version();
        if app.prefs.check_updates && !settings_only && !app.managed {
            app.check_updates(ctx);
        }
        #[cfg(feature = "shots")]
        app.pose();
        app
    }

    /// Pictures of a given page: RESTRIKE_PAGE, RESTRIKE_TAB, RESTRIKE_KARMA, RESTRIKE_UPD.
    #[cfg(feature = "shots")]
    fn pose(&mut self) {
        let v = |k: &str| std::env::var(k).unwrap_or_default();
        if let Some((p, _)) = PAGES
            .iter()
            .find(|(p, _)| format!("{p:?}").eq_ignore_ascii_case(&v("RESTRIKE_PAGE")))
        {
            self.page = *p;
        }
        self.tab = v("RESTRIKE_TAB").parse().unwrap_or(0);
        if !v("RESTRIKE_KARMA").is_empty() {
            self.prefs.karma = Karma::from_key(&v("RESTRIKE_KARMA"));
        }
        if v("RESTRIKE_UPD") == "newer" {
            self.dev = false;
            self.upd = Arc::new(Mutex::new(Upd::Newer {
                release: update::Release {
                    tag: "v9.9.9".into(),
                    version: "9.9.9".into(),
                    title: "Sample release (design preview)".into(),
                    notes: "## Sample notes\n- A first point that explains one change\n- A second point, long enough to need more than a single line in this window, so wrapping can be judged\n- **Bold** and `code` lose their marks\n\nA closing sentence.".into(),
                    date: "2026-12-24".into(),
                    assets: vec![],
                },
                work: Some((14, 3_400_000, update::Effort::Minutes)),
            }));
        }
    }

    /// Does this build have DLSS / FSR? Reads the whole program file, so on its own thread.
    fn scan_features(&self, ctx: &egui::Context) {
        let (exe, cache) = (
            self.state.launch.exe.clone(),
            self.state.launch.cache_path(),
        );
        if !exe.is_file() {
            return;
        }
        let (slot, ctx) = (self.features.clone(), ctx.clone());
        std::thread::spawn(move || {
            *slot.lock().unwrap() = Some(launch::scan_features(&exe, &cache));
            ctx.request_repaint();
        });
    }

    /// Another launch.txt: another version, so perhaps other defaults.
    fn take(&mut self, l: Launch) {
        let features = self.state.features;
        self.state = State::new(l);
        if let (None, Some(f)) = (self.state.features, features) {
            self.state.set_features(f);
        }
    }

    fn product(&self) -> &str {
        self.manifest
            .as_ref()
            .map(|m| m.product.as_str())
            .unwrap_or("Restrike")
    }

    fn refresh_version(&mut self) {
        self.previous = update::previous(&self.root);
        self.pending = update::pending_path(&self.root).is_file();
        self.version = match &self.previous {
            Some(p) if p.active => p.version.clone(),
            _ => update::built_version(&self.root)
                .or_else(|| self.manifest.as_ref().map(|m| m.version.clone()))
                .unwrap_or_default(),
        };
    }

    fn busy(&self) -> bool {
        self.job
            .as_ref()
            .is_some_and(|(_, j)| j.progress.lock().unwrap().done.is_none())
    }

    fn update_waiting(&self) -> bool {
        self.pending || matches!(&*self.upd.lock().unwrap(), Upd::Newer { .. })
    }

    fn check_updates(&mut self, ctx: &egui::Context) {
        let Some(m) = self.manifest.clone().filter(|_| !self.dev && !self.managed) else {
            return;
        };
        *self.upd.lock().unwrap() = Upd::Checking;
        let (slot, ctx, root) = (self.upd.clone(), ctx.clone(), self.root.clone());
        std::thread::spawn(move || {
            let set = |u: Upd| {
                *slot.lock().unwrap() = u;
                ctx.request_repaint();
            };
            let found = update::Remote::new(&m, None, None)
                .and_then(|r| Ok((update::latest_release(&r)?, r)));
            match found {
                Err(_) => set(Upd::Failed(
                    "GitHub could not be reached. Check the internet connection and try again."
                        .into(),
                )),
                Ok((None, _)) => set(Upd::None),
                Ok((Some(rel), _)) if !update::is_newer(&rel.version, &m.version) => {
                    set(Upd::Current)
                }
                Ok((Some(rel), mut remote)) => {
                    remote.branch = rel.tag.clone();
                    set(Upd::Newer {
                        release: rel.clone(),
                        work: None,
                    });
                    if let Ok(p) = update::plan(&root, &m, &remote) {
                        set(Upd::Newer {
                            release: rel,
                            work: Some((p.fetch.len(), p.download_bytes(), update::effort(&p))),
                        });
                    }
                }
            }
        });
    }

    fn start_job(&mut self, job: Job, ctx: &egui::Context) {
        self.go(Page::Updates);
        if saves::running(&self.state.launch.exe) {
            self.job = None;
            self.note = Some((false, "The game is running. Close it first.".into()));
            return;
        }
        let args: &[&str] = match &job {
            Job::Update => &["update"],
            Job::Repair => &["install", "-y"],
            Job::Add(id) => &["install", "-y", "--add", id],
            Job::Remove(id) => &["install", "-y", "--remove", id],
        };
        let args = args.iter().map(|a| a.to_string()).collect();
        let c = ctx.clone();
        self.job = Some((
            job,
            Installer::start_cli(
                self.root.clone(),
                args,
                Arc::new(move || c.request_repaint()),
            ),
        ));
        self.settled = false;
        self.show_log = false;
        self.note = None;
    }

    fn play(&mut self, ctx: &egui::Context) {
        if self.busy() {
            return;
        }
        // a picture never starts the game
        #[cfg(feature = "shots")]
        if std::env::var("RESTRIKE_SHOT").is_ok() {
            return;
        }
        match self.state.play() {
            Ok(()) => {
                *self.accepted.lock().unwrap() = true;
                ctx.send_viewport_cmd(ViewportCommand::Close);
            }
            Err(e) => {
                self.note = Some((false, e.replace("\n\n", " ")));
                self.page = Page::Home;
            }
        }
    }

    /// After an update: the new launcher takes over.
    fn restart(&mut self, ctx: &egui::Context) {
        let exe = self.root.join(format!("{}.exe", self.product()));
        match std::process::Command::new(&exe)
            .current_dir(&self.root)
            .spawn()
        {
            Ok(_) => ctx.send_viewport_cmd(ViewportCommand::Close),
            Err(e) => self.note = Some((false, format!("Could not start {}: {e}", exe.display()))),
        }
    }

    fn go(&mut self, p: Page) {
        if self.page != p {
            self.page = p;
            self.note = None;
            self.adding = None;
            // what is on the disk may have changed meanwhile
            self.mods = None;
            self.saves = None;
        }
    }

    fn show_note(&self, ui: &mut Ui) {
        if let Some((ok, t)) = &self.note {
            ui.horizontal_top(|ui| {
                ui::sign(ui, if *ok { Sign::Good } else { Sign::Bad });
                ui.add(
                    egui::Label::new(RichText::new(t).color(if *ok { TEXT } else { BAD }))
                        .wrap()
                        .selectable(true),
                );
            });
        }
    }

    // ---- left column ---------------------------------------------------------------------

    fn column(&mut self, ui: &mut Ui, r: Rect) {
        let a = ui::accent(ui.ctx());
        let x = r.left() + MARGIN;
        ui::wordmark(ui.painter(), pos2(x, r.top() + 52.0), 36.0, TEXT, a);
        ui.painter().text(
            pos2(x, r.top() + 104.0),
            egui::Align2::LEFT_TOP,
            "An unofficial PC port of inFAMOUS",
            ui::body(13.0),
            MUTED,
        );
        let mut y = r.top() + 156.0;
        let settings_only = self.state.launch.settings_only;
        for (p, name) in PAGES {
            if settings_only && p != Page::Settings {
                continue;
            }
            let nr = Rect::from_min_size(pos2(x, y), vec2(210.0, 34.0));
            let dot = p == Page::Updates && self.update_waiting() && !self.busy();
            if ui::nav(ui, nr, name, self.page == p, dot).clicked() {
                self.go(p);
            }
            y += 40.0;
        }

        let br = Rect::from_min_size(pos2(x, r.bottom() - 116.0), vec2(212.0, 54.0));
        let busy = self.busy();
        let text = match &self.job {
            Some((Job::Update, _)) if busy => "Updating",
            Some((Job::Repair, _)) if busy => "Repairing",
            Some(_) if busy => "Rebuilding",
            _ => "Play",
        };
        let b = ui::big_button(ui, br, text, !busy);
        if self.focus_big && !busy {
            b.request_focus();
            self.focus_big = false;
        }
        if b.clicked() {
            self.play(ui.ctx());
        }
        let line = if busy {
            "Play is available again when this is done.".to_string()
        } else {
            self.state.summary()
        };
        ui.painter().text(
            pos2(x, br.bottom() + 12.0),
            egui::Align2::LEFT_TOP,
            line,
            ui::body(12.5),
            MUTED,
        );
    }

    // ---- pages ---------------------------------------------------------------------------

    fn home(&mut self, ui: &mut Ui, r: Rect) {
        // version, bottom right
        let (text, link) = if self.dev {
            (
                format!("Version {}, development folder", self.version),
                false,
            )
        } else if self.pending && !self.busy() {
            ("The last update is not finished".to_string(), true)
        } else {
            match &*self.upd.lock().unwrap() {
                Upd::Newer { release, .. } => {
                    (format!("Version {} is available", release.version), true)
                }
                Upd::Current => (format!("Version {}, up to date", self.version), false),
                _ => (format!("Version {}", self.version), false),
            }
        };
        let br = r.right_bottom() - vec2(24.0, 24.0);
        if link {
            let w = 260.0;
            let at = Rect::from_min_max(br - vec2(w, 34.0), br);
            let mut u = ui.new_child(
                egui::UiBuilder::new()
                    .max_rect(at)
                    .layout(egui::Layout::right_to_left(egui::Align::Center)),
            );
            if ui::action(&mut u, &text).clicked() {
                self.go(Page::Updates);
            }
        } else {
            chip(ui, br, &text);
        }
        if self.note.is_some() {
            let at = Rect::from_min_size(pos2(r.left() + 340.0, r.top() + 60.0), vec2(440.0, 90.0));
            ui.painter().rect_filled(at, 0.0, ui::PANEL);
            let mut u = ui.new_child(egui::UiBuilder::new().max_rect(at.shrink(16.0)));
            self.show_note(&mut u);
        }
    }

    /// Three dots: which side the launcher is on.
    fn karma(&mut self, ui: &mut Ui, r: Rect) {
        let mut x = r.right() - 24.0 - 26.0 * 3.0;
        let y = r.top() + 60.0;
        for k in Karma::ALL {
            let b = Rect::from_center_size(pos2(x + 13.0, y), vec2(26.0, 28.0));
            let resp = ui
                .interact(b, Id::new(("karma", k.key())), egui::Sense::click())
                .on_hover_cursor(egui::CursorIcon::PointingHand)
                .on_hover_text(format!("{} colours", k.name()));
            resp.widget_info(|| {
                egui::WidgetInfo::selected(
                    egui::WidgetType::RadioButton,
                    true,
                    self.prefs.karma == k,
                    format!("{} colours", k.name()),
                )
            });
            let on = self.prefs.karma == k;
            let p = ui.painter();
            p.circle_filled(b.center(), if on { 7.0 } else { 5.0 }, k.accent());
            if on || resp.has_focus() || resp.hovered() {
                p.circle_stroke(b.center(), 10.5, egui::Stroke::new(1.5_f32, TEXT));
            }
            if resp.clicked() && !on {
                self.prefs.karma = k;
                self.prefs.save();
                self.strike.fire();
            }
            x += 26.0;
        }
    }

    /// The add-ons to offer on this PC, or (`in_game`) the ones that can be taken out again.
    fn addons(&self, in_game: bool) -> Vec<Addon> {
        let (Some(m), Some(f)) = (&self.manifest, self.state.features) else {
            return Vec::new();
        };
        // RecompLauncher's setup has these as ticks.
        if self.managed || self.state.launch.settings_only || !setup::is_installed(&self.root) {
            return Vec::new();
        }
        m.addons
            .iter()
            .filter(|a| {
                let built = match a.id.as_str() {
                    "dlss" => f.dlss,
                    _ => f.fsr,
                };
                let there = built && addons::present(&self.root, a);
                if in_game {
                    there && addons::ours(&self.root, a)
                } else {
                    !there && addons::suits(a, &self.cards)
                }
            })
            .cloned()
            .collect()
    }

    /// What adding it means, before anything is downloaded.
    fn add_page(&mut self, ui: &mut Ui, a: &Addon) {
        ui::heading(ui, &format!("Add {}", a.name), &a.about);
        ui.label(format!(
            "Restrike downloads {} straight from {}'s GitHub page and rebuilds the part of the game that uses it. That takes a few minutes. Saves and settings stay as they are.",
            util::human_bytes(a.bytes()),
            a.maker
        ));
        ui.label(format!(
            "These files belong to {0} and are not part of Restrike. By adding them you accept {0}'s license.",
            a.maker
        ));
        ui.add_space(6.0);
        ui.horizontal(|ui| {
            if ui::action(ui, "Accept and add").clicked() {
                self.start_job(Job::Add(a.id.clone()), ui.ctx());
            }
            if ui::button(ui, "Read the license").clicked() {
                setup::open_url(&a.license_url());
            }
            if ui::button(ui, "Cancel").clicked() {
                self.adding = None;
            }
        });
    }

    fn settings(&mut self, ui: &mut Ui) {
        if let Some(a) = self
            .adding
            .as_ref()
            .and_then(|id| self.manifest.as_ref()?.addons.iter().find(|a| a.id == *id))
            .cloned()
        {
            return self.add_page(ui, &a);
        }
        ui::heading(ui, "Settings", "");
        let groups = self.state.groups();
        let names: Vec<&str> = groups.iter().map(|(n, _)| *n).collect();
        self.tab = self.tab.min(groups.len() - 1);
        ui.input(|i| {
            if i.key_pressed(Key::PageDown) {
                self.tab = (self.tab + 1) % names.len();
            }
            if i.key_pressed(Key::PageUp) {
                self.tab = (self.tab + names.len() - 1) % names.len();
            }
        });
        if let Some(t) = ui::tabs(ui, &names, self.tab) {
            self.tab = t;
        }
        let mut changed = false;
        let busy = self.busy();
        let (missing, added) = (self.addons(false), self.addons(true));
        let mut remove = None;
        ui::scroll(ui, groups[self.tab].0, 48.0, |ui| {
            ui.spacing_mut().item_spacing.y = 0.0;
            let last_aa = groups[self.tab]
                .1
                .iter()
                .rev()
                .find(|r| matches!(r.key, "AA_MODE" | "DLSS_UP" | "FSR_UP"))
                .map(|r| r.key);
            for r in &groups[self.tab].1 {
                let i = self.state.get(r);
                let disabled = self.state.row_disabled(r.key);
                let hint = if disabled {
                    match r.key {
                        "DLSS_UP" => "Turn off AMD FSR to enable NVIDIA DLSS.",
                        "FSR_UP" => "Turn off NVIDIA DLSS to enable AMD FSR.",
                        _ => "Disabled while DLSS or FSR is on (they include their own anti-aliasing).",
                    }
                } else {
                    r.hint
                };
                ui.add_enabled_ui(!disabled, |ui| {
                    if let Some(n) = ui::option_row(ui, r.label, hint, r.names, i) {
                        self.state.set(r, n);
                        changed = true;
                    }
                });
                if last_aa == Some(r.key) {
                    for a in &missing {
                        if ui::action_row(ui, &a.name, &a.about, "Add", !busy) {
                            self.adding = Some(a.id.clone());
                        }
                    }
                }
            }
            if groups[self.tab].0 == "Display" {
                for a in &added {
                    let t = format!(
                        "Added from {}, version {}.",
                        a.maker,
                        a.tag.trim_start_matches('v')
                    );
                    if ui::action_row(ui, &a.name, &t, "Remove", !busy) {
                        remove = Some(a.id.clone());
                    }
                }
            }
        });
        ui::footer(ui, |ui| {
            if ui::button(ui, "Restore defaults").clicked() {
                self.state.restore_defaults(&groups[self.tab].1);
                changed = true;
            }
            match &self.note {
                Some((false, _)) => self.show_note(ui),
                _ => {
                    ui::small(
                        ui,
                        if self.state.launch.settings_only {
                            "Play saves the changes. Closing the window discards them."
                        } else {
                            "Saved at once. The same settings are in the game (F12)."
                        },
                        MUTED,
                    );
                }
            }
        });
        if let Some(id) = remove {
            self.start_job(Job::Remove(id), ui.ctx());
        }
        // --settings-only keeps "close = cancel"
        if changed && !self.state.launch.settings_only {
            self.note = self.state.save().err().map(|e| (false, e));
        }
    }

    fn updates(&mut self, ui: &mut Ui) {
        if self.job.is_some() {
            return self.job_page(ui);
        }
        ui::heading(
            ui,
            "Updates and repair",
            &format!("You are playing version {}.", self.version),
        );
        ui::scroll(
            ui,
            "updates",
            if self.dev || self.managed { 0.0 } else { 48.0 },
            |ui| self.updates_body(ui),
        );
        if !self.dev && !self.managed && self.job.is_none() {
            ui::footer(ui, |ui| {
                if ui::toggle(
                    ui,
                    &mut self.prefs.check_updates,
                    "Look for updates when the launcher starts",
                )
                .changed()
                {
                    self.prefs.save();
                }
            });
        }
    }

    fn updates_body(&mut self, ui: &mut Ui) {
        self.show_note(ui);
        let upd = self.upd.lock().unwrap().clone();
        let ctx = ui.ctx().clone();
        if self.dev || self.managed {
            ui.horizontal_top(|ui| {
                ui::sign(ui, Sign::Todo);
                ui.add(egui::Label::new(if self.managed { "RecompLauncher keeps this copy up to date. DLSS and FSR 3 are ticks in its setup." } else { "This is a development folder (a git working copy), so the launcher never updates it: that could overwrite your work. Use git here." }).wrap());
            });
        } else {
            let mut start = false;
            let mut check = false;
            match &upd {
                Upd::Newer { release, work } => {
                    ui.label(
                        RichText::new(if release.title == release.tag {
                            format!("Version {}", release.version)
                        } else {
                            release.title.clone()
                        })
                        .font(ui::strong(18.0)),
                    );
                    ui::small(
                        ui,
                        &format!("Version {}, published {}", release.version, release.date),
                        MUTED,
                    );
                    ui.add_space(4.0);
                    egui::ScrollArea::vertical()
                        .max_height(196.0)
                        .auto_shrink([false, true])
                        .show(ui, |ui| notes(ui, &release.notes));
                    ui.add_space(8.0);
                    match work {
                        Some((n, bytes, e)) => ui::small(
                            ui,
                            &format!(
                                "{n} changed files, {}. {}",
                                util::human_bytes(*bytes),
                                e.text()
                            ),
                            TEXT,
                        ),
                        None => ui::small(ui, "Comparing files...", MUTED),
                    };
                    ui.add_space(4.0);
                    ui.horizontal(|ui| {
                        start = ui::action(ui, "Update now").clicked();
                        ui::small(ui, "Your saves and settings stay as they are.", MUTED);
                    });
                }
                _ if self.pending => {
                    ui.horizontal(|ui| {
                        ui::sign(ui, Sign::Todo);
                        ui.label("The last update stopped before it was finished. You can still play the version you had.");
                    });
                    start = ui::action(ui, "Finish the update").clicked();
                }
                other => {
                    let (s, t) = match other {
                        Upd::Checking => (Sign::Busy, "Looking for a newer version...".to_string()),
                        Upd::Current => (Sign::Good, "This is the newest version.".into()),
                        Upd::None => (Sign::Good, "No release has been published yet.".into()),
                        Upd::Failed(e) => (Sign::Bad, e.clone()),
                        _ => (Sign::Todo, "Not checked yet.".into()),
                    };
                    ui.horizontal(|ui| {
                        ui::sign(ui, s);
                        ui.label(t);
                    });
                    ui.add_space(4.0);
                    let can = !matches!(other, Upd::Checking);
                    check = ui::button_on(ui, "Check now", can, false).clicked();
                }
            }
            if start {
                self.start_job(Job::Update, &ctx);
            } else if check {
                self.check_updates(&ctx);
            }
        }

        if let Some(p) = self.previous.clone() {
            ui::rule(ui);
            let (title, text, label) = if p.active {
                (
                    "You went back to the previous version",
                    "The newer version is still installed.",
                    "Use the newer version".to_string(),
                )
            } else {
                (
                    "Undo the last update",
                    "The version before it was kept. Switching takes a moment and keeps your saves.",
                    format!("Go back to {}", p.version),
                )
            };
            ui::section(ui, title);
            ui::small(ui, text, MUTED);
            if ui::button(ui, &label).clicked() {
                match update::use_previous(&self.root, !p.active)
                    .map_err(|e| e.0)
                    .and_then(|_| Launch::load(&self.root))
                {
                    Ok(l) => {
                        self.take(l);
                        self.refresh_version();
                        self.note = Some((true, format!("Play now starts {}.", self.version)));
                    }
                    Err(e) => self.note = Some((false, e)),
                }
            }
        }
        ui::rule(ui);
        ui::section(ui, "Something not working?");
        ui::small(
            ui,
            "Repair checks the game's files and builds whatever is missing. Saves and settings stay as they are.",
            MUTED,
        );
        ui.horizontal(|ui| {
            let can = setup::is_installed(&self.root);
            if ui::button_on(ui, "Repair", can, false).clicked() {
                self.start_job(Job::Repair, &ctx);
            }
            if ui::button(ui, "Open logs folder").clicked() {
                setup::open_folder(&self.state.launch.cwd);
            }
            if ui::button(ui, "Open install folder").clicked() {
                setup::open_folder(&self.root);
            }
        });
    }

    fn job_page(&mut self, ui: &mut Ui) {
        let Some((kind, inst)) = &self.job else {
            return;
        };
        let kind = kind.clone();
        let name = |id: &str| {
            let m = self.manifest.as_ref();
            m.and_then(|m| m.addons.iter().find(|a| a.id == *id))
                .map(|a| a.name.clone())
                .unwrap_or_default()
        };
        let (doing, did) = match &kind {
            Job::Update => ("Updating".to_string(), "Updated".to_string()),
            Job::Repair => ("Repairing".to_string(), "Repaired".to_string()),
            Job::Add(id) => (
                format!("Adding {}", name(id)),
                format!("{} is in the game", name(id)),
            ),
            Job::Remove(id) => (
                format!("Removing {}", name(id)),
                format!("{} is removed", name(id)),
            ),
        };
        let (f, phase, detail, done, secs, log) = {
            let p = inst.progress.lock().unwrap();
            (
                p.fraction,
                p.phase.clone(),
                p.detail.clone(),
                p.done.clone(),
                p.started.map(|s| s.elapsed().as_secs()).unwrap_or(0),
                if self.show_log {
                    p.log.join("\n")
                } else {
                    String::new()
                },
            )
        };
        let ctx = ui.ctx().clone();
        let mut close = false;
        let mut retry = false;
        let mut restart = false;
        let mut choose = false;
        match &done {
            None => {
                ui::heading(ui, &doing, "You can use the PC for other things meanwhile.");
                ui::section(ui, if phase.is_empty() { "Starting" } else { &phase });
                ui::progress(ui, f);
                ui.horizontal(|ui| {
                    ui::small(ui, if detail.is_empty() { " " } else { &detail }, MUTED);
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        ui::small(ui, &format!("{}:{:02}", secs / 60, secs % 60), MUTED);
                    });
                });
                ui.ctx().request_repaint_after(Duration::from_millis(500));
            }
            Some(Ok(())) => {
                ui::heading(ui, &did, "Everything is ready to play.");
                if kind == Job::Update {
                    ui.label("If something is worse than before, you can go back to the previous version on this page.");
                    ui.add_space(4.0);
                    restart = ui::action(ui, "Restart the launcher").clicked();
                } else if let Job::Add(_) = kind {
                    ui.label("It is off until you choose it: Settings, Video, Upscaling. The same setting is in the game's own menu.");
                    ui.add_space(4.0);
                    ui.horizontal(|ui| {
                        choose = ui::action(ui, "Choose it now").clicked();
                        close = ui::button(ui, "Later").clicked();
                    });
                } else {
                    close = ui::action(ui, "Done").clicked();
                }
            }
            Some(Err(e)) => {
                ui::heading(
                    ui,
                    if e == "cancelled" {
                        "Stopped"
                    } else {
                        "That didn't work"
                    },
                    "Nothing is lost. Trying again continues where it stopped.",
                );
                if e != "cancelled" {
                    ui.horizontal_top(|ui| {
                        ui::sign(ui, Sign::Bad);
                        ui.add(
                            egui::Label::new(RichText::new(e).color(BAD))
                                .wrap()
                                .selectable(true),
                        );
                    });
                }
                ui.add_space(4.0);
                ui.horizontal(|ui| {
                    retry = ui::action(ui, "Try again").clicked();
                    close = ui::button(ui, "Back").clicked();
                });
            }
        }
        ui.add_space(6.0);
        ui.horizontal(|ui| {
            if ui::button(
                ui,
                if self.show_log {
                    "Hide details"
                } else {
                    "Show details"
                },
            )
            .clicked()
            {
                self.show_log = !self.show_log;
            }
            if done.is_some() && ui::button(ui, "Copy details").clicked() {
                let all = inst.progress.lock().unwrap().log.join("\n");
                ui.output_mut(|o| o.copied_text = all);
            }
            if done.is_none() && ui::button(ui, "Stop").clicked() {
                inst.stop();
            }
        });
        if self.show_log {
            ui::log_box(ui, &log, 210.0);
        }
        if done.is_some() && !self.settled {
            // whatever happened, show what is true now
            self.settled = true;
            if let Ok(l) = Launch::load(&self.root) {
                self.take(l);
            }
            self.manifest = Manifest::load(&self.root.join("installer").join("infamous.toml")).ok();
            self.refresh_version();
            self.scan_features(&ctx);
        }
        if retry {
            self.start_job(kind, &ctx);
        } else if restart {
            self.restart(&ctx);
        } else if choose {
            self.job = None;
            self.go(Page::Settings);
            self.tab = 0;
        } else if close {
            self.job = None;
        }
    }

    /// Put the player's DLC file where the game looks for it (`None`: take it out).
    fn set_dlc(&mut self, file: Option<&Path>) {
        let Some(games) = self.state.launch.hdd_games() else {
            return;
        };
        let done = match file {
            Some(f) => dlc::add(&games, f)
                .map(|()| "Gigawatt Blades added. Restart the game if it is running."),
            None => dlc::remove(&games).map(|()| "Gigawatt Blades removed."),
        };
        self.note = Some(match done {
            Ok(t) => (true, t.into()),
            Err(e) => (false, e),
        });
    }

    /// Unpack mods into the mods folder, on their own thread.
    fn add_mods(&mut self, files: Vec<PathBuf>, ctx: &egui::Context) {
        let Some(dir) = mods::folder(&self.state.launch.exe) else {
            return;
        };
        if matches!(*self.mods_job.lock().unwrap(), ModsJob::Busy) {
            return;
        }
        *self.mods_job.lock().unwrap() = ModsJob::Busy;
        self.note = None;
        let (job, ctx) = (self.mods_job.clone(), ctx.clone());
        std::thread::spawn(move || {
            let n = files.len();
            let bad: Vec<String> = files
                .iter()
                .filter_map(|a| mods::add(&dir, a).err())
                .collect();
            *job.lock().unwrap() = ModsJob::Done(match (bad.is_empty(), n) {
                (true, 1) => (true, "Added.".into()),
                (true, _) => (true, format!("{n} mods added.")),
                _ => (false, bad.join("\n")),
            });
            ctx.request_repaint();
        });
    }

    fn mods_page(&mut self, ui: &mut Ui) {
        ui::heading(
            ui,
            "Mods & DLC",
            "Your DLC file, and picture mods: other button prompts, HUD colours, clothes.",
        );
        let ctx = ui.ctx().clone();
        let exe = self.state.launch.exe.clone();
        let Some(dir) = mods::folder(&exe) else {
            return;
        };
        let busy = {
            let mut j = self.mods_job.lock().unwrap();
            if let ModsJob::Done(r) = &*j {
                self.note = Some(r.clone());
                self.mods = None;
                *j = ModsJob::Idle;
            }
            matches!(*j, ModsJob::Busy)
        };
        let mut add: Vec<PathBuf> = Vec::new();
        ui.horizontal(|ui| {
            if ui::button_on(ui, "Add a mod", !busy, true).clicked() {
                add = rfd::FileDialog::new()
                    .set_title("Choose the downloaded mod")
                    .add_filter("Mods", &["zip", "7z", "rar"])
                    .pick_files()
                    .unwrap_or_default();
            }
            if ui::button(ui, "Open mods folder").clicked() {
                match std::fs::create_dir_all(&dir) {
                    Ok(()) => setup::open_folder(&dir),
                    Err(e) => {
                        self.note =
                            Some((false, format!("Could not create {}: {e}", dir.display())))
                    }
                }
            }
            if ui::button_on(ui, "Refresh", !busy, false).clicked() {
                self.note = None;
                self.mods = None;
            }
            if busy {
                ui::sign(ui, Sign::Busy);
                ui::small(ui, "Adding...", MUTED);
            }
        });
        self.show_note(ui);
        ui.add_space(4.0);
        let found = self.mods.get_or_insert_with(|| mods::find(&exe)).clone();
        let mut change = None;
        let games = self.state.launch.hdd_games();
        let blades = games.is_some_and(|g| dlc::installed(&g));
        let mut dlc_press = false;
        ui::scroll(ui, "mods", 8.0, |ui| {
            let (hint, button) = if blades {
                ("Added from your own file.", "Remove")
            } else {
                (
                    "Own this DLC? Add your file, super_melee_sentinel.edat.",
                    "Add file",
                )
            };
            dlc_press = ui::action_row(ui, "Gigawatt Blades", hint, button, true);
            ui::rule(ui);
            if found.mods.is_empty() {
                ui::section(ui, "No mods yet");
                ui::small(
                    ui,
                    "Press Add a mod, or drop the file you downloaded onto this window.",
                    MUTED,
                );
            }
            for m in &found.mods {
                ui.horizontal(|ui| {
                    let mut on = self.state.mod_on(&m.key);
                    if ui::toggle(ui, &mut on, &m.name).changed() {
                        change = Some((m.key.clone(), on));
                    }
                    let n = m.pictures;
                    let t = format!("{n} picture{}", if n == 1 { "" } else { "s" });
                    ui::small(ui, &t, MUTED);
                });
            }
            if !found.packed.is_empty() || !found.unusable.is_empty() {
                ui::rule(ui);
                ui::section(ui, "Also in the mods folder");
            }
            for p in &found.packed {
                ui.horizontal(|ui| {
                    if ui::button_on(ui, "Unpack", !busy, false).clicked() {
                        add.push(p.clone());
                    }
                    ui.label(p.file_name().unwrap_or_default().to_string_lossy());
                });
            }
            for (name, why) in &found.unusable {
                ui.label(name);
                ui::small(ui, why, MUTED);
            }
            ui::rule(ui);
            ui::small(
                ui,
                "If two mods change the same picture, the upper one is shown. You can also switch them while playing (F12). Mods with new models or other game files do not work.",
                MUTED,
            );
        });
        if let Some((key, on)) = change {
            self.note = self.state.set_mod(&key, on).err().map(|e| (false, e));
        }
        if !add.is_empty() {
            self.add_mods(add, &ctx);
        }
        if dlc_press {
            if blades {
                self.set_dlc(None);
            } else if let Some(f) = rfd::FileDialog::new()
                .set_title("Choose your Gigawatt Blades file")
                .add_filter("DLC file", &["edat"])
                .pick_file()
            {
                self.set_dlc(Some(&f));
            }
        }
    }

    fn saves_page(&mut self, ui: &mut Ui) {
        ui::heading(
            ui,
            "Saves",
            "Back up your saves, go back to an earlier one, or copy them from another install.",
        );
        let exe = self.state.launch.exe.clone();
        let root = self.state.launch.env_value("SAVEDATA_ROOT");
        let f = saves::Folders::new(
            &self.state.launch.cwd,
            root.as_deref(),
            self.state.launch.title_id(),
        );
        let id = f.title_id.as_deref();
        let mut p = self.saves.take().unwrap_or_else(|| SavesPage {
            saves: saves::list(&f.saves),
            backups: saves::backups(&f),
            confirm: None,
        });
        // What the player asked for; done after drawing.
        let mut result: Option<Result<String, String>> = None;
        let closed = || match saves::running(&exe) {
            true => Err(
                "The game is running. Close it first: it could write a save at the same moment."
                    .to_string(),
            ),
            false => Ok(()),
        };

        if let Some((from, what)) = p.confirm.take() {
            ui::section(ui, &format!("Use {what}?"));
            let mut answer = None;
            ui::scroll(ui, "confirm", 48.0, |ui| {
                for (s, slot) in &saves::incoming(&f, &from) {
                    ui.label(match saves::other_version(&s.slot, id) {
                        Some(v) => {
                            format!("{}, converted from the {v} version", save_name(s))
                        }
                        None => save_name(s),
                    });
                    let t = match p.saves.iter().find(|c| c.slot == *slot) {
                        Some(n) => format!("replaces {}", save_name(n)),
                        None => "replaces nothing, this slot is empty now".into(),
                    };
                    ui::small(ui, &t, MUTED);
                }
            });
            ui::footer(ui, |ui| {
                if ui::action(ui, "Yes, use them").clicked() {
                    answer = Some(true);
                }
                if ui::button(ui, "Cancel").clicked() {
                    answer = Some(false);
                }
                ui::small(ui, "Your current saves are backed up first.", MUTED);
            });
            match answer {
                None => p.confirm = Some((from, what)),
                Some(false) => {}
                Some(true) => {
                    result = Some(closed().and_then(|()| saves::put(&f, &from)).map(|n| {
                        let s = if n == 1 { "save is" } else { "saves are" };
                        format!("{n} {s} in place. The ones from before are in the backups.")
                    }))
                }
            }
        } else {
            let mut refresh = false;
            ui.horizontal(|ui| {
                if ui::button_on(ui, "Back up now", !p.saves.is_empty(), true).clicked() {
                    result = Some(
                        closed()
                            .and_then(|()| saves::backup(&f, false))
                            .map(|_| "Backed up.".to_string()),
                    );
                }
                if ui::button(ui, "Copy from another install").clicked() {
                    if let Some(d) = rfd::FileDialog::new()
                        .set_title("Choose the other install's folder, or a backup")
                        .pick_folder()
                    {
                        match saves::look_in(&d) {
                            Some(from) => {
                                p.confirm = Some((from, format!("the saves from {}", d.display())));
                                self.note = None;
                            }
                            None => {
                                result = Some(Err(format!(
                                    "There are no saves of this port in {}.",
                                    d.display()
                                )))
                            }
                        }
                    }
                }
                if ui::button(ui, "Open folder").clicked() {
                    match std::fs::create_dir_all(&f.saves) {
                        Ok(()) => setup::open_folder(&f.saves),
                        Err(e) => {
                            result = Some(Err(format!("Could not open {}: {e}", f.saves.display())))
                        }
                    }
                }
                refresh = ui::button(ui, "Refresh").clicked();
            });
            self.show_note(ui);
            ui.add_space(4.0);
            ui::scroll(ui, "saves", 8.0, |ui| {
                ui::section(ui, "Your saves");
                if p.saves.is_empty() {
                    ui::small(
                        ui,
                        "No saves yet. The game saves by itself while you play.",
                        MUTED,
                    );
                }
                for s in &p.saves {
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 0.0;
                        ui.horizontal(|ui| {
                            ui.label(save_name(s));
                            ui.with_layout(
                                egui::Layout::right_to_left(egui::Align::Center),
                                |ui| {
                                    ui::small(
                                        ui,
                                        &s.when.map(saves::date).unwrap_or_default(),
                                        MUTED,
                                    );
                                },
                            );
                        });
                        let t = match saves::other_version(&s.slot, id) {
                            Some(v) => {
                                let to = saves::slot_for(&s.slot, id);
                                let how = if p.saves.iter().any(|c| c.slot == to) {
                                    "Its slot is in use by a save of this version."
                                } else {
                                    "To convert it, back up and then restore that backup."
                                };
                                format!("From the {v} version: this game can't see it. {how}")
                            }
                            None => s.details.join(", "),
                        };
                        ui::small(ui, &t, MUTED);
                    });
                }
                ui::rule(ui);
                ui::section(ui, "Backups");
                if p.backups.is_empty() {
                    ui::small(ui, "No backups yet.", MUTED);
                }
                for b in &p.backups {
                    ui.horizontal(|ui| {
                        if ui::button(ui, "Restore").clicked() {
                            p.confirm = Some((b.path.clone(), format!("the backup of {}", b.when)));
                            self.note = None;
                        }
                        ui.vertical(|ui| {
                            ui.spacing_mut().item_spacing.y = 1.0;
                            ui.label(if b.automatic {
                                format!("{}, made before saves were replaced", b.when)
                            } else {
                                b.when.clone()
                            });
                            let names: Vec<String> = b.saves.iter().map(save_name).collect();
                            ui::small(ui, &names.join(", "), MUTED);
                        });
                    });
                }
            });
            if refresh {
                self.note = None;
                return; // read again
            }
        }
        match result {
            Some(r) => {
                self.note = Some(match r {
                    Ok(t) => (true, t),
                    Err(t) => (false, t),
                });
            }
            None => self.saves = Some(p),
        }
    }

    fn about(&mut self, ui: &mut Ui) {
        ui::heading(
            ui,
            &format!("{} {}", self.product(), self.version),
            "An unofficial PC port of inFAMOUS (PlayStation 3, 2009).",
        );
        let repo = self
            .manifest
            .as_ref()
            .and_then(|m| m.update_repo.clone())
            .map(|r| format!("https://github.com/{r}"));
        let mut open = None;
        ui.add(egui::Label::new("Restrike is built on inFAMOUSreborn Tuned by dombom645, who made most of the speed, many fixes, the controller icons, the picture mods and the save tools, and allowed us to use them. Tuned is based on inFAMOUSreborn by whompay and contributors, the original port.").wrap());
        ui.add_space(2.0);
        ui.add(egui::Label::new("All of them are built with ps3recomp by sp00nznet and contributors. RPCS3 unlocks the game's program file during installation. The controller icons use the font Libre Franklin (SIL Open Font License).").wrap());
        ui.add_space(6.0);
        ui.horizontal(|ui| {
            for (t, u) in [
                ("Restrike", repo.as_deref()),
                ("inFAMOUSreborn Tuned", Some(TUNED)),
                ("inFAMOUSreborn", Some(UPSTREAM)),
                ("ps3recomp", Some(PS3RECOMP)),
            ] {
                if let Some(u) = u {
                    if ui::button(ui, t).on_hover_text(u).clicked() {
                        open = Some(u.to_string());
                    }
                }
            }
        });
        ui::rule(ui);
        ui.add(egui::Label::new(RichText::new("Please report problems with Restrike to Restrike, not to dombom645 or whompay.").color(MUTED)).wrap());
        ui.add_space(2.0);
        ui.add(egui::Label::new(RichText::new("No game files are included. The game is made on your PC from your own copy, and the picture behind this window comes from it. inFAMOUS belongs to Sony Interactive Entertainment and was made by Sucker Punch Productions. Neither is involved in this project.").color(MUTED)).wrap());
        if let Some(u) = open {
            setup::open_url(&u);
        }
    }
}

/// Small text on a dark plate, for use on top of the picture. `br` is its bottom right corner.
fn chip(ui: &Ui, br: egui::Pos2, text: &str) {
    let g = ui
        .painter()
        .layout_no_wrap(text.to_string(), ui::body(12.5), TEXT);
    let r = Rect::from_min_max(br - g.size() - vec2(20.0, 12.0), br);
    ui.painter()
        .rect_filled(r, 0.0, Color32::from_black_alpha(170));
    ui.painter().galley(r.min + vec2(10.0, 6.0), g, TEXT);
}

/// Release notes: headings, bullets and plain paragraphs; Markdown's marks are left out.
fn notes(ui: &mut Ui, text: &str) {
    ui.spacing_mut().item_spacing.y = 5.0;
    if text.trim().is_empty() {
        ui::small(ui, "This release has no notes.", MUTED);
    }
    for l in text.lines().map(str::trim) {
        let clean = |s: &str| s.replace("**", "").replace('`', "");
        if let Some(h) = l.strip_prefix('#') {
            ui.label(RichText::new(clean(h.trim_start_matches('#').trim())).font(ui::strong(15.0)));
        } else if let Some(b) = l.strip_prefix("- ").or_else(|| l.strip_prefix("* ")) {
            ui.horizontal_top(|ui| {
                ui.label(RichText::new("•").color(ui::accent(ui.ctx())));
                ui.add(egui::Label::new(clean(b)).wrap());
            });
        } else if !l.is_empty() {
            ui.add(egui::Label::new(clean(l)).wrap());
        }
    }
}

/// "Autosave: ..." or the save's own title.
fn save_name(s: &saves::Save) -> String {
    if s.auto {
        format!("{} (autosave)", s.title)
    } else {
        s.title.clone()
    }
}

impl eframe::App for App {
    fn raw_input_hook(&mut self, _ctx: &egui::Context, raw: &mut egui::RawInput) {
        self.pad.feed(raw);
    }

    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        ui::set_accent(ctx, self.prefs.karma);
        ui::track_input(ctx);
        if let Some(f) = self.features.lock().unwrap().take() {
            self.state.set_features(f);
        }
        let dropped: Vec<PathBuf> = ctx.input(|i| {
            let f = i.raw.dropped_files.iter();
            f.filter_map(|f| f.path.clone()).collect()
        });
        if !dropped.is_empty() && !self.state.launch.settings_only {
            self.go(Page::Mods);
            let (files, mods): (Vec<_>, Vec<_>) = dropped.into_iter().partition(|f| dlc::is_dlc(f));
            if !mods.is_empty() {
                self.add_mods(mods, ctx);
            }
            if let Some(f) = files.first() {
                self.set_dlc(Some(f));
            }
        }
        if ctx.input(|i| i.viewport().close_requested()) && self.busy() && !self.ask_close {
            ctx.send_viewport_cmd(ViewportCommand::CancelClose);
            self.ask_close = true;
        }
        if ctx.input(|i| i.key_pressed(Key::Escape)) {
            if self.ask_close {
                self.ask_close = false;
            } else if !self.state.launch.settings_only {
                self.go(Page::Home);
                self.focus_big = true;
            }
        }
        let a = ui::accent(ctx);
        egui::CentralPanel::default()
            .frame(egui::Frame::none())
            .show(ctx, |ui| {
                let r = ui.max_rect();
                self.art.paint(ctx, ui.painter(), r, a);
                self.strike.paint(ctx, ui.painter(), r, a);
                self.column(ui, r);
                let page = self.page;
                let t = ctx.animate_bool_with_time(
                    Id::new("page"),
                    page != Page::Home,
                    if ui::motion() { 0.14 } else { 0.0 },
                );
                if page == Page::Home {
                    if t > 0.0 {
                        ui::page(ui, r, t, |_| {});
                    }
                    self.home(ui, r);
                    self.karma(ui, r);
                } else {
                    ui::page(ui, r, t, |ui| match page {
                        Page::Settings => self.settings(ui),
                        Page::Updates => self.updates(ui),
                        Page::Mods => self.mods_page(ui),
                        Page::Saves => self.saves_page(ui),
                        Page::About => self.about(ui),
                        Page::Home => {}
                    });
                }
                ui::window_buttons(ui, r);
            });
        if self.ask_close {
            self.close_question(ctx);
        }
        #[cfg(feature = "shots")]
        if !(self.busy() && std::env::var("RESTRIKE_SHOT_DONE").is_ok()) {
            ui::shot(ctx, &mut self.frames);
        }
    }
}

impl App {
    fn close_question(&mut self, ctx: &egui::Context) {
        egui::Window::new("Stop?")
            .title_bar(false)
            .collapsible(false)
            .resizable(false)
            .anchor(egui::Align2::CENTER_CENTER, vec2(0.0, 0.0))
            .frame(egui::Frame::window(&ctx.style()).inner_margin(24.0))
            .show(ctx, |ui| {
                ui.set_width(380.0);
                ui::section(ui, "Stop and close?");
                ui.add(
                    egui::Label::new(
                        "The work is not finished. The next time, it continues where it stopped.",
                    )
                    .wrap(),
                );
                ui.add_space(6.0);
                ui.horizontal(|ui| {
                    if ui::action(ui, "Keep going").clicked() {
                        self.ask_close = false;
                    }
                    if ui::button(ui, "Stop and close").clicked() {
                        if let Some((_, j)) = &self.job {
                            j.stop();
                        }
                        ctx.send_viewport_cmd(ViewportCommand::Close);
                    }
                });
            });
    }
}

fn main() {
    let argv: Vec<String> = std::env::args().skip(1).collect();
    let settings_only = argv.iter().any(|a| a == "--settings-only");
    let here = std::env::current_exe()
        .ok()
        .and_then(|p| p.parent().map(Path::to_path_buf));
    if let (Some(root), true) = (&here, argv.iter().any(|a| a == "--prepare")) {
        std::process::exit(managed::prepare(root, &argv));
    }
    let folder = here.clone();
    let loaded = if settings_only {
        Launch::from_args(&argv)
    } else {
        here.ok_or_else(|| "The launcher can't find its own folder.".to_string())
            .and_then(|root| {
                // Development: `--root <dir>` shows another installation.
                let root = argv
                    .iter()
                    .position(|a| a == "--root")
                    .and_then(|i| argv.get(i + 1))
                    .map(PathBuf::from)
                    .unwrap_or(root);
                Launch::load(&root)
            })
    };
    let launch = match loaded {
        Ok(l) => l,
        Err(e) if managed::in_launcher() => {
            eprintln!("{e}");
            if let Some(l) = folder.and_then(|r| managed::last_setup(&r)) {
                eprintln!("\nThe last setup ended like this:\n{l}");
            }
            std::process::exit(managed::NO_BUILD);
        }
        Err(e) => {
            ui::message(&e);
            std::process::exit(1);
        }
    };
    if !settings_only && managed::is(&launch.root) && argv.iter().any(|a| a == "--play") {
        // RecompLauncher shows its own message for these codes, and backs up the saves when this ends.
        if let Some((code, why)) = managed::problem(&launch.root) {
            eprintln!("{why}");
            std::process::exit(code);
        }
        match launch.run() {
            Ok(code) => std::process::exit(code),
            Err(e) => {
                eprintln!("{e}");
                std::process::exit(1);
            }
        }
    }
    if !settings_only && argv.iter().any(|a| a == "--play" || a == "-play") {
        if let Err(e) = launch.start() {
            ui::message(&e);
            std::process::exit(1);
        }
        return;
    }
    let accepted = Arc::new(Mutex::new(false));
    let acc = accepted.clone();
    let r = eframe::run_native(
        "Restrike",
        ui::options("Restrike"),
        Box::new(move |cc| Ok(Box::new(App::new(cc, State::new(launch), acc)))),
    );
    if let Err(e) = r {
        ui::message(&format!(
            "The launcher window could not open ({e}).\n\nUpdate your graphics driver, or start the game with \"Play Restrike.cmd\"."
        ));
        std::process::exit(1);
    }
    if settings_only && !*accepted.lock().unwrap() {
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn preferences_round_trip() {
        let d = std::env::temp_dir().join(format!("restrike-prefs-{}", std::process::id()));
        std::fs::create_dir_all(d.join("installer")).unwrap();
        let mut p = Prefs::load(&d);
        assert!(p.check_updates && p.karma == Karma::Disc);
        p.karma = Karma::Infamous;
        p.check_updates = false;
        p.save();
        let p = Prefs::load(&d);
        assert!(!p.check_updates && p.karma == Karma::Infamous);
        let _ = std::fs::remove_dir_all(&d);
    }
}
