//! Restrike Setup: one page (your game, where to put it, what is still missing) and one button. The
//! work itself is in `infamous_installer::setup`.
#![cfg_attr(windows, windows_subsystem = "windows")]

use eframe::egui::{self, pos2, vec2, Id, Rect, RichText, Ui, ViewportCommand};
use infamous_installer::manifest::Addon;
use infamous_installer::ui::{self, Karma, Sign, BAD, MARGIN, MUTED, TEXT};
use infamous_installer::{addons, game, iso, pipeline, setup, update, util};
use setup::{Check, GameInfo, GameProblem, GameSource, Installer};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};
use std::time::Duration;

#[derive(Clone)]
enum GameState {
    None,
    Checking,
    Ok(GameInfo),
    Problem(GameProblem),
}

struct Tools {
    python: Check,
    compiler: Check,
}

struct App {
    source: Option<setup::Source>,
    payload_bytes: u64,
    load_error: Option<String>,
    product: String,
    repo: Option<String>,
    version: String,
    title_ids: Vec<String>,
    link_name: String,
    /// What can be added on this PC, and whether the player wants it.
    addons: Vec<(Addon, bool)>,
    repaint: Arc<dyn Fn() + Send + Sync>,

    tools: Arc<Mutex<Tools>>,
    game: Option<GameSource>,
    game_state: Arc<Mutex<(u64, GameState)>>,
    game_gen: u64,
    rpcs3: Option<PathBuf>,
    rpcs3_searched: bool,

    location: String,
    /// The version already installed at `location`, checked when the location changes.
    existing: Option<String>,
    checked_location: String,
    desktop: bool,
    start_menu: bool,

    art: ui::Art,
    strike: ui::Strike,
    pad: ui::Pad,
    installer: Option<Installer>,
    show_log: bool,
    ask_close: bool,
    #[cfg(feature = "shots")]
    frames: u32,
}

impl App {
    fn new(cc: &eframe::CreationContext<'_>) -> Self {
        let ctx = cc.egui_ctx.clone();
        ui::install(&ctx);
        let repaint: Arc<dyn Fn() + Send + Sync> = {
            let ctx = ctx.clone();
            Arc::new(move || ctx.request_repaint())
        };
        let mut app = App {
            source: None,
            payload_bytes: 0,
            load_error: None,
            product: "Restrike".into(),
            repo: None,
            version: String::new(),
            title_ids: [
                "BCES00220",
                "BCES00591",
                "BCES00609",
                "BCUS98119",
                "NPUA80480",
            ]
            .map(String::from)
            .to_vec(),
            link_name: "Infamous (Europe) (Fr,De,Es,It,Nl)".into(),
            addons: Vec::new(),
            repaint,
            tools: Arc::new(Mutex::new(Tools {
                python: Check::Checking,
                compiler: Check::Checking,
            })),
            game: None,
            game_state: Arc::new(Mutex::new((0, GameState::None))),
            game_gen: 0,
            rpcs3: None,
            rpcs3_searched: false,
            location: String::new(),
            existing: None,
            checked_location: String::new(),
            desktop: true,
            start_menu: true,
            art: Default::default(),
            strike: Default::default(),
            pad: ui::Pad::start(&ctx),
            installer: None,
            show_log: false,
            ask_close: false,
            #[cfg(feature = "shots")]
            frames: 0,
        };
        match setup::find_source(&std::env::current_exe().unwrap_or_default()) {
            Ok(info) => {
                app.payload_bytes = info.bytes;
                app.product = info.manifest.product.clone();
                app.repo = info.manifest.update_repo.clone();
                app.version = info.manifest.version.clone();
                app.title_ids = info.manifest.title_ids.clone();
                if let Some(l) = info.manifest.link_name.clone() {
                    app.link_name = l;
                }
                let cards = addons::graphics_cards();
                app.addons = info
                    .manifest
                    .addons
                    .iter()
                    .filter(|a| addons::suits(a, &cards))
                    .map(|a| (a.clone(), false))
                    .collect();
                app.source = Some(info.source);
            }
            Err(e) => app.load_error = Some(e),
        }
        let repo = app.repo.as_deref();
        app.location = util::path_str(
            &setup::last_location(&app.product, repo)
                .unwrap_or_else(|| setup::default_location(&app.product, repo)),
        );
        app.strike.fire();
        app.check_tools();
        app.location_changed(&ctx);
        #[cfg(feature = "shots")]
        app.pose(&ctx);
        app
    }

