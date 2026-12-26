"""Draws Restrike's own wordmark and icon (no game artwork).

    python installer/brand/make_brand.py

Writes, next to this file: wordmark.txt (the polygons the launcher and Setup draw), restrike.svg and
restrike-dark.svg (README, dark and light backgrounds) and restrike.ico (program icon). Needs Pillow.
"""
from pathlib import Path

HERE = Path(__file__).resolve().parent
AMBER, WHITE, INK, BG = "#F2A81D", "#EDEBE6", "#17130E", "#0A0A0B"

# Letters are convex pieces on a grid 100 units high; pieces overlap so no seam shows.
E_ = (58, [[(0, 0), (22, 0), (22, 100), (0, 100)], [(10, 0), (58, 0), (50, 20), (10, 20)],
           [(10, 40), (50, 40), (43, 59), (10, 59)], [(10, 80), (58, 80), (50, 100), (10, 100)]])
R_ = (66, [[(0, 0), (22, 0), (22, 100), (0, 100)], [(10, 0), (52, 0), (64, 12), (64, 20), (10, 20)],
           [(42, 10), (64, 12), (64, 48), (42, 50)], [(10, 40), (64, 40), (64, 48), (52, 60), (10, 60)],
           [(22, 54), (46, 54), (67, 100), (42, 100)]])
S_ = (62, [[(12, 0), (62, 0), (54, 20), (0, 20), (0, 12)], [(0, 12), (22, 12), (22, 50), (0, 48)],
           [(0, 40), (50, 40), (62, 52), (62, 60), (12, 60), (0, 48)], [(40, 50), (62, 52), (62, 88), (40, 88)],
           [(8, 80), (62, 80), (62, 88), (50, 100), (0, 100)]])
T_ = (64, [[(6, 0), (64, 0), (56, 20), (0, 20)], [(20, 10), (42, 10), (42, 100), (20, 100)]])
K_ = (68, [[(0, 0), (22, 0), (22, 100), (0, 100)], [(42, 0), (67, 0), (36, 58), (14, 58)],
           [(20, 42), (42, 38), (69, 100), (44, 100)]])
BOLT = (50, [[(40, -20), (0, 58), (27, 42)], [(0, 58), (24, 58), (27, 42)],
             [(27, 42), (24, 58), (10, 122)], [(27, 42), (10, 122), (50, 40)]])
GAP = 15


def layout():
    x, out = 0, []
    for w, polys, bolt in [(*R_, 0), (*E_, 0), (*S_, 0), (*T_, 0), (*R_, 0), (*BOLT, 1), (*K_, 0), (*E_, 0)]:
        if bolt:
            x -= 3
        out += [(bolt, [(px + x, py) for px, py in p]) for p in polys]
        x += w + GAP - (3 if bolt else 0)
    return x - GAP, out


def svg(path, ink):
    w, polys = layout()
    s = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="-4 -24 {w + 8} 150" role="img" aria-label="Restrike">']
    for bolt, p in polys:
        c = AMBER if bolt else ink
        s.append(f'<polygon fill="{c}" stroke="{c}" stroke-width=".6" points="' + " ".join(f"{x},{y}" for x, y in p) + '"/>')
    path.write_text("\n".join(s + ["</svg>", ""]), encoding="utf-8", newline="\n")


def icon(n):
    from PIL import Image, ImageDraw
    k = 8
    im = Image.new("RGBA", (n * k, n * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.rounded_rectangle([0, 0, n * k - 1, n * k - 1], radius=n * k * 0.16, fill=BG)
    # A wider bolt than in the wordmark, more so in the small sizes, or it turns into a scratch.
    h = (0.92 if n <= 32 else 0.84) * n * k / 142
    wide = h * (2.1 if n <= 24 else 1.7)
    ox, oy = n * k / 2 - 25 * wide, n * k / 2 - 51 * h
    for p in BOLT[1]:
        d.polygon([(ox + x * wide, oy + y * h) for x, y in p], fill=AMBER, outline=AMBER)
    return im.resize((n, n), Image.LANCZOS)


if __name__ == "__main__":
    w, polys = layout()
    rows = [f"width {w}"] + [("bolt " if b else "ink ") + " ".join(f"{x},{y}" for x, y in p) for b, p in polys]
    (HERE / "wordmark.txt").write_text("\n".join(rows) + "\n", encoding="utf-8", newline="\n")
    svg(HERE / "restrike-dark.svg", WHITE)
    svg(HERE / "restrike.svg", INK)
    sizes = [16, 20, 24, 32, 48, 64, 128, 256]
    ims = [icon(n) for n in sizes]
    ims[-1].save(HERE / "restrike.ico", sizes=[(n, n) for n in sizes], append_images=ims[:-1])
    icon(256).save(HERE / "restrike-icon.png")
