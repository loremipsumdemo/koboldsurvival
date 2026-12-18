"""Starting shapes for tools/make_items_ai.py: a shaded silhouette of an item at 1024 x 1024 on the backdrop colour.

The model paints over one of these (img2img, see SHAPE_DENOISE in make_items_ai.py), so it keeps the outline, the
proportions and the colours, and adds the detail and the painted look. They replace make_items.py's 32-unit drawings
for items where those came back as grids, bars and rakes (blocky starts stay blocky), and for items the model drew as
something else (a face in a hood, a gem for a stone).

What makes a good start:
  - the item's true silhouette, big (filling about 70% of the square), seen the way it should be drawn (armour front on,
    shoes and skulls from the side so no face appears);
  - volume: each part is lit from the top left (shade() does this), so the model reads a 3D object, not a flat badge;
  - only the colours the item has, and the pattern the material has (staggered plates, mail rings, wood planks) in
    small irregular marks, never a regular square grid, which the model copies as a grid;
  - no eyes or openings that look like a face, and nothing behind the item.

Add one: write a function (c) that draws on a Pic, and list it in SHAPES under the item's full name (material + name).
Run python tools/item_shapes.py "Name" ... to write the starts to out/art_preview/shapes/ and look at them.
"""
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

N = 1024
EDGE = (30, 20, 22)


def mix(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def light(col, t=0.35):
    return mix(col, (255, 255, 255), t)


def dark(col, t=0.4):
    return mix(col, (0, 0, 0), t)


def rot(points, deg, cx=512, cy=512):
    a = math.radians(deg)
    ca, sa = math.cos(a), math.sin(a)
    return [(cx + (x - cx) * ca - (y - cy) * sa, cy + (x - cx) * sa + (y - cy) * ca) for x, y in points]


def capsule(p, q, w):
    """A thick round-ended line from p to q as a polygon (for rotated handles, shafts and bones)."""
    a = math.atan2(q[1] - p[1], q[0] - p[0])
    r = w / 2
    pts = []
    for (cx, cy), start in ((q, a - math.pi / 2), (p, a + math.pi / 2)):
        for k in range(13):
            t = start + math.pi * k / 12
            pts.append((cx + math.cos(t) * r, cy + math.sin(t) * r))
    return pts


class Pic:
    def __init__(self, back):
        self.im = Image.new('RGB', (N, N), back)
        self.edge = 9

    def mask(self, fn):
        m = Image.new('L', (N, N), 0)
        fn(ImageDraw.Draw(m))
        return m

    def shade(self, m, col, top=0.38, bottom=0.42, outline=True):
        """Fills mask m with col lit from the top left: lighter there, darker at the bottom right, dark outline."""
        box = m.getbbox()
        if not box:
            return
        x0, y0, x1, y1 = box
        w, h = max(1, x1 - x0), max(1, y1 - y0)
        v = Image.linear_gradient('L')
        g = Image.blend(v, v.transpose(Image.Transpose.ROTATE_90).transpose(Image.Transpose.FLIP_LEFT_RIGHT), 0.5)
        g = g.resize((w, h))
        lo, hi = light(col, top), dark(col, bottom)
        fill = Image.composite(Image.new('RGB', (w, h), hi), Image.new('RGB', (w, h), lo), g)
        layer = self.im.copy()
        layer.paste(fill, (x0, y0))
        if outline:
            grown = m.filter(ImageFilter.MaxFilter(self.edge * 2 + 1))
            self.im.paste(EDGE, (0, 0), grown)
        self.im.paste(layer, (0, 0), m)

    def poly(self, pts, col, **kw):
        self.shade(self.mask(lambda d: d.polygon(pts, fill=255)), col, **kw)

    def ellipse(self, box, col, **kw):
        self.shade(self.mask(lambda d: d.ellipse(box, fill=255)), col, **kw)

    def rrect(self, box, r, col, **kw):
        self.shade(self.mask(lambda d: d.rounded_rectangle(box, r, fill=255)), col, **kw)

    def bar(self, p, q, w, col, **kw):
        self.poly(capsule(p, q, w), col, **kw)

    def stroke(self, pts, w, col, **kw):
        """A thick curve through pts with round ends, shaded as one part."""
        def fn(d):
            d.line(pts, fill=255, width=int(w), joint='curve')
            for x, y in (pts[0], pts[-1]):
                d.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=255)
        self.shade(self.mask(fn), col, **kw)

    def marks(self, clip, fn):
        """Draws fn(draw) on a layer kept only inside the clip mask (patterns on a part)."""
        layer = Image.new('RGBA', (N, N), (0, 0, 0, 0))
        fn(ImageDraw.Draw(layer))
        a = ImageChops.multiply(layer.getchannel('A'), clip)
        self.im.paste(layer.convert('RGB'), (0, 0), a)


def pmask(c, pts):
    return c.mask(lambda d: d.polygon(pts, fill=255))


# Colours
IVORY = (232, 220, 190)
BONE = (226, 214, 186)
LEATHER = (130, 78, 44)
LEATHER_D = (92, 54, 32)
IRON = (140, 146, 156)
STEEL = (176, 186, 200)
SILVER = (206, 212, 224)
BRONZE = (196, 132, 58)
GOLD = (236, 186, 52)
RED = (186, 40, 40)
WOOD = (150, 98, 52)
MEAT = (200, 48, 58)
FAT = (246, 222, 214)
STRING = (230, 214, 170)


# Torso
VEST = [(330, 190), (440, 190), (512, 330), (584, 190), (694, 190), (722, 300), (702, 420), (744, 500), (744, 820),
        (512, 860), (280, 820), (280, 500), (322, 420), (302, 300)]


def lamellar(c):
    m = pmask(c, VEST)
    c.shade(m, LEATHER_D)

    def plates(d):
        for row, y in enumerate(range(200, 860, 58)):
            off = 0 if row % 2 else 26
            for x in range(240 + off, 790, 52):
                jx = (x * 7 + y * 3) % 9 - 4
                d.rounded_rectangle((x + jx, y, x + jx + 46, y + 62), 16, fill=EDGE)
                d.rounded_rectangle((x + jx + 4, y + 3, x + jx + 42, y + 56), 14, fill=IVORY)
                d.rounded_rectangle((x + jx + 8, y + 6, x + jx + 22, y + 34), 7, fill=light(IVORY, 0.5))
            d.line((240, y + 60, 790, y + 60), fill=LEATHER, width=7)
    c.marks(m, plates)


def brigandine(c):
    m = pmask(c, VEST)
    c.shade(m, RED)

    def rivets(d):
        for row, y in enumerate(range(240, 840, 46)):
            for x in range(300 + (row % 2) * 23, 740, 46):
                d.ellipse((x - 11, y - 11, x + 11, y + 11), fill=dark(BRONZE, 0.3))
                d.ellipse((x - 7, y - 8, x + 4, y + 3), fill=light(BRONZE, 0.4))
        for y in (560, 700):
            d.rectangle((280, y - 16, 744, y + 16), fill=LEATHER_D)
            d.rectangle((490, y - 24, 534, y + 24), outline=GOLD, width=8)
    c.marks(m, rivets)


def breastplate(c):
    pts = [(300, 250), (420, 210), (512, 262), (604, 210), (724, 250), (764, 420), (724, 640), (640, 790), (512, 830),
           (384, 790), (300, 640), (260, 420)]
    m = pmask(c, pts)
    c.shade(m, BRONZE)

    def detail(d):
        d.polygon([(500, 270), (524, 270), (540, 800), (484, 800)], fill=light(BRONZE, 0.45))
        d.arc((330, 150, 694, 380), 20, 160, fill=dark(BRONZE, 0.45), width=16)
        for y in (690, 760):
            d.arc((280, y - 260, 744, y + 40), 40, 140, fill=dark(BRONZE, 0.35), width=10)
    c.marks(m, detail)


# Legs
PANTS = [(296, 240), (728, 240), (752, 860), (566, 870), (512, 430), (458, 870), (272, 860)]


