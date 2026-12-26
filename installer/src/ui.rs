//! The look shared by the launcher and the setup program: a dark, full-window picture with the
//! wordmark, slanted buttons and one accent colour that follows the chosen karma.
//!
//! No game artwork is in this project. The background picture is read from the player's own copy of
//! the disc (`PS3_GAME/PIC1.PNG`); without one, a city is drawn instead (see `city`).

use crate::city::{self, Rand};
use eframe::egui::{
    self, pos2, vec2, Align2, Color32, ColorImage, EventFilter, FontFamily, FontId, Id, Key, Mesh,
    Pos2, Rect, Response, Sense, Shape, Stroke, Ui, Vec2, ViewportCommand,
};
use std::path::Path;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

pub const SIZE: Vec2 = vec2(1040.0, 585.0);
/// Left column (wordmark, navigation, the big button); pages start right of it.
pub const COLUMN: f32 = 318.0;
pub const MARGIN: f32 = 40.0;

pub const BG: Color32 = Color32::from_rgb(0x0A, 0x0A, 0x0B);
pub const PANEL: Color32 = Color32::from_rgb(0x10, 0x10, 0x12);
pub const LINE: Color32 = Color32::from_rgb(0x2B, 0x2A, 0x29);
pub const RAISED: Color32 = Color32::from_rgb(0x1D, 0x1C, 0x1D);
pub const TEXT: Color32 = Color32::from_rgb(0xED, 0xEB, 0xE6);
pub const MUTED: Color32 = Color32::from_rgb(0xAD, 0xA9, 0xA1);
pub const GOOD: Color32 = Color32::from_rgb(0x6C, 0xC4, 0x7A);
pub const BAD: Color32 = Color32::from_rgb(0xFF, 0x7A, 0x6B);

// ---- karma -----------------------------------------------------------------------------------

#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub enum Karma {
    Hero,
    #[default]
    Disc,
    Infamous,
}

impl Karma {
    pub const ALL: [Karma; 3] = [Karma::Hero, Karma::Disc, Karma::Infamous];

    pub fn accent(self) -> Color32 {
        match self {
            Karma::Hero => Color32::from_rgb(0x5C, 0xBB, 0xFF),
            Karma::Disc => Color32::from_rgb(0xF2, 0xA8, 0x1D),
            Karma::Infamous => Color32::from_rgb(0xFF, 0x50, 0x40),
        }
    }
    pub fn name(self) -> &'static str {
        match self {
            Karma::Hero => "Hero",
            Karma::Disc => "Neutral",
            Karma::Infamous => "Infamous",
        }
    }
    pub fn key(self) -> &'static str {
        match self {
            Karma::Hero => "hero",
            Karma::Disc => "neutral",
            Karma::Infamous => "infamous",
        }
    }
    pub fn from_key(k: &str) -> Karma {
        Karma::ALL
            .into_iter()
            .find(|x| x.key() == k.trim())
            .unwrap_or_default()
    }
}

// ---- fonts and style -------------------------------------------------------------------------

/// Headings and buttons.
pub fn display(size: f32) -> FontId {
    FontId::new(size, FontFamily::Name("display".into()))
}
pub fn body(size: f32) -> FontId {
    FontId::new(size, FontFamily::Proportional)
}
pub fn strong(size: f32) -> FontId {
    FontId::new(size, FontFamily::Name("strong".into()))
}

/// Windows' own fonts, read from the PC (nothing to ship); egui's built-in font is the fallback.
pub fn install(ctx: &egui::Context) {
    let mut f = egui::FontDefinitions::default();
    let dir = std::env::var("SystemRoot").unwrap_or_else(|_| r"C:\Windows".into());
    let builtin = f.families[&FontFamily::Proportional].clone();
    for (family, file) in [
        (FontFamily::Proportional, "segoeui.ttf"),
        (FontFamily::Name("strong".into()), "seguisb.ttf"),
        (FontFamily::Name("display".into()), "bahnschrift.ttf"),
    ] {
        let mut list = builtin.clone();
        if let Ok(d) = std::fs::read(Path::new(&dir).join("Fonts").join(file)) {
            f.font_data
                .insert(file.to_string(), egui::FontData::from_owned(d));
            list.insert(0, file.to_string());
        }
        f.families.insert(family, list);
    }
    ctx.set_fonts(f);

    let mut s = (*ctx.style()).clone();
    use egui::TextStyle;
    s.text_styles = [
        (TextStyle::Heading, display(26.0)),
        (TextStyle::Body, body(14.5)),
        (TextStyle::Button, body(14.5)),
        (TextStyle::Small, body(12.5)),
        (
            TextStyle::Monospace,
            FontId::new(12.0, FontFamily::Monospace),
        ),
    ]
    .into();
    s.spacing.item_spacing = vec2(10.0, 8.0);
    s.spacing.scroll.floating = true;
    s.spacing.scroll.dormant_handle_opacity = 0.35; // always visible: there is more
    s.interaction.selectable_labels = false;
    let mut v = egui::Visuals::dark();
    v.override_text_color = Some(TEXT);
    v.panel_fill = BG;
    v.window_fill = PANEL;
    v.window_stroke = Stroke::new(1.0_f32, LINE);
    v.extreme_bg_color = Color32::from_rgb(0x08, 0x08, 0x09);
    let square = egui::Rounding::ZERO;
    for w in [
        &mut v.widgets.noninteractive,
        &mut v.widgets.inactive,
        &mut v.widgets.hovered,
        &mut v.widgets.active,
        &mut v.widgets.open,
    ] {
        w.rounding = square;
    }
    v.window_rounding = square;
    v.menu_rounding = square;
    v.widgets.inactive.bg_stroke = Stroke::new(1.0_f32, LINE);
    s.visuals = v;
    ctx.set_theme(egui::ThemePreference::Dark);
    ctx.set_style_of(egui::Theme::Dark, s.clone());
    ctx.set_style_of(egui::Theme::Light, s);
}

/// The current accent, set once per frame so that every widget finds it.
pub fn set_accent(ctx: &egui::Context, k: Karma) {
    ctx.data_mut(|d| d.insert_temp(Id::new("accent"), k.accent()));
    ctx.style_mut(|s| {
        s.visuals.selection.bg_fill = k.accent().gamma_multiply(0.45);
        s.visuals.hyperlink_color = k.accent();
    });
}
pub fn accent(ctx: &egui::Context) -> Color32 {
    ctx.data(|d| d.get_temp(Id::new("accent")))
        .unwrap_or(Karma::Disc.accent())
}

// ---- wordmark --------------------------------------------------------------------------------

struct Mark {
    width: f32,
    parts: Vec<(bool, Vec<Vec2>)>,
}