    /// Pictures: RESTRIKE_GAME=<folder or iso>, RESTRIKE_POSE=progress|failed|done.
    #[cfg(feature = "shots")]
    fn pose(&mut self, ctx: &egui::Context) {
        if let Ok(g) = std::env::var("RESTRIKE_GAME") {
            self.offer(PathBuf::from(g), ctx);
        }
        let done = match std::env::var("RESTRIKE_POSE").as_deref() {
            Ok("progress") => None,
            Ok("failed") => Some(Err("sample error text for judging the layout".to_string())),
            Ok("done") => Some(Ok(())),
            _ => return,
        };
        self.installer = Some(Installer::posed(
            0.71,
            "Compiling the game (the long part)",
            "310 of 942 parts  ·  sample",
            done,
        ));
    }

    // ---- checks, each on its own thread ---------------------------------------------------

    fn check_tools(&self) {
        let (t, rp) = (self.tools.clone(), self.repaint.clone());
        let root = PathBuf::from(self.location.trim());
        std::thread::spawn(move || {
            setup::refresh_path();
            let c = setup::check_python();
            t.lock().unwrap().python = c;
            rp();
            let c = setup::check_build_tools(&root);
            t.lock().unwrap().compiler = c;
            rp();
        });
    }

    fn set_game(&mut self, src: GameSource, ctx: &egui::Context) {
        self.game = Some(src.clone());
        self.game_gen += 1;
        let gen = self.game_gen;
        *self.game_state.lock().unwrap() = (gen, GameState::Checking);
        let (st, rp, ids) = (
            self.game_state.clone(),
            self.repaint.clone(),
            self.title_ids.clone(),
        );
        let s = src.clone();
        std::thread::spawn(move || {
            let r = match setup::check_game(&s, &ids) {
                Ok(i) => GameState::Ok(i),
                Err(p) => GameState::Problem(p),
            };
            let mut g = st.lock().unwrap();
            if g.0 == gen {
                g.1 = r;
            }
            drop(g);
            rp();
        });
        // The disc's own picture becomes the background.
        if !self.art.present() {
            self.art.load(ctx, move || match src {
                GameSource::Folder(d) => {
                    std::fs::read(game::locate(&d).ok()?.content_dir().join("PIC1.PNG")).ok()
                }
                GameSource::Iso { path, key } => {
                    let key = match key {
                        Some(k) => Some(iso::read_key_file(&k).ok()?),
                        None => None,
                    };
                    let mut img = iso::open_ready(&path, key).ok()?;
                    let e = img.find("PS3_GAME/PIC1.PNG")?;
                    if e.size > 32 << 20 {
                        return None;
                    }
                    img.read_file(&e).ok()
                }
            });
        }
    }

    /// A file or folder that was picked or dropped on the window.
    fn offer(&mut self, p: PathBuf, ctx: &egui::Context) {
        let ext = p
            .extension()
            .map(|e| e.to_string_lossy().to_ascii_lowercase())
            .unwrap_or_default();
        if p.is_dir() {
            self.set_game(GameSource::Folder(p), ctx);
        } else if ["dkey", "key"].contains(&ext.as_str()) {
            if let Some(GameSource::Iso { path, .. }) = self.game.clone() {
                self.set_game(GameSource::Iso { path, key: Some(p) }, ctx);
            }
        } else {
            self.set_game(GameSource::Iso { path: p, key: None }, ctx);
        }
    }

