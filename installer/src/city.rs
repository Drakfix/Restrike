//! The background while there is no picture from the player's own copy: a storm over a made-up city.
//!
//! It is drawn here, once, from shapes and noise. Nothing in it comes from the game. The result is two pictures of
//! one size: the city in greys, and the light on it, which the window adds in its own colour.

pub const W: usize = 1920;
pub const H: usize = 1080;

/// The tip of the tower's mast, as a part of the picture's size. The launcher's lightning strikes it.
pub const TIP: (f32, f32) = (0.754, 0.32);

pub struct City {
    pub grey: Vec<u8>,
    pub light: Vec<u8>,
}

pub struct Rand(pub u32);
impl Rand {
    pub fn next(&mut self) -> f32 {
        self.0 ^= self.0 << 13;
        self.0 ^= self.0 >> 17;
        self.0 ^= self.0 << 5;
        (self.0 % 10_000) as f32 / 10_000.0
    }
    fn range(&mut self, a: f32, b: f32) -> f32 {
        a + (b - a) * self.next()
    }
}

type P = (f32, f32);

fn smooth(a: f32, b: f32, x: f32) -> f32 {
    let t = ((x - a) / (b - a)).clamp(0.0, 1.0);
    t * t * (3.0 - 2.0 * t)
}

// ---- noise -----------------------------------------------------------------------------------

fn lattice(x: i32, y: i32, seed: u32) -> f32 {
    let mut h = (x as u32).wrapping_mul(0x9E37_79B1) ^ (y as u32).wrapping_mul(0x85EB_CA77) ^ seed;
    h = (h ^ (h >> 15)).wrapping_mul(0x2C1B_3C6D);
    h = (h ^ (h >> 12)).wrapping_mul(0x297A_2D39);
    ((h ^ (h >> 15)) & 0xFFFF) as f32 / 65535.0
}

fn noise(x: f32, y: f32, seed: u32) -> f32 {
    let (ix, iy) = (x.floor(), y.floor());
    let (fx, fy) = (x - ix, y - iy);
    let (ux, uy) = (fx * fx * (3.0 - 2.0 * fx), fy * fy * (3.0 - 2.0 * fy));
    let (ix, iy) = (ix as i32, iy as i32);
    let a = lattice(ix, iy, seed) * (1.0 - ux) + lattice(ix + 1, iy, seed) * ux;
    let b = lattice(ix, iy + 1, seed) * (1.0 - ux) + lattice(ix + 1, iy + 1, seed) * ux;
    a * (1.0 - uy) + b * uy
}

fn clouds(mut x: f32, mut y: f32, seed: u32) -> f32 {
    let (mut sum, mut amp) = (0.0, 0.5);
    for i in 0..5 {
        sum += amp * noise(x, y, seed + i);
        (x, y) = (1.6 * x + 1.2 * y, 1.6 * y - 1.2 * x);
        amp *= 0.5;
    }
    sum / 0.97
}

/// A soft field, worked out for every fourth pixel and blended between them.
fn field(f: impl Fn(f32, f32) -> f32) -> Vec<f32> {
    const N: usize = 4;
    let (w, h) = (W / N + 2, H / N + 2);
    let small: Vec<f32> = (0..w * h)
        .map(|i| f((i % w * N) as f32, (i / w * N) as f32))
        .collect();
    let mut out = Vec::with_capacity(W * H);
    for y in 0..H {
        let (sy, ty) = (y / N, (y % N) as f32 / N as f32);
        for x in 0..W {
            let (i, tx) = (sy * w + x / N, (x % N) as f32 / N as f32);
            let a = small[i] * (1.0 - tx) + small[i + 1] * tx;
            let b = small[i + w] * (1.0 - tx) + small[i + w + 1] * tx;
            out.push(a * (1.0 - ty) + b * ty);
        }
    }
    out
}

// ---- shapes ----------------------------------------------------------------------------------

/// How much of each pixel is covered.
struct Mask(Vec<f32>);

impl Mask {
    fn new() -> Self {
        Mask(vec![0.0; W * H])
    }