def pants(c, col, belt=True):
    m = pmask(c, PANTS)
    c.shade(m, col)
    if belt:
        c.rrect((284, 170, 740, 252), 14, LEATHER_D)
    return m


def bone_leggings(c):
    m = pants(c, LEATHER)

    def plates(d):
        for row, y in enumerate(range(270, 880, 66)):
            for x in range(280 + (row % 2) * 34, 760, 68):
                d.rounded_rectangle((x, y, x + 60, y + 58), 18, fill=EDGE)
                d.rounded_rectangle((x + 4, y + 3, x + 56, y + 52), 16, fill=BONE)
                d.rounded_rectangle((x + 9, y + 7, x + 24, y + 30), 7, fill=light(BONE, 0.5))
    c.marks(m, plates)


def chausses(c):
    m = pants(c, BRONZE)

    def rings(d):
        for row, y in enumerate(range(250, 880, 22)):
            for x in range(270 + (row % 2) * 11, 760, 22):
                d.ellipse((x - 9, y - 9, x + 9, y + 9), outline=dark(BRONZE, 0.45), width=4)
    c.marks(m, rings)


def tassets(c):
    c.rrect((210, 190, 814, 270), 18, LEATHER_D)
    c.rrect((480, 180, 544, 280), 8, GOLD)
    for x0 in (250, 532):
        for k, y in enumerate((270, 440, 610)):
            w = 230 - k * 14
            cx = x0 + 121
            pts = [(cx - w / 2, y), (cx + w / 2, y), (cx + w / 2 - 6, y + 190), (cx, y + 210), (cx - w / 2 + 6, y + 190)]
            c.poly(pts, BRONZE)
            m = pmask(c, pts)
            c.marks(m, lambda d, y=y, cx=cx: [d.ellipse((cx + s - 12, y + 30, cx + s + 12, y + 54),
                                                         fill=light(BRONZE, 0.5)) for s in (-70, 70)])


def cuisses(c):
    for cx in (370, 654):
        thigh = [(cx - 115, 170), (cx + 115, 170), (cx + 85, 600), (cx - 85, 600)]
        c.poly(thigh, IRON)
        c.marks(pmask(c, thigh), lambda d, cx=cx: d.polygon([(cx - 20, 180), (cx + 4, 180), (cx - 4, 590), (cx - 22, 590)],
                                                            fill=light(IRON, 0.5)))
        c.ellipse((cx - 150, 600, cx + 150, 700), dark(IRON, 0.15))
        c.ellipse((cx - 92, 580, cx + 92, 760), IRON)
        c.marks(c.mask(lambda d, cx=cx: d.ellipse((cx - 92, 580, cx + 92, 760), fill=255)),
                lambda d, cx=cx: d.ellipse((cx - 50, 610, cx + 10, 680), fill=light(IRON, 0.5)))
        c.rrect((cx - 120, 240, cx + 120, 280), 10, LEATHER_D)


def greaves(c, col, trim=None):
    for cx in (372, 652):
        pts = [(cx - 100, 160), (cx + 100, 160), (cx + 118, 380), (cx + 72, 760), (cx + 110, 860), (cx - 110, 860),
               (cx - 72, 760), (cx - 118, 380)]
        c.poly(pts, col)
        m = pmask(c, pts)

        def det(d, cx=cx):
            d.polygon([(cx - 14, 170), (cx + 10, 170), (cx + 4, 850), (cx - 16, 850)], fill=light(col, 0.55))
            if trim:
                d.line([(cx - 100, 160), (cx - 118, 380), (cx - 72, 760), (cx - 110, 860)], fill=trim, width=26)
                d.line([(cx + 100, 160), (cx + 118, 380), (cx + 72, 760), (cx + 110, 860)], fill=trim, width=26)
                d.line([(cx - 100, 166), (cx + 100, 166)], fill=trim, width=26)
            else:
                for y in (280, 620):
                    d.rectangle((cx - 130, y - 18, cx + 130, y + 18), fill=LEATHER_D)
        c.marks(m, det)


def iron_greaves(c):
    greaves(c, IRON)


def gilded_greaves(c):
    greaves(c, SILVER, GOLD)


# Feet: a pair seen from the side, the back one higher and darker
def shoe_pair(c, one):
    one(c, 150, 420, 0.25)
    one(c, 250, 520, 0.0)


def sabaton(c, x, y, shadow, toe=380, pointed=False):
    col = dark(IRON, shadow)
    pts = [(x, y), (x + 170, y), (x + 180, y + 160), (x + toe - 60, y + 220), (x + toe + (90 if pointed else 0), y + 300),
           (x + toe - 10, y + 330), (x, y + 330)]
    c.poly(pts, col)
    m = pmask(c, pts)

    def lames(d):
        for k in range(5):
            xx = x + 190 + k * 48
            d.arc((xx - 120, y + 150, xx + 30, y + 360), 280, 360, fill=dark(col, 0.45), width=10)
        d.rectangle((x, y + 300, x + toe + 100, y + 340), fill=dark(col, 0.5))
    c.marks(m, lames)


def sabatons(c):
    shoe_pair(c, lambda c, x, y, s: sabaton(c, x, y, s))


def sollerets(c):
    shoe_pair(c, lambda c, x, y, s: sabaton(c, x, y, s, toe=420, pointed=True))


def warboot(c, x, y, s):
    col = dark(STEEL, s)
    shaft = [(x, y - 230), (x + 190, y - 230), (x + 190, y + 160), (x + 330, y + 220), (x + 390, y + 300),
             (x + 380, y + 340), (x, y + 340)]
    c.poly(shaft, col)
    for k in range(3):
        yy = y - 170 + k * 120
        c.poly([(x + 186, yy), (x + 260, yy + 30), (x + 186, yy + 60)], light(col, 0.2))
    c.poly([(x + 330, y + 220), (x + 400, y + 170), (x + 370, y + 250)], light(col, 0.2))
    c.marks(pmask(c, shaft), lambda d: [d.rectangle((x, yy, x + 190, yy + 14), fill=dark(col, 0.45))
                                        for yy in range(y - 150, y + 160, 80)])


def warboots(c):
    warboot(c, 160, 470, 0.25)
    warboot(c, 290, 560, 0.0)


def wrappings(c):
    c.ellipse((610, 300, 760, 640), dark(STRING, 0.15))
    body = [(300, 300), (690, 300), (690, 640), (300, 640)]
    c.poly(body, STRING)
    c.marks(pmask(c, body), lambda d: [d.line((x, 300, x + 60, 640), fill=dark(STRING, 0.3), width=10)
                                       for x in range(280, 700, 56)])
    c.ellipse((230, 300, 380, 640), light(STRING, 0.1))
    c.ellipse((280, 420, 330, 520), dark(STRING, 0.35), outline=False)
    c.poly([(560, 630), (640, 640), (620, 860), (520, 880)], STRING)
    c.rrect((450, 290, 500, 650), 12, LEATHER)


# Cloaks, hoods, helmets
def cloak(c):
    pts = [(400, 200), (624, 200), (700, 330), (800, 840), (660, 870), (512, 850), (364, 870), (224, 840), (324, 330)]
    m = pmask(c, pts)
    c.shade(m, RED)
    c.marks(m, lambda d: [d.line((x, 330, x + (x - 512) * 0.5, 870), fill=dark(RED, 0.35), width=18)
                          for x in (420, 470, 554, 604)])
    c.rrect((380, 180, 644, 260), 30, dark(RED, 0.2))
    c.ellipse((470, 196, 554, 280), GOLD)


def hood_side(c, col, mail=False):
    pts = [(560, 150), (640, 200), (700, 330), (720, 480), (790, 560), (820, 780), (512, 840), (210, 800), (240, 600),
           (330, 520), (330, 330), (420, 200)]
    m = pmask(c, pts)
    c.shade(m, col)
    if mail:
        c.marks(m, lambda d: [d.ellipse((x - 10, y - 10, x + 10, y + 10), outline=dark(col, 0.45), width=4)
                              for r, y in enumerate(range(160, 860, 22)) for x in range(200 + (r % 2) * 11, 830, 22)])
    else:
        c.marks(m, lambda d: d.line([(560, 160), (450, 360), (420, 560)], fill=dark(col, 0.35), width=14))
    # the face opening, on the right edge, seen side on: a shadowed fold, not a hole
    c.poly([(640, 240), (700, 340), (712, 480), (650, 520), (620, 420)], dark(col, 0.45), outline=False)


