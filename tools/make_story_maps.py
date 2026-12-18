"""Bakes the Story Mode maps: data/story/map_<n>.txt, read by src/story_map.cpp.

Each map is drawn by hand here, one function each, from shapes (fills, discs, winding rivers, roads, walls of cliff)
and a little seeded noise for the lie of the land, so every map has a theme of its own instead of a world seed.
The format: a legend of tile characters (ground, height, walkable, nature prop on it), the rows of tiles, and a lift
grid raising each tile by whole steps.

    python tools/make_story_maps.py            all maps
    python tools/make_story_maps.py 1 3        maps 1 and 3

Then rebuild: the maps go into data.pak. Previews are written to out/art_preview/story_map_<n>.png.
"""
import math
import os
import random
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# The tile characters every map shares: ground (src/biome.h), base height, walkable, nature prop standing on it
LEGEND = {
    '.': ("Grass", 0.6, True, None),
    ',': ("Floodplain", 0.45, True, None),
    'f': ("Forest", 0.6, True, None),
    'T': ("Forest", 0.6, True, "Tree"),
    't': ("Grass", 0.6, True, "Tree"),
    'w': ("Water", -0.9, False, None),
    '~': ("Shelf", -0.35, False, None),
    's': ("Sand", 0.25, True, None),
    'b': ("Beach", 0.3, True, None),
    'r': ("Road", 0.6, True, None),
    'k': ("Rock", 0.7, True, None),
    'o': ("Rock", 0.7, True, "Boulder"),
    'C': ("CliffRock", 3.2, False, None),
    'x': ("Scree", 0.9, True, None),
    'S': ("Snow", 0.8, True, None),
    'P': ("Snow", 0.8, True, "Tree"),
    'd': ("Desert", 0.5, True, None),
    'a': ("AridSoil", 0.55, True, None),
    'c': ("Clay", 0.5, True, None),
    'g': ("Gravel", 0.55, True, None),
    'm': ("Silt", 0.35, True, None),
}

VEG = {'.': 225, 'f': 240, 'T': 240, 't': 225, ',': 200, 'P': 90, 'S': 0}

PREVIEW = {
    "Grass": (96, 150, 70), "Floodplain": (110, 140, 80), "Forest": (50, 100, 45), "Water": (40, 80, 150),
    "Shelf": (70, 120, 170), "Sand": (210, 195, 140), "Beach": (225, 210, 160), "Road": (180, 160, 110),
    "Rock": (130, 128, 125), "CliffRock": (90, 85, 80), "Scree": (150, 145, 135), "Snow": (235, 240, 245),
    "Desert": (220, 190, 120), "AridSoil": (185, 150, 100), "Clay": (170, 110, 80), "Gravel": (150, 150, 140),
    "Silt": (120, 115, 90),
}