    /// Rows from `y0` to `y1`; `f` gives a row's left and right end.
    fn rows(&mut self, y0: f32, y1: f32, v: f32, f: impl Fn(f32) -> P) {
        for y in y0.max(0.0) as usize..(y1.ceil().max(0.0) as usize).min(H) {
            let cy = (y1.min(y as f32 + 1.0) - y0.max(y as f32)).clamp(0.0, 1.0);
            let (a, b) = f(y as f32 + 0.5);
            if b <= a {
                continue;
            }
            for x in a.max(0.0) as usize..(b.ceil().max(0.0) as usize).min(W) {
                let c = (b.min(x as f32 + 1.0) - a.max(x as f32)).clamp(0.0, 1.0) * cy * v;
                let m = &mut self.0[y * W + x];
                *m = m.max(c);
            }
        }
    }

    fn rect(&mut self, x0: f32, y0: f32, x1: f32, y1: f32) {
        self.rows(y0, y1, 1.0, |_| (x0, x1));
    }

    /// Centred on `x`, `w0` wide at the top and `w1` at the bottom.
    fn taper(&mut self, x: f32, y0: f32, y1: f32, w0: f32, w1: f32) {
        self.rows(y0, y1, 1.0, |y| {
            let w = w0 + (w1 - w0) * (y - y0) / (y1 - y0);
            (x - w / 2.0, x + w / 2.0)
        });
    }

    fn line(&mut self, a: P, b: P, w: f32, v: f32) {
        let r = w / 2.0 + 1.0;
        let (dx, dy) = (b.0 - a.0, b.1 - a.1);
        let l2 = (dx * dx + dy * dy).max(1e-3);
        let clamp = |v: f32, n: usize| v.clamp(0.0, n as f32) as usize;
        for y in clamp(a.1.min(b.1) - r, H)..clamp(a.1.max(b.1) + r + 1.0, H) {
            for x in clamp(a.0.min(b.0) - r, W)..clamp(a.0.max(b.0) + r + 1.0, W) {
                let (px, py) = (x as f32 + 0.5 - a.0, y as f32 + 0.5 - a.1);
                let t = ((px * dx + py * dy) / l2).clamp(0.0, 1.0);
                let d = ((px - t * dx).powi(2) + (py - t * dy).powi(2)).sqrt();
                let c = (w / 2.0 + 0.5 - d).clamp(0.0, 1.0) * v * w.min(1.0);
                let m = &mut self.0[y * W + x];
                *m = m.max(c);
            }
        }
    }

    /// A wire that hangs through by `sag`.
    fn wire(&mut self, a: P, b: P, sag: f32, w: f32) {
        let at = |t: f32| {
            let y = a.1 + (b.1 - a.1) * t + sag * 4.0 * t * (1.0 - t);
            (a.0 + (b.0 - a.0) * t, y)
        };
        for i in 0..40 {
            self.line(at(i as f32 / 40.0), at((i + 1) as f32 / 40.0), w, 1.0);
        }
    }

    /// Three box blurs, close to a round one.
    fn blur(&mut self, r: usize) {
        let k = 1.0 / (2 * r + 1) as f32;
        let mut line = vec![0.0; W.max(H)];
        for _ in 0..3 {
            for (n, count, step, next) in [(W, H, 1, W), (H, W, W, 1)] {
                for c in 0..count {
                    let at = |i: usize| c * next + i * step;
                    let mut sum: f32 = (0..=r.min(n - 1)).map(|i| self.0[at(i)]).sum();
                    for (i, l) in line[..n].iter_mut().enumerate() {
                        *l = sum * k;
                        if i + r + 1 < n {
                            sum += self.0[at(i + r + 1)];
                        }
                        if i >= r {
                            sum -= self.0[at(i - r)];
                        }
                    }
                    for (i, l) in line[..n].iter().enumerate() {
                        self.0[at(i)] = *l;
                    }
                }
            }
        }
    }
}

/// One depth of the city: outlines, darker marks on the walls, and lit windows.
struct Layer {
    shape: Mask,
    marks: Mask,
    lit: Mask,
}

impl Layer {
    fn new() -> Self {
        Layer {
            shape: Mask::new(),
            marks: Mask::new(),
            lit: Mask::new(),
        }
    }

