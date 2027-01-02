//! Starting an installed game (`installer/launch.txt`) and its settings (`settings.ini`). No GUI code here;
//! `src/bin/infamous-launch.rs` draws the pages.

use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

fn resolve(root: &Path, p: &str) -> PathBuf {
    let pb = PathBuf::from(p);
    if pb.is_absolute() {
        pb
    } else {
        p.split('/')
            .filter(|s| !s.is_empty())
            .fold(root.to_path_buf(), |a, s| a.join(s))
    }
}

pub struct Launch {
    pub root: PathBuf,
    pub exe: PathBuf,
    pub cwd: PathBuf,
    args: Vec<PathBuf>,
    env: Vec<(String, String)>,
    out: Option<String>,
    err: Option<String>,
    /// `--settings-only`: Play just saves and returns to the calling script.
    pub settings_only: bool,
}

impl Launch {
    /// The install in `root` (`installer/launch.txt`).
    pub fn load(root: &Path) -> Result<Self, String> {
        let root = root.to_path_buf();
        let cfg = root.join("installer").join("launch.txt");
        let txt = std::fs::read_to_string(&cfg).map_err(|_| {
            if crate::managed::is(&root) {
                "The game has not been built yet. This is the download for RecompLauncher: install Restrike there and press Set Up.\n\nWithout RecompLauncher, use Restrike-Setup.exe.".to_string()
            } else {
                "The game has not been built yet. Run Restrike Setup first.".to_string()
            }
        })?;
        let (mut exe, mut cwd, mut out, mut err) = (None, None, None, None);
        let mut args = Vec::new();
        let mut env = Vec::new();
        for line in txt.lines() {
            let line = line.trim_end();
            if line.starts_with('#') || line.is_empty() {
                continue;
            }
            let Some((k, v)) = line.split_once('=') else {
                continue;
            };
            match k {
                "exe" => exe = Some(resolve(&root, v)),
                "cwd" => cwd = Some(resolve(&root, v)),
                "arg" => args.push(resolve(&root, v)),
                "stdout" => out = Some(v.to_string()),
                "stderr" => err = Some(v.to_string()),
                "env" => {
                    if let Some((a, b)) = v.split_once('=') {
                        env.push((a.to_string(), b.to_string()));
                    }
                }
                // a folder of this install
                "envpath" => {
                    if let Some((a, b)) = v.split_once('=') {
                        let p = resolve(&root, b);
                        env.push((a.to_string(), p.to_string_lossy().into_owned()));
                    }
                }
                _ => {}
            }
        }
        let exe = exe.ok_or("launch.txt names no game executable")?;
        let cwd = cwd.unwrap_or_else(|| root.clone());
        if crate::managed::is(&root) {
            // The console's hard disk. Without this it is in the game folder, which can be the player's own copy.
            env.push(crate::managed::hard_disk(&cwd));
        }
        Ok(Self {
            root,
            exe,
            cwd,
            args,
            env,
            out,
            err,
            settings_only: false,
        })
    }

    /// `--settings-only --cwd <dir> --exe <exe>` (dev scripts).
    pub fn from_args(args: &[String]) -> Result<Self, String> {
        let get = |name: &str| {
            args.iter()
                .position(|a| a == name)
                .and_then(|i| args.get(i + 1))
                .map(|v| PathBuf::from(v.trim_end_matches(['\\', '/'])))
        };
        let cwd = match get("--cwd") {
            Some(d) => d,
            None => std::env::current_dir().map_err(|e| e.to_string())?,
        };
        let exe = get("--exe").unwrap_or_default();
        let root = std::env::current_exe()
            .ok()
            .and_then(|p| p.parent().map(Path::to_path_buf))
            .unwrap_or_else(|| cwd.clone());
        Ok(Self {
            root,
            exe,
            cwd,
            args: Vec::new(),
            env: Vec::new(),
            out: None,
            err: None,
            settings_only: true,
        })
    }

    /// The picture on the player's own copy of the game: the launcher's background.
    pub fn disc_art(&self) -> Option<PathBuf> {
        let p = self.content_dir()?.join("PIC1.PNG");
        p.is_file().then_some(p)
    }

    /// The game's PS3_GAME folder.
    fn content_dir(&self) -> Option<PathBuf> {
        if let Some((_, d)) = self.env.iter().find(|(k, _)| k == "PS3_VFS_ROOT") {
            return Some(Path::new(d).join("PS3_GAME"));
        }
        let elf = self.args.first()?; // .../PS3_GAME/USRDIR/EBOOT.elf
        Some(elf.parent()?.parent()?.to_path_buf())
    }

    /// The title id of the game this install was made from.
    pub fn title_id(&self) -> Option<String> {
        let sfo = self.content_dir()?.join("PARAM.SFO");
        crate::game::read_sfo(&sfo).ok()?.remove("TITLE_ID")
    }

    /// `game` on the console's hard disk: `PS3_HDD0_ROOT` if set, else it is in the game folder.
    pub fn hdd_games(&self) -> Option<PathBuf> {
        match self.env_value("PS3_HDD0_ROOT") {
            Some(d) => Some(Path::new(&d).join("game")),
            None => Some(self.content_dir()?.parent()?.join("game")),
        }
    }

    /// Where the exe-feature cache goes: the installer folder of an install, else next to the game's settings.
    pub fn cache_path(&self) -> PathBuf {
        if self.settings_only {
            self.cwd.join("launcher-features.txt")
        } else {
            self.root.join("installer").join("launcher-features.txt")
        }
    }

    pub fn env_value(&self, key: &str) -> Option<String> {
        self.env
            .iter()
            .rev()
            .find(|(k, _)| k == key)
            .map(|(_, v)| v.clone())
            .or_else(|| std::env::var(key).ok())
    }

    /// `settings.ini` lives in the game's working folder (the in-game menu writes it there too).
    pub fn settings_path(&self) -> PathBuf {
        self.cwd.join("settings.ini")
    }

    pub fn start(&self) -> Result<(), String> {
        self.spawn().map(|_| ())
    }

    /// Start the game and stay until it is closed; its exit code.
    pub fn run(&self) -> Result<i32, String> {
        let st = self.spawn()?.wait().map_err(|e| e.to_string())?;
        Ok(st.code().unwrap_or(-1))
    }