class Canvas:
    def __init__(self, size, ground='.', seed=1):
        self.n = size
        self.t = [[ground] * size for _ in range(size)]
        self.lift = [[0] * size for _ in range(size)]
        self.rng = random.Random(seed)

    def inside(self, x, z):
        return 0 <= x < self.n and 0 <= z < self.n

    def set(self, x, z, c):
        if self.inside(x, z):
            self.t[z][x] = c

    def get(self, x, z):
        return self.t[z][x] if self.inside(x, z) else 'C'

    def rect(self, x0, z0, x1, z1, c):
        for z in range(z0, z1 + 1):
            for x in range(x0, x1 + 1):
                self.set(x, z, c)

    def disc(self, cx, cz, r, c, only=None, rough=0.25):
        """A round patch, its edge made ragged by noise (rough: how far in and out it goes, as a share of r)"""
        reach = r * (1 + rough)
        for z in range(int(cz - reach) - 1, int(cz + reach) + 2):
            for x in range(int(cx - reach) - 1, int(cx + reach) + 2):
                edge = r * (1 + rough * (self.noise(x, z, 5.0) * 2 - 1)) if r > 3 else r
                if (x + 0.5 - cx) ** 2 + (z + 0.5 - cz) ** 2 <= edge * edge and (only is None or self.get(x, z) in only):
                    self.set(x, z, c)

    def path(self, points, width, c, only=None):
        """A band of tiles along a line through the points (a river, a road)"""
        for (ax, az), (bx, bz) in zip(points, points[1:]):
            steps = int(max(abs(bx - ax), abs(bz - az)) * 2) + 1
            for i in range(steps + 1):
                u = i / steps
                self.disc(ax + (bx - ax) * u, az + (bz - az) * u, width * 0.5, c, only)

    def wander(self, start, end, wobble, step=6):
        """Points from start to end that bend about, for a river or a trail"""
        (ax, az), (bx, bz) = start, end
        length = math.hypot(bx - ax, bz - az)
        nx, nz = -(bz - az) / length, (bx - ax) / length
        count = max(2, int(length / step))
        pts = []
        phase = self.rng.uniform(0, 6.28)
        for i in range(count + 1):
            u = i / count
            off = math.sin(u * 6.28 * 1.3 + phase) * wobble * math.sin(u * math.pi) + self.rng.uniform(-1, 1) * wobble * 0.15
            pts.append((ax + (bx - ax) * u + nx * off, az + (bz - az) * u + nz * off))
        return pts

    def border(self, width, c='C', jag=3):
        """A wall of cliff round the map, with a ragged inner edge"""
        n = self.n
        for z in range(n):
            for x in range(n):
                d = min(x, z, n - 1 - x, n - 1 - z)
                if d < width + self.noise(x, z, 9.0) * jag:
                    self.t[z][x] = c

    def scatter(self, c, on, chance, spacing=2):
        """Nature props on some of the tiles of a ground, never two within spacing tiles"""
        placed = []
        for z in range(self.n):
            for x in range(self.n):
                if self.t[z][x] in on and self.rng.random() < chance:
                    if all(abs(x - px) > spacing or abs(z - pz) > spacing for px, pz in placed[-200:]):
                        self.t[z][x] = c
                        placed.append((x, z))

    def noise(self, x, z, scale):
        """Smooth value noise, 0 to 1"""
        def h(i, j):
            v = math.sin(i * 127.1 + j * 311.7 + self.seedf) * 43758.5453
            return v - math.floor(v)
        fx, fz = x / scale, z / scale
        i, j = math.floor(fx), math.floor(fz)
        u, v = fx - i, fz - j
        u, v = u * u * (3 - 2 * u), v * v * (3 - 2 * v)
        a = h(i, j) * (1 - u) + h(i + 1, j) * u
        b = h(i, j + 1) * (1 - u) + h(i + 1, j + 1) * u
        return a * (1 - v) + b * v

    @property
    def seedf(self):
        return getattr(self, "_seedf", 0.0)

    def hills(self, scale, most, keep_flat=()):
        """Rolling ground: each walkable dry tile lifted 0 to most steps; flat discs kept where camps stand"""
        for z in range(self.n):
            for x in range(self.n):
                c = self.t[z][x]
                if c in 'w~sbm':
                    continue
                level = self.noise(x, z, scale) * most
                for (fx, fz, r) in keep_flat:
                    d = math.hypot(x - fx, z - fz)
                    if d < r:
                        level *= 0.0
                    elif d < r + 6:
                        level *= (d - r) / 6
                if c == 'C':
                    level += 4
                self.lift[z][x] = max(self.lift[z][x], int(round(level)))

    def must_connect(self, *places):
        """Stops the bake unless every place can be walked to from the first (a mission's camp, its goals)"""
        from collections import deque
        start = places[0]
        seen = {start}
        q = deque([start])
        while q:
            x, z = q.popleft()
            for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                a, b = x + dx, z + dz
                if self.inside(a, b) and (a, b) not in seen and LEGEND[self.t[b][a]][2]:
                    seen.add((a, b))
                    q.append((a, b))
        cut = [p for p in places[1:] if p not in seen]
        if cut:
            sys.exit(f"cannot walk from {start} to {cut}")

    def write(self, name, step=0.25):
        used = sorted({c for row in self.t for c in row})
        lines = ["# Baked by tools/make_story_maps.py: edit the script, not this file", f"size {self.n}"]
        for c in used:
            ground, height, walk, prop = LEGEND[c]
            extra = f" veg={VEG[c]}" if c in VEG else ""
            if prop:
                extra += f" prop={prop}"
            lines.append(f"tile {c} {ground} {height} {'walk' if walk else 'block'}{extra}")
        lines.append("rows")
        lines += ["".join(row) for row in self.t]
        lines.append(f"lift {step}")
        digits = "0123456789abcdefghijklmnopqrstuvwxyz"
        lines += ["".join(digits[min(35, v)] for v in row) for row in self.lift]
        path = os.path.join(ROOT, "data", "story", f"{name}.txt")
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", newline="\n") as f:
            f.write("\n".join(lines) + "\n")
        self.preview(name, step)
        print(f"wrote {path}")

    def preview(self, name, step):
        try:
            from PIL import Image
        except ImportError:
            return
        scale = 4
        img = Image.new("RGB", (self.n * scale, self.n * scale))
        px = img.load()
        for z in range(self.n):
            for x in range(self.n):
                c = self.t[z][x]
                ground, height, walk, prop = LEGEND[c]
                r, g, b = PREVIEW[ground]
                shade = 1.0 + 0.04 * self.lift[z][x]
                col = (min(255, int(r * shade)), min(255, int(g * shade)), min(255, int(b * shade)))
                for j in range(scale):
                    for i in range(scale):
                        px[x * scale + i, (self.n - 1 - z) * scale + j] = col
                if prop:
                    pc = (20, 60, 20) if prop == "Tree" else (90, 90, 90)
                    for j in range(1, scale - 1):
                        for i in range(1, scale - 1):
                            px[x * scale + i, (self.n - 1 - z) * scale + j] = pc
        out = os.path.join(ROOT, "out", "art_preview")
        os.makedirs(out, exist_ok=True)
        img.save(os.path.join(out, f"story_{name}.png"))