    /// `k` is the size of a window here; `lit` how many of them have light.
    fn windows(&mut self, r: [f32; 4], k: f32, lit: f32, rnd: &mut Rand) {
        let [x0, y0, x1, y1] = r;
        let (w, h) = (7.0 * k, 12.0 * k);
        let cols = ((x1 - x0 - 8.0 * k) / (15.0 * k)).floor().max(1.0);
        let step = (x1 - x0 - 8.0 * k) / cols;
        let mut y = y0 + 12.0 * k;
        while y + h < y1 {
            // light comes in groups: a floor somebody still works on
            let floor = if rnd.next() < 0.12 { 5.0 } else { 0.6 };
            for c in 0..cols as usize {
                let x = x0 + 4.0 * k + step * (c as f32 + 0.5) - w / 2.0;
                let v = rnd.range(0.55, 1.0);
                self.marks.rows(y, y + h, v, |_| (x, x + w));
                if rnd.next() < lit * floor {
                    let v = rnd.range(0.25, 1.0);
                    let top = y + h * if rnd.next() < 0.4 { 0.45 } else { 0.0 };
                    self.lit.rows(top, y + h, v, |_| (x, x + w));
                }
            }
            y += 23.0 * k;
        }
    }

    fn water_tower(&mut self, x: f32, base: f32, k: f32) {
        let m = &mut self.shape;
        let (w, h) = (34.0 * k, 38.0 * k);
        let top = base - 30.0 * k - h;
        m.taper(x, top - 15.0 * k, top, 2.0 * k, w + 5.0 * k);
        m.taper(x, top, top + h, w * 0.95, w);
        m.rect(x - w * 0.56, top + h, x + w * 0.56, top + h + 3.0 * k);
        for s in [-1.0, 1.0] {
            m.line(
                (x + s * w * 0.40, top + h),
                (x + s * w * 0.48, base),
                2.6 * k,
                1.0,
            );
            m.line(
                (x + s * w * 0.42, top + h),
                (x - s * w * 0.46, base),
                1.3 * k,
                1.0,
            );
        }
        m.line((x, top + h), (x, base), 2.0 * k, 1.0);
        for i in 1..5 {
            let y = top + h * i as f32 / 5.0;
            self.marks
                .rows(y, y + 1.4 * k, 0.8, |_| (x - w / 2.0, x + w / 2.0));
        }
    }

    fn aerial(&mut self, x: f32, base: f32, h: f32, k: f32) {
        self.shape.line((x, base), (x, base - h), 2.0 * k, 1.0);
        for i in 0..4 {
            let (y, l) = (
                base - h * (0.62 + 0.11 * i as f32),
                (13.0 - 2.4 * i as f32) * k,
            );
            self.shape
                .line((x - l, y), (x + l, y + 1.5 * k), 1.2 * k, 1.0);
        }
    }

    /// What stands on a flat roof.
    fn roof(&mut self, x0: f32, x1: f32, y: f32, k: f32, rnd: &mut Rand) {
        let w = x1 - x0;
        self.shape.rect(x0 - 3.0 * k, y, x1 + 3.0 * k, y + 5.0 * k);
        self.shape
            .rect(x0 - 1.5 * k, y + 5.0 * k, x1 + 1.5 * k, y + 8.0 * k);
        if w < 50.0 * k {
            return;
        }
        let at = |r: &mut Rand| x0 + w * r.range(0.16, 0.84);
        if rnd.next() < 0.75 {
            let (c, bw, bh) = (
                at(rnd),
                rnd.range(18.0, 34.0) * k,
                rnd.range(14.0, 26.0) * k,
            );
            self.shape.rect(c - bw / 2.0, y - bh, c + bw / 2.0, y);
            self.shape.rect(
                c - bw / 2.0 - 2.0 * k,
                y - bh,
                c + bw / 2.0 + 2.0 * k,
                y - bh + 3.0 * k,
            );
        }
        if rnd.next() < 0.45 && w > 80.0 * k {
            let c = at(rnd);
            self.water_tower(c, y, k * rnd.range(0.85, 1.15));
        }
        for _ in 0..(rnd.next() * 3.0) as usize {
            let (c, h) = (at(rnd), rnd.range(6.0, 15.0) * k);
            self.shape.rect(c - 3.0 * k, y - h, c + 3.0 * k, y);
        }
        if rnd.next() < 0.5 {
            let (c, h) = (at(rnd), rnd.range(35.0, 80.0) * k);
            self.aerial(c, y, h, k * 0.8);
        }
    }