    fn spawn(&self) -> Result<std::process::Child, String> {
        if !self.exe.is_file() {
            return Err(format!(
                "{} is missing. Use Updates > Repair to build the game again.",
                self.exe.display()
            ));
        }
        let mut c = Command::new(&self.exe);
        c.args(&self.args)
            .current_dir(&self.cwd)
            .envs(self.env.iter().cloned())
            .stdin(Stdio::null());
        // The previous run's log is kept as <name>.prev.log (play.err.prev.log): a player who hits a problem
        // usually restarts the game before sending the log, and File::create would have emptied it.
        for n in [&self.out, &self.err].into_iter().flatten() {
            if let Some(d) = resolve(&self.cwd, n).parent() {
                let _ = std::fs::create_dir_all(d);
            }
        }
        let open = |name: &Option<String>| -> Stdio {
            match name
                .as_deref()
                .map(|n| resolve(&self.cwd, n))
                .and_then(|p| {
                    if p.is_file() {
                        let prev = p.with_extension("prev.log");
                        let _ = std::fs::remove_file(&prev);
                        let _ = std::fs::rename(&p, &prev);
                    }
                    std::fs::File::create(p).ok()
                }) {
                Some(f) => Stdio::from(f),
                None => Stdio::null(),
            }
        };
        c.stdout(open(&self.out)).stderr(open(&self.err));
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
        }
        c.spawn()
            .map_err(|e| format!("Could not start {}: {e}", self.exe.display()))
    }
}

// ---- the settings (same table as the in-game menu: ps3recomp/libs/video/rsx_ui_overlay.c) -----

pub struct Row {
    pub key: &'static str,
    pub label: &'static str,
    /// Tooltip.
    pub hint: &'static str,
    pub vals: &'static [&'static str],
    pub names: &'static [&'static str],
    /// Shown when neither settings.ini nor the launcher sets the key (menu_init's built-in default).
    pub fallback: usize,
}

const DISPLAY: &[Row] = &[
    Row {
        key: "FULLSCREEN",
        label: "Display Mode",
        hint: "Also switchable in game with F11.",
        vals: &["0", "1"],
        names: &["Windowed", "Fullscreen"],
        fallback: 1,
    },
    Row {
        key: "RES_SCALE",
        label: "Resolution",
        hint: "How sharp the game is drawn. Higher needs a faster graphics card.",
        vals: &["1", "1.5", "2", "2.5", "3"],
        names: &["720p", "1080p", "1440p", "1800p", "2160p (4K)"],
        fallback: 0,
    },
    Row {
        key: "ASPECT_RATIO",
        label: "Aspect Ratio (experimental)",
        hint: "Not played through on real screens of these shapes yet. Wider shows more at the sides, higher more above and below.",
        vals: &["5:4", "4:3", "3:2", "16:10", "16:9", "21:9", "32:9"],
        names: &["5:4", "4:3", "3:2", "16:10", "16:9 (original)", "21:9", "32:9"],
        fallback: 4,
    },
    Row {
        key: "UW_HUD",
        label: "HUD Position",
        hint: "Where health, map and texts go when Aspect Ratio is not 16:9.",
        vals: &["1", "2", "0"],
        names: &["Centered", "Screen Edges", "Stretched"],
        fallback: 0,
    },
    Row {
        key: "PRESENT_VSYNC",
        label: "V-Sync",
        hint: "On removes tearing. Off reacts a little faster.",
        vals: &["0", "1"],
        names: &["Off", "On"],
        fallback: 0,
    },
    Row {
        key: "BACK_BUFFERS",
        label: "Buffering",
        hint: "Double can be a little more responsive with V-Sync on; triple is usually smoother.",
        vals: &["3", "2"],
        names: &["Triple", "Double"],
        fallback: 0,
    },
    Row {
        key: "UI_FPS_CAP",
        label: "Frame Rate Limit",
        hint: "A steady limit can feel smoother than a changing rate.",
        vals: &[
            "0", "240", "200", "180", "165", "144", "120", "100", "90", "82", "72", "60", "50",
            "45", "40", "30",
        ],
        names: &[
            "Off", "240 FPS", "200 FPS", "180 FPS", "165 FPS", "144 FPS", "120 FPS", "100 FPS",
            "90 FPS", "82 FPS", "72 FPS", "60 FPS", "50 FPS", "45 FPS", "40 FPS", "30 FPS",
        ],
        fallback: 0,
    },
    Row {
        key: "COLOR_BRIGHT",
        label: "Brightness",
        hint: "Makes midtones brighter or darker while keeping black and white in place.",
        vals: COLOR_VALS,
        names: COLOR_NAMES,
        fallback: 10,
    },
    Row {
        key: "COLOR_CONTRAST",
        label: "Contrast",
        hint: "Strengthens or softens the difference between dark and bright areas.",
        vals: COLOR_VALS,
        names: COLOR_NAMES,
        fallback: 10,
    },
    Row {
        key: "COLOR_SAT",
        label: "Saturation",
        hint: "Makes colours stronger or more muted.",
        vals: COLOR_VALS,
        names: COLOR_NAMES,
        fallback: 10,
    },
    Row {
        key: "LOW_LATENCY",
        label: "Low Latency",
        hint: "Starts each frame as late as possible, so the picture follows the controller sooner. \
               The Reflex choices need an NVIDIA card; on others they work like On.",
        vals: &["0", "1", "2", "3"],
        names: &["Off", "On", "On + NVIDIA Reflex", "On + Reflex Boost"],
        fallback: 0,
    },
    Row {
        key: "MEM_FULL",
        label: "Graphics Memory",
        hint: "As Needed takes memory when a scene needs it; the first time in a heavy place that can stutter for a moment. Reserved takes enough for the heaviest places at once.",
        vals: &["0", "1"],
        names: &["As Needed", "Reserved"],
        fallback: 0,
    },
];

const AA_ROW: Row = Row {
    key: "AA_MODE",
    label: "Anti-Aliasing",
    hint:
        "Post-process anti-aliasing for any GPU. FXAA is fastest; SMAA is sharper with no ghosting.",
    vals: &["off", "fxaa", "smaa_medium", "smaa_high", "smaa_ultra"],
    names: &["Off", "FXAA", "SMAA Medium", "SMAA High", "SMAA Ultra"],
    fallback: 0,
};
const DLSS_ROW: Row = Row {
    key: "DLSS_UP",
    label: "NVIDIA DLSS",
    hint: "DLAA or upscaling for NVIDIA RTX cards. Locks Anti-Aliasing and FSR while active.",
    vals: &["off", "dlaa", "quality", "balanced", "performance"],
    names: &["Off", "DLAA", "Quality", "Balanced", "Performance"],
    fallback: 0,
};
const FSR_ROW: Row = Row {
    key: "FSR_UP",
    label: "AMD FSR 3 / 4",
    hint: "Native AA or upscaling for any modern GPU (FSR 4 on supported AMD GPUs, FSR 3.1 elsewhere). Locks Anti-Aliasing and DLSS while active.",
    vals: &["off", "native", "quality", "balanced", "performance"],
    names: &["Off", "Native AA", "Quality", "Balanced", "Performance"],
    fallback: 0,
};