def canvas(size, ground, seed):
    c = Canvas(size, ground, seed)
    c._seedf = seed * 1.618
    return c


# ---- the maps. Coordinates are tiles, x east and z north; the mission files place things on them.

def map_1():
    """What the Herbalist Keeps: a fen clearing ringed by forest. A stream runs down the east side with one sandy ford;
    Jade's little camp sits on dry ground at the west, the downed Verdant scout lies past the ford."""
    c = canvas(128, 'f', 11)
    c.border(6)
    # The clearing: open grass round the camp, marshy flats to the south
    c.disc(52, 66, 26, '.', only='f')
    c.disc(76, 60, 14, '.', only='f')
    c.disc(50, 40, 12, ',', only='f.')
    c.disc(60, 36, 8, 'm', only='f.,')
    # The stream, north to south, and the ford where it is shallow
    river = c.wander((86, 124), (92, 4), 8)
    c.path(river, 5, 'w', only='f.,m')
    c.path(river, 8, 'm', only='f')
    for (x, z) in river:
        if 62 <= z <= 72:
            c.disc(x, z, 4.0, 's', only='wm')
    # Past the ford: a glade where the scout lies
    c.disc(104, 70, 9, '.', only='fm')
    # Groves of birch and alder close by the camp, inside its claim: the wood the mission needs
    for gx, gz, gr in ((33, 58, 5), (38, 78, 4.5), (58, 79, 4), (31, 70, 3.5)):
        c.disc(gx, gz, gr, 'f', only='.,')
    # Trees: thick in the forest, a few standing in the clearing; boulders by the stream
    c.scatter('T', 'f', 0.3, spacing=1)
    c.scatter('t', '.', 0.012, spacing=4)
    c.scatter('o', 'm', 0.02, spacing=5)
    c.hills(18.0, 3, keep_flat=[(46, 64, 9), (104, 70, 5)])
    c.must_connect((44, 61), (104, 70))
    c.write("map_1")