def leather_hood(c):
    hood_side(c, LEATHER)


def iron_coif(c):
    hood_side(c, IRON, mail=True)


def great_helm(c):
    m = c.mask(lambda d: d.rounded_rectangle((320, 190, 704, 830), 60, fill=255))
    c.shade(m, IRON)

    def det(d):
        d.rectangle((336, 410, 688, 456), fill=(20, 18, 22))
        d.rectangle((492, 400, 532, 830), fill=light(IRON, 0.35))
        for k in range(4):
            for j in range(3):
                d.ellipse((560 + j * 36, 560 + k * 40, 576 + j * 36, 576 + k * 40), fill=(20, 18, 22))
        d.rectangle((320, 260, 704, 282), fill=dark(IRON, 0.35))
        d.rectangle((340, 200, 420, 820), fill=light(IRON, 0.25))
    c.marks(m, det)


def bronze_helm(c):
    # side on: dome, brim, nose guard in front, neck guard behind
    c.poly([(290, 520), (380, 520), (390, 760), (300, 720)], dark(BRONZE, 0.15))
    m = c.mask(lambda d: d.chord((280, 200, 760, 680), 180, 360, fill=255))
    c.shade(m, BRONZE)
    c.marks(m, lambda d: d.arc((330, 240, 700, 640), 200, 280, fill=light(BRONZE, 0.55), width=24))
    c.rrect((270, 420, 770, 480), 20, dark(BRONZE, 0.1))
    c.poly([(720, 450), (770, 450), (760, 700), (730, 720)], BRONZE)
    c.ellipse((480, 400, 540, 460), GOLD)


def silver_crown(c):
    pts = [(260, 380), (340, 560), (420, 330), (512, 540), (604, 330), (684, 560), (764, 380), (744, 740), (280, 740)]
    m = pmask(c, pts)
    c.shade(m, SILVER)
    c.rrect((260, 640, 764, 760), 20, SILVER)
    for x, y in ((260, 380), (420, 330), (604, 330), (764, 380), (512, 520)):
        c.ellipse((x - 30, y - 30, x + 30, y + 30), light(SILVER, 0.2))
    for x, col in ((360, (200, 30, 40)), (512, (40, 90, 220)), (664, (200, 30, 40))):
        c.ellipse((x - 34, 666, x + 34, 734), col)


# Weapons and ammunition
def arrow(c, p, q, w, head, fletch, flame=False):
    c.bar(p, q, w, WOOD)
    dx, dy = q[0] - p[0], q[1] - p[1]
    d = math.hypot(dx, dy)
    ux, uy = dx / d, dy / d
    nx, ny = -uy, ux
    hl, hw = w * 3.4, w * 2.0
    tip = (q[0] + ux * hl * 0.8, q[1] + uy * hl * 0.8)
    base = (q[0] - ux * hl * 0.2, q[1] - uy * hl * 0.2)
    if flame:
        fl = [(base[0] + nx * hw, base[1] + ny * hw), (tip[0] + ux * 60, tip[1] + uy * 60),
              (base[0] - nx * hw, base[1] - ny * hw)]
        c.poly(fl, (250, 120, 30))
        c.poly([(base[0] + nx * hw * 0.5, base[1] + ny * hw * 0.5), (tip[0], tip[1]),
                (base[0] - nx * hw * 0.5, base[1] - ny * hw * 0.5)], (255, 220, 80), outline=False)
    else:
        c.poly([(base[0] + nx * hw, base[1] + ny * hw), tip, (base[0] - nx * hw, base[1] - ny * hw)], head)
    fl = min(150, d * 0.27)  # fletching length: long on arrows, stubby on bolts
    for s in (1, -1):
        f0 = (p[0] + ux * 20, p[1] + uy * 20)
        f1 = (p[0] + ux * fl, p[1] + uy * fl)
        c.poly([f0, f1, (f1[0] + nx * s * w * 1.1 - ux * 40, f1[1] + ny * s * w * 1.1 - uy * 40),
                (f0[0] + nx * s * w * 2.2, f0[1] + ny * s * w * 2.2)], fletch)


# Ammunition is one family: three shafts fanned out from the bottom left (a parallel tied bundle read as a raft or a
# ladder). Arrows are long and thin and differ only in head and fletching; bolts are short and thick with broad heads.
FAN = (-1, 0, 1)


def fan(c, length, w, head, fletch, flame=False, spread=12, gap=70):
    for k in FAN:
        a = math.radians(-45 + k * spread)
        # tails side by side across the shafts, heads spreading further apart
        base = (200 + gap * k * 0.707 + 60, 820 + gap * k * 0.707 - 60)
        base = (base[0] - math.cos(a) * 0, base[1])
        q = (base[0] + math.cos(a) * length, base[1] + math.sin(a) * length)
        arrow(c, base, q, w, head, fletch, flame)


def wood_arrows(c):
    fan(c, 640, 24, STEEL, RED)


def bone_arrows(c):
    fan(c, 640, 24, IVORY, (245, 245, 245))


def fire_arrows(c):
    fan(c, 640, 24, STEEL, RED, flame=True)


def bolts(c):
    fan(c, 470, 44, IRON, RED, spread=14, gap=110)


def bow_points(c, pts, w, col):
    for a, b in zip(pts, pts[1:]):
        c.bar(a, b, w, col, outline=False)


def bow(c, top, bottom, bulge, w, recurve):
    """A bow stave from top to bottom bowing out by bulge, with a straight string; recurve flicks the tips back."""
    tx, ty = top
    bx, by = bottom
    dx, dy = bx - tx, by - ty
    L = math.hypot(dx, dy)
    ux, uy = dx / L, dy / L
    nx, ny = uy, -ux
    pts = []
    for k in range(25):
        t = k / 24
        b = math.sin(math.pi * t) * bulge
        if recurve:
            b -= recurve * (math.exp(-((t - 0.0) / 0.08) ** 2) + math.exp(-((t - 1.0) / 0.08) ** 2))
        pts.append((tx + dx * t + nx * b, ty + dy * t + ny * b))
    c.bar(pts[0], pts[-1], 12, (245, 240, 225))
    c.stroke(pts, w, WOOD)
    mid = pts[12]
    c.bar((mid[0] - ux * 60, mid[1] - uy * 60), (mid[0] + ux * 60, mid[1] + uy * 60), w + 12, LEATHER_D)


def short_bow(c):
    bow(c, (420, 200), (420, 824), 230, 40, 60)


def long_bow(c):
    bow(c, (250, 880), (780, 150), 150, 30, 0)


def greatsword(c):
    blade = [(800, 150), (840, 180), (440, 640), (370, 590)]
    c.poly(blade, STEEL)
    c.marks(pmask(c, blade), lambda d: d.line([(818, 166), (400, 620)], fill=light(STEEL, 0.6), width=12))
    c.bar((330, 520), (500, 700), 46, GOLD)
    c.bar((400, 620), (250, 770), 44, LEATHER_D)
    c.ellipse((200, 740, 290, 830), GOLD)


def warhammer(c):
    c.bar((240, 810), (640, 400), 44, WOOD)
    head = rot([(560, 260), (760, 260), (760, 420), (560, 420)], 45, 660, 340)
    c.poly(head, IRON)
    c.poly(rot([(600, 220), (720, 220), (720, 260), (600, 260)], 45, 660, 340), light(IRON, 0.2))
    c.bar((380, 670), (460, 590), 56, LEATHER_D)