const QUALITY: &[Row] = &[
    Row {
        key: "SHADOWS",
        label: "Shadows",
        hint: "Off puts everything in full light. Only for comparing or very weak graphics cards.",
        vals: &["1", "0"],
        names: &["On", "Off"],
        fallback: 0,
    },
    Row {
        key: "SHADOW_RES",
        label: "Shadow Quality",
        hint: "Finer shadows: thin things like power lines keep theirs. Costs graphics card time.",
        vals: &["1024", "2048", "4096"],
        names: &["Original", "High", "Very High"],
        fallback: 0,
    },
    Row {
        key: "SHADOW_DIST",
        label: "Shadow Distance",
        hint: "Sharper shadows reach further out. The nearer ones get coarser by the same factor, so raise Shadow Quality too. Costs CPU time.",
        vals: &["1", "1.5", "2", "3"],
        names: &["Original", "1.5x", "2x", "3x"],
        fallback: 0,
    },
    Row {
        key: "AMBIENT_OCC",
        label: "Ambient Occlusion",
        hint: "Soft shade in corners and where things touch. High is finest and costs the most graphics card time.",
        vals: &["off", "low", "medium", "high"],
        names: &["Off (original)", "Low", "Medium", "High"],
        fallback: 0,
    },
    Row {
        key: "BOUNCE_LIGHT",
        label: "Bounced Light",
        hint: "Lit things and signs cast their colour on what is near them. Looks best with Ambient Occlusion. Costs graphics card time.",
        vals: &["off", "low", "medium", "high"],
        names: &["Off (original)", "Low", "Medium", "High"],
        fallback: 0,
    },
    Row {
        key: "SUN_GLOW",
        label: "Sun Glow",
        hint: "The sky shines past the edges of buildings when you look towards the sun. Costs a little graphics card time.",
        vals: &["off", "low", "high"],
        names: &["Off (original)", "Low", "High"],
        fallback: 0,
    },
    Row {
        key: "DIST_BLUR",
        label: "Distance Blur",
        hint: "No Haze keeps the far blur but not the glow it puts around nearer things. Off shows the distance sharp, objects popping in too.",
        vals: &["game", "nohaze", "off"],
        names: &["Original", "No Haze", "Off"],
        fallback: 0,
    },
    Row {
        key: "DIST_FOG",
        label: "Distance Fog",
        hint: "Off shows the far city clearly. You also see where it ends: objects popping in and a hard line on the water.",
        vals: &["1", "0"],
        names: &["On (original)", "Off"],
        fallback: 0,
    },
    Row {
        key: "COLOR_FILTER",
        label: "Colour Filter",
        hint: "Off keeps full colour instead of the washed-out look, which grows stronger with distance.",
        vals: &["1", "0"],
        names: &["On (original)", "Off"],
        fallback: 0,
    },
    Row {
        key: "FIRE_RES",
        label: "Fire and Smoke",
        hint: "How finely fire, smoke and explosions are drawn. Original looks blocky above 720p. Very High costs graphics card time close to big fires.",
        vals: &["0", "1", "2"],
        names: &["Original", "High", "Very High"],
        fallback: 1,
    },
    Row {
        key: "BLOOM",
        label: "Bloom",
        hint: "Off removes the glow around lamps, signs and other bright things. The night looks cleaner, above all on OLED screens.",
        vals: &["1", "0"],
        names: &["On (original)", "Off"],
        fallback: 0,
    },
    Row {
        key: "CUTSCENE_BARS",
        label: "Cutscene Black Bars",
        hint: "Off removes the black strips at the top and bottom of cutscenes. You may see things that were meant to be hidden.",
        vals: &["1", "0"],
        names: &["On (original)", "Off"],
        fallback: 0,
    },
    Row {
        key: "TEX_ANISO",
        label: "Texture Filter",
        hint: "Sharper ground and walls seen at a flat angle.",
        vals: &["-1", "0", "4", "8", "16"],
        names: &["Game Default", "Bilinear", "Anisotropic 4x", "Anisotropic 8x", "Anisotropic 16x"],
        fallback: 0,
    },
    Row {
        key: "TEX_MIPS",
        label: "Mipmaps",
        hint: "Off = distant surfaces shimmer. Only for comparing.",
        vals: &["1", "0"],
        names: &["On", "Off"],
        fallback: 0,
    },
    Row {
        key: "LOD_CLASS_SCALE",
        label: "Detail Distance",
        hint: "How far away things keep their full detail, within the city blocks loaded in detail (see Detailed City Blocks). Costs CPU time.",
        vals: &["1", "1.25", "1.5", "2", "2.5", "3"],
        names: &["Original", "1.25x", "1.5x (default)", "2x", "2.5x", "3x"],
        fallback: 2,
    },
    Row {
        key: "BLOCK_SLOTS",
        label: "Detailed City Blocks",
        hint: "How many city blocks around you are loaded in full. The others are blurry stand-ins. Best with Detail Distance 2x or more. Costs CPU time, most of all high up.",
        vals: &["8", "10", "12", "16"],
        names: &["8 (original)", "10", "12", "16"],
        fallback: 0,
    },
    Row {
        key: "MAP_ICONS",
        label: "Map Icons",
        hint: "The symbols on the map and minimap. Redrawn: sharper above 720p, the same look.",
        vals: &["1", "0"],
        names: &["Redrawn", "Original"],
        fallback: 0,
    },
    Row {
        key: "HIDE_LAST",
        label: "Skip Covered Scenery",
        hint: "Scenery that stands fully behind buildings is not drawn. Saves CPU time.",
        vals: &["1", "0"],
        names: &["On", "Off (original)"],
        fallback: 0,
    },
    Row {
        key: "LOD_SHADOW_ORIG",
        label: "Detail Distance in Shadows",
        hint: "Same as Picture: shadows are cast by the detailed models as far out as you see them. Costs CPU time.",
        vals: &["1", "0"],
        names: &["Original", "Same as Picture"],
        fallback: 0,
    },
    Row {
        key: "CAR_PARK_SCALE",
        label: "Parked Car Distance",
        hint: "How far away parked cars appear and vanish.",
        vals: &["1", "1.5", "2", "3"],
        names: &["Original", "1.5x", "2x", "3x"],
        fallback: 0,
    },
    Row {
        key: "ANIM_LOD",
        label: "Crowd Animation",
        hint: "Every 2nd Frame: simple characters move at half the frame rate. Saves CPU time.",
        vals: &["0", "1"],
        names: &["Every Frame", "Every 2nd Frame"],
        fallback: 0,
    },
    Row {
        key: "ADAPT_LOD",
        label: "Dynamic Detail",
        hint: "Brings the detail distance down towards the original while the game runs below 60 FPS.",
        vals: &["0", "1"],
        names: &["Off", "Below 60 FPS"],
        fallback: 0,
    },
];