    fn location_changed(&mut self, ctx: &egui::Context) {
        self.checked_location = self.location.clone();
        let dir = PathBuf::from(self.location.trim());
        self.existing = setup::is_installed(&dir)
            .then(|| update::built_version(&dir).unwrap_or_else(|| "?".into()));
        // An installation knows its game already.
        let linked = dir.join(&self.link_name);
        if self.existing.is_some() && self.game.is_none() && linked.join("PS3_GAME").is_dir() {
            self.set_game(GameSource::Folder(linked), ctx);
        }
    }

    fn game_info(&self) -> Option<GameInfo> {
        match &self.game_state.lock().unwrap().1 {
            GameState::Ok(i) => Some(i.clone()),
            _ => None,
        }
    }

    fn rpcs3_ready(&self) -> bool {
        self.rpcs3.as_ref().is_some_and(|p| p.is_file())
    }

    fn space(&self) -> (u64, Option<u64>) {
        let mut copy = self.game_info().map(|i| i.copy_bytes).unwrap_or(0);
        // A game folder is copied too, if the drive can't hold a link to it.
        if let Some(GameSource::Folder(p)) = &self.game {
            let link = Path::new(self.location.trim()).join(&self.link_name);
            if pipeline::cannot_link(p, &link)
                && !game::locate(p).is_ok_and(|g| pipeline::is_copy_of(&link, &g.root))
            {
                copy = self.game_info().map(|i| i.folder_bytes).unwrap_or(0);
            }
        }
        let need = if self.existing.is_some() {
            2 << 30
        } else {
            setup::space_needed(self.payload_bytes, copy)
        };
        (need, util::free_space(Path::new(self.location.trim())))
    }

    /// Why Install can't be pressed yet.
    fn blocked(&self) -> Option<String> {
        if self.load_error.is_some() {
            return Some("Setup is incomplete.".into());
        }
        match &self.game_state.lock().unwrap().1 {
            GameState::None => return Some("Choose your game first.".into()),
            GameState::Checking => return Some("Checking your game...".into()),
            GameState::Problem(_) => return Some("Your game needs attention.".into()),
            GameState::Ok(_) => {}
        }
        if self.game_info().is_some_and(|i| i.needs_rpcs3) && !self.rpcs3_ready() {
            return Some("RPCS3 is needed once.".into());
        }
        let dir = PathBuf::from(self.location.trim());
        if self.location.trim().is_empty() || !dir.is_absolute() {
            return Some("Choose a folder.".into());
        }
        if update::is_dev_checkout(&dir) {
            return Some("That folder is a git working copy.".into());
        }
        if setup::other_version(&dir, self.repo.as_deref()).is_some() {
            return Some("That folder holds another version of this port.".into());
        }
        let (need, free) = self.space();
        if free.is_some_and(|f| f < need) {
            return Some("Not enough free space.".into());
        }
        let t = self.tools.lock().unwrap();
        if matches!(t.python, Check::Checking) || matches!(t.compiler, Check::Checking) {
            return Some("Checking this PC...".into());
        }
        None
    }

    fn start(&mut self) {
        let (Some(game), Some(source)) = (self.game.clone(), self.source.clone()) else {
            return;
        };
        let needs = self.game_info().map(|i| i.needs_rpcs3).unwrap_or(true);
        let (need_python, need_tools) = {
            let t = self.tools.lock().unwrap();
            (
                !matches!(t.python, Check::Ok(_)),
                !matches!(t.compiler, Check::Ok(_)),
            )
        };
        let opts = setup::InstallOpts {
            source,
            location: PathBuf::from(self.location.trim()),
            game,
            rpcs3: if needs { self.rpcs3.clone() } else { None },
            desktop_shortcut: self.desktop,
            start_menu: self.start_menu,
            product: self.product.clone(),
            link_name: self.link_name.clone(),
            need_python,
            need_tools,
            addons: self
                .addons
                .iter()
                .filter(|(_, on)| *on)
                .map(|(a, _)| a.id.clone())
                .collect(),
        };
        self.installer = Some(Installer::start(opts, self.repaint.clone()));
        self.show_log = false;
        self.strike.fire();
    }