fn mark() -> &'static Mark {
    static M: std::sync::OnceLock<Mark> = std::sync::OnceLock::new();
    M.get_or_init(|| {
        let mut m = Mark {
            width: 1.0,
            parts: Vec::new(),
        };
        for l in include_str!("../brand/wordmark.txt").lines() {
            let mut it = l.split_whitespace();
            match it.next() {
                Some("width") => m.width = it.next().and_then(|v| v.parse().ok()).unwrap_or(1.0),
                Some(kind) => m.parts.push((
                    kind == "bolt",
                    it.filter_map(|p| {
                        let (x, y) = p.split_once(',')?;
                        Some(vec2(x.parse().ok()?, y.parse().ok()?))
                    })
                    .collect(),
                )),
                None => {}
            }
        }
        m
    })
}

/// RESTRIKE with the bolt as its I. `h` is the height of the letters; returns the width.
pub fn wordmark(p: &egui::Painter, at: Pos2, h: f32, ink: Color32, bolt: Color32) -> f32 {
    let k = h / 100.0;
    for (is_bolt, pts) in &mark().parts {
        // A plain mesh: egui's own smoothing draws hairlines off the bolt's sharp tips. The window's
        // multisampling (see `options`) smooths these edges.
        let c = if *is_bolt { bolt } else { ink };
        let mut m = Mesh::default();
        for v in pts {
            m.colored_vertex(at + *v * k, c);
        }
        for i in 1..pts.len() as u32 - 1 {
            m.add_triangle(0, i, i + 1);
        }
        p.add(Shape::mesh(m));
    }
    mark().width * k
}

pub fn window_icon() -> egui::IconData {
    eframe::icon_data::from_png_bytes(include_bytes!("../brand/restrike-icon.png"))
        .unwrap_or_default()
}

// ---- background ------------------------------------------------------------------------------

/// The background picture, decoded on its own thread so that the window opens at once.
#[derive(Default)]
pub struct Art {
    loaded: Arc<Mutex<Option<ColorImage>>>,
    reading: Arc<AtomicBool>,
    texture: Option<egui::TextureHandle>,
    since: Option<Instant>,
    /// Drawn only if there is no picture: the city, and the light on it.
    drawn: Arc<Mutex<Option<[ColorImage; 2]>>>,
    drawing: bool,
    city: Option<[egui::TextureHandle; 2]>,
    city_since: Option<Instant>,
}

fn fade_in(since: Option<Instant>) -> f32 {
    match since {
        Some(t) if motion() => (t.elapsed().as_secs_f32() / 0.35).min(1.0),
        Some(_) => 1.0,
        None => 0.0,
    }
}

impl Art {
    pub fn load(
        &mut self,
        ctx: &egui::Context,
        read: impl FnOnce() -> Option<Vec<u8>> + Send + 'static,
    ) {
        let (slot, reading, ctx) = (self.loaded.clone(), self.reading.clone(), ctx.clone());
        reading.store(true, Ordering::SeqCst);
        std::thread::spawn(move || {
            let img = read().and_then(|d| image::load_from_memory(&d).ok());
            let fits = |n: u32, least: u32| (least..=4096).contains(&n);
            if let Some(img) = img.filter(|i| fits(i.width(), 640) && fits(i.height(), 360)) {
                let img = img.to_rgb8();
                let size = [img.width() as usize, img.height() as usize];
                *slot.lock().unwrap() = Some(ColorImage::from_rgb(size, img.as_raw()));
            }
            reading.store(false, Ordering::SeqCst);
            ctx.request_repaint();
        });
    }

    pub fn present(&self) -> bool {
        self.texture.is_some()
    }

    fn draw_city(&mut self, ctx: &egui::Context) {
        self.drawing = true;
        let (slot, ctx) = (self.drawn.clone(), ctx.clone());
        std::thread::spawn(move || {
            let c = city::draw();
            let size = [city::W, city::H];
            // No alpha of its own: this one is added to what is below it.
            let light = c
                .light
                .iter()
                .map(|v| Color32::from_rgba_premultiplied(*v, *v, *v, 0));
            let light = ColorImage {
                size,
                pixels: light.collect(),
            };
            *slot.lock().unwrap() = Some([ColorImage::from_gray(size, &c.grey), light]);
            ctx.request_repaint();
        });
    }

    /// Paint picture (or city), and the shade that keeps the left column readable.
    pub fn paint(&mut self, ctx: &egui::Context, p: &egui::Painter, r: Rect, accent: Color32) {
        // Asked before the picture is taken: once the reader is done, its picture is there.
        let reading = self.reading.load(Ordering::SeqCst);
        if let Some(img) = self.loaded.lock().unwrap().take() {
            self.texture = Some(ctx.load_texture("art", img, egui::TextureOptions::LINEAR));
            self.since = Some(Instant::now());
        }
        if self.texture.is_none() && !reading && !self.drawing {
            self.draw_city(ctx);
        }
        if let Some(imgs) = self.drawn.lock().unwrap().take() {
            let o = egui::TextureOptions {
                mipmap_mode: Some(egui::TextureFilter::Linear),
                ..egui::TextureOptions::LINEAR
            };
            self.city = Some(imgs.map(|i| ctx.load_texture("city", i, o)));
            self.city_since = Some(Instant::now());
        }
        p.rect_filled(r, 0.0, BG);
        let cover = |t: &egui::TextureHandle, tint: Color32| {
            let s = t.size_vec2();
            let k = (r.width() / s.x).max(r.height() / s.y);
            let uv = vec2(r.width() / (s.x * k), r.height() / (s.y * k));
            let uv = Rect::from_min_size(pos2(1.0 - uv.x, (1.0 - uv.y) / 2.0), uv);
            p.image(t.id(), r, uv, tint);
        };
        let fade = fade_in(self.since);
        if fade >= 1.0 {
            self.city = None;
        }
        if let Some([grey, light]) = &self.city {
            let k = fade_in(self.city_since);
            cover(grey, Color32::WHITE.gamma_multiply(k));
            cover(light, accent.gamma_multiply(k));
            if k < 1.0 {
                ctx.request_repaint();
            }
        }
        if let Some(t) = &self.texture {
            cover(t, Color32::from_white_alpha((fade * 255.0) as u8));
            if fade < 1.0 {
                ctx.request_repaint();
            }
        }
        let shade = Rect::from_min_max(r.min, pos2(r.left() + 560.0, r.bottom()));
        gradient(
            p,
            shade,
            Color32::from_black_alpha(215),
            Color32::TRANSPARENT,
        );
    }
}