# Materials and food
def ingot(c):
    c.poly([(320, 400), (760, 400), (700, 520), (260, 520)], light(IRON, 0.15))
    c.poly([(760, 400), (830, 600), (780, 720), (700, 520)], dark(IRON, 0.25))
    c.poly([(260, 520), (700, 520), (780, 720), (190, 720)], IRON)


def stone(c):
    m = c.mask(lambda d: [d.ellipse(b, fill=255) for b in ((230, 380, 650, 780), (400, 300, 790, 700), (330, 470, 800, 800))])
    m = m.filter(ImageFilter.GaussianBlur(20)).point(lambda v: 255 if v > 128 else 0)
    c.shade(m, (138, 134, 128))
    c.marks(m, lambda d: [d.line(l, fill=(96, 92, 88), width=8) for l in
                          ([(440, 420), (480, 520), (460, 600)], [(620, 560), (680, 640)], [(330, 640), (400, 700)])]
            + [d.ellipse((x, y, x + 16, y + 16), fill=(110, 106, 100)) for x, y in ((520, 680), (600, 420), (380, 520))])


def ration(c):
    CLOTH = (196, 166, 116)
    c.ellipse((270, 380, 754, 830), CLOTH)
    c.poly([(440, 300), (584, 300), (610, 420), (414, 420)], CLOTH)
    c.poly([(380, 210), (470, 300), (554, 300), (650, 200), (600, 320), (424, 320)], light(CLOTH, 0.1))
    c.rrect((410, 330, 614, 376), 18, LEATHER)
    c.marks(c.mask(lambda d: d.ellipse((270, 380, 754, 830), fill=255)),
            lambda d: [d.line((x, 420, x + 40, 820), fill=dark(CLOTH, 0.2), width=8) for x in (380, 470, 560, 650)])


def herb(c):
    for ang in (-40, -20, 0, 20, 40):
        leaf = rot([(512, 180), (580, 330), (512, 520), (444, 330)], ang, 512, 640)
        c.poly(leaf, (70, 170, 60))
        c.marks(pmask(c, leaf), lambda d, ang=ang: d.line(rot([(512, 200), (512, 510)], ang, 512, 640),
                                                           fill=light((70, 170, 60), 0.4), width=8))
    c.bar((500, 500), (480, 860), 26, (90, 120, 50))
    c.bar((524, 500), (560, 860), 26, (90, 120, 50))
    c.rrect((450, 640, 590, 690), 14, STRING)
    c.ellipse((560, 260, 650, 350), (240, 120, 170))
    c.ellipse((590, 290, 620, 320), (255, 230, 120), outline=False)


def bucket(c):
    body = [(270, 360), (754, 360), (700, 820), (324, 820)]
    c.poly(body, WOOD)
    c.marks(pmask(c, body), lambda d: [d.line((x, 360, 512 + (x - 512) * 0.88, 820), fill=dark(WOOD, 0.35), width=8)
                                       for x in range(330, 720, 70)])
    for y in (440, 720):
        k = (y - 360) / 460
        c.poly([(270 + 54 * k, y - 22), (754 - 54 * k, y - 22), (754 - 54 * k, y + 22), (270 + 54 * k, y + 22)], IRON)
    c.ellipse((270, 310, 754, 410), dark(WOOD, 0.3))
    c.ellipse((300, 325, 724, 400), (60, 140, 230), outline=False)
    c.ellipse((380, 340, 520, 370), (190, 230, 255), outline=False)
    c.marks(c.mask(lambda d: d.rectangle((0, 0, N, N), fill=255)),
            lambda d: d.arc((300, 130, 724, 560), 190, 350, fill=EDGE, width=26))
    c.marks(c.mask(lambda d: d.rectangle((0, 0, N, N), fill=255)),
            lambda d: d.arc((304, 134, 720, 556), 190, 350, fill=IRON, width=14))


def cheese(c):
    Y = (246, 200, 60)
    # a wedge seen from the front left: the thin point at the left, the tall rind end at the right
    c.poly([(700, 300), (840, 400), (840, 600), (700, 500)], (226, 160, 40))
    c.poly([(200, 600), (700, 300), (840, 400)], light(Y, 0.2))
    front = [(200, 600), (840, 400), (840, 600), (200, 760)]
    c.poly(front, Y)
    c.marks(pmask(c, front), lambda d: [d.ellipse(b, fill=dark(Y, 0.3)) for b in
                                        ((340, 640, 400, 690), (520, 560, 600, 620), (700, 500, 750, 545),
                                         (460, 650, 500, 690), (640, 580, 670, 610))])


def gizmo(c):
    def cog(cx, cy, r, teeth, col):
        pts = []
        for k in range(teeth * 4):
            a = 2 * math.pi * k / (teeth * 4)
            rr = r if (k % 4) in (0, 1) else r * 0.8
            pts.append((cx + math.cos(a) * rr, cy + math.sin(a) * rr))
        c.poly(pts, col)
        c.ellipse((cx - r * 0.3, cy - r * 0.3, cx + r * 0.3, cy + r * 0.3), dark(col, 0.4))
    brass = (214, 164, 70)
    cog(430, 560, 250, 12, brass)
    cog(680, 360, 160, 9, light(brass, 0.1))
    for k in range(7):
        c.ellipse((600 + k * 24, 600 + k * 30, 700 + k * 24, 650 + k * 30), (150, 150, 160))


def talisman(c):
    c.marks(c.mask(lambda d: d.rectangle((0, 0, N, N), fill=255)),
            lambda d: d.line([(330, 150), (512, 330), (694, 150)], fill=LEATHER, width=22))
    c.ellipse((290, 320, 734, 764), BONE)
    m = c.mask(lambda d: d.ellipse((290, 320, 734, 764), fill=255))
    c.marks(m, lambda d: (d.ellipse((330, 360, 694, 724), outline=dark(BONE, 0.3), width=12),
                          d.line([(512, 400), (512, 690)], fill=(170, 30, 40), width=26),
                          d.line([(430, 470), (512, 560), (594, 470)], fill=(170, 30, 40), width=26)))
    for x in (380, 644):
        c.ellipse((x - 24, 260, x + 24, 308), (190, 40, 40))


def amulet(c):
    links = []
    for k in range(14):
        t = k / 13
        x = 270 + t * 484
        y = 160 + math.sin(math.pi * t) * 360
        links.append((x, y))
    for x, y in links:
        c.ellipse((x - 20, y - 14, x + 20, y + 14), SILVER)
    c.bar((512, 520), (512, 600), 20, SILVER)
    c.ellipse((392, 580, 632, 860), SILVER)
    c.ellipse((432, 620, 592, 820), (40, 170, 90))
    c.ellipse((470, 650, 520, 710), (170, 240, 190), outline=False)


# Meat
def loin(c):
    body = capsule((260, 700), (760, 320), 230)
    c.poly(body, MEAT)
    m = pmask(c, body)
    c.marks(m, lambda d: (d.line([(250, 640), (720, 280)], fill=FAT, width=30),
                          [d.line(rot([(x, 420), (x, 820)], 37, x, 520), fill=STRING, width=16) for x in (380, 510, 640)]))
    c.ellipse((680, 230, 850, 410), mix(MEAT, FAT, 0.25))


def duck_breast(c):
    pts = [(250, 560), (360, 360), (560, 300), (760, 380), (800, 540), (680, 720), (430, 760)]
    c.poly(pts, MEAT)
    c.poly([(250, 560), (360, 360), (560, 300), (760, 380), (800, 540), (760, 470), (560, 380), (360, 430)], (238, 206, 170))
    c.marks(pmask(c, pts), lambda d: [d.line([(x, 520), (x + 60, 660)], fill=FAT, width=10) for x in (420, 520, 620)])


def drumstick(c):
    c.bar((560, 520), (780, 300), 60, IVORY)
    c.ellipse((730, 220, 830, 320), IVORY)
    c.ellipse((780, 270, 870, 360), IVORY)
    c.ellipse((200, 420, 620, 800), (232, 140, 140))
    c.marks(c.mask(lambda d: d.ellipse((200, 420, 620, 800), fill=255)),
            lambda d: [d.ellipse((x, y, x + 30, y + 22), fill=(246, 190, 180)) for x, y in ((300, 520), (420, 600), (340, 680))])