    fn building(&mut self, x: f32, w: f32, top: f32, k: f32, lit: f32, rnd: &mut Rand) {
        let bottom = H as f32;
        let steps = if w > 90.0 * k {
            (rnd.next() * 3.0) as usize
        } else {
            0
        };
        let (mut x0, mut x1, mut y) = (x, x + w, top + steps as f32 * 46.0 * k);
        self.shape.rect(x0, y, x1, bottom);
        self.windows([x0, y + 6.0 * k, x1, bottom], k, lit, rnd);
        for _ in 0..steps {
            self.roof(x0, x1, y, k, &mut Rand(1));
            let (a, b) = (rnd.range(0.10, 0.18), rnd.range(0.10, 0.18));
            (x0, x1) = (x0 + w * a, x1 - w * b);
            self.shape.rect(x0, y - 46.0 * k, x1, y + 1.0);
            self.windows([x0, y - 42.0 * k, x1, y], k, lit, rnd);
            y -= 46.0 * k;
        }
        self.roof(x0, x1, y, k, rnd);
    }

    /// Landings, railings and ladders down the front of a house.
    fn fire_escape(&mut self, x: f32, w: f32, y0: f32, floor: f32, k: f32) {
        let mut y = y0;
        let mut left = true;
        while y < H as f32 {
            let m = &mut self.shape;
            m.rect(x, y, x + w, y + 3.0 * k);
            m.rect(x, y - 17.0 * k, x + w, y - 15.6 * k);
            for i in 0..=9 {
                let bx = x + w * i as f32 / 9.0;
                m.line((bx, y - 17.0 * k), (bx, y), 1.2 * k, 1.0);
            }
            let (a, b) = if left { (0.12, 0.82) } else { (0.82, 0.12) };
            for s in [0.0, 9.0 * k] {
                m.line((x + w * a + s, y), (x + w * b + s, y + floor), 1.8 * k, 1.0);
            }
            left = !left;
            y += floor;
        }
    }

    /// The tower in the middle: stepped, with a lantern and a mast.
    fn tower(&mut self, tip: P, rnd: &mut Rand) {
        let (x, y) = tip;
        let m = &mut self.shape;
        m.taper(x, y, y + 74.0, 1.6, 5.0);
        for (dy, w) in [(30.0, 13.0), (46.0, 19.0), (60.0, 25.0)] {
            m.rect(x - w / 2.0, y + dy, x + w / 2.0, y + dy + 2.4);
        }
        m.taper(x, y + 72.0, y + 112.0, 12.0, 44.0);
        m.rect(x - 27.0, y + 110.0, x + 27.0, y + 117.0);
        let steps = [
            (117.0, 23.0),
            (152.0, 40.0),
            (212.0, 58.0),
            (318.0, 76.0),
            (470.0, 96.0),
        ];
        for (i, (dy, half)) in steps.iter().enumerate() {
            let end = steps.get(i + 1).map_or(H as f32, |s| y + s.0);
            let top = y + dy;
            self.shape.rect(x - half, top, x + half, end + 1.0);
            self.shape
                .rect(x - half - 3.0, top, x + half + 3.0, top + 4.0);
            for s in [-1.0, 1.0] {
                // corner blocks
                let c = x + s * (half - 5.0);
                self.shape.rect(c - 5.0, top - 12.0, c + 5.0, top);
            }
            let ribs = (half / 9.5) as i32;
            for r in -ribs..=ribs {
                let rx = x + r as f32 * 9.0;
                if i == 0 {
                    // the lantern
                    self.lit
                        .rows(top + 9.0, end - 6.0, 0.9, |_| (rx - 2.6, rx + 2.6));
                    continue;
                }
                let mut wy = top + 13.0;
                while wy + 9.0 < end {
                    self.marks.rows(wy, wy + 9.0, 0.9, |_| (rx - 2.4, rx + 2.4));
                    if rnd.next() < 0.05 {
                        let v = rnd.range(0.3, 0.9);
                        self.lit.rows(wy, wy + 9.0, v, |_| (rx - 2.4, rx + 2.4));
                    }
                    wy += 14.0;
                }
            }
        }
    }
}