/// Left to right.
fn gradient(p: &egui::Painter, r: Rect, a: Color32, b: Color32) {
    let mut m = Mesh::default();
    m.colored_vertex(r.left_top(), a);
    m.colored_vertex(r.right_top(), b);
    m.colored_vertex(r.right_bottom(), b);
    m.colored_vertex(r.left_bottom(), a);
    m.add_triangle(0, 1, 2);
    m.add_triangle(0, 2, 3);
    p.add(Shape::mesh(m));
}

/// Windows' "Show animations" setting.
pub fn motion() -> bool {
    #[cfg(windows)]
    {
        static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
        *ON.get_or_init(|| {
            use windows_sys::Win32::UI::WindowsAndMessaging::{
                SystemParametersInfoW, SPI_GETCLIENTAREAANIMATION,
            };
            let mut on: i32 = 1;
            // SAFETY: the call writes one BOOL.
            unsafe {
                SystemParametersInfoW(
                    SPI_GETCLIENTAREAANIMATION,
                    0,
                    &mut on as *mut i32 as *mut core::ffi::c_void,
                    0,
                )
            };
            on != 0
        })
    }
    #[cfg(not(windows))]
    true
}

/// One lightning strike, about half a second. Between strikes nothing is redrawn.
#[derive(Default)]
pub struct Strike {
    at: Option<Instant>,
    seed: u32,
}

impl Strike {
    pub fn fire(&mut self) {
        if motion() {
            self.at = Some(Instant::now());
            self.seed = self.seed.wrapping_mul(31).wrapping_add(0x9E37);
        }
    }

    pub fn paint(&mut self, ctx: &egui::Context, p: &egui::Painter, r: Rect, accent: Color32) {
        let Some(at) = self.at else { return };
        let t = at.elapsed().as_secs_f32() / 0.55;
        if t >= 1.0 {
            self.at = None;
            return;
        }
        // struck, dimmer, struck again (the restrike), gone
        let glow = if t < 0.18 {
            1.0 - t * 3.0
        } else if t < 0.30 {
            0.25
        } else {
            (1.0 - (t - 0.30) / 0.70).powi(2)
        };
        let mut rnd = Rand(self.seed | 1);
        let to = pos2(
            r.left() + r.width() * city::TIP.0,
            r.top() + r.height() * city::TIP.1,
        );
        let from = pos2(
            r.left() + r.width() * (0.72 + 0.12 * rnd.next()),
            r.top() - 6.0,
        );
        let main = jag(from, to, 26.0, &mut rnd);
        let mut arcs = vec![(main.clone(), 1.0_f32)];
        for _ in 0..3 {
            let a = main[(rnd.next() * (main.len() - 2) as f32) as usize];
            let b = a + vec2(150.0 * (rnd.next() - 0.5), 40.0 + 60.0 * rnd.next());
            arcs.push((jag(a, b, 14.0, &mut rnd), 0.45));
        }
        for (pts, k) in arcs {
            for (w, c) in [
                (15.0, accent.gamma_multiply(0.10 * glow * k)),
                (6.0, accent.gamma_multiply(0.45 * glow * k)),
                (1.8, Color32::WHITE.gamma_multiply(glow * k)),
            ] {
                p.add(Shape::line(
                    pts.clone(),
                    Stroke::new(w * (0.5 + 0.5 * k), c),
                ));
            }
        }
        ctx.request_repaint();
    }
}

fn jag(a: Pos2, b: Pos2, amount: f32, rnd: &mut Rand) -> Vec<Pos2> {
    let pts = city::jag((a.x, a.y), (b.x, b.y), amount, 4, rnd);
    pts.into_iter().map(Pos2::from).collect()
}

// ---- focus: shown only while the keyboard or a controller is in use ---------------------------

pub fn track_input(ctx: &egui::Context) {
    let (keys, mouse) = ctx.input(|i| {
        (
            i.events
                .iter()
                .any(|e| matches!(e, egui::Event::Key { pressed: true, .. })),
            i.pointer.any_pressed() || i.pointer.delta().length() > 1.0,
        )
    });
    if keys || mouse {
        ctx.data_mut(|d| d.insert_temp(Id::new("keys"), keys));
    }
    // egui ignores the arrow keys while nothing has the focus, for example after a button that replaced the page. The
    // first arrow key then goes to the page's first widget (see `follow`), or to the big button if it has none.
    let arrow = ctx.input(|i| {
        [
            Key::ArrowUp,
            Key::ArrowDown,
            Key::ArrowLeft,
            Key::ArrowRight,
        ]
        .iter()
        .any(|k| i.key_pressed(*k))
    });
    let lost = ctx.memory(|m| m.focused().is_none());
    let step = match lost_step(ctx) {
        _ if !lost => 0,
        0 => u8::from(arrow),
        n => (n + 1) % 4,
    };
    ctx.data_mut(|d| d.insert_temp(Id::new("lost"), step));
    if step > 0 {
        ctx.request_repaint();
    }
}
/// 0: nothing to do, 1: an arrow key was pressed without a focus, 2: the page's turn, 3: the big button's turn.
fn lost_step(ctx: &egui::Context) -> u8 {
    ctx.data(|d| d.get_temp(Id::new("lost")).unwrap_or(0))
}
fn take_lost(r: &Response, turn: u8) {
    if lost_step(&r.ctx) == turn && r.sense.focusable && r.ctx.memory(|m| m.focused().is_none()) {
        r.request_focus();
    }
}
fn show_focus(ui: &Ui, r: &Response) -> bool {
    r.has_focus() && ui.data(|d| d.get_temp(Id::new("keys")).unwrap_or(false))
}

/// Scroll to a widget once when the keyboard or a controller reaches it. (egui's `gained_focus` stays
/// false when the arrow keys moved the focus.)
fn follow(ui: &Ui, r: &Response) {
    take_lost(r, 2);
    let key = Id::new("followed");
    if r.has_focus() && ui.data(|d| d.get_temp::<Id>(key)) != Some(r.id) {
        ui.data_mut(|d| d.insert_temp(key, r.id));
        r.scroll_to_me(None);
    }
}

fn describe(r: &Response, kind: egui::WidgetType, on: bool, text: &str) {
    r.widget_info(|| egui::WidgetInfo::labeled(kind, on, text));
}

/// For the mouse only: never a stop for the keyboard or a controller.
const MOUSE: Sense = Sense {
    click: true,
    drag: false,
    focusable: false,
};

// ---- widgets ---------------------------------------------------------------------------------

/// A bar with the wordmark's slanted end.
fn slab(r: Rect, cut: f32) -> Vec<Pos2> {
    vec![
        r.left_top(),
        r.right_top(),
        pos2(r.right() - cut, r.bottom()),
        r.left_bottom(),
    ]
}