def skewer(c):
    c.bar((200, 820), (820, 200), 20, WOOD)
    for x, y in ((330, 690), (480, 540), (630, 390)):
        c.poly(rot([(x - 90, y - 70), (x + 90, y - 80), (x + 100, y + 70), (x - 80, y + 80)], 10, x, y), (150, 30, 40))


def lizard_tail(c):
    pts = []
    for k in range(21):
        t = k / 20
        pts.append((250 + t * 560, 560 - math.sin(t * 2.4) * 260 + t * 120))
    def fn(d):
        for a, b, k in zip(pts, pts[1:], range(20)):
            r = (170 - k * 7) / 2
            d.line((a, b), fill=255, width=int(r * 2))
            d.ellipse((b[0] - r, b[1] - r, b[0] + r, b[1] + r), fill=255)
    m = c.mask(fn)
    c.shade(m, MEAT)
    c.marks(m, lambda d: [d.line(rot([(x, 380), (x, 760)], 20, x, 560), fill=dark(MEAT, 0.25), width=8)
                          for x in range(340, 800, 60)])
    c.ellipse((170, 470, 330, 650), mix(MEAT, FAT, 0.3))


def snake_spiral(c):
    pts = []
    for k in range(80):
        a = k * 0.16
        r = 60 + k * 3.4
        pts.append((512 + math.cos(a) * r, 512 + math.sin(a) * r))
    c.stroke(pts, 76, (176, 100, 42))


# Bones
def turtle_shell(c):
    # one dome seen from above at an angle; no underside, which made it a clam
    m = c.mask(lambda d: d.ellipse((210, 260, 814, 760), fill=255))
    c.shade(m, BONE)
    c.marks(m, lambda d: [d.polygon([(x - 70, y), (x - 35, y - 60), (x + 35, y - 60), (x + 70, y), (x + 35, y + 60),
                                     (x - 35, y + 60)], outline=dark(BONE, 0.35), width=10)
                          for x, y in ((512, 400), (380, 460), (644, 460), (512, 520))])


def bird_skull(c, beak, hooked):
    c.ellipse((200, 300, 560, 640), BONE)
    if hooked:
        c.poly([(520, 360), (760, 400), (830, 520), (800, 620), (760, 540), (540, 560)], beak)
    else:
        c.poly([(520, 420), (840, 450), (860, 520), (520, 540)], beak)
    c.poly([(300, 600), (520, 560), (520, 640), (340, 700)], dark(BONE, 0.15))
    c.ellipse((330, 380, 450, 490), (60, 44, 40), outline=False)


def duck_skull(c):
    bird_skull(c, (226, 190, 90), False)


def griffin_skull(c):
    bird_skull(c, GOLD, True)


def wolf_bones(c):
    for p, q in (((240, 300), (780, 760)), ((780, 300), (240, 760))):
        c.bar(p, q, 70, BONE)
        for e in (p, q):
            dx, dy = (q[0] - p[0]), (q[1] - p[1])
            d = math.hypot(dx, dy)
            nx, ny = -dy / d * 36, dx / d * 36
            c.ellipse((e[0] + nx - 46, e[1] + ny - 46, e[0] + nx + 46, e[1] + ny + 46), BONE)
            c.ellipse((e[0] - nx - 46, e[1] - ny - 46, e[0] - nx + 46, e[1] - ny + 46), BONE)
    c.poly([(470, 420), (560, 420), (540, 560), (512, 660), (480, 560)], light(BONE, 0.2))


# Real anatomy. Skulls are drawn side on (lateral view, facing right) as a museum specimen is shown: cranium, snout,
# a large dark orbit set where the species has it, the zygomatic arch under it, a nasal opening at the tip, real teeth
# (incisors, canines, a diastema where the species has one) and the lower jaw slightly open. No ears (cartilage), no
# eyes, no skin. Each species differs where it really does: snout length and depth, orbit size, crest, horns, tusks.
SOCKET = (58, 44, 40)


def mammal_skull(c, R=150, L=260, h=120, orbit=62, canine=0, crest=0, incisor=0, diastema=False, drop=0.0,
                 cx=360, cy=460, brow=0.0, flat_end=False, holes=False):
    """A mammal skull, lateral view. R: braincase radius; L: snout length past the braincase; h: snout depth at its
    root; orbit: eye socket radius; canine: canine length; crest: sagittal crest height; incisor: curved front teeth
    length (rodents, rabbits); diastema: a toothless gap behind the front teeth (deer, horse, rabbit); drop: how far
    the face bends down (0 straight, 0.3 a pig's dish); brow: forehead bulge; flat_end: a pig's snout disc."""
    tip = cx + R * 0.55 + L
    top_root = cy - R * 0.62
    nose_top = cy - h * 0.25 + L * drop
    nose_bot = cy + h * 0.55 + L * drop * 0.5
    skull = [(cx - R * 1.02, cy + R * 0.15), (cx - R * 0.9, cy - R * 0.55), (cx - R * 0.45, cy - R * 0.92 - crest),
             (cx + R * 0.15, cy - R * 0.9 - brow * R), (cx + R * 0.6, top_root),
             (tip - L * 0.25, nose_top - h * 0.12), (tip, nose_top), (tip + 14, (nose_top + nose_bot) / 2),
             (tip - 6, nose_bot), (tip - L * 0.45, cy + h * 0.6 + L * drop * 0.4), (cx + R * 0.55, cy + R * 0.5),
             (cx - R * 0.1, cy + R * 0.62), (cx - R * 0.75, cy + R * 0.55)]
    # lower jaw: from the hinge below the braincase forward under the snout, a little open
    jaw_y = cy + R * 0.75
    jaw = [(cx - R * 0.35, cy + R * 0.35), (cx - R * 0.15, cy + R * 0.3), (cx + R * 0.05, jaw_y),
           (tip - 30, nose_bot + 70), (tip - 20, nose_bot + 110), (tip - L * 0.55, nose_bot + 120 + L * drop * 0.2),
           (cx + R * 0.1, jaw_y + 70), (cx - R * 0.45, jaw_y + 40)]
    c.poly(jaw, dark(BONE, 0.12))
    if flat_end:
        c.ellipse((tip - 30, nose_top - 10, tip + 40, nose_bot + 10), BONE)
    m = pmask(c, skull)
    c.shade(m, BONE)

    def det(d):
        ox, oy = cx + R * 0.45, cy - R * 0.2
        d.ellipse((ox - orbit, oy - orbit, ox + orbit, oy + orbit), fill=SOCKET)
        d.ellipse((ox - orbit * 0.7, oy - orbit * 0.7, ox + orbit * 0.3, oy + orbit * 0.3), fill=mix(SOCKET, BONE, 0.15))
        d.line([(cx - R * 0.2, cy + R * 0.25), (ox + orbit * 0.2, oy + orbit * 1.05), (ox + orbit * 1.6, oy + orbit * 0.6)],
               fill=light(BONE, 0.4), width=22)
        d.ellipse((tip - 40, nose_top + 6, tip - 2, nose_top + h * 0.45), fill=SOCKET)
        d.line([(cx - R * 0.45, cy - R * 0.9), (cx + R * 0.1, cy - R * 0.55), (tip - L * 0.3, nose_top + 10)],
               fill=dark(BONE, 0.2), width=6)
        if holes:  # a rabbit's lattice of openings in the side of the snout
            for k in range(5):
                for j in range(2):
                    x = cx + R * 0.85 + k * 34
                    y = cy + j * 34
                    d.ellipse((x, y, x + 18, y + 14), fill=SOCKET)
        for k in range(6):
            x = tip - L * 0.6 + k * L * 0.07
            if diastema and x > tip - L * 0.55 + L * 0.3:
                break
            d.polygon([(x, cy + h * 0.55), (x + 18, cy + h * 0.55), (x + 9, cy + h * 0.55 + 22)], fill=light(BONE, 0.3))
    c.marks(m, det)
    if canine:
        x = tip - L * 0.22
        c.poly([(x - 18, nose_bot - 10), (x + 18, nose_bot - 10), (x + 4, nose_bot + canine)], light(BONE, 0.3))
        c.poly([(x - 50, nose_bot + 120), (x - 18, nose_bot + 120), (x - 30, nose_bot + 120 - canine * 0.8)],
               light(BONE, 0.3))
    if incisor:
        c.stroke([(tip - 8, nose_bot - 6), (tip + 12, nose_bot + incisor * 0.5), (tip - 6, nose_bot + incisor)], 26,
                 (238, 214, 150))
    return tip, nose_top, nose_bot