def map_2():
    """No Quarter: the Greywater, a wide river crossing the map west to east with a single gravel ford. Garnet's raiding
    camp sits on red clay and dry scrub to the south; Verdant's watch post stands on a green rise to the north, a road
    climbing to it from the ford, woods on both flanks to hide an approach."""
    c = canvas(128, '.', 22)
    c.border(5)
    # The south: dry clay and scrub, Garnet's side
    for z in range(c.n):
        for x in range(c.n):
            if z < 50 + c.noise(x, z, 7.0) * 14 and c.t[z][x] == '.':
                c.t[z][x] = 'a'
    for (x, z, r) in ((26, 26, 14), (60, 18, 10), (96, 30, 12)):
        c.disc(x, z, r, 'c', only='a')
    # The river, wide, with shelving banks, and the one ford
    river = c.wander((2, 60), (125, 66), 6)
    c.path(river, 14, '~', only='.ac')
    c.path(river, 9, 'w', only='~')
    c.path(river, 18, 's', only='.ac')
    fz = min(river, key=lambda p: abs(p[0] - 66))[1]   # where the river runs at the ford
    c.path([(66, fz - 12), (66, fz + 12)], 10, 'g', only='w~s')
    # The north: green, a road from the ford up to the post on its rise
    road = c.wander((67, 66), (88, 100), 4, step=5)
    c.path(road, 2.2, 'r', only='.s')
    c.disc(88, 102, 10, 'k', only='.')
    c.disc(88, 102, 6, '.', only='k')
    # Woods on the flanks, a scatter of trees on both banks
    for (x, z, r) in ((40, 92, 14), (116, 96, 12), (30, 112, 10), (100, 40, 9), (12, 40, 8)):
        c.disc(x, z, r, 'f', only='.a')
    c.scatter('T', 'f', 0.3, spacing=1)
    c.scatter('t', '.', 0.01, spacing=5)
    c.scatter('o', 'ak', 0.012, spacing=6)
    c.hills(22.0, 4, keep_flat=[(24, 28, 8), (88, 102, 6)])
    # The post stands raised over the road
    for z in range(c.n):
        for x in range(c.n):
            d = math.hypot(x - 88, z - 102)
            if d < 12 and c.t[z][x] in '.kr':
                c.lift[z][x] = max(c.lift[z][x], int(round(6 - d * 0.4)))
    c.must_connect((27, 31), (88, 99))
    c.write("map_2")


def map_3():
    """The Wall Holds: Briar Hollow, Thicket's home, a bowl of grass ringed by a cliff wall with only two ways in: a narrow
    west gate down to the woods and a wider east gap where the road from Garnet's lands comes in. Thicket's camp sits in
    the middle, groves inside the ring to cut from; the raid comes up the east road."""
    c = canvas(128, 'f', 33)
    c.border(5)
    cx, cz = 64, 64
    for z in range(c.n):
        for x in range(c.n):
            d = math.hypot(x - cx, z - cz) + c.noise(x, z, 6.0) * 5
            if d < 33:
                c.t[z][x] = '.'
            elif d < 40:
                c.t[z][x] = 'C'
            elif d < 43:
                c.t[z][x] = 'x'
            elif c.noise(x, z, 9.0) < 0.1:
                c.t[z][x] = '.'
    # The two ways in: the narrow west gate, the wide east gap and its road
    c.path([(cx - 44, cz + 4), (cx - 28, cz + 2)], 4, 'g', only='Cx.f')
    c.path([(cx + 28, cz - 2), (cx + 48, cz - 6)], 9, 'x', only='Cxf')
    road = c.wander((cx + 8, cz), (122, cz - 8), 3, step=5)
    c.path(road, 2.2, 'r', only='.xf')
    # Groves inside the ring to cut from; the woods outside
    for (x, z, r) in ((50, 80, 6), (76, 82, 5), (48, 48, 5)):
        c.disc(x, z, r, 'f', only='.')
    c.scatter('T', 'f', 0.32, spacing=1)
    c.scatter('o', 'x', 0.03, spacing=4)
    c.hills(14.0, 2, keep_flat=[(cx, cz, 12)])
    c.must_connect((cx, cz), (118, cz - 8), (cx - 44, cz + 4))
    c.write("map_3")