/// The one big button in the left column (Play, Install).
pub fn big_button(ui: &mut Ui, r: Rect, text: &str, on: bool) -> Response {
    let a = accent(ui.ctx());
    let resp = ui.interact(
        r,
        Id::new("big"),
        if on { Sense::click() } else { Sense::hover() },
    );
    describe(&resp, egui::WidgetType::Button, on, text);
    take_lost(&resp, 3);
    let hot = ui
        .ctx()
        .animate_bool(Id::new("big-hot"), on && resp.hovered());
    let fill = if !on {
        Color32::from_rgb(0x2A, 0x29, 0x29)
    } else {
        lerp(a, Color32::WHITE, 0.22 * hot)
    };
    let shape = if resp.is_pointer_button_down_on() {
        r.translate(vec2(0.0, 1.0))
    } else {
        r
    };
    if show_focus(ui, &resp) {
        ui.painter().add(Shape::closed_line(
            slab(r.expand(5.0), 22.0),
            Stroke::new(2.0_f32, TEXT),
        ));
    }
    ui.painter()
        .add(Shape::convex_polygon(slab(shape, 20.0), fill, Stroke::NONE));
    ui.painter().text(
        shape.center() - vec2(8.0, 0.0),
        Align2::CENTER_CENTER,
        text,
        display(22.0),
        if on { BG } else { MUTED },
    );
    if on {
        resp.on_hover_cursor(egui::CursorIcon::PointingHand)
    } else {
        resp
    }
}

fn lerp(a: Color32, b: Color32, t: f32) -> Color32 {
    let f = |x: u8, y: u8| (x as f32 + (y as f32 - x as f32) * t) as u8;
    Color32::from_rgb(f(a.r(), b.r()), f(a.g(), b.g()), f(a.b(), b.b()))
}

/// An ordinary button.
pub fn button(ui: &mut Ui, text: &str) -> Response {
    button_on(ui, text, true, false)
}
/// The page's main action.
pub fn action(ui: &mut Ui, text: &str) -> Response {
    button_on(ui, text, true, true)
}
pub fn button_on(ui: &mut Ui, text: &str, on: bool, main: bool) -> Response {
    let a = accent(ui.ctx());
    let ink = match (on, main) {
        (false, _) => Color32::from_rgb(0x75, 0x72, 0x6D),
        (_, true) => BG,
        _ => TEXT,
    };
    let g = ui
        .painter()
        .layout_no_wrap(text.to_string(), strong(14.0), ink);
    let (r, resp) = ui.allocate_exact_size(
        vec2(g.size().x + 34.0, 34.0),
        if on { Sense::click() } else { Sense::hover() },
    );
    describe(&resp, egui::WidgetType::Button, on, text);
    follow(ui, &resp);
    let hot = on && resp.hovered();
    let fill = match (on && main, hot) {
        (true, false) => a,
        (true, true) => lerp(a, Color32::WHITE, 0.22),
        (false, true) => Color32::from_rgb(0x33, 0x31, 0x31),
        _ => RAISED,
    };
    let edge = if show_focus(ui, &resp) {
        Stroke::new(2.0_f32, if main { TEXT } else { a })
    } else if main {
        Stroke::NONE
    } else {
        Stroke::new(1.0_f32, Color32::from_rgb(0x3A, 0x38, 0x37))
    };
    let p = ui.painter();
    p.add(Shape::convex_polygon(slab(r, 9.0), fill, edge));
    p.galley(r.center() - g.size() / 2.0 - vec2(3.0, 0.0), g, ink);
    if on {
        resp.on_hover_cursor(egui::CursorIcon::PointingHand)
    } else {
        resp
    }
}

/// One entry of the left navigation.
pub fn nav(ui: &mut Ui, r: Rect, text: &str, selected: bool, dot: bool) -> Response {
    let a = accent(ui.ctx());
    let id = Id::new(("nav", text));
    let resp = ui.interact(r, id, Sense::click());
    describe(&resp, egui::WidgetType::SelectableLabel, true, text);
    let on = ui.ctx().animate_bool(id, selected);
    let p = ui.painter();
    if on > 0.0 {
        let h = 20.0 * on;
        p.add(Shape::convex_polygon(
            vec![
                pos2(r.left() + 5.0, r.center().y - h / 2.0),
                pos2(r.left() + 9.0, r.center().y - h / 2.0),
                pos2(r.left() + 4.0, r.center().y + h / 2.0),
                pos2(r.left(), r.center().y + h / 2.0),
            ],
            a,
            Stroke::NONE,
        ));
    }
    let ink = if selected || resp.hovered() || show_focus(ui, &resp) {
        TEXT
    } else {
        MUTED
    };
    let t = p.text(
        pos2(r.left() + 18.0 * on.max(0.0), r.center().y),
        Align2::LEFT_CENTER,
        text,
        display(18.0),
        ink,
    );
    if dot {
        p.circle_filled(pos2(t.right() + 12.0, r.center().y), 4.0, a);
    }
    if show_focus(ui, &resp) {
        p.line_segment(
            [
                t.left_bottom() + vec2(0.0, 2.0),
                t.right_bottom() + vec2(0.0, 2.0),
            ],
            Stroke::new(2.0_f32, a),
        );
    }
    resp.on_hover_cursor(egui::CursorIcon::PointingHand)
}

/// Tabs above a page. Returns the newly chosen one.
pub fn tabs(ui: &mut Ui, names: &[&str], current: usize) -> Option<usize> {
    let a = accent(ui.ctx());
    let mut pick = None;
    let (line, _) = ui.allocate_exact_size(vec2(ui.available_width(), 32.0), Sense::hover());
    ui.painter()
        .hline(line.x_range(), line.bottom(), Stroke::new(1.0_f32, LINE));
    let mut x = line.left();
    for (i, n) in names.iter().enumerate() {
        let g = ui
            .painter()
            .layout_no_wrap(n.to_string(), display(16.0), Color32::PLACEHOLDER);
        let r = Rect::from_min_size(pos2(x, line.top()), vec2(g.size().x, 32.0));
        let resp = ui.interact(
            r.expand2(vec2(9.0, 0.0)),
            Id::new(("tab", *n)),
            Sense::click(),
        );
        describe(&resp, egui::WidgetType::SelectableLabel, true, n);
        let lit = i == current || resp.hovered() || show_focus(ui, &resp);
        if show_focus(ui, &resp) {
            ui.painter().rect(
                r.expand2(vec2(9.0, 0.0)),
                0.0,
                RAISED,
                Stroke::new(1.5_f32, a),
            );
        }
        ui.painter().galley(
            pos2(r.left(), r.center().y - g.size().y / 2.0 - 2.0),
            g,
            if lit { TEXT } else { MUTED },
        );
        if i == current || show_focus(ui, &resp) {
            ui.painter().hline(
                r.x_range(),
                line.bottom(),
                Stroke::new(if i == current { 3.0_f32 } else { 1.5 }, a),
            );
        }
        if resp.clicked() {
            pick = Some(i);
        }
        x += r.width() + 26.0;
    }
    ui.add_space(4.0);
    pick
}