def bear_skull(c):
    mammal_skull(c, R=175, L=200, h=150, orbit=50, canine=95, crest=40)


def wolf_skull(c):
    mammal_skull(c, R=150, L=300, h=118, orbit=52, canine=90, crest=30)


def pig_skull(c):
    mammal_skull(c, R=150, L=320, h=130, orbit=44, canine=30, crest=60, drop=0.12, flat_end=True)


def boar_skull(c):
    tip, top, bot = mammal_skull(c, R=150, L=320, h=130, orbit=44, crest=70, drop=0.12, flat_end=True)
    c.stroke([(tip - 110, bot + 100), (tip - 60, bot - 20), (tip - 90, bot - 120)], 34, light(BONE, 0.35))


def rabbit_skull(c):
    mammal_skull(c, R=150, L=260, h=96, orbit=78, incisor=80, diastema=True, holes=True)


def deer_skull(c):
    tip, _, _ = mammal_skull(c, R=130, L=340, h=100, orbit=58, diastema=True, cy=560)
    # an antler: a main beam sweeping up and back, with tines rising from its front
    ant = (214, 190, 150)
    for dx, col in ((0, ant),):  # the near antler only: the far one hides behind it, and two read as a tangle
        beam = [(380 + dx, 400), (330 + dx, 300), (260 + dx, 200), (220 + dx, 100), (240 + dx, 30)]
        c.stroke(beam, 40, col)
        for (bx, by), (tx, ty) in (((340, 320), (440, 250)), ((280, 230), (370, 140)), ((235, 140), (310, 60))):
            c.stroke([(bx + dx, by), (tx + dx, ty)], 28, col)


def sheep_skull(c):
    # a ram's horn grows from the top back of the skull, sweeps back and down, then coils forward beside the cheek;
    # it hides the back of the braincase but not the eye socket or the muzzle
    R, cx, cy = 140, 470, 470
    mammal_skull(c, R=R, L=260, h=118, orbit=56, diastema=True, cx=cx, cy=cy)
    horn = (206, 186, 150)
    centre = (cx - R * 0.55, cy + R * 0.2)
    pts, widths = [], []
    for k in range(34):
        t = k / 33
        a = -1.9 - t * 4.6  # from up and back, round behind and under, ending forward
        r = 210 - t * 140
        pts.append((centre[0] + math.cos(a) * r, centre[1] + math.sin(a) * r))
        widths.append(120 - t * 80)

    def fn(d):
        for (a, b), w in zip(zip(pts, pts[1:]), widths):
            d.line((a, b), fill=255, width=int(w))
            d.ellipse((b[0] - w / 2, b[1] - w / 2, b[0] + w / 2, b[1] + w / 2), fill=255)
    m = c.mask(fn)
    c.shade(m, horn)
    c.marks(m, lambda d: [d.line([(pts[k][0], pts[k][1] - widths[k] / 2), (pts[k][0], pts[k][1] + widths[k] / 2)],
                                 fill=dark(horn, 0.3), width=6) for k in range(1, 33, 2)])


def cow_skull(c):
    mammal_skull(c, R=140, L=330, h=140, orbit=54, diastema=True, cx=380)
    # horn cores grow sideways from the poll; side on, the near one sweeps out, up and forward, thick at the base
    horn = (222, 204, 166)
    for dx, col, w in ((40, dark(horn, 0.15), 1.0), (0, horn, 1.15)):
        pts = [(300 + dx, 350), (250 + dx, 280), (250 + dx, 210), (300 + dx, 160), (360 + dx, 150)]
        def fn(d, pts=pts, w=w):
            for k, (a, b) in enumerate(zip(pts, pts[1:])):
                r = (64 - k * 12) * w
                d.line((a, b), fill=255, width=int(r))
                d.ellipse((b[0] - r / 2, b[1] - r / 2, b[0] + r / 2, b[1] + r / 2), fill=255)
        c.shade(c.mask(fn), col)


def horse_skull(c):
    R, cx, cy = 125, 300, 520
    # the horn first, its base rooted inside the forehead, so the skull's outline closes over it
    base = (cx + R * 0.55, cy - R * 0.55)
    tipp = (base[0] + 130, base[1] - 330)
    purple = (150, 90, 200)

    def fn(d):
        for k in range(12):
            t0, t1 = k / 12, (k + 1) / 12
            a = (base[0] + (tipp[0] - base[0]) * t0, base[1] + (tipp[1] - base[1]) * t0)
            b = (base[0] + (tipp[0] - base[0]) * t1, base[1] + (tipp[1] - base[1]) * t1)
            w = 84 * (1 - t0) + 8
            d.line((a, b), fill=255, width=int(w))
            d.ellipse((a[0] - w / 2, a[1] - w / 2, a[0] + w / 2, a[1] + w / 2), fill=255)
    m = c.mask(fn)
    c.shade(m, purple)
    c.marks(m, lambda d: [d.line([(base[0] - 60 + (tipp[0] - base[0]) * t, base[1] + (tipp[1] - base[1]) * t + 20),
                                  (base[0] + 60 + (tipp[0] - base[0]) * t, base[1] + (tipp[1] - base[1]) * t - 20)],
                                 fill=(110, 60, 160), width=10) for t in (0.15, 0.3, 0.45, 0.6, 0.75)])
    mammal_skull(c, R=R, L=420, h=130, orbit=56, diastema=True, cx=cx, cy=cy)


def lion_skull(c):
    # a scorpion tail: five chitin segments shrinking in a curve under the skull, then the venom bulb and its hooked
    # barb, lying in front of the jaw
    chitin = (150, 96, 60)
    # from behind the skull, down under the jaw and out to the front, so the bulb and barb stand clear
    pts = [(200, 600), (220, 730), (300, 830), (420, 880), (550, 885), (670, 850), (770, 780)]
    # one tail: joined segments, each a little narrower, with a dark ring at every joint
    for k, (a, b) in enumerate(zip(pts, pts[1:])):
        c.bar(a, b, 92 - k * 9, chitin if k % 2 else light(chitin, 0.12))
    for k, p in enumerate(pts[1:-1]):
        c.ellipse((p[0] - 10, p[1] - 10, p[0] + 10, p[1] + 10), dark(chitin, 0.4), outline=False)
    bx, by = pts[-1]
    c.ellipse((bx - 30, by - 70, bx + 80, by + 30), light(chitin, 0.15))  # the venom bulb
    hook = [(bx + 50, by - 60), (bx + 110, by - 150), (bx + 170, by - 170), (bx + 120, by - 110), (bx + 80, by - 30)]
    c.poly(hook, (50, 34, 30))
    mammal_skull(c, R=170, L=170, h=160, orbit=66, canine=120, crest=30, cx=400, cy=380)