def map_4():
    """Terms: the Grey Moor, open rolling silt and heather with peat pools and scree outcrops, nowhere to hide. A ring of
    standing stones crowns the middle rise, where Thicket's envoy waits to talk; Jade's camp is to the west on firm
    ground; Garnet's captain camps among the rocks to the east."""
    c = canvas(128, '.', 44)
    c.border(5)
    for z in range(c.n):
        for x in range(c.n):
            if c.t[z][x] == '.' and c.noise(x, z, 8.0) > 0.6:
                c.t[z][x] = 'm'
    # Peat pools, shelving
    for (x, z, r) in ((40, 92, 6), (86, 30, 7), (58, 34, 4), (100, 92, 5), (24, 40, 4)):
        c.disc(x, z, r + 2, '~', only='.m')
        c.disc(x, z, r, 'w', only='~')
    # Scree outcrops, the captain's rocks to the east
    for (x, z, r) in ((104, 64, 9), (30, 104, 5), (70, 104, 4), (112, 30, 5)):
        c.disc(x, z, r, 'x', only='.m')
    c.disc(104, 64, 4, 'k', only='x')
    # The stone ring on the middle rise, an old track through it
    track = c.wander((10, 62), (120, 66), 3, step=6)
    c.path(track, 1.6, 'r', only='.mx')
    c.disc(64, 64, 7, 'k', only='.mr')
    for i in range(9):
        a = i / 9 * math.tau
        c.t[round(64 + math.sin(a) * 6)][round(64 + math.cos(a) * 6)] = 'o'
    c.scatter('o', 'x', 0.05, spacing=3)
    c.scatter('t', '.', 0.006, spacing=6)
    c.hills(26.0, 3, keep_flat=[(24, 62, 7), (104, 64, 5)])
    for z in range(c.n):
        for x in range(c.n):
            d = math.hypot(x - 64, z - 64)
            if d < 16:
                c.lift[z][x] = max(c.lift[z][x], int(round(4 - d * 0.25)))
    c.must_connect((24, 62), (64, 64), (104, 64))
    c.write("map_4")


def map_5():
    """Ash and Horn: Redwall Canyon, red cliff masses over desert with one winding dry wash between them. Ember's camp
    sits at the canyon mouth in the south-west; the wash climbs north-east to a spring under palms (an oasis of grass and
    a pool), where the wolves den."""
    c = canvas(128, 'd', 55)
    c.border(5)
    for z in range(c.n):
        for x in range(c.n):
            n = c.noise(x, z, 10.0)
            if c.t[z][x] == 'd' and n > 0.55:
                c.t[z][x] = 'C'
            elif c.t[z][x] == 'd' and n > 0.47:
                c.t[z][x] = 'x'
            elif c.t[z][x] == 'd' and n < 0.22:
                c.t[z][x] = 'a'
    # The canyon: a wide floor of sand, scree under the walls, a gravel wash down the middle
    wash = c.wander((18, 18), (104, 104), 7, step=6)
    c.path(wash, 13, 'x', only='C')
    c.path(wash, 10, 'd', only='Cx')
    c.path(wash, 1.6, 'g', only='d')
    # The camp at the mouth, the oasis at the head
    c.disc(20, 20, 11, 'a', only='Cxdg')
    c.disc(104, 104, 14, 'x', only='C')
    c.disc(104, 104, 12, '.', only='Cxdg')
    c.disc(108, 108, 3, '~', only='.')
    c.disc(108, 108, 2, 'w', only='~')
    c.scatter('t', '.', 0.06, spacing=3)
    c.scatter('o', 'x', 0.04, spacing=4)
    c.scatter('o', 'd', 0.004, spacing=8)
    c.hills(18.0, 2, keep_flat=[(20, 20, 8)])
    c.must_connect((20, 20), (104, 104))
    c.write("map_5")


def map_6():
    """Whiteveil Pass: a snow valley climbing north between two mountain walls, pines on the lower slopes, a frozen tarn
    in a hollow on the east side. Solar comes up from the south; their elder fell halfway, under an overhang where bears
    have taken shelter."""
    c = canvas(128, 'S', 66)
    c.border(5)
    # The valley floor, winding north; the mountain walls either side
    valley = c.wander((64, 6), (60, 122), 10, step=7)
    for z in range(c.n):
        for x in range(c.n):
            vx = min(valley, key=lambda p: abs(p[1] - z))[0]
            d = abs(x - vx) + c.noise(x, z, 6.0) * 8
            if d > 30:
                c.t[z][x] = 'C'
            elif d > 25:
                c.t[z][x] = 'x'
    c.path(valley, 2.0, 'g', only='S')
    # Pines on the lower slopes, a frozen tarn
    for z in range(c.n):
        for x in range(c.n):
            if c.t[z][x] == 'S' and c.noise(x + 50, z, 7.0) > 0.62:
                c.t[z][x] = 'P'
    c.disc(84, 52, 7, '~', only='SPx')
    c.disc(84, 52, 4, 'w', only='~')
    c.disc(64, 72, 7, 'S', only='PCx')   # the overhang's hollow
    c.scatter('o', 'x', 0.05, spacing=3)
    c.hills(20.0, 3, keep_flat=[(64, 16, 7), (64, 72, 6)])
    for z in range(c.n):
        for x in range(c.n):
            if c.t[z][x] in 'Cx':
                c.lift[z][x] = max(c.lift[z][x], 3)
    c.must_connect((64, 16), (64, 72), (60, 118))
    c.write("map_6")