const CONTROLS: &[Row] = &[
    Row {
        key: "PAD_MOUSE_FOLLOW",
        label: "Camera Follows Cole",
        hint: "The view turns back by itself while Cole moves and after aiming. Off: it stays where you left it. Mouse: needs Native mouse look.",
        vals: &["1", "0"],
        names: &["On (original)", "Off"],
        fallback: 0,
    },
    Row {
        key: "AIM_DOT",
        label: "Aiming Circle",
        hint: "What you see in the middle while you aim.",
        vals: &["0", "1"],
        names: &["Circle (original)", "Small Dot"],
        fallback: 0,
    },
    Row {
        key: "KBM_GLYPHS",
        label: "Button Prompts",
        hint: "Automatic follows whichever device you used last.",
        vals: &["1", "0", "2"],
        names: &["Automatic", "Controller", "Keyboard & Mouse"],
        fallback: 0,
    },
    Row {
        key: "PAD_ICONS",
        label: "Controller Icons",
        hint: "The look of the controller buttons. Automatic follows the controller in use. Drawn for this version, not official icons. Button mods are prioritized.",
        vals: &["auto", "original", "ds3", "ds4", "ds5", "x360", "xone", "xser", "swpro"],
        names: &[
            "Automatic",
            "Original (PS3)",
            "DualShock 3",
            "DualShock 4",
            "DualSense",
            "Xbox 360",
            "Xbox One",
            "Xbox Series",
            "Switch Pro",
        ],
        fallback: 0,
    },
    Row {
        key: "PAD_CROSS",
        label: "Black Cross Behind Buttons",
        hint: "The faint black cross behind the four buttons while you play. Always shown with the Original (PS3) icons.",
        vals: &["0", "1"],
        names: &["Hidden", "Shown (original)"],
        fallback: 0,
    },
    Row {
        key: "PAD_SWAP_TRIGGERS",
        label: "Aim and Shoot",
        hint: "Triggers aim and shoot; what they did moves to L1 and R1. The button pictures follow. Controller only.",
        vals: &["0", "1"],
        names: &["L1 / R1 (original)", "L2 / R2 (triggers)"],
        fallback: 0,
    },
    Row {
        key: "PAD_RUMBLE",
        label: "Vibration",
        hint: "Off stops the controller from vibrating.",
        vals: &["1", "0"],
        names: &["On", "Off"],
        fallback: 0,
    },
    Row {
        key: "PAD_MOUSE_NATIVE",
        label: "Mouse Look",
        hint: "Native: the view follows your hand exactly. Stick: the mouse works like a controller stick.",
        vals: &["1", "0"],
        names: &["Native", "Stick"],
        fallback: 0,
    },
    Row {
        key: "PAD_MOUSE_LOOK",
        label: "Mouse Speed",
        hint: "How far the view turns when you move the mouse.",
        vals: &[
            "10", "15", "20", "25", "30", "40", "50", "60", "70", "80", "90", "100", "110",
            "125", "150", "175", "200", "250", "300", "400", "500", "600", "800", "1000",
        ],
        names: &[
            "10%", "15%", "20%", "25%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%",
            "110%", "125%", "150%", "175%", "200%", "250%", "300%", "400%", "500%", "600%",
            "800%", "1000%",
        ],
        fallback: 11,
    },
    Row {
        key: "PAD_MOUSE_AIM",
        label: "Aim Mouse Speed",
        hint: "The same while you aim.",
        vals: &[
            "10", "15", "20", "25", "30", "40", "50", "60", "70", "80", "90", "100", "110",
            "125", "150", "175", "200", "250", "300", "400", "500", "600", "800", "1000",
        ],
        names: &[
            "10%", "15%", "20%", "25%", "30%", "40%", "50%", "60%", "70%", "80%", "90%", "100%",
            "110%", "125%", "150%", "175%", "200%", "250%", "300%", "400%", "500%", "600%",
            "800%", "1000%",
        ],
        fallback: 11,
    },
    Row {
        key: "PAD_MOUSE_INVERT_Y",
        label: "Invert Mouse Y",
        hint: "Move the mouse up to look down.",
        vals: &["0", "1"],
        names: &["Off", "On"],
        fallback: 0,
    },
    Row {
        key: "PAD_RUN_DEFAULT",
        label: "Default Movement",
        hint: "Keyboard: hold Shift for the other speed.",
        vals: &["0", "1"],
        names: &["Walk (Shift: Run)", "Run (Shift: Walk)"],
        fallback: 0,
    },
    Row {
        key: "PAD_DZ_RIGHT",
        label: "Camera Stick Dead Zone",
        hint: "How far the camera stick moves before the game reacts.",
        vals: PERCENT,
        names: DEAD_ZONE,
        fallback: 7,
    },
    Row {
        key: "PAD_DZ_LEFT",
        label: "Move Stick Dead Zone",
        hint: "How far the movement stick moves before the game reacts.",
        vals: PERCENT,
        names: DEAD_ZONE,
        fallback: 7,
    },
    Row {
        key: "PAD_CAM_ACCEL",
        label: "Camera Acceleration",
        hint: "How much the camera speeds up while you hold the stick.",
        vals: PERCENT,
        names: ACCEL,
        fallback: 0,
    },
    Row {
        key: "PAD_PORT_DZ",
        label: "Extra Dead Zone",
        hint: "The original port's own 24% dead zone on top of the game's.",
        vals: &["0", "1"],
        names: &["Off", "On (24%)"],
        fallback: 0,
    },
];

const PERCENT: &[&str] = &[
    "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75",
    "80", "85", "90", "95", "100",
];
const DEAD_ZONE: &[&str] = &[
    "0% (none)",
    "5%",
    "10%",
    "15%",
    "20%",
    "25%",
    "30%",
    "35% (original)",
    "40%",
    "45%",
    "50%",
    "55%",
    "60%",
    "65%",
    "70%",
    "75%",
    "80%",
    "85%",
    "90%",
    "95%",
    "100%",
];
const ACCEL: &[&str] = &[
    "Off",
    "5%",
    "10%",
    "15%",
    "20%",
    "25%",
    "30%",
    "35%",
    "40%",
    "45%",
    "50%",
    "55%",
    "60%",
    "65%",
    "70%",
    "75%",
    "80%",
    "85%",
    "90%",
    "95%",
    "100% (original)",
];
const COLOR_VALS: &[&str] = &[
    "50", "55", "60", "65", "70", "75", "80", "85", "90", "95", "100", "105", "110", "115", "120",
    "125", "130", "135", "140", "145", "150",
];
const COLOR_NAMES: &[&str] = &[
    "50%",
    "55%",
    "60%",
    "65%",
    "70%",
    "75%",
    "80%",
    "85%",
    "90%",
    "95%",
    "100% (original)",
    "105%",
    "110%",
    "115%",
    "120%",
    "125%",
    "130%",
    "135%",
    "140%",
    "145%",
    "150%",
];

const VOLUME: &[&str] = &[
    "Muted", "5%", "10%", "15%", "20%", "25%", "30%", "35%", "40%", "45%", "50%", "55%", "60%",
    "65%", "70%", "75%", "80%", "85%", "90%", "95%", "100%",
];