def bird_skull_real(c, beak, kind):
    """A bird skull, lateral view: a big round braincase, a huge orbit ringed by bone, a thin jaw, the beak sheath."""
    c.ellipse((170, 300, 520, 620), BONE)
    m = c.mask(lambda d: d.ellipse((170, 300, 520, 620), fill=255))
    c.marks(m, lambda d: (d.ellipse((330, 340, 490, 500), fill=SOCKET),
                          d.ellipse((350, 360, 430, 440), fill=mix(SOCKET, BONE, 0.15))))
    if kind == 'duck':
        c.poly([(470, 420), (860, 450), (900, 500), (860, 545), (470, 530)], beak)
        c.poly([(470, 545), (850, 560), (860, 600), (470, 590)], dark(beak, 0.15))
        c.marks(pmask(c, [(470, 420), (860, 450), (900, 500), (860, 545), (470, 530)]),
                lambda d: d.ellipse((560, 450, 610, 480), fill=SOCKET))
    elif kind == 'eagle':
        c.poly([(470, 390), (700, 400), (820, 470), (840, 560), (800, 660), (770, 560), (700, 520), (470, 540)], beak)
        c.poly([(470, 545), (700, 540), (740, 580), (470, 590)], dark(BONE, 0.12))
        c.marks(pmask(c, [(470, 390), (700, 400), (820, 470), (840, 560), (800, 660), (770, 560), (700, 520), (470, 540)]),
                lambda d: d.ellipse((560, 430, 620, 470), fill=SOCKET))
        c.poly([(330, 330), (500, 330), (480, 360), (330, 360)], light(BONE, 0.1))


def duck_skull_real(c):
    bird_skull_real(c, (226, 196, 110), 'duck')


def eagle_skull_real(c):
    bird_skull_real(c, (226, 180, 70), 'eagle')


def chicken_bones_real(c):
    # a drumstick bone (tibiotarsus) and a wishbone (furcula), the bones left from a chicken meal
    c.bar((260, 760), (620, 300), 58, BONE)
    for e in ((260, 760), (620, 300)):
        c.ellipse((e[0] - 52, e[1] - 42, e[0] + 52, e[1] + 42), BONE)
    c.stroke([(560, 820), (640, 640), (700, 480)], 30, light(BONE, 0.1))
    c.stroke([(820, 820), (760, 640), (700, 480)], 30, light(BONE, 0.1))
    c.ellipse((672, 450, 728, 506), BONE)


def fish_skeleton(c):
    c.poly([(780, 360), (900, 500), (780, 640), (700, 560), (700, 440)], BONE)
    m = pmask(c, [(780, 360), (900, 500), (780, 640), (700, 560), (700, 440)])
    c.marks(m, lambda d: d.ellipse((770, 440, 820, 490), fill=SOCKET))
    c.bar((240, 500), (710, 500), 26, BONE)
    for x in range(300, 690, 48):
        h = 120 - abs(x - 500) * 0.25
        c.stroke([(x, 500), (x - 20, 500 - h * 0.6), (x - 50, 500 - h)], 14, BONE, outline=False)
        c.stroke([(x, 500), (x - 20, 500 + h * 0.6), (x - 50, 500 + h)], 14, BONE, outline=False)
    for k in range(-3, 4):
        c.stroke([(240, 500), (140, 500 + k * 45)], 12, BONE, outline=False)


def vertebrae(c, pts, w):
    for a, b in zip(pts, pts[1:]):
        c.bar(a, b, w * 0.6, BONE, outline=False)
    for p in pts[::2]:
        c.ellipse((p[0] - w / 2, p[1] - w / 2, p[0] + w / 2, p[1] + w / 2), BONE)


def snake_skeleton(c):
    pts = [(220 + k * 13, 520 + math.sin(k * 0.12) * 200) for k in range(46)]
    for p in pts[2:-6:2]:
        c.stroke([(p[0], p[1]), (p[0] - 10, p[1] + 50), (p[0] - 30, p[1] + 80)], 10, BONE, outline=False)
        c.stroke([(p[0], p[1]), (p[0] - 10, p[1] - 50), (p[0] - 30, p[1] - 80)], 10, BONE, outline=False)
    vertebrae(c, pts, 36)
    hx, hy = pts[-1]
    c.poly([(hx - 10, hy - 50), (hx + 120, hy - 20), (hx + 140, hy + 20), (hx - 10, hy + 50)], BONE)
    c.marks(pmask(c, [(hx - 10, hy - 50), (hx + 120, hy - 20), (hx + 140, hy + 20), (hx - 10, hy + 50)]),
            lambda d: d.ellipse((hx + 30, hy - 30, hx + 70, hy), fill=SOCKET))


def lizard_skeleton(c):
    # seen from above: skull, spine, ribs, four splayed legs, long tail
    spine = [(512, 260 + k * 22) for k in range(14)] + [(512 + math.sin(k * 0.25) * 60 * k / 10, 568 + k * 22) for k in range(1, 16)]
    for p in spine[2:11]:
        c.stroke([(p[0], p[1]), (p[0] - 70, p[1] + 20)], 12, BONE, outline=False)
        c.stroke([(p[0], p[1]), (p[0] + 70, p[1] + 20)], 12, BONE, outline=False)
    for (sx, sy), dx in (((512, 320), -1), ((512, 320), 1), ((512, 540), -1), ((512, 540), 1)):
        c.stroke([(sx, sy), (sx + dx * 130, sy + 20), (sx + dx * 170, sy + 120), (sx + dx * 220, sy + 140)], 22, BONE)
    vertebrae(c, spine, 30)
    c.poly([(450, 270), (470, 150), (512, 100), (554, 150), (574, 270)], BONE)
    c.marks(pmask(c, [(450, 270), (470, 150), (512, 100), (554, 150), (574, 270)]),
            lambda d: (d.ellipse((470, 170, 500, 210), fill=SOCKET), d.ellipse((524, 170, 554, 210), fill=SOCKET)))


def frog_skeleton(c):
    # seen from above: a wide flat skull, a short spine, the long urostyle, splayed long hind legs
    c.ellipse((390, 170, 634, 340), BONE)
    c.marks(c.mask(lambda d: d.ellipse((390, 170, 634, 340), fill=255)),
            lambda d: (d.ellipse((420, 200, 490, 280), fill=SOCKET), d.ellipse((534, 200, 604, 280), fill=SOCKET)))
    for s in (-1, 1):
        c.stroke([(512 + s * 40, 380), (512 + s * 140, 420), (512 + s * 180, 330), (512 + s * 230, 300)], 22, BONE)
        c.stroke([(512 + s * 40, 600), (512 + s * 200, 640), (512 + s * 140, 780), (512 + s * 270, 850)], 28, BONE)
        c.stroke([(512 + s * 40, 470), (512 + s * 110, 520), (512 + s * 60, 600)], 22, BONE)
    vertebrae(c, [(512, 340 + k * 28) for k in range(9)], 40)


def bat_skeleton(c):
    # the wing is a hand: a long forearm, then four long finger bones spreading to the wingtip
    vertebrae(c, [(512, 330 + k * 30) for k in range(10)], 34)
    c.ellipse((462, 230, 562, 340), BONE)
    for s in (-1, 1):
        sh = (512 + s * 30, 380)
        wr = (512 + s * 220, 300)
        c.stroke([sh, (512 + s * 120, 440), wr], 24, BONE)
        tips = [(512 + s * fx, fy) for fx, fy in ((470, 180), (450, 380), (390, 560), (300, 650))]
        # a thin membrane between the fingers so the hand reads as a wing
        c.poly([wr] + tips + [(512 + s * 40, 560)], (120, 90, 100), outline=False)
        for t in tips:
            c.stroke([wr, t], 24, BONE)
        c.stroke([(512 + s * 20, 620), (512 + s * 90, 720), (512 + s * 120, 800)], 18, BONE)


def turtle_carapace(c):
    # seen from above: the real plate layout, five vertebral scutes down the middle, four costal scutes a side,
    # small marginal scutes round the rim
    c.ellipse((220, 180, 804, 860), dark(BONE, 0.08))
    m = c.mask(lambda d: d.ellipse((260, 220, 764, 820), fill=255))
    c.shade(m, BONE)

    def det(d):
        for k in range(5):
            y = 270 + k * 106
            d.polygon([(512 - 70, y), (512 + 70, y), (512 + 82, y + 53), (512 + 70, y + 106), (512 - 70, y + 106),
                       (512 - 82, y + 53)], outline=dark(BONE, 0.4), width=10)
        for s in (-1, 1):
            for k in range(4):
                y = 290 + k * 125
                d.polygon([(512 + s * 82, y), (512 + s * 230, y + 20), (512 + s * 236, y + 125), (512 + s * 82, y + 125)],
                          outline=dark(BONE, 0.4), width=10)
        d.ellipse((260, 220, 764, 820), outline=dark(BONE, 0.4), width=10)
    c.marks(m, det)
    c.marks(c.mask(lambda d: d.ellipse((220, 180, 804, 860), fill=255)),
            lambda d: [d.line([(512 + math.cos(a) * 252, 520 + math.sin(a) * 300),
                               (512 + math.cos(a) * 292, 520 + math.sin(a) * 340)], fill=dark(BONE, 0.4), width=8)
                       for a in [k * math.pi / 12 for k in range(24)]])


