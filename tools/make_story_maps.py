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
    c.write("map_1")


MAPS = {1: map_1}

if __name__ == "__main__":
    which = [int(a) for a in sys.argv[1:]] or sorted(MAPS)
    for n in which:
        MAPS[n]()