const GAME: &[Row] = &[
    Row {
        key: "PS3_LANG",
        label: "Language",
        hint: "Dialogue, subtitles and HUD. Korean and Chinese are text only.",
        vals: &[
            "english",
            "british",
            "french",
            "german",
            "italian",
            "spanish",
            "dutch",
            "polish",
            "portuguese",
            "russian",
            "korean",
            "chinese_t",
        ],
        names: &[
            "English (US)",
            "English (UK)",
            "French",
            "German",
            "Italian",
            "Spanish",
            "Dutch",
            "Polish",
            "Portuguese",
            "Russian",
            "Korean (text)",
            "Chinese (text)",
        ],
        fallback: 0,
    },
    Row {
        key: "ROLL_SMOOTH",
        label: "Forward Roll",
        hint: "Smoothed softens the jump at the end of the forward roll and lowers the raised right arm.",
        vals: &["1", "0"],
        names: &["Smoothed", "Original"],
        fallback: 0,
    },
    Row {
        key: "TV_PIP",
        label: "TV Broadcasts",
        hint: "Story broadcasts (news and TV Jacker) play in the top right corner while they run on a TV nearby. Ads and cartoons stay on the TVs.",
        vals: &["1", "0"],
        names: &["Top Right Corner", "Only on TVs (original)"],
        fallback: 0,
    },
    Row {
        key: "JUMP_HZ",
        label: "Parkour Grab Search",
        hint: "How often the game looks for something to grab or land on while Cole is in the air. Fewer searches save CPU time in jumps. The PS3 did it about 30 times a second.",
        vals: &["0", "30", "45", "60", "90", "120"],
        names: &["Every Frame", "30 per Second", "45 per Second", "60 per Second", "90 per Second", "120 per Second"],
        fallback: 0,
    },
    Row {
        key: "SKIP_INTRO",
        label: "Skip Intro",
        hint: "Skips the logo movies and the autosave notice.",
        vals: &["0", "1"],
        names: &["Off", "On"],
        fallback: 0,
    },
    Row {
        key: "AUTOSAVES",
        label: "Autosaves Kept",
        hint: "How many older autosaves you can go back to in Load Game.",
        vals: &["10", "0", "5", "25", "50"],
        names: &["10", "Newest Only", "5", "25", "50"],
        fallback: 0,
    },
    Row {
        key: "PHOTO_KEY",
        label: "Photo Mode",
        hint: "Stops the world and lets you fly the camera, without the HUD, with filters and frames. This key opens it, or View + A on a controller (Select + Cross).",
        vals: &["F2", "F3", "F4", "F5", "F9", "off"],
        names: &["F2", "F3", "F4", "F5", "F9", "Off"],
        fallback: 0,
    },
    Row {
        key: "CHEATS",
        label: "Cheats",
        hint: "Lets you open the cheats while you play: F10, or View + X on a controller (Select + Square).",
        vals: &["0", "1"],
        names: &["Off", "On"],
        fallback: 0,
    },
    Row {
        key: "START_HINT",
        label: "Key Hints at Start",
        hint: "Shows the keys or buttons for the menus for a few seconds when you start playing.",
        vals: &["1", "0"],
        names: &["On", "Off"],
        fallback: 0,
    },
    Row {
        key: "TEST_KEYS",
        label: "Test Keys (F2 to F9)",
        hint: "Extra keys for finding problems in the game. Leave this off to play.",
        vals: &["0", "1"],
        names: &["Off", "On"],
        fallback: 0,
    },
    Row {
        key: "AUDIO_VOLUME",
        label: "Master Volume",
        hint: "Overall game volume.",
        vals: PERCENT,
        names: VOLUME,
        fallback: 20,
    },
    Row {
        key: "AUDIO_STEADY",
        label: "Steady Sound",
        hint: "When a big fight is too much for the processor, the sound plays a little slower instead of breaking up into a buzz.",
        vals: &["1", "0"],
        names: &["On", "Off"],
        fallback: 0,
    },
];

/// Order the in-game menu writes the keys in.
const INI_ORDER: &[&str] = &[
    "FULLSCREEN",
    "RES_SCALE",
    "ASPECT_RATIO",
    "UW_HUD",
    "AA_MODE",
    "DLSS_UP",
    "FSR_UP",
    "PRESENT_VSYNC",
    "BACK_BUFFERS",
    "UI_FPS_CAP",
    "COLOR_BRIGHT",
    "COLOR_CONTRAST",
    "COLOR_SAT",
    "LOW_LATENCY",
    "MEM_FULL",
    "KBM_GLYPHS",
    "PAD_ICONS",
    "PAD_CROSS",
    "PAD_SWAP_TRIGGERS",
    "PAD_RUMBLE",
    "PAD_MOUSE_NATIVE",
    "PAD_MOUSE_LOOK",
    "PAD_MOUSE_AIM",
    "PAD_MOUSE_INVERT_Y",
    "PAD_MOUSE_FOLLOW",
    "AIM_DOT",
    "PAD_RUN_DEFAULT",
    "PAD_PORT_DZ",
    "PAD_DZ_RIGHT",
    "PAD_DZ_LEFT",
    "PAD_CAM_ACCEL",
    "SHADOWS",
    "SHADOW_RES",
    "SHADOW_DIST",
    "AMBIENT_OCC",
    "BOUNCE_LIGHT",
    "SUN_GLOW",
    "DIST_BLUR",
    "DIST_FOG",
    "COLOR_FILTER",
    "FIRE_RES",
    "BLOOM",
    "CUTSCENE_BARS",
    "TEX_ANISO",
    "TEX_MIPS",
    "LOD_CLASS_SCALE",
    "BLOCK_SLOTS",
    "MAP_ICONS",
    "TV_PIP",
    "HIDE_LAST",
    "LOD_SHADOW_ORIG",
    "CAR_PARK_SCALE",
    "ANIM_LOD",
    "ADAPT_LOD",
    "ROLL_SMOOTH",
    "JUMP_HZ",
    "SKIP_INTRO",
    "AUTOSAVES",
    "AUDIO_VOLUME",
    "AUDIO_STEADY",
    "PHOTO_KEY",
    "CHEATS",
    "START_HINT",
    "TEST_KEYS",
    "PS3_LANG",
];

impl Row {
    pub(crate) fn find(&self, v: &str) -> Option<usize> {
        let v = v.trim();
        if v.is_empty() {
            return None;
        }
        self.vals.iter().position(|x| *x == v).or_else(|| {
            if self.key == "RES_SCALE" {
                let f: f64 = v.parse().ok()?;
                self.vals
                    .iter()
                    .position(|x| (x.parse::<f64>().unwrap_or(-9.0) - f).abs() < 0.01)
            } else {
                None
            }
        })
    }
}