/// A setting: name and explanation left, the value with arrows right. Left/right (or the arrows)
/// change it, so it works the same with a mouse, the keyboard and a controller.
pub fn option_row(ui: &mut Ui, label: &str, hint: &str, names: &[&str], i: usize) -> Option<usize> {
    let a = accent(ui.ctx());
    let w = ui.available_width();
    const VALUE: f32 = 236.0;
    let hint = ui
        .painter()
        .layout(hint.to_string(), body(12.5), MUTED, w - VALUE - 24.0);
    let (r, _) = ui.allocate_exact_size(vec2(w, 38.0 + hint.size().y), Sense::hover());
    let id = Id::new(("opt", label));
    let resp = ui.interact(r, id, Sense::click());
    resp.widget_info(|| {
        egui::WidgetInfo::labeled(
            egui::WidgetType::ComboBox,
            true,
            format!("{label}: {}", names[i]),
        )
    });
    follow(ui, &resp);
    let mut step = 0i32;
    if resp.has_focus() {
        ui.memory_mut(|m| {
            m.set_focus_lock_filter(
                id,
                EventFilter {
                    horizontal_arrows: true,
                    ..Default::default()
                },
            )
        });
        ui.input(|inp| {
            step += inp.key_pressed(Key::ArrowRight) as i32;
            step -= inp.key_pressed(Key::ArrowLeft) as i32;
        });
    }
    let focus = show_focus(ui, &resp);
    let p = ui.painter();
    if focus || resp.hovered() {
        p.rect_filled(r, 0.0, RAISED);
    }
    if focus {
        p.rect_filled(Rect::from_min_size(r.min, vec2(3.0, r.height())), 0.0, a);
    }
    p.hline(r.x_range(), r.bottom(), Stroke::new(1.0_f32, LINE));
    p.text(
        r.left_top() + vec2(12.0, 9.0),
        Align2::LEFT_TOP,
        label,
        strong(15.0),
        TEXT,
    );
    p.galley(r.left_top() + vec2(12.0, 30.0), hint, MUTED);
    let v = Rect::from_min_max(pos2(r.right() - VALUE, r.top()), r.max - vec2(8.0, 0.0));
    p.text(
        v.center() - vec2(0.0, 4.0),
        Align2::CENTER_CENTER,
        names[i],
        strong(15.0),
        TEXT,
    );
    // where in the list the value is
    let n = names.len() as f32;
    let y = v.center().y + 11.0;
    let dim = Color32::from_rgb(0x45, 0x43, 0x41);
    if n > 10.0 {
        let bar = Rect::from_min_size(pos2(v.center().x - 55.0, y), vec2(110.0, 2.0));
        let mark = pos2(bar.left() + 100.0 * i as f32 / (n - 1.0), y - 0.5);
        p.rect_filled(bar, 0.0, dim);
        p.rect_filled(Rect::from_min_size(mark, vec2(10.0, 3.0)), 0.0, a);
    } else {
        let (dot, gap) = (if n > 7.0 { 6.0 } else { 12.0 }, 3.0);
        let x0 = v.center().x - (n * dot + (n - 1.0) * gap) / 2.0;
        for k in 0..names.len() {
            p.rect_filled(
                Rect::from_min_size(pos2(x0 + k as f32 * (dot + gap), y), vec2(dot, 2.0)),
                0.0,
                if k == i { a } else { dim },
            );
        }
    }
    for (dir, x) in [(-1i32, v.left() + 14.0), (1, v.right() - 14.0)] {
        let hit = Rect::from_center_size(pos2(x, v.center().y), vec2(34.0, 44.0));
        let b = ui
            .interact(hit, id.with(dir), MOUSE)
            .on_hover_cursor(egui::CursorIcon::PointingHand);
        let c = hit.center();
        let d = dir as f32;
        ui.painter().add(Shape::line(
            vec![
                c + vec2(-3.0 * d, -6.0),
                c + vec2(3.0 * d, 0.0),
                c + vec2(-3.0 * d, 6.0),
            ],
            Stroke::new(2.2_f32, if b.hovered() { a } else { MUTED }),
        ));
        if b.clicked() {
            step += dir;
        }
    }
    if resp.clicked() && step == 0 {
        step = 1;
        resp.request_focus();
    }
    (step != 0).then(|| (i as i32 + step).rem_euclid(names.len() as i32) as usize)
}

/// A line like the option rows, with a button instead of a value. True when it is pressed.
pub fn action_row(ui: &mut Ui, label: &str, hint: &str, text: &str, on: bool) -> bool {
    let w = ui.available_width();
    const SIDE: f32 = 130.0;
    let hint = ui
        .painter()
        .layout(hint.to_string(), body(12.5), MUTED, w - SIDE - 24.0);
    let (r, _) = ui.allocate_exact_size(vec2(w, 38.0 + hint.size().y), Sense::hover());
    ui.painter().text(
        r.left_top() + vec2(12.0, 9.0),
        Align2::LEFT_TOP,
        label,
        strong(15.0),
        TEXT,
    );
    ui.painter()
        .galley(r.left_top() + vec2(12.0, 30.0), hint, MUTED);
    ui.painter()
        .hline(r.x_range(), r.bottom(), Stroke::new(1.0_f32, LINE));
    let b = Rect::from_min_max(pos2(r.right() - SIDE, r.top()), r.max - vec2(8.0, 0.0));
    let mut ui = ui.new_child(
        egui::UiBuilder::new()
            .max_rect(b)
            .layout(egui::Layout::right_to_left(egui::Align::Center)),
    );
    button_on(&mut ui, text, on, false).clicked()
}

/// On/off line.
pub fn toggle(ui: &mut Ui, on: &mut bool, text: &str) -> Response {
    let a = accent(ui.ctx());
    let g = ui
        .painter()
        .layout_no_wrap(text.to_string(), body(14.5), TEXT);
    let (r, mut resp) = ui.allocate_exact_size(vec2(g.size().x + 32.0, 28.0), Sense::click());
    if resp.clicked() {
        *on = !*on;
        resp.mark_changed();
    }
    follow(ui, &resp);
    resp.widget_info(|| egui::WidgetInfo::selected(egui::WidgetType::Checkbox, true, *on, text));
    let b = Rect::from_center_size(pos2(r.left() + 10.0, r.center().y), vec2(18.0, 18.0));
    let p = ui.painter();
    p.rect(
        b,
        0.0,
        if *on { a } else { RAISED },
        Stroke::new(
            if show_focus(ui, &resp) { 2.0_f32 } else { 1.0 },
            if *on || show_focus(ui, &resp) {
                a
            } else {
                Color32::from_rgb(0x55, 0x52, 0x50)
            },
        ),
    );
    if *on {
        p.add(Shape::line(
            vec![
                b.center() + vec2(-4.5, 0.0),
                b.center() + vec2(-1.2, 3.8),
                b.center() + vec2(5.0, -4.0),
            ],
            Stroke::new(2.4_f32, BG),
        ));
    }
    p.galley(
        pos2(r.left() + 30.0, r.center().y - g.size().y / 2.0),
        g,
        TEXT,
    );
    resp.on_hover_cursor(egui::CursorIcon::PointingHand)
}