    fn result(&self) -> Option<Option<Result<(), String>>> {
        self.installer
            .as_ref()
            .map(|i| i.progress.lock().unwrap().done.clone())
    }

    // ---- left column ---------------------------------------------------------------------

    fn column(&mut self, ui: &mut Ui, r: Rect) {
        let a = ui::accent(ui.ctx());
        let x = r.left() + MARGIN;
        ui::wordmark(ui.painter(), pos2(x, r.top() + 52.0), 36.0, TEXT, a);
        let text = |y: f32, t: &str, f, c| {
            let g = ui.painter().layout(t.to_string(), f, c, 236.0);
            let h = g.size().y;
            ui.painter().galley(pos2(x, y), g, c);
            y + h
        };
        text(
            r.top() + 104.0,
            "An unofficial PC port of inFAMOUS",
            ui::body(13.0),
            MUTED,
        );
        let y = text(
            r.top() + 160.0,
            "Setup makes the game on this PC from your own copy of the PS3 game.",
            ui::body(15.0),
            TEXT,
        );
        let y = text(
            y + 12.0,
            "The first time takes about 10 minutes on a fast PC and longer on a slower one. You can use the PC for other things meanwhile.",
            ui::body(13.0),
            MUTED,
        );
        text(
            y + 12.0,
            "Built on inFAMOUSreborn Tuned by dombom645 and inFAMOUSreborn by whompay. Not connected to Sony or Sucker Punch.",
            ui::body(12.5),
            MUTED,
        );

        let br = Rect::from_min_size(pos2(x, r.bottom() - 116.0), vec2(212.0, 54.0));
        let (label, on, line) = match self.result() {
            Some(None) => ("Installing", false, String::new()),
            Some(Some(Ok(()))) => ("Play", true, String::new()),
            Some(Some(Err(_))) => ("Try again", true, String::new()),
            None => {
                let b = self.blocked();
                let label = if self.existing.is_some() {
                    "Update"
                } else {
                    "Install"
                };
                (label, b.is_none(), b.unwrap_or_default())
            }
        };
        if ui::big_button(ui, br, label, on).clicked() {
            match self.result() {
                Some(Some(Ok(()))) => {
                    let dir = PathBuf::from(self.location.trim());
                    let _ = std::process::Command::new(dir.join(format!("{}.exe", self.product)))
                        .current_dir(&dir)
                        .spawn();
                    ui.ctx().send_viewport_cmd(ViewportCommand::Close);
                }
                _ => self.start(),
            }
        }
        ui.painter().text(
            pos2(x, br.bottom() + 12.0),
            egui::Align2::LEFT_TOP,
            line,
            ui::body(12.5),
            MUTED,
        );
    }

    // ---- the page ------------------------------------------------------------------------

    fn choices(&mut self, ui: &mut Ui) {
        ui::heading(ui, &format!("{} {} Setup", self.product, self.version), "");
        if let Some(e) = &self.load_error {
            line(ui, Sign::Bad, e, BAD);
            return;
        }
        self.game_part(ui);
        ui::rule(ui);
        self.folder_part(ui);
        ui::rule(ui);
        self.tools_part(ui);
        if !self.addons.is_empty() {
            ui::rule(ui);
            self.addons_part(ui);
        }
    }