// ---- which upscaler rows this build has --------------------------------------------------------

/// The DLSS / FSR rows only exist in a game built with those SDKs; their menu labels are then
/// compiled into the exe, so look for them. Cached per exe (size + modified time).
#[derive(Clone, Copy, Default)]
pub struct Features {
    pub dlss: bool,
    pub fsr: bool,
}

fn exe_stamp(exe: &Path) -> Option<String> {
    let m = std::fs::metadata(exe).ok()?;
    let t = m
        .modified()
        .ok()?
        .duration_since(std::time::UNIX_EPOCH)
        .ok()?
        .as_secs();
    Some(format!("{} {}", m.len(), t))
}

pub fn scan_features(exe: &Path, cache: &Path) -> Features {
    let stamp = exe_stamp(exe);
    if let (Some(stamp), Ok(txt)) = (&stamp, std::fs::read_to_string(cache)) {
        let mut it = txt.lines();
        if it.next() == Some(stamp.as_str()) {
            let mut f = Features::default();
            for l in it {
                match l.trim() {
                    "dlss" => f.dlss = true,
                    "fsr" => f.fsr = true,
                    _ => {}
                }
            }
            return f;
        }
    }
    let mut f = Features::default();
    let needles: [&[u8]; 2] = [b"NVIDIA DLSS\0", b"AMD FSR 3 / 4\0"];
    if let Ok(mut file) = std::fs::File::open(exe) {
        use std::io::Read;
        let keep = 16usize;
        let mut buf = vec![0u8; 8 << 20];
        let mut have = 0usize;
        loop {
            let n = match file.read(&mut buf[have..]) {
                Ok(0) | Err(_) => break,
                Ok(n) => n,
            };
            let end = have + n;
            let hay = &buf[..end];
            for (i, nd) in needles.iter().enumerate() {
                let hit = if i == 0 { &mut f.dlss } else { &mut f.fsr };
                if !*hit {
                    *hit = hay.windows(nd.len()).any(|w| w == *nd);
                }
            }
            if f.dlss && f.fsr {
                break;
            }
            let tail = end.min(keep);
            buf.copy_within(end - tail..end, 0);
            have = tail;
        }
        if let Some(stamp) = stamp {
            let mut t = stamp;
            if f.dlss {
                t.push_str("\ndlss");
            }
            if f.fsr {
                t.push_str("\nfsr");
            }
            t.push('\n');
            let _ = std::fs::write(cache, t);
        }
    }
    f
}

// ---- settings model (shared by the window and the tests) ----------------------------------------

/// `UPSCALER`, the one setting versions before 1.2.2 had, as the rows that replaced it; rows that are there already count.
/// The game does the same (rsx_old_upscaler.h).
fn migrate_upscaler(ini: &mut BTreeMap<String, String>) {
    let Some(old) = ini.remove("UPSCALER") else {
        return;
    };
    if old.is_empty() || ini.contains_key("DLSS_UP") || ini.contains_key("FSR_UP") {
        return;
    }
    let quality = |q: &str| match q {
        "balanced" | "performance" => q.to_string(),
        _ => "quality".to_string(),
    };
    let off = || "off".to_string();
    let (dlss, fsr) = match old.split_once('_') {
        Some(("dlss", q)) => (quality(q), off()),
        Some(("fsr", "native")) => (off(), "native".to_string()),
        Some(("fsr" | "fsr1", q)) => (off(), quality(q)),
        _ if old == "dlaa" => (old.clone(), off()),
        _ => (off(), off()),
    };
    ini.insert("DLSS_UP".into(), dlss);
    ini.insert("FSR_UP".into(), fsr);
    if old == "smaa" {
        ini.insert("AA_MODE".into(), "smaa_high".into());
    }
}

/// Aim Mouse Speed of versions up to 1.6.0, as the per cent that turn the view as far (the game does the same: mouse_look.h).
const OLD_AIM: &[(&str, &str)] = &[
    ("3600", "40"),
    ("2800", "50"),
    ("2200", "60"),
    ("1600", "90"),
    ("1200", "125"),
    ("900", "150"),
    ("650", "100"),
    ("450", "300"),
    ("325", "400"),
    ("225", "600"),
    ("150", "1000"),
];

/// The old Mouse Speed is dropped: how far it turned the view depended on how fast the mouse moved.
fn migrate_mouse(ini: &mut BTreeMap<String, String>) {
    ini.remove("PAD_MOUSE_SPEED");
    let old = ini.remove("PAD_MOUSE_AIM_SPEED").unwrap_or_default();
    if let Some((_, new)) = OLD_AIM.iter().find(|o| o.0 == old) {
        ini.entry("PAD_MOUSE_AIM".into())
            .or_insert_with(|| new.to_string());
    }
}

/// The cached exe scan, if it matches the exe (instant); `None` means a scan is needed.
fn cached_features(exe: &Path, cache: &Path) -> Option<Features> {
    let stamp = exe_stamp(exe)?;
    let txt = std::fs::read_to_string(cache).ok()?;
    let mut it = txt.lines();
    if it.next() != Some(stamp.as_str()) {
        return None;
    }
    let mut f = Features::default();
    for l in it {
        match l.trim() {
            "dlss" => f.dlss = true,
            "fsr" => f.fsr = true,
            _ => {}
        }
    }
    Some(f)
}

/// The tabs of the in-game menu: Display = screen and picture size, Graphics = what is drawn and how.
fn groups(features: Option<Features>) -> Vec<(&'static str, Vec<&'static Row>)> {
    let (size, sync) = DISPLAY.split_at(2);
    let mut video: Vec<&'static Row> = size.iter().collect();
    video.push(&AA_ROW);
    if let Some(f) = features {
        if f.dlss {
            video.push(&DLSS_ROW);
        }
        if f.fsr {
            video.push(&FSR_ROW);
        }
    }
    video.extend(sync.iter());
    vec![
        ("Display", video),
        ("Graphics", QUALITY.iter().collect()),
        ("Controls", CONTROLS.iter().collect()),
        ("Game", GAME.iter().collect()),
    ]
}

/// Every setting any build of the game has.
pub fn all_rows() -> Vec<(&'static str, Vec<&'static Row>)> {
    groups(Some(Features {
        dlss: true,
        fsr: true,
    }))
}

pub struct State {
    pub launch: Launch,
    /// Values on disk in settings.ini (all keys, incl. ones the window doesn't show).
    ini: BTreeMap<String, String>,
    /// What the game would use right now for each shown key (index into the row's values).
    effective: BTreeMap<&'static str, usize>,
    cur: BTreeMap<&'static str, usize>,
    pub features: Option<Features>,
}

