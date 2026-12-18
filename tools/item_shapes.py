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
    'Turtle Bones': turtle_shell, 'Duck Bones': duck_skull, 'Griffin Bones': griffin_skull, 'Wolf Bones': wolf_bones,
}


def start(full, back_rgb):
    """The start drawing of an item (RGB, 1024 x 1024), or None if it has none."""
    fn = SHAPES.get(full)
    if not fn:
        return None
    c = Pic(back_rgb)
    fn(c)
    return c.im


if __name__ == '__main__':
    out = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), 'out', 'art_preview', 'shapes')
    os.makedirs(out, exist_ok=True)
    names = sys.argv[1:] or list(SHAPES)
    for n in names:
        start(n, (40, 200, 70)).save(os.path.join(out, n.lower().replace(' ', '_') + '.png'))
    print('wrote', len(names), 'to', out)