def map_7():
    """The Amber Road: farm country, fields of floodplain soil between hedgerows of trees, the road running west to east
    from Dawn's camp to Amber's waystation in the middle (a gravel yard), and a wooded ridge of scree to the north
    where Umber's bandits watch the road."""
    c = canvas(128, '.', 77)
    c.border(5)
    # Fields in a loose grid, hedgerows between them
    for fz in range(8, 120, 22):
        for fx in range(8, 120, 26):
            if c.noise(fx, fz, 3.0) > 0.35:
                for z in range(fz + 2, min(fz + 19, c.n)):
                    for x in range(fx + 2, min(fx + 23, c.n)):
                        if c.t[z][x] == '.':
                            c.t[z][x] = ','
    for fz in range(8, 120, 22):
        c.path([(6, fz), (122, fz)], 0.8, 't', only='.')
        for x in range(c.n):
            if c.t[fz][x] == 't' and c.noise(x, fz, 2.0) < 0.45:
                c.t[fz][x] = '.'   # gaps in the hedge
    # The ridge to the north, wooded
    for z in range(c.n):
        for x in range(c.n):
            if z > 96 + c.noise(x, 0, 8.0) * 10 and c.t[z][x] in '.,t':
                c.t[z][x] = 'f' if c.noise(x, z, 5.0) > 0.4 else 'x'
    # The road, the waystation yard, the camp
    road = c.wander((8, 56), (120, 60), 4, step=6)
    c.path(road, 2.2, 'r', only='.,tfx')
    c.disc(66, 62, 6, 'g', only='.,trfx')
    c.disc(18, 54, 7, '.', only=',trfx')
    c.scatter('T', 'f', 0.3, spacing=1)
    c.scatter('o', 'x', 0.05, spacing=3)
    c.hills(24.0, 2, keep_flat=[(18, 54, 6), (66, 62, 5)])
    for z in range(c.n):
        for x in range(c.n):
            if z > 92:
                c.lift[z][x] = max(c.lift[z][x], min(5, (z - 92) // 4))
    c.must_connect((18, 54), (66, 62), (70, 104))
    c.write("map_7")


def map_8():
    """Salvage: the Shoals, open sea with four islands joined by sandbars that stand clear at low tide. Tidal's camp is
    on the west island; one wreck lies on the south island's beach, another on the east island, where snakes live in the
    scrub."""
    c = canvas(128, 'w', 88)
    c.border(5)
    islands = {'home': (26, 64, 15), 'north': (62, 100, 12), 'east': (100, 70, 14), 'south': (66, 24, 12)}
    for (x, z, r) in islands.values():
        c.disc(x, z, r + 5, '~', only='w')
        c.disc(x, z, r + 2, 'b', only='w~')
        c.disc(x, z, r, '.', only='b')
    # Sandbars: home to south, home to north, north to east
    for a, b in (('home', 'south'), ('home', 'north'), ('north', 'east')):
        (ax, az, _), (bx, bz, _) = islands[a], islands[b]
        bar = c.wander((ax, az), (bx, bz), 5, step=6)
        c.path(bar, 7, '~', only='w')
        c.path(bar, 4, 's', only='w~')
    # Palms and scrub inland, rocks on the beaches
    c.scatter('t', '.', 0.07, spacing=3)
    c.disc(104, 74, 6, 'f', only='.')
    c.scatter('T', 'f', 0.25, spacing=2)
    c.scatter('o', 'b', 0.01, spacing=6)
    c.hills(16.0, 2, keep_flat=[(26, 64, 6)])
    c.must_connect((26, 64), (66, 22), (104, 72), (62, 100))
    c.write("map_8")


def map_9():
    """Triage: Ashford Meadow the morning after Umber's raid on Solar's column. A broad meadow runs down to a river on
    the east; the burned hamlet of Ashford sits in the middle, its ground scorched to clay and gravel and strewn with
    stones; the wounded lie across the field; Dawn sets up at the meadow's west edge by the woods."""
    c = canvas(128, '.', 99)
    c.border(5)
    river = c.wander((112, 4), (106, 124), 5, step=7)
    c.path(river, 12, '~', only='.')
    c.path(river, 7, 'w', only='~')
    c.path(river, 15, 'm', only='.')
    # Woods behind Dawn's camp; the scorched hamlet; trampled tracks across the field
    for (x, z, r) in ((12, 30, 10), (14, 100, 12), (40, 116, 8)):
        c.disc(x, z, r, 'f', only='.')
    for (x, z, r) in ((70, 66, 13), (58, 80, 6), (82, 54, 7)):
        c.disc(x, z, r, 'c', only='.m')
        c.disc(x, z, r * 0.5, 'g', only='c')
    for a, b in (((30, 64), (100, 60)), ((40, 30), (90, 100))):
        c.path(c.wander(a, b, 4, step=6), 1.4, 'a', only='.c')
    c.scatter('o', 'cg', 0.03, spacing=3)
    c.scatter('T', 'f', 0.3, spacing=1)
    c.scatter('t', '.', 0.008, spacing=6)
    c.hills(30.0, 2, keep_flat=[(30, 64, 8)])
    c.must_connect((30, 64), (60, 70), (72, 52), (84, 80), (66, 90))
    c.write("map_9")


def map_10():
    """Garnet's Hold: red badlands of clay and bare rock. Garnet's hold stands on a plateau in the north-east, walled by
    cliff on every side but one switchback road; Verdant gathers at the forest edge in the south-west; the shell of an
    old watchtower stands halfway, where Thicket's envoy waits."""
    c = canvas(128, 'c', 1010)
    c.border(5)
    for z in range(c.n):
        for x in range(c.n):
            n = c.noise(x, z, 9.0)
            if c.t[z][x] != 'c':
                continue
            if n > 0.62:
                c.t[z][x] = 'k'
            elif n < 0.25:
                c.t[z][x] = 'a'
    # The forest edge in the south-west
    for (x, z, r) in ((14, 14, 16), (34, 8, 9), (8, 36, 9)):
        c.disc(x, z, r, 'f', only='cak')
    c.disc(24, 26, 7, '.', only='fcak')
    # The plateau, its cliff ring, and the one road up
    px, pz = 96, 96
    for z in range(c.n):
        for x in range(c.n):
            d = math.hypot(x - px, z - pz) + c.noise(x, z, 5.0) * 4
            if d < 18:
                c.t[z][x] = 'g' if d < 9 else 'k'
                c.lift[z][x] = 6
            elif d < 23:
                c.t[z][x] = 'C'
    ramp = [(px - 4, pz - 20), (px - 14, pz - 24), (px - 22, pz - 30)]
    c.path([(px - 2, pz - 12)] + ramp, 4, 'r', only='Ckcag')
    for i, (x, z) in enumerate([(px - 2, pz - 12)] + ramp):
        c.disc(x, z, 3, 'r', only='rCk')
    for z in range(c.n):
        for x in range(c.n):
            if c.t[z][x] == 'r' and z < pz - 10 and x < px + 4:
                d = math.hypot(x - px, z - pz)
                c.lift[z][x] = max(0, min(6, int(round(6 - (d - 18) * 0.35))))
    # The road from the forest to the foot of the ramp, past the old watchtower
    c.path(c.wander((24, 26), (px - 22, pz - 30), 4, step=6), 2.0, 'r', only='cak.')
    c.disc(56, 54, 5, 'x', only='cakr')
    c.scatter('T', 'f', 0.3, spacing=1)
    c.scatter('o', 'kx', 0.04, spacing=3)
    c.hills(22.0, 2, keep_flat=[(24, 26, 6), (56, 54, 4), (px, pz, 15)])
    c.must_connect((24, 26), (56, 54), (px, pz))
    c.write("map_10")


MAPS = {1: map_1, 2: map_2, 3: map_3, 4: map_4, 5: map_5, 6: map_6, 7: map_7, 8: map_8, 9: map_9, 10: map_10}

if __name__ == "__main__":
    which = [int(a) for a in sys.argv[1:]] or sorted(MAPS)
    for n in which:
        MAPS[n]()