pub fn heading(ui: &mut Ui, title: &str, sub: &str) {
    ui.spacing_mut().item_spacing.y = 4.0;
    ui.label(egui::RichText::new(title).font(display(27.0)));
    if !sub.is_empty() {
        ui.label(egui::RichText::new(sub).color(MUTED));
    }
    ui.add_space(10.0);
    ui.spacing_mut().item_spacing.y = 8.0;
}

pub fn small(ui: &mut Ui, text: &str, color: Color32) -> Response {
    ui.label(egui::RichText::new(text).font(body(13.0)).color(color))
}

pub fn section(ui: &mut Ui, text: &str) {
    ui.label(egui::RichText::new(text).font(strong(15.5)));
}

pub fn rule(ui: &mut Ui) {
    ui.add_space(8.0);
    let (r, _) = ui.allocate_exact_size(vec2(ui.available_width(), 1.0), Sense::hover());
    ui.painter()
        .hline(r.x_range(), r.center().y, Stroke::new(1.0_f32, LINE));
    ui.add_space(8.0);
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Sign {
    Good,
    Bad,
    Todo,
    Busy,
}

/// A small state mark in front of a line; differs in shape, not only in colour.
pub fn sign(ui: &mut Ui, s: Sign) {
    let (r, _) = ui.allocate_exact_size(vec2(22.0, 20.0), Sense::hover());
    let c = r.center();
    let a = accent(ui.ctx());
    let p = ui.painter();
    match s {
        Sign::Good => {
            p.add(Shape::line(
                vec![
                    c + vec2(-6.0, 0.5),
                    c + vec2(-1.8, 5.0),
                    c + vec2(6.5, -5.0),
                ],
                Stroke::new(2.6_f32, GOOD),
            ));
        }
        Sign::Bad => {
            let s = Stroke::new(2.6_f32, BAD);
            p.line_segment([c + vec2(-5.0, -5.0), c + vec2(5.0, 5.0)], s);
            p.line_segment([c + vec2(5.0, -5.0), c + vec2(-5.0, 5.0)], s);
        }
        Sign::Todo => {
            p.rect_stroke(
                Rect::from_center_size(c, vec2(11.0, 11.0)),
                0.0,
                Stroke::new(2.0_f32, a),
            );
        }
        Sign::Busy => {
            egui::Spinner::new()
                .size(16.0)
                .color(a)
                .paint_at(ui, Rect::from_center_size(c, vec2(16.0, 16.0)));
        }
    }
}

pub fn progress(ui: &mut Ui, f: f32) {
    let a = accent(ui.ctx());
    let (r, resp) = ui.allocate_exact_size(vec2(ui.available_width(), 12.0), Sense::hover());
    resp.widget_info(|| {
        let mut i = egui::WidgetInfo::new(egui::WidgetType::ProgressIndicator);
        i.value = Some(f as f64);
        i
    });
    let p = ui.painter();
    p.add(Shape::convex_polygon(slab(r, 6.0), RAISED, Stroke::NONE));
    let f = ui
        .ctx()
        .animate_value_with_time(Id::new("progress"), f.clamp(0.0, 1.0), 0.3);
    if f > 0.0 {
        let mut b = r;
        b.set_width((r.width() * f).max(12.0));
        p.add(Shape::convex_polygon(slab(b, 6.0), a, Stroke::NONE));
    }
}

pub fn log_box(ui: &mut Ui, text: &str, h: f32) {
    egui::Frame::none()
        .fill(Color32::from_rgb(0x08, 0x08, 0x09))
        .stroke(Stroke::new(1.0_f32, LINE))
        .inner_margin(10.0_f32)
        .show(ui, |ui| {
            egui::ScrollArea::vertical()
                .id_salt("log")
                .max_height(h)
                .stick_to_bottom(true)
                .auto_shrink([false, false])
                .show(ui, |ui| {
                    ui.add(
                        egui::Label::new(egui::RichText::new(text).monospace().color(MUTED))
                            .selectable(true),
                    );
                });
        });
}

// ---- the window ------------------------------------------------------------------------------

fn viewport(title: &str) -> egui::ViewportBuilder {
    egui::ViewportBuilder::default()
        .with_title(title)
        .with_inner_size(SIZE)
        .with_resizable(false)
        .with_maximize_button(false)
        .with_decorations(false)
        .with_icon(window_icon())
}

/// The window has no system frame: the top strip moves it, and it has its own two buttons.
pub fn window_buttons(ui: &mut Ui, r: Rect) {
    let strip = Rect::from_min_size(r.min, vec2(r.width() - 96.0, 36.0));
    let d = ui.interact(
        strip,
        Id::new("strip"),
        Sense {
            click: false,
            drag: true,
            focusable: false,
        },
    );
    if d.drag_started_by(egui::PointerButton::Primary) {
        ui.ctx().send_viewport_cmd(ViewportCommand::StartDrag);
    }
    for (k, name) in ["Minimize", "Close"].iter().enumerate() {
        let b = Rect::from_min_size(
            pos2(r.right() - 92.0 + 46.0 * k as f32, r.top()),
            vec2(46.0, 32.0),
        );
        let resp = ui.interact(b, Id::new(*name), MOUSE);
        describe(&resp, egui::WidgetType::Button, true, name);
        let p = ui.painter();
        if resp.hovered() || show_focus(ui, &resp) {
            p.rect_filled(
                b,
                0.0,
                if k == 1 {
                    Color32::from_rgb(0xC4, 0x2B, 0x1C)
                } else {
                    Color32::from_white_alpha(28)
                },
            );
        }
        let (c, s) = (b.center(), Stroke::new(1.3_f32, TEXT));
        if k == 0 {
            p.hline(c.x - 5.0..=c.x + 5.0, c.y, s);
        } else {
            p.line_segment([c + vec2(-5.0, -5.0), c + vec2(5.0, 5.0)], s);
            p.line_segment([c + vec2(5.0, -5.0), c + vec2(-5.0, 5.0)], s);
        }
        if resp.clicked() {
            ui.ctx().send_viewport_cmd(if k == 0 {
                ViewportCommand::Minimized(true)
            } else {
                ViewportCommand::Close
            });
        }
    }
    ui.painter()
        .rect_stroke(r.shrink(0.5), 0.0, Stroke::new(1.0_f32, LINE));
}

/// The area right of the left column, for a page. `shown` runs from 0 to 1 while it slides in.
pub fn page(ui: &mut Ui, r: Rect, shown: f32, add: impl FnOnce(&mut Ui)) {
    let area = Rect::from_min_max(pos2(r.left() + COLUMN, r.top()), r.max);
    ui.painter()
        .rect_filled(area, 0.0, PANEL.gamma_multiply(0.955 * shown));
    let inner = Rect::from_min_max(
        area.min + vec2(34.0 + 14.0 * (1.0 - shown), 46.0),
        area.max - vec2(34.0, 18.0),
    );
    let mut ui = ui.new_child(egui::UiBuilder::new().max_rect(inner));
    ui.set_clip_rect(area);
    ui.multiply_opacity(shown);
    add(&mut ui);
}

/// The part of a page that scrolls. `below` stays free under it, for a footer.
pub fn scroll(ui: &mut Ui, id: &str, below: f32, add: impl FnOnce(&mut Ui)) {
    let h = ui.max_rect().bottom() - below - ui.cursor().top();
    egui::ScrollArea::vertical()
        .id_salt(id)
        .max_height(h)
        .auto_shrink([false, true])
        .show(ui, |ui| {
            // the bar lies on the right edge
            ui.set_max_width(ui.available_width() - 14.0);
            add(ui)
        });
}

/// A row at the bottom of a page.
pub fn footer(ui: &mut Ui, add: impl FnOnce(&mut Ui)) {
    let r = ui.max_rect();
    let r = Rect::from_min_max(pos2(r.left(), r.bottom() - 36.0), r.max);
    let mut ui = ui.new_child(
        egui::UiBuilder::new()
            .max_rect(r)
            .layout(egui::Layout::left_to_right(egui::Align::Center)),
    );
    add(&mut ui);
}

/// Window options both programs use.
pub fn options(title: &str) -> eframe::NativeOptions {
    let shot = cfg!(feature = "shots") && std::env::var("RESTRIKE_SHOT").is_ok();
    let mut v = viewport(title);
    if shot {
        v = v.with_position([-4000.0, 100.0]).with_active(false);
    }
    eframe::NativeOptions {
        viewport: v,
        centered: !shot,
        multisampling: 4,
        ..Default::default()
    }
}

/// Error dialog without a window of our own (when the window itself can't open).
pub fn message(text: &str) {
    #[cfg(windows)]
    {
        use windows_sys::Win32::UI::WindowsAndMessaging::{MessageBoxW, MB_ICONERROR, MB_OK};
        let w = |s: &str| s.encode_utf16().chain(Some(0)).collect::<Vec<u16>>();
        let (t, c) = (w(text), w("Restrike"));
        // SAFETY: both strings are NUL-terminated UTF-16.
        unsafe {
            MessageBoxW(
                core::ptr::null_mut(),
                t.as_ptr(),
                c.as_ptr(),
                MB_OK | MB_ICONERROR,
            )
        };
    }
    #[cfg(not(windows))]
    eprintln!("{text}");
}

// ---- controller ------------------------------------------------------------------------------

/// XInput buttons as the keys that do the same thing.
pub fn pad_keys(buttons: u16, lx: i16, ly: i16) -> Vec<Key> {
    const DEAD: i16 = 18_000;
    let mut k = Vec::new();
    for (on, key) in [
        (buttons & 0x0001 != 0 || ly > DEAD, Key::ArrowUp),
        (buttons & 0x0002 != 0 || ly < -DEAD, Key::ArrowDown),
        (buttons & 0x0004 != 0 || lx < -DEAD, Key::ArrowLeft),
        (buttons & 0x0008 != 0 || lx > DEAD, Key::ArrowRight),
        (buttons & 0x1000 != 0, Key::Enter),    // A
        (buttons & 0x2000 != 0, Key::Escape),   // B
        (buttons & 0x0100 != 0, Key::PageUp),   // LB
        (buttons & 0x0200 != 0, Key::PageDown), // RB
    ] {
        if on {
            k.push(key);
        }
    }
    k
}

/// Reads the controllers on its own thread and hands over key presses (repeating while held).
pub struct Pad {
    queue: Arc<Mutex<Vec<Key>>>,
    focused: Arc<std::sync::atomic::AtomicBool>,
}

impl Pad {
    pub fn start(ctx: &egui::Context) -> Pad {
        let pad = Pad {
            queue: Default::default(),
            focused: Default::default(),
        };
        #[cfg(windows)]
        {
            let (q, focused, ctx) = (pad.queue.clone(), pad.focused.clone(), ctx.clone());
            std::thread::spawn(move || {
                use windows_sys::Win32::UI::Input::XboxController::{XInputGetState, XINPUT_STATE};
                let mut held: Vec<(Key, Instant)> = Vec::new();
                loop {
                    if !focused.load(std::sync::atomic::Ordering::Relaxed) {
                        held.clear();
                        std::thread::sleep(Duration::from_millis(250));
                        continue;
                    }
                    let mut now = Vec::new();
                    let mut any = false;
                    for i in 0..4 {
                        // SAFETY: XINPUT_STATE is plain data the call fills in.
                        let mut st: XINPUT_STATE = unsafe { std::mem::zeroed() };
                        if unsafe { XInputGetState(i, &mut st) } == 0 {
                            any = true;
                            let g = st.Gamepad;
                            now.extend(pad_keys(g.wButtons, g.sThumbLX, g.sThumbLY));
                        }
                    }
                    let t = Instant::now();
                    held.retain(|(k, _)| now.contains(k));
                    for k in now {
                        let arrow = matches!(
                            k,
                            Key::ArrowUp | Key::ArrowDown | Key::ArrowLeft | Key::ArrowRight
                        );
                        let fire = match held.iter_mut().find(|(h, _)| *h == k) {
                            None => {
                                held.push((k, t + Duration::from_millis(400)));
                                true
                            }
                            Some((_, next)) if arrow && t >= *next => {
                                *next = t + Duration::from_millis(110);
                                true
                            }
                            _ => false,
                        };
                        if fire {
                            q.lock().unwrap().push(k);
                            ctx.request_repaint();
                        }
                    }
                    // asking for controllers that aren't there is slow, so do that rarely
                    std::thread::sleep(Duration::from_millis(if any { 16 } else { 2000 }));
                }
            });
        }
        #[cfg(not(windows))]
        let _ = ctx;
        pad
    }

    /// `RESTRIKE_KEYS="ArrowDown Enter"`: press these, one every sixth frame.
    #[cfg(feature = "shots")]
    fn script(&self) {
        use std::sync::atomic::{AtomicUsize, Ordering};
        static FRAME: AtomicUsize = AtomicUsize::new(0);
        let n = FRAME.fetch_add(1, Ordering::Relaxed);
        if n < 12 || n % 6 != 0 {
            return;
        }
        let keys = std::env::var("RESTRIKE_KEYS").unwrap_or_default();
        if let Some(k) = keys
            .split_whitespace()
            .nth(n / 6 - 2)
            .and_then(Key::from_name)
        {
            self.queue.lock().unwrap().push(k);
        }
    }

    /// Call from `raw_input_hook`.
    pub fn feed(&self, raw: &mut egui::RawInput) {
        self.focused
            .store(raw.focused, std::sync::atomic::Ordering::Relaxed);
        #[cfg(feature = "shots")]
        if std::env::var("RESTRIKE_KEYS").is_ok() {
            raw.focused = true; // the off-screen window is never the active one
            self.script();
        }
        for key in self.queue.lock().unwrap().drain(..) {
            for pressed in [true, false] {
                raw.events.push(egui::Event::Key {
                    key,
                    physical_key: None,
                    pressed,
                    repeat: false,
                    modifiers: Default::default(),
                });
            }
        }
    }
}

// ---- pictures of the window, for checking the design ------------------------------------------

/// `RESTRIKE_SHOT=<file.png>`: draw the window off-screen, save a picture of it and quit.
/// Only in builds with the `shots` feature.
#[cfg(feature = "shots")]
pub fn shot(ctx: &egui::Context, frames: &mut u32) {
    let Ok(path) = std::env::var("RESTRIKE_SHOT") else {
        return;
    };
    *frames += 1;
    let wait: u32 = std::env::var("RESTRIKE_SHOT_FRAMES")
        .ok()
        .and_then(|v| v.parse().ok())
        .unwrap_or(70);
    if *frames == wait {
        ctx.send_viewport_cmd(ViewportCommand::Screenshot);
    }
    let img = ctx.input(|i| {
        i.raw.events.iter().find_map(|e| match e {
            egui::Event::Screenshot { image, .. } => Some(image.clone()),
            _ => None,
        })
    });
    if let Some(i) = img {
        let raw: Vec<u8> = i
            .pixels
            .iter()
            .flat_map(|c| [c.r(), c.g(), c.b()])
            .collect();
        let _ = image::save_buffer(
            path,
            &raw,
            i.size[0] as u32,
            i.size[1] as u32,
            image::ExtendedColorType::Rgb8,
        );
        std::process::exit(0);
    }
    ctx.request_repaint();
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wordmark_is_complete() {
        assert!(mark().width > 400.0);
        assert!(mark().parts.iter().any(|(b, _)| *b));
        assert!(mark().parts.iter().all(|(_, p)| p.len() >= 3));
    }

    #[test]
    fn karma_names_survive_the_file() {
        for k in Karma::ALL {
            assert_eq!(Karma::from_key(k.key()), k);
        }
        assert_eq!(Karma::from_key("?"), Karma::Disc);
    }

    #[test]
    fn controller_buttons() {
        assert_eq!(pad_keys(0x1000, 0, 0), vec![Key::Enter]);
        assert_eq!(pad_keys(0, 0, -30000), vec![Key::ArrowDown]);
        assert_eq!(pad_keys(0, 5000, 5000), vec![]);
        assert_eq!(pad_keys(0x0009, 0, 0), vec![Key::ArrowUp, Key::ArrowRight]);
    }

    /// One frame of an option row at a fixed place; returns what it changed to.
    fn row_frame(ctx: &egui::Context, i: usize, events: Vec<egui::Event>) -> Option<usize> {
        let mut out = None;
        let input = egui::RawInput {
            screen_rect: Some(Rect::from_min_size(Pos2::ZERO, vec2(700.0, 200.0))),
            events,
            ..Default::default()
        };
        let _ = ctx.run(input, |ctx| {
            egui::CentralPanel::default()
                .frame(egui::Frame::none())
                .show(ctx, |ui| {
                    out = option_row(ui, "Row", "hint", &["a", "b", "c"], i);
                });
        });
        out
    }

    #[test]
    fn option_row_mouse_and_keyboard() {
        let ctx = egui::Context::default();
        install(&ctx);
        let click = |x: f32| {
            let pos = pos2(x, 27.0);
            [true, false].map(|pressed| egui::Event::PointerButton {
                pos,
                button: egui::PointerButton::Primary,
                pressed,
                modifiers: Default::default(),
            })
        };
        let press = |i: usize, x: f32| {
            row_frame(&ctx, i, vec![egui::Event::PointerMoved(pos2(x, 27.0))]);
            let [down, up] = click(x);
            let a = row_frame(&ctx, i, vec![down]);
            a.or(row_frame(&ctx, i, vec![up]))
        };
        let (left, right) = (700.0 - 236.0 + 14.0, 700.0 - 8.0 - 14.0);
        assert_eq!(press(0, right), Some(1));
        assert_eq!(press(1, left), Some(0));
        assert_eq!(press(0, left), Some(2), "wraps around");
        assert_eq!(press(2, 100.0), Some(0), "the row itself steps on");
        // the row has the focus after that click
        let key = |key| egui::Event::Key {
            key,
            physical_key: None,
            pressed: true,
            repeat: false,
            modifiers: Default::default(),
        };
        row_frame(&ctx, 1, vec![]);
        assert_eq!(row_frame(&ctx, 1, vec![key(Key::ArrowRight)]), Some(2));
        assert_eq!(row_frame(&ctx, 1, vec![key(Key::ArrowLeft)]), Some(0));
        assert_eq!(row_frame(&ctx, 1, vec![]), None);
    }

    #[test]
    fn text_is_readable_on_its_background() {
        let lum = |c: Color32| {
            let f = |v: u8| {
                let v = v as f32 / 255.0;
                if v <= 0.03928 {
                    v / 12.92
                } else {
                    ((v + 0.055) / 1.055).powf(2.4)
                }
            };
            0.2126 * f(c.r()) + 0.7152 * f(c.g()) + 0.0722 * f(c.b())
        };
        let ratio = |a, b| {
            let (x, y): (f32, f32) = (lum(a), lum(b));
            (x.max(y) + 0.05) / (x.min(y) + 0.05)
        };
        for c in [TEXT, MUTED, GOOD, BAD] {
            assert!(ratio(c, RAISED) > 4.5, "{c:?}");
        }
        for k in Karma::ALL {
            assert!(ratio(k.accent(), PANEL) > 4.5, "{k:?}");
            assert!(ratio(k.accent(), BG) > 4.5, "{k:?}"); // dark text on the button
        }
    }
}