    fn addons_part(&mut self, ui: &mut Ui) {
        ui::section(ui, "Better upscaling, if you like");
        ui.horizontal(|ui| {
            for (a, on) in &mut self.addons {
                ui::toggle(ui, on, &format!("Add {}", a.name)).on_hover_text(a.about.as_str());
                ui.add_space(14.0);
            }
        });
        ui.horizontal(|ui| {
            ui.spacing_mut().item_spacing.x = 4.0;
            let sizes: Vec<String> = self
                .addons
                .iter()
                .map(|(a, _)| format!("{} from {}", util::human_bytes(a.bytes()), a.maker))
                .collect();
            ui::small(
                ui,
                &format!("{}. Adding one accepts its license:", sizes.join(", ")),
                MUTED,
            );
            for (a, _) in &self.addons {
                let t = RichText::new(&a.maker).font(ui::body(13.0));
                if ui.link(t).clicked() {
                    setup::open_url(&a.license_url());
                }
            }
        });
    }

    fn game_part(&mut self, ui: &mut Ui) {
        let ctx = ui.ctx().clone();
        ui::section(ui, "Your game");
        let state = self.game_state.lock().unwrap().1.clone();
        let shown = match &self.game {
            Some(GameSource::Iso { path, .. }) => util::path_str(path),
            Some(GameSource::Folder(p)) => util::path_str(p),
            None => String::new(),
        };
        match &state {
            GameState::None => {
                ui::small(
                    ui,
                    "The European disc (BCES00220, BCES00591 or BCES00609), the USA disc (BCUS98119) or the USA PlayStation Store version (NPUA80480). Drop a disc image (.iso) or a game folder here, or choose it.",
                    MUTED,
                );
            }
            GameState::Checking => line(ui, Sign::Busy, "Checking...", TEXT),
            GameState::Ok(i) => {
                line(
                    ui,
                    Sign::Good,
                    &match game::version_name(&i.title_id) {
                        Some(n) => format!("{}, {n} ({})", i.title, i.title_id),
                        None => format!("{} ({})", i.title, i.title_id),
                    },
                    TEXT,
                );
                ui::small(ui, &elide(&shown, 86), MUTED).on_hover_text(&shown);
            }
            GameState::Problem(p) => {
                line(ui, Sign::Bad, &p.to_string(), BAD);
                ui::small(ui, &elide(&shown, 86), MUTED).on_hover_text(&shown);
            }
        }
        let first = matches!(state, GameState::None);
        ui.horizontal(|ui| {
            if let (
                GameState::Problem(GameProblem::NeedsKey | GameProblem::BadKey),
                Some(GameSource::Iso { path, .. }),
            ) = (&state, self.game.clone())
            {
                if ui::action(ui, "Choose disc key (.dkey)").clicked() {
                    let mut d = rfd::FileDialog::new()
                        .set_title("Choose the disc key for this image")
                        .add_filter("Disc key", &["dkey", "key", "txt"]);
                    if let Some(dir) = path.parent() {
                        d = d.set_directory(dir);
                    }
                    if let Some(k) = d.pick_file() {
                        self.set_game(GameSource::Iso { path, key: Some(k) }, &ctx);
                    }
                }
            }
            if ui::button_on(ui, "Choose disc image", true, first).clicked() {
                if let Some(p) = rfd::FileDialog::new()
                    .set_title("Choose your disc image")
                    .add_filter("PS3 disc image", &["iso", "ISO"])
                    .pick_file()
                {
                    self.offer(p, &ctx);
                }
            }
            if ui::button(ui, "Choose folder").clicked() {
                if let Some(p) = rfd::FileDialog::new()
                    .set_title("Choose the folder that contains PS3_GAME, or the installed game (NPUA80480)")
                    .pick_folder()
                {
                    self.offer(p, &ctx);
                }
            }
        });
        if !matches!(&state, GameState::Ok(i) if i.needs_rpcs3) {
            return;
        }
        if !self.rpcs3_searched {
            self.rpcs3_searched = true;
            self.rpcs3 = setup::find_rpcs3();
        }
        if self.rpcs3_ready() {
            line(
                ui,
                Sign::Good,
                "RPCS3 found. It unlocks the game's program file once.",
                TEXT,
            );
            return;
        }
        line(
            ui,
            Sign::Todo,
            "The free PS3 emulator RPCS3 is needed once, to unlock the game's program file.",
            TEXT,
        );
        ui.horizontal(|ui| {
            if ui::button(ui, "Get RPCS3").clicked() {
                setup::open_url("https://rpcs3.net/download");
            }
            if ui::action(ui, "Locate rpcs3.exe").clicked() {
                if let Some(p) = rfd::FileDialog::new()
                    .set_title("Find rpcs3.exe")
                    .add_filter("RPCS3", &["exe"])
                    .pick_file()
                {
                    self.rpcs3 = Some(p);
                }
            }
        });
    }