def crab_claw(c):
    # an empty claw (chela): the palm, the fixed finger and the hinged one, toothed inside, pale and chalky
    # a real chela: the wrist (carpus), a long swollen palm (propodus) whose lower front runs on as the fixed finger,
    # and the movable finger (dactyl) hinged at the top front; both curve in to meet at the tips, toothed inside
    shell = (236, 196, 170)
    c.ellipse((150, 520, 330, 700), dark(shell, 0.12))
    palm = [(260, 520), (420, 440), (600, 450), (660, 520), (650, 660), (560, 720), (300, 700), (240, 620)]
    fixed = [(600, 600), (860, 620), (900, 660), (860, 680), (640, 700)]
    dactyl = [(600, 470), (720, 400), (860, 440), (920, 520), (880, 540), (800, 490), (640, 540)]
    c.poly(fixed, dark(shell, 0.08))
    c.poly(palm, shell)
    c.poly(dactyl, light(shell, 0.08))
    c.marks(pmask(c, fixed), lambda d: [d.polygon([(x, 620), (x + 24, 620), (x + 12, 596)], fill=light(shell, 0.45))
                                        for x in range(640, 860, 44)])
    c.marks(pmask(c, dactyl), lambda d: [d.polygon([(x, 516 - (x - 660) * 0.12), (x + 24, 516 - (x - 660) * 0.12),
                                                    (x + 12, 540 - (x - 660) * 0.12)], fill=light(shell, 0.45))
                                         for x in range(680, 860, 44)])
    c.marks(pmask(c, palm), lambda d: [d.ellipse((x, y, x + 14, y + 14), fill=dark(shell, 0.25))
                                       for x, y in ((360, 520), (440, 600), (520, 540), (400, 650), (560, 640))])


def bone_pile(c):
    # two femurs crossed: each has a ball head on an angled neck at the top, a shaft that narrows in the middle, and
    # two rounded condyles at the knee end
    def femur(top, bottom, col):
        dx, dy = bottom[0] - top[0], bottom[1] - top[1]
        d = math.hypot(dx, dy)
        ux, uy = dx / d, dy / d
        nx, ny = -uy, ux
        def at(t, s=0.0):
            return (top[0] + dx * t + nx * s, top[1] + dy * t + ny * s)

        def fn(dr):
            shaft = [at(0.08, 40), at(0.5, 28), at(0.9, 46), at(0.9, -46), at(0.5, -28), at(0.08, -40)]
            dr.polygon(shaft, fill=255)
            hx, hy = at(-0.02, 70)  # the head sits off the shaft's line on a neck
            dr.line([at(0.08, 10), (hx, hy)], fill=255, width=56)
            dr.ellipse((hx - 52, hy - 52, hx + 52, hy + 52), fill=255)
            gx, gy = at(0.04, -40)  # the greater trochanter, the knob opposite the head
            dr.ellipse((gx - 40, gy - 40, gx + 40, gy + 40), fill=255)
            for s in (34, -34):
                cx_, cy_ = at(0.97, s)
                dr.ellipse((cx_ - 44, cy_ - 44, cx_ + 44, cy_ + 44), fill=255)
        m = c.mask(fn)
        c.shade(m, col)
        c.marks(m, lambda dr: dr.line([at(0.15, 10), at(0.85, 14)], fill=light(col, 0.4), width=12))
    femur((230, 230), (800, 800), dark(BONE, 0.06))
    femur((800, 230), (230, 800), BONE)


# Full item name -> start drawing
SHAPES = {
    'Bone Lamellar Vest': lamellar, 'Bronze Brigandine': brigandine, 'Bronze Breastplate': breastplate,
    'Bone Leggings': bone_leggings, 'Bronze Chausses': chausses, 'Bronze Tassets': tassets, 'Iron Cuisses': cuisses,
    'Iron Greaves': iron_greaves, 'Silver Gilded Greaves': gilded_greaves,
    'Iron Sabatons': sabatons, 'Steel Sollerets': sollerets, 'Steel Warboots': warboots, 'Bone Wrappings': wrappings,
    'Leather Cloak': cloak, 'Leather Hood': leather_hood, 'Iron Coif': iron_coif, 'Iron Great Helm': great_helm,
    'Bronze Helm': bronze_helm, 'Silver Crown': silver_crown,
    'Wood Arrows': wood_arrows, 'Bone Arrows': bone_arrows, 'Fire Arrows': fire_arrows, 'Crossbow Bolts': bolts,
    'Short Bow': short_bow, 'Long Bow': long_bow, 'Steel Greatsword': greatsword, 'Iron Warhammer': warhammer,
    'Iron Ingot': ingot, 'Stone': stone, 'Trail Ration': ration, 'Healing Herb': herb, 'Water': bucket,
    'Cheese Wedge': cheese, 'Gizmo': gizmo, 'Bone Talisman': talisman, 'Silver Amulet': amulet,
    'Raw Deer Meat': loin, 'Raw Duck Meat': duck_breast, 'Raw Chicken Meat': drumstick, 'Raw Bat Meat': skewer,
    'Raw Lizard Meat': lizard_tail, 'Cooked Snake Meat': snake_spiral,
    # bones: real anatomy (see mammal_skull)
    'Bear Bones': bear_skull, 'Wolf Bones': wolf_skull, 'Pig Bones': pig_skull, 'Boar Bones': boar_skull,
    'Rabbit Bones': rabbit_skull, 'Deer Bones': deer_skull, 'Sheep Bones': sheep_skull, 'Cow Bones': cow_skull,
    'Gorlicorn Bones': horse_skull, 'Manticore Bones': lion_skull, 'Duck Bones': duck_skull_real,
    'Griffin Bones': eagle_skull_real, 'Chicken Bones': chicken_bones_real, 'Fish Bones': fish_skeleton,
    'Snake Bones': snake_skeleton, 'Lizard Bones': lizard_skeleton, 'Frog Bones': frog_skeleton,
    'Bat Bones': bat_skeleton, 'Turtle Bones': turtle_carapace, 'Crab Bones': crab_claw, 'Bones': bone_pile,
}


def start(full, back_rgb):
    """The start drawing of an item (RGB, 1024 x 1024), or None if it has none."""
    fn = SHAPES.get(full)
    if not fn:
        return None
    c = Pic(back_rgb)
    fn(c)
    return fill_frame(c.im, back_rgb)


def fill_frame(im, back, size=820):
    """Scales the drawing so its longer side is size px, centred: the model paints more detail into a bigger subject."""
    diff = ImageChops.difference(im, Image.new('RGB', im.size, back)).convert('L').point(lambda v: 255 if v > 8 else 0)
    box = diff.getbbox()
    if not box:
        return im
    part = im.crop(box)
    w, h = part.size
    k = size / max(w, h)
    part = part.resize((max(1, round(w * k)), max(1, round(h * k))), Image.LANCZOS)
    out = Image.new('RGB', im.size, back)
    out.paste(part, ((N - part.width) // 2, (N - part.height) // 2))
    return out


if __name__ == '__main__':
    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'out', 'art_preview', 'shapes')
    os.makedirs(out, exist_ok=True)
    names = sys.argv[1:] or list(SHAPES)
    for n in names:
        start(n, (40, 200, 70)).save(os.path.join(out, n.lower().replace(' ', '_') + '.png'))
    print('wrote', len(names), 'to', out)