impl State {
    pub fn new(launch: Launch) -> Self {
        let mut ini: BTreeMap<String, String> = std::fs::read_to_string(launch.settings_path())
            .map(|t| {
                t.lines()
                    .filter(|l| !l.starts_with(';') && !l.starts_with('#'))
                    .filter_map(|l| l.split_once('='))
                    .map(|(k, v)| (k.trim().to_string(), v.trim().to_string()))
                    .collect()
            })
            .unwrap_or_default();
        migrate_upscaler(&mut ini);
        migrate_mouse(&mut ini);
        let features = cached_features(&launch.exe, &launch.cache_path());
        let mut s = Self {
            launch,
            ini,
            effective: BTreeMap::new(),
            cur: BTreeMap::new(),
            features,
        };
        s.sync_rows();
        s
    }

    pub fn set_features(&mut self, f: Features) {
        self.features = Some(f);
        self.sync_rows();
    }

    /// Groups of rows, in display order, with their headings.
    pub fn groups(&self) -> Vec<(&'static str, Vec<&'static Row>)> {
        groups(self.features)
    }

    fn rows(&self) -> Vec<&'static Row> {
        self.groups().into_iter().flat_map(|(_, r)| r).collect()
    }

    /// Choose value `i` of a row; `save` writes it.
    pub fn set(&mut self, r: &'static Row, i: usize) {
        self.cur.insert(r.key, i.min(r.vals.len() - 1));
    }

    /// A picture mod's switch (see mods.rs): on unless settings.ini or the launch file says 0, as in the game.
    pub fn mod_on(&self, key: &str) -> bool {
        let v = self
            .ini
            .get(key)
            .cloned()
            .or_else(|| self.launch.env_value(key));
        !v.is_some_and(|v| v.starts_with('0'))
    }

    pub fn set_mod(&mut self, key: &str, on: bool) -> Result<(), String> {
        let v = if on { "1" } else { "0" };
        let old = self.ini.insert(key.to_string(), v.to_string());
        self.save().inspect_err(|_| {
            match old {
                Some(o) => self.ini.insert(key.to_string(), o),
                None => self.ini.remove(key),
            };
        })
    }

    fn default_index(&self, r: &Row) -> usize {
        self.launch
            .env_value(r.key)
            .and_then(|v| r.find(&v))
            .unwrap_or(r.fallback)
    }

    fn sync_rows(&mut self) {
        for r in self.rows() {
            if self.effective.contains_key(r.key) {
                continue;
            }
            let k = self
                .ini
                .get(r.key)
                .and_then(|v| r.find(v))
                .unwrap_or_else(|| self.default_index(r));
            self.effective.insert(r.key, k);
            self.cur.insert(r.key, k);
        }
    }

    pub fn get(&self, r: &Row) -> usize {
        self.cur
            .get(r.key)
            .copied()
            .unwrap_or(r.fallback)
            .min(r.vals.len() - 1)
    }

    /// Whether a row is mutually excluded by another active upscaler setting.
    pub fn row_disabled(&self, key: &str) -> bool {
        let active = |k: &str| self.cur.get(k).copied().unwrap_or(0) != 0;
        match key {
            "DLSS_UP" => active("FSR_UP"),
            "FSR_UP" => active("DLSS_UP"),
            "AA_MODE" => active("DLSS_UP") || active("FSR_UP"),
            _ => false,
        }
    }

    pub fn dirty(&self) -> bool {
        self.cur
            .iter()
            .any(|(k, v)| self.effective.get(k) != Some(v))
    }

    pub fn save(&mut self) -> Result<(), String> {
        let rows: Vec<&'static Row> = self.rows();
        let mut vals = self.ini.clone();
        for (k, &i) in &self.cur {
            // Only what the player chose: a default that is written down would stay as it is when a
            // later version finds a better one.
            if !vals.contains_key(*k) && self.effective.get(k) == Some(&i) {
                continue;
            }
            if let Some(r) = rows.iter().find(|r| r.key == *k) {
                vals.insert(k.to_string(), r.vals[i.min(r.vals.len() - 1)].to_string());
            }
        }
        let mut t = String::from(
            "; inFamous recomp settings (written by the in-game Settings menu, F10). Loaded at startup; overrides the launcher.\n",
        );
        for k in INI_ORDER {
            if let Some(v) = vals.get(*k) {
                t.push_str(&format!("{k}={v}\n"));
            }
        }
        for (k, v) in &vals {
            if !INI_ORDER.contains(&k.as_str()) {
                t.push_str(&format!("{k}={v}\n"));
            }
        }
        std::fs::write(self.launch.settings_path(), t)
            .map_err(|e| format!("Could not save settings.ini: {e}"))?;
        self.ini = vals;
        self.effective = self.cur.clone();
        Ok(())
    }

    /// Back to the defaults, only for these rows (the page's, as in the game's menu).
    pub fn restore_defaults(&mut self, rows: &[&'static Row]) {
        for r in rows {
            let d = self.default_index(r);
            self.ini.remove(r.key);
            self.cur.insert(r.key, d);
            self.effective.insert(r.key, d);
        }
    }

    /// "1080p, no frame rate limit": the line under the Play button.
    pub fn summary(&self) -> String {
        let name = |k: &str| {
            self.rows()
                .into_iter()
                .find(|r| r.key == k)
                .map(|r| r.names[self.get(r)])
        };
        let mut parts = Vec::new();
        parts.extend(name("RES_SCALE").map(str::to_string));
        if let Some(n) = name("DLSS_UP").filter(|n| *n != "Off") {
            parts.push(if n == "DLAA" {
                "DLAA".to_string()
            } else {
                format!("DLSS {n}")
            });
        } else if let Some(n) = name("FSR_UP").filter(|n| *n != "Off") {
            parts.push(format!("FSR {n}"));
        } else if let Some(n) = name("AA_MODE").filter(|n| *n != "Off") {
            parts.push(n.to_string());
        }
        parts.extend(name("UI_FPS_CAP").map(|n| {
            if n == "Off" {
                "no frame rate limit".to_string()
            } else {
                format!("limited to {n}")
            }
        }));
        parts.join(", ")
    }

    /// Play: save if needed, then start the game (or, `--settings-only`, just report success).
    pub fn play(&mut self) -> Result<(), String> {
        if self.dirty() {
            self.save()?;
        }
        if self.launch.settings_only {
            Ok(())
        } else {
            self.launch.start()
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn state(name: &str, ini: &str) -> State {
        let d = std::env::temp_dir().join(format!("restrike-{name}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&d);
        std::fs::create_dir_all(d.join("installer")).unwrap();
        std::fs::create_dir_all(d.join("port")).unwrap();
        std::fs::write(
            d.join("installer").join("launch.txt"),
            "# comment\nexe=port/game.exe\ncwd=port\narg=disc/PS3_GAME/USRDIR/EBOOT.elf\nenv=RES_SCALE=1.5\nenv=PAD_MOUSE_LOOK=100\n",
        )
        .unwrap();
        if !ini.is_empty() {
            std::fs::write(d.join("port").join("settings.ini"), ini).unwrap();
        }
        State::new(Launch::load(&d).unwrap())
    }

    fn row(s: &State, key: &str) -> &'static Row {
        s.rows().into_iter().find(|r| r.key == key).unwrap()
    }

    fn ini(s: &State) -> String {
        std::fs::read_to_string(s.launch.settings_path()).unwrap_or_default()
    }

    #[test]
    fn reads_launch_file_and_defaults() {
        let s = state("read", "");
        assert!(s.launch.exe.ends_with("port/game.exe"));
        let r = row(&s, "RES_SCALE");
        assert_eq!(r.names[s.get(r)], "1080p"); // from launch.txt, not the built-in 720p
        assert!(!s.dirty());
        assert!(s.launch.disc_art().is_none());
        assert_eq!(s.summary(), "1080p, no frame rate limit");
        let _ = std::fs::remove_dir_all(&s.launch.root);
    }

    #[test]
    fn saves_only_what_was_chosen_and_keeps_unknown_keys() {
        let mut s = state("save", "; note\nSHADOWS=0\nSOMETHING_ELSE=7\n");
        let r = row(&s, "RES_SCALE");
        s.set(r, 4);
        assert!(s.dirty());
        s.save().unwrap();
        assert!(!s.dirty());
        let t = ini(&s);
        assert!(t.contains("RES_SCALE=3\n") && t.contains("SHADOWS=0\n"));
        assert!(t.contains("SOMETHING_ELSE=7\n"));
        assert!(
            !t.contains("TEX_ANISO"),
            "untouched defaults are not pinned: {t}"
        );
        // the file is read back the same way
        let again = State::new(Launch::load(&s.launch.root).unwrap());
        assert_eq!(again.get(row(&again, "RES_SCALE")), 4);
        // defaults: the shown settings leave the file, foreign ones stay
        let rows = s.rows();
        s.restore_defaults(&rows);
        s.save().unwrap();
        let t = ini(&s);
        assert!(!t.contains("RES_SCALE") && !t.contains("SHADOWS"));
        assert!(t.contains("SOMETHING_ELSE=7\n"));
        assert_eq!(s.get(r), 1);
        let _ = std::fs::remove_dir_all(&s.launch.root);
    }

    #[test]
    fn the_old_upscaler_setting_is_carried_over() {
        // (UPSCALER, DLSS_UP, FSR_UP); tools/tests/test_old_upscaler.py checks the game's side with these lines
        const OLD: &[(&str, &str, &str)] = &[
            ("off", "off", "off"),
            ("dlaa", "dlaa", "off"),
            ("dlss_quality", "quality", "off"),
            ("dlss_balanced", "balanced", "off"),
            ("dlss_performance", "performance", "off"),
            ("fsr_native", "off", "native"),
            ("fsr_quality", "off", "quality"),
            ("fsr_balanced", "off", "balanced"),
            ("fsr_performance", "off", "performance"),
            ("fsr1_ultra", "off", "quality"),
            ("fsr1_quality", "off", "quality"),
            ("fsr1_balanced", "off", "balanced"),
            ("fsr1_performance", "off", "performance"),
            ("smaa", "off", "off"),
        ];
        for (old, dlss, fsr) in OLD {
            let mut s = state("oldups", &format!("UPSCALER={old}\n"));
            s.save().unwrap();
            let t = ini(&s);
            assert!(
                t.contains(&format!("DLSS_UP={dlss}\nFSR_UP={fsr}\n")),
                "{old}: {t}"
            );
            assert!(!t.contains("UPSCALER"), "{old}: {t}");
            assert_eq!(t.contains("AA_MODE=smaa_high\n"), *old == "smaa", "{t}");
            let _ = std::fs::remove_dir_all(&s.launch.root);
        }
        // a choice made in the new rows is not touched
        let mut s = state("oldups", "UPSCALER=dlaa\nDLSS_UP=off\nFSR_UP=quality\n");
        s.save().unwrap();
        assert!(ini(&s).contains("DLSS_UP=off\nFSR_UP=quality\n"));
        let _ = std::fs::remove_dir_all(&s.launch.root);
    }

    #[test]
    fn the_old_aim_speed_is_carried_over() {
        let mut s = state("oldaim", "PAD_MOUSE_SPEED=150\nPAD_MOUSE_AIM_SPEED=1200\n");
        s.save().unwrap();
        let t = ini(&s);
        assert!(t.contains("PAD_MOUSE_AIM=125\n"), "{t}");
        assert!(!t.contains("_SPEED"), "{t}");
        let _ = std::fs::remove_dir_all(&s.launch.root);
        // a choice made in the new row is not touched
        let mut s = state("oldaim", "PAD_MOUSE_AIM_SPEED=1200\nPAD_MOUSE_AIM=70\n");
        s.save().unwrap();
        assert!(ini(&s).contains("PAD_MOUSE_AIM=70\n"));
        let _ = std::fs::remove_dir_all(&s.launch.root);
    }

    /// The launcher and the in-game menu write the same settings.ini: every row must exist on both sides.
    #[test]
    fn rows_match_the_in_game_menu() {
        let c =
            Path::new(env!("CARGO_MANIFEST_DIR")).join("../ps3recomp/libs/video/rsx_ui_overlay.c");
        let c = String::from_utf8_lossy(&std::fs::read(c).unwrap()).into_owned();
        let a = c.find("static MItem s_mi[] = {").unwrap();
        let menu = &c[a..a + c[a..].find("\n};").unwrap()];
        let macro_at = c.find("#define PCT21").unwrap();
        let known = format!("{}{menu}", &c[macro_at..a]);
        let upscalers = [&AA_ROW, &DLSS_ROW, &FSR_ROW];
        let mut rows: Vec<&Row> = DISPLAY
            .iter()
            .chain(QUALITY)
            .chain(CONTROLS)
            .chain(GAME)
            .collect();
        rows.extend(upscalers);
        for r in &rows {
            assert!(menu.contains(&format!("{{ \"{}\"", r.key)), "{}", r.key);
            assert_eq!(r.vals.len(), r.names.len(), "{}", r.key);
            assert!(!r.hint.is_empty(), "{}", r.key);
            assert!(r.fallback < r.vals.len(), "{}", r.key);
            assert!(INI_ORDER.contains(&r.key), "{}", r.key);
            for v in r.vals {
                assert!(known.contains(&format!("\"{v}\"")), "{} {v}", r.key);
            }
        }
        for line in menu.lines() {
            let Some(rest) = line.strip_prefix("    { \"") else {
                continue;
            };
            let key = rest.split('"').next().unwrap();
            // Only in test builds of the game; and lines of the game's menu that say what is not installed.
            if !["CUTSCENE_SKIP", "DLSS_ADD", "FSR_ADD"].contains(&key) {
                assert!(rows.iter().any(|r| r.key == key), "{key}");
            }
        }
    }
}