    fn folder_part(&mut self, ui: &mut Ui) {
        ui::section(ui, "Install to");
        ui.horizontal(|ui| {
            let w = ui.available_width() - 110.0;
            ui.add(
                egui::TextEdit::singleline(&mut self.location)
                    .desired_width(w)
                    .margin(vec2(10.0, 8.0)),
            );
            if ui::button(ui, "Change").clicked() {
                let mut d = rfd::FileDialog::new().set_title("Choose where to install");
                if let Some(p) = Path::new(self.location.trim())
                    .ancestors()
                    .find(|p| p.is_dir())
                {
                    d = d.set_directory(p);
                }
                if let Some(p) = d.pick_folder() {
                    self.location = util::path_str(&inside(p, &self.product));
                }
            }
        });
        if self.location != self.checked_location {
            let ctx = ui.ctx().clone();
            self.location_changed(&ctx);
        }
        let (need, free) = self.space();
        let (t, c) = match (free, &self.existing) {
            (Some(f), _) if f < need => (
                format!(
                    "Needs about {}, but only {} is free there.",
                    util::human_bytes(need),
                    util::human_bytes(f)
                ),
                BAD,
            ),
            (_, Some(v)) => (
                format!("Version {v} is installed here. It is updated or repaired; saves and settings stay."),
                MUTED,
            ),
            (Some(f), _) => (
                format!(
                    "Needs about {}. {} free.",
                    util::human_bytes(need),
                    util::human_bytes(f)
                ),
                MUTED,
            ),
            _ => (format!("Needs about {}.", util::human_bytes(need)), MUTED),
        };
        ui::small(ui, &t, c);
        if self.location.contains(['(', ')', '&', '%', '!', '^']) {
            line(
                ui,
                Sign::Todo,
                "A folder without ( ) & % ! ^ in its name avoids trouble with the compiler.",
                TEXT,
            );
        }
        ui.horizontal(|ui| {
            ui::toggle(ui, &mut self.desktop, "Desktop shortcut");
            ui.add_space(14.0);
            ui::toggle(ui, &mut self.start_menu, "Start menu");
        });
    }

    fn tools_part(&mut self, ui: &mut Ui) {
        ui::section(ui, "Free tools the build needs");
        let (py, cc) = {
            let t = self.tools.lock().unwrap();
            (t.python.clone(), t.compiler.clone())
        };
        if matches!((&py, &cc), (Check::Ok(_), Check::Ok(_))) {
            line(
                ui,
                Sign::Good,
                "Python and the build tools: already here",
                TEXT,
            );
            return;
        }
        for (c, name, how) in [
            (
                &py,
                "Python",
                "installed for you when you start (a small download)",
            ),
            (
                &cc,
                "Microsoft's build tools",
                "downloaded when you start (about 200 MB). They stay in Restrike's folder; nothing is installed in Windows.",
            ),
        ] {
            match c {
                Check::Ok(_) => line(ui, Sign::Good, &format!("{name}: already here"), TEXT),
                Check::Missing(_) => line(ui, Sign::Todo, &format!("{name}: {how}"), TEXT),
                _ => line(ui, Sign::Busy, &format!("{name}: checking"), MUTED),
            }
        }
        if matches!(cc, Check::Missing(_)) {
            ui.horizontal_wrapped(|ui| {
                ui::small(ui, "By installing you accept", MUTED);
                let text = egui::RichText::new("Microsoft's license for them")
                    .font(ui::body(13.0))
                    .underline();
                if ui.link(text).clicked() {
                    setup::open_url(setup::TOOLS_LICENSE);
                }
            });
        }
    }