/// From `a` to `b` with kinks, each half as large as the one before.
pub fn jag(a: P, b: P, mut amount: f32, rounds: usize, rnd: &mut Rand) -> Vec<P> {
    let mut pts = vec![a, b];
    for _ in 0..rounds {
        let mut next = Vec::with_capacity(pts.len() * 2);
        for w in pts.windows(2) {
            let (dx, dy) = (w[1].0 - w[0].0, w[1].1 - w[0].1);
            let l = (dx * dx + dy * dy).sqrt().max(1e-3);
            let o = amount * (2.0 * rnd.next() - 1.0) / l;
            next.push(w[0]);
            next.push((w[0].0 + dx * 0.5 - dy * o, w[0].1 + dy * 0.5 + dx * o));
        }
        next.push(b);
        pts = next;
        amount *= 0.55;
    }
    pts
}

// ---- the picture -----------------------------------------------------------------------------

pub fn draw() -> City {
    let tip = (TIP.0 * W as f32, TIP.1 * H as f32);
    let (w, h) = (W as f32, H as f32);
    let mut rnd = Rand(0x51ED);

    let mut core = Mask::new();
    let main = jag((tip.0 + 92.0, -20.0), tip, 70.0, 6, &mut Rand(0x2F6B));
    for (i, s) in main.windows(2).enumerate() {
        core.line(s[0], s[1], 3.4 + 1.6 * (i as f32 / main.len() as f32), 1.0);
    }
    let mut r = Rand(0x77A1);
    for (from, dx, dy, v) in [
        (0.22, -330.0, 150.0, 0.55),
        (0.40, 260.0, 130.0, 0.5),
        (0.56, -170.0, 150.0, 0.45),
        (0.70, 120.0, 95.0, 0.4),
    ] {
        let a = main[(main.len() as f32 * from) as usize];
        let b = (a.0 + dx, a.1 + dy);
        let arm = jag(a, b, 42.0, 5, &mut r);
        let n = arm.len() as f32;
        for (i, s) in arm.windows(2).enumerate() {
            let t = 1.0 - i as f32 / n;
            core.line(s[0], s[1], 0.7 + 1.7 * t, v * (0.35 + 0.65 * t));
        }
        let c = arm[arm.len() / 2];
        let twig = jag(c, (c.0 + dx * 0.25, c.1 + dy * 0.75), 22.0, 4, &mut r);
        for s in twig.windows(2) {
            core.line(s[0], s[1], 1.0, v * 0.5);
        }
    }
    let mut glow = Mask(core.0.clone());
    glow.blur(5);
    let mut halo = Mask(core.0.clone());
    halo.blur(26);

    // How strongly the strike lights a place: the distance to the line it follows.
    let near = |x: f32, y: f32| {
        let t = (y / tip.1).clamp(0.0, 1.0);
        let lx = tip.0 + 92.0 * (1.0 - t);
        ((x - lx).powi(2) + (y - tip.1 * t).powi(2)).sqrt()
    };
    let shine = |x: f32, y: f32| {
        let d = near(x, y);
        0.75 * (-d / 210.0).exp() + 0.42 * (-d / 620.0).exp()
    };
    let sky = |x: f32, y: f32| {
        let (u, v) = (x / 330.0, y / 175.0);
        let (a, b) = (clouds(u, v, 11), clouds(u + 5.2, v + 1.3, 23));
        clouds(u + 1.9 * a, v + 1.5 * b, 37)
    };
    let mist = |x: f32, y: f32| {
        let (u, v) = (x / 300.0, y / 150.0);
        clouds(u + 1.5 * clouds(u, v, 51), v, 67)
    };
    let (shine, sky, mist) = std::thread::scope(|s| {
        let (a, b) = (s.spawn(|| field(shine)), s.spawn(|| field(sky)));
        (a.join().unwrap(), b.join().unwrap(), field(mist))
    });

    let mut grey = vec![0.0f32; W * H];
    let mut light = vec![0.0f32; W * H];
    for i in 0..W * H {
        let y = (i / W) as f32 / h;
        let n = smooth(0.30, 0.78, sky[i]);
        grey[i] = 0.016 + 0.085 * n * (1.0 - 0.45 * y) + 0.02 * y + 0.16 * shine[i] * n * n;
        light[i] = shine[i] * (0.10 + 0.62 * n * n) + 0.018 * n;
        light[i] += 0.55 * glow.0[i] * 2.2 + 1.9 * halo.0[i];
        grey[i] = grey[i].max(core.0[i]) + 0.8 * glow.0[i];
    }

    // far to near: (window size, tone, haze over it, light in windows)
    let layers = [
        (0.42, 0.052, 0.80, 0.020),
        (0.62, 0.042, 0.72, 0.028),
        (0.85, 0.032, 0.62, 0.030),
        (1.30, 0.021, 0.30, 0.022),
        (1.90, 0.010, 0.00, 0.000),
    ];
    for (n, (k, tone, haze, lit)) in layers.into_iter().enumerate() {
        let mut l = Layer::new();
        match n {
            0..=2 => {
                let mut x = -40.0 * rnd.next();
                while x < w {
                    let bw = rnd.range(85.0, 210.0) * k * 1.25;
                    let c = (x + bw / 2.0) / w;
                    // lower around the tower, so that it stands alone
                    let gap = (-((c - TIP.0) / 0.13).powi(2)).exp();
                    let base = [0.47, 0.57, 0.68][n] + [0.10, 0.12, 0.13][n] * gap;
                    let top = h * (base + rnd.range(-0.12, 0.07) * (1.0 - 0.6 * gap));
                    l.building(x, bw, top, k, lit, &mut rnd);
                    x += bw
                        + if rnd.next() < 0.3 {
                            rnd.range(2.0, 22.0) * k
                        } else {
                            -2.0
                        };
                }
                if n == 1 {
                    l.tower(tip, &mut rnd);
                }
            }
            3 => {
                for (x, bw, top) in [
                    (-30.0, 250.0, 0.50),
                    (212.0, 215.0, 0.66),
                    (470.0, 260.0, 0.42),
                    (742.0, 190.0, 0.69),
                    (1610.0, 205.0, 0.60),
                    (1788.0, 220.0, 0.36),
                ] {
                    l.building(x, bw, h * top, k, lit, &mut rnd);
                }
                l.water_tower(905.0, h * 0.69, 1.25);
                l.fire_escape(690.0, 84.0, h * 0.50, 62.0, 1.0);
                l.fire_escape(1752.0, 82.0, h * 0.44, 62.0, 1.0);
            }
            _ => {
                // the roof one stands on
                let y = h * 0.945;
                l.shape.rect(0.0, y, w, h);
                l.shape.rect(1010.0, y - 26.0, 1130.0, h);
                l.shape.rect(1002.0, y - 32.0, 1138.0, y - 24.0);
                l.water_tower(1690.0, y + 4.0, 3.1);
                // a pole with two arms, and the wires on them
                let (px, top) = (1190.0, h * 0.665);
                l.shape.taper(px, top, y, 8.0, 13.0);
                for (dy, half) in [(16.0, 62.0), (50.0, 46.0)] {
                    let ay = top + dy;
                    l.shape.rect(px - half, ay, px + half, ay + 6.0);
                    for s in [-1.0, 1.0] {
                        l.shape
                            .line((px + s * half * 0.55, ay + 4.0), (px, ay + 30.0), 2.6, 1.0);
                    }
                    for i in [-1.0, -0.62, 0.62, 1.0] {
                        let x = px + i * (half - 5.0);
                        l.shape.rect(x - 2.6, ay - 10.0, x + 2.6, ay);
                        l.shape
                            .wire((x, ay - 9.0), (720.0, h * 0.585 + dy + 9.0 * i), 62.0, 1.4);
                        l.shape
                            .wire((x, ay - 9.0), (1800.0, h * 0.560 + dy + 9.0 * i), 78.0, 1.4);
                    }
                }
                l.shape.rect(px + 7.0, top + 66.0, px + 29.0, top + 104.0);
                for (x, up) in [(1236.0, 40.0), (1262.0, 58.0), (1500.0, 34.0)] {
                    l.shape.rect(x - 9.0, y - up, x + 9.0, y);
                    l.shape.rect(x - 13.0, y - up - 6.0, x + 13.0, y - up);
                }
            }
        }
        let mut lamps = Mask(l.lit.0.clone());
        lamps.blur((3.0 + 3.0 * k) as usize);

        for i in 0..W * H {
            let m = l.shape.0[i];
            let (x, y) = (i % W, i / W);
            if m > 0.0 {
                // edges towards the light catch it
                let (dx, dy) = (tip.0 - x as f32, tip.1 * 0.8 - y as f32);
                let d = (dx * dx + dy * dy).sqrt().max(1.0);
                let reach = 1.0 + 1.5 * k;
                let (ex, ey) = (x as f32 + dx / d * reach, y as f32 + dy / d * reach);
                let out = |x: f32, y: f32| {
                    let (x, y) = (x.max(0.0) as usize, y.max(0.0) as usize);
                    1.0 - l.shape.0[y.min(H - 1) * W + x.min(W - 1)]
                };
                let edge = out(ex, ey).max(0.6 * out(x as f32, y as f32 - reach));
                let wall = 1.0 - 0.45 * l.marks.0[i];
                let g = tone * wall * (0.75 + 0.5 * mist[i]) + (0.012 + 0.09 * shine[i]) * edge;
                let s = shine[i] * (0.10 * wall * (1.0 - 0.18 * n as f32) + 1.15 * edge);
                grey[i] = grey[i] * (1.0 - m) + m * g;
                light[i] = light[i] * (1.0 - m) + m * s;
                light[i] += 0.72 * l.lit.0[i] * m;
                grey[i] += 0.16 * l.lit.0[i] * m;
            }
            light[i] += 0.5 * lamps.0[i];
            // haze and smoke in the streets, before the next houses
            let y = y as f32 / h;
            let puff = smooth(0.30, 0.72, mist[i]);
            let f = haze * smooth(0.40, 0.92, y + 0.42 * (mist[i] - 0.5)) * (0.25 + 0.95 * puff);
            let f = f.clamp(0.0, 0.92);
            grey[i] = grey[i] * (1.0 - f) + f * (0.085 + 0.085 * puff);
            light[i] = light[i] * (1.0 - f) + f * (0.03 + (0.35 + 0.75 * puff) * shine[i]);
        }
    }

    let mut r = Rand(0x9E37_79B9);
    let mut byte = |v: f32| {
        // a little grain: dark gradients show steps without it
        let v = v.max(0.0);
        let v = v / (1.0 + 0.28 * v);
        (v * 255.0 + 1.6 * (r.next() + r.next() - 1.0) + 0.5).clamp(0.0, 255.0) as u8
    };
    let mut city = City {
        grey: Vec::with_capacity(W * H),
        light: Vec::with_capacity(W * H),
    };
    for i in 0..W * H {
        let (x, y) = ((i % W) as f32 / w - 0.6, (i / W) as f32 / h - 0.45);
        let v = 1.0 - 0.55 * smooth(0.25, 0.85, (x * x + y * y).sqrt());
        city.grey.push(byte(grey[i] * v));
        city.light.push(byte(light[i] * v));
    }
    city
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_city_is_the_same_every_time_and_the_strike_meets_the_mast() {
        let again = std::thread::spawn(draw);
        let c = draw();
        assert_eq!((c.grey.len(), c.light.len()), (W * H, W * H));
        assert!(c.grey == again.join().unwrap().grey);
        let (x, y) = ((TIP.0 * W as f32) as usize, (TIP.1 * H as f32) as usize);
        let bright = (y - 8..y).any(|y| {
            c.grey[y * W + x - 6..y * W + x + 6]
                .iter()
                .any(|v| *v > 170)
        });
        assert!(bright, "no lightning at the tip of the mast");
        // the menu's side stays dark enough to read on
        let left = (0..H).flat_map(|y| &c.grey[y * W..y * W + 600]);
        assert!(left.map(|v| *v as u64).sum::<u64>() / ((H * 600) as u64) < 40);
    }
}