    fn progress(&mut self, ui: &mut Ui) {
        let Some(inst) = &self.installer else {
            return;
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
        let mut back = false;
        match &done {
            None => {
                ui::heading(
                    ui,
                    "Making your game",
                    "You can use the PC for other things meanwhile.",
                );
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
                ui::heading(ui, "Ready to play", "");
                line(
                    ui,
                    Sign::Good,
                    &format!("Installed in {}", self.location.trim()),
                    TEXT,
                );
                let place = match (self.desktop, self.start_menu) {
                    (true, true) => "from the desktop or the Start menu".to_string(),
                    (true, false) => "from the desktop".to_string(),
                    (false, true) => "from the Start menu".to_string(),
                    _ => format!("with {}.exe in that folder", self.product),
                };
                ui.label(format!("Start it any time {place}."));
                ui.label("New versions appear in the launcher under Updates. You don't need Setup again.");
            }
            Some(Err(e)) => {
                let stopped = e == "cancelled";
                ui::heading(
                    ui,
                    if stopped {
                        "Stopped"
                    } else {
                        "That didn't work"
                    },
                    "Nothing is lost. Trying again continues where it stopped.",
                );
                if !stopped {
                    ui.horizontal_top(|ui| {
                        ui::sign(ui, Sign::Bad);
                        ui.add(
                            egui::Label::new(RichText::new(e).color(BAD))
                                .wrap()
                                .selectable(true),
                        );
                    });
                }
            }
        }
        ui.add_space(8.0);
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
            match &done {
                None => {
                    if ui::button(ui, "Stop").clicked() {
                        inst.stop();
                    }
                }
                Some(Ok(())) => {
                    if ui::button(ui, "Open folder").clicked() {
                        setup::open_folder(Path::new(self.location.trim()));
                    }
                }
                Some(Err(_)) => back = ui::button(ui, "Back").clicked(),
            }
        });
        if self.show_log {
            ui::log_box(ui, &log, 230.0);
        }
        if back {
            self.installer = None;
            self.check_tools();
            let ctx = ui.ctx().clone();
            self.location_changed(&ctx);
        }
    }
}

fn line(ui: &mut Ui, s: Sign, text: &str, color: egui::Color32) {
    ui.horizontal_top(|ui| {
        ui::sign(ui, s);
        ui.add(egui::Label::new(RichText::new(text).color(color)).wrap());
    });
}

/// Long paths lose their middle, not their end.
fn elide(s: &str, max: usize) -> String {
    let c: Vec<char> = s.chars().collect();
    if c.len() <= max {
        return s.to_string();
    }
    let head = max / 3;
    let tail = max - head - 3;
    format!(
        "{}...{}",
        c[..head].iter().collect::<String>(),
        c[c.len() - tail..].iter().collect::<String>()
    )
}

/// An empty folder or an earlier installation is used as it is; otherwise a folder inside it.
fn inside(p: PathBuf, product: &str) -> PathBuf {
    let empty = std::fs::read_dir(&p)
        .map(|mut r| r.next().is_none())
        .unwrap_or(true);
    if empty || p.join("installer").join("infamous.toml").is_file() {
        p
    } else {
        p.join(product)
    }
}

impl eframe::App for App {
    fn raw_input_hook(&mut self, _ctx: &egui::Context, raw: &mut egui::RawInput) {
        self.pad.feed(raw);
    }

    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        ui::set_accent(ctx, Karma::Disc);
        ui::track_input(ctx);
        if self.installer.is_none() {
            let dropped = ctx.input(|i| i.raw.dropped_files.first().and_then(|f| f.path.clone()));
            if let Some(p) = dropped {
                self.offer(p, ctx);
            }
        }
        let running = matches!(self.result(), Some(None));
        if ctx.input(|i| i.viewport().close_requested()) && running && !self.ask_close {
            ctx.send_viewport_cmd(ViewportCommand::CancelClose);
            self.ask_close = true;
        }
        let a = ui::accent(ctx);
        egui::CentralPanel::default()
            .frame(egui::Frame::none())
            .show(ctx, |ui| {
                let r = ui.max_rect();
                self.art.paint(ctx, ui.painter(), r, a);
                self.strike.paint(ctx, ui.painter(), r, a);
                self.column(ui, r);
                ui::page(ui, r, 1.0, |ui| {
                    if self.installer.is_some() {
                        self.progress(ui);
                    } else {
                        egui::ScrollArea::vertical()
                            .auto_shrink([false, false])
                            .show(ui, |ui| self.choices(ui));
                    }
                });
                if ctx.input(|i| !i.raw.hovered_files.is_empty()) && self.installer.is_none() {
                    ui.painter()
                        .rect_stroke(r.shrink(6.0), 0.0, egui::Stroke::new(4.0_f32, a));
                }
                ui::window_buttons(ui, r);
            });
        if self.ask_close && running {
            egui::Window::new("Stop?")
                .id(Id::new("stop"))
                .title_bar(false)
                .resizable(false)
                .anchor(egui::Align2::CENTER_CENTER, vec2(0.0, 0.0))
                .frame(egui::Frame::window(&ctx.style()).inner_margin(24.0))
                .show(ctx, |ui| {
                    ui.set_width(380.0);
                    ui::section(ui, "Stop and close?");
                    ui.add(egui::Label::new("The game is not finished. The next time, Setup continues where it stopped.").wrap());
                    ui.add_space(6.0);
                    ui.horizontal(|ui| {
                        if ui::action(ui, "Keep going").clicked() {
                            self.ask_close = false;
                        }
                        if ui::button(ui, "Stop and close").clicked() {
                            if let Some(i) = &self.installer {
                                i.stop();
                            }
                            ctx.send_viewport_cmd(ViewportCommand::Close);
                        }
                    });
                });
        } else {
            self.ask_close = false;
        }
        #[cfg(feature = "shots")]
        ui::shot(ctx, &mut self.frames);
    }
}

fn main() {
    util::repair_path();
    if let Err(e) = eframe::run_native(
        "Restrike Setup",
        ui::options("Restrike Setup"),
        Box::new(|cc| Ok(Box::new(App::new(cc)))),
    ) {
        ui::message(&format!(
            "The Setup window could not open ({e}).\n\nUpdate your graphics driver and try again."
        ));
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn long_paths_keep_their_end() {
        assert_eq!(elide("short", 20), "short");
        let e = elide(&format!("D:\\{}\\game.iso", "x".repeat(200)), 60);
        assert_eq!(e.chars().count(), 60);
        assert!(e.starts_with("D:\\") && e.ends_with("game.iso"));
    }

    #[test]
    fn picking_a_full_folder_makes_one_inside() {
        let d = std::env::temp_dir().join(format!("restrike-inside-{}", std::process::id()));
        std::fs::create_dir_all(d.join("empty")).unwrap();
        assert_eq!(inside(d.join("empty"), "Restrike"), d.join("empty"));
        assert_eq!(inside(d.clone(), "Restrike"), d.join("Restrike"));
        std::fs::create_dir_all(d.join("installer")).unwrap();
        std::fs::write(d.join("installer/infamous.toml"), "").unwrap();
        assert_eq!(inside(d.clone(), "Restrike"), d);
        let _ = std::fs::remove_dir_all(&d);
    }
}
