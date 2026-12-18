#include "building_designs.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include "base_design.h"
#include "build.h"
#include "building.h"
#include "game_tables.h"

namespace {
PlanPiece piece(PropKind kind, int x, int z, int level = 0) {
    PlanPiece p;
    p.kind = kind;
    p.x = (float)x + 0.5f;
    p.z = (float)z + 0.5f;
    p.level = level;
    return p;
}

// The kinds of building, in BuildingPurpose's order; the town rolls one of the first TOWN_KINDS
enum Kind { STORE, VAULT, ARMORY, BARRACKS, WORKSHOP, HALL, PANTRY, DECOY, COTTAGE, KITCHEN, GUARDHOUSE };
constexpr int TOWN_KINDS = 8;
// A fixed shape as the roll that picks it (the town rolls 0 to 119: box 0-4, L 5-16, T 17-28, U 29-40, cross 41-54, circle 55-69,
// oval 70-84, two ovals 85-99, a compound of shapes 100-119)
constexpr int SHAPE_ROLL[(int)BuildingShape::Count] = { 0, 5, 17, 29, 41, 55, 70, 85, 100 };
constexpr int SHAPE_ROLL_MOST = 119;
}

void designBuilding(std::mt19937& rng, int w, int d, const std::function<std::pair<int, int>(int, int)>& map, const BuildingGenes& genes,
                    BuildingOut& out) {
    using Tile = std::pair<int, int>;
    auto roll = [&](int lo, int hi) { return hi <= lo ? lo : lo + (int)(rng() % (unsigned)(hi - lo + 1)); };
    auto put = [&](PropKind k, int x, int z, int level = 0) { out.put(k, x, z, level); };
    PropKind trap = PropKind::Barrel, bombMachine = PropKind::Barrel, torch = PropKind::Barrel;
    propKindNamed("Trap", trap);
    propKindNamed("BombMachine", bombMachine);
    propKindNamed("WallTorch", torch);
    const int kind = genes.purpose >= 0 ? genes.purpose : roll(0, TOWN_KINDS - 1);   // what it is for: first, as a Great Hall has no inner walls
    out.purpose = kind;
    std::vector<std::vector<char>> f((size_t)w, std::vector<char>((size_t)d, 1));   // in the footprint
    auto cut = [&](int i0, int j0, int i1, int j1) {
        for (int i = std::max(0, i0); i <= std::min(w - 1, i1); ++i)
            for (int j = std::max(0, j0); j <= std::min(d - 1, j1); ++j) f[(size_t)i][(size_t)j] = 0;
    };
    // The shape: a plain box only now and then, else an L, T, U or cross (arms at least 5 tiles thick), a circle, an oval or two
    // ovals run together; one too small for its shape takes a simpler one
    auto oval = [&](float ci, float cj, float ri, float rj) {
        for (int i = 0; i < w; ++i)
            for (int j = 0; j < d; ++j) {
                const float a = ((float)i + 0.5f - ci) / ri, b = ((float)j + 0.5f - cj) / rj;
                if (a * a + b * b <= 1.0f) f[(size_t)i][(size_t)j] = 2;
            }
    };
    int shape = genes.shape >= 0 ? SHAPE_ROLL[genes.shape] : roll(0, SHAPE_ROLL_MOST);
    if (shape >= 100 && !(w >= 12 && d >= 10)) shape = 85;          // a compound
    if (shape >= 85 && shape < 100 && !(w >= 12 && d >= 8)) shape = 70;   // two ovals
    if (shape >= 55 && shape < 85 && !(w >= 7 && d >= 7)) shape = 0;  // a circle or an oval
    if (shape >= 41 && shape < 55 && !(w >= 11 && d >= 11)) shape = 25;
    if (shape >= 29 && shape < 41 && !(w >= 13 && d >= 8)) shape = 25;
    if (shape >= 17 && shape < 29 && !(w >= 11 && d >= 8)) shape = 10;
    if (shape >= 5 && shape < 17 && !(w >= 8 && d >= 8)) shape = 0;
    if (shape >= 5 && shape < 17) {   // L: a back corner gone
        const int cw = roll(3, w - 5), cd = roll(3, d - 5);
        if (roll(0, 1)) cut(0, d - cd, cw - 1, d - 1);
        else cut(w - cw, d - cd, w - 1, d - 1);
    } else if (shape >= 17 && shape < 29) {   // T: both back corners gone
        const int cw = roll(3, (w - 5) / 2), cd = roll(3, d - 5);
        cut(0, d - cd, cw - 1, d - 1);
        cut(w - cw, d - cd, w - 1, d - 1);
    } else if (shape >= 29 && shape < 41) {   // U: a courtyard out of the back
        const int nw = roll(3, w - 10), nd = roll(3, d - 5), i0 = (w - nw) / 2;
        cut(i0, d - nd, i0 + nw - 1, d - 1);
    } else if (shape >= 41 && shape < 55) {   // a cross: all four corners gone
        const int cw = roll(3, (w - 5) / 2), cd = roll(3, (d - 5) / 2);
        cut(0, 0, cw - 1, cd - 1);
        cut(w - cw, 0, w - 1, cd - 1);
        cut(0, d - cd, cw - 1, d - 1);
        cut(w - cw, d - cd, w - 1, d - 1);
    } else if (shape >= 100) {
        // A compound: a few circles and rectangles run together, from a pattern or as a random cluster, mirrored or not, so no two
        // need be alike: a rotunda with a smaller one at its front, a keep with corner towers and a porch, a wing on a rotunda, a
        // square with a round tower at each corner, a long hall with a round middle and round ends, a cluster grown one shape at a time
        cut(0, 0, w - 1, d - 1);
        const float W = (float)w, D = (float)d, S = (float)std::min(w, d);
        auto rect = [&](float i0, float j0, float i1, float j1) {   // [i0, i1) by [j0, j1), in tiles
            for (int i = std::max(0, (int)std::floor(i0)); i < std::min(w, (int)std::ceil(i1)); ++i)
                for (int j = std::max(0, (int)std::floor(j0)); j < std::min(d, (int)std::ceil(j1)); ++j) f[(size_t)i][(size_t)j] = 2;
        };
        auto circle = [&](float ci, float cj, float r) { oval(ci, cj, std::max(r, 2.6f), std::max(r, 2.6f)); };
        const bool longOne = W >= D * 1.5f;
        static const int LONG[] = { 2, 4, 6 }, SQUARE[] = { 0, 1, 2, 3, 5 };
        const int pattern = longOne ? LONG[roll(0, 2)] : SQUARE[roll(0, 4)];
        switch (pattern) {
        case 0: {   // a rotunda, a smaller one overlapping its front corner
            const float r = S * 0.4f;
            circle(W * 0.58f, D - r - 0.5f, r);
            circle(W * 0.58f - r * 0.9f, D - r - 0.5f - r * 1.0f, r * 0.6f);
            break;
        }
        case 1: {   // a keep: towers on its back corners (or its front ones), a porch out of the front
            const float t = std::max(5.0f, S * 0.36f), i0 = W * 0.2f, i1 = W * 0.8f, j0 = D * 0.25f, j1 = D - t * 0.5f;
            rect(i0, j0, i1, j1);
            const float tj = j1;
            rect(i0 - t * 0.5f, tj - t * 0.5f, i0 + t * 0.5f, tj + t * 0.5f);
            rect(i1 - t * 0.5f, tj - t * 0.5f, i1 + t * 0.5f, tj + t * 0.5f);
            rect(W * 0.32f, 0.0f, W * 0.68f, j0 + 3.0f);
            break;
        }
        case 2: {   // a wing run into a rotunda
            const float r = std::min(D * 0.5f, W * 0.36f);
            circle(W - r, D * 0.5f, r);
            const float half = std::max(2.5f, D * 0.22f);
            rect(W * 0.05f, D * 0.5f - half, W - r, D * 0.5f + half);
            break;
        }
        case 3: {   // a square with a round tower at each corner
            const float r = std::max(3.0f, S * 0.24f);
            rect(r, r, W - r, D - r);
            for (float ci : { r, W - r })
                for (float cj : { r, D - r }) circle(ci, cj, r);
            break;
        }
        case 4: {   // a long hall, round in the middle and round at both ends
            const float half = std::max(2.5f, D * 0.22f), end = std::max(2.6f, D * 0.32f);
            rect(end, D * 0.5f - half, W - end, D * 0.5f + half);
            circle(W * 0.5f, D * 0.5f, D * 0.5f);
            circle(end, D * 0.5f, end);
            circle(W - end, D * 0.5f, end);
            break;
        }
        case 6: {   // two rotundas joined by a hall, a porch out of its middle half the time
            const float r = std::max(2.6f, D * 0.42f), half = std::max(2.5f, D * 0.2f);
            circle(r + 0.2f, D - r, r);
            circle(W - r - 0.2f, D - r, r);
            rect(r, D - r - half, W - r, D - r + half);
            if (roll(0, 1)) rect(W * 0.5f - 2.5f, 0.0f, W * 0.5f + 2.5f, D - r);
            break;
        }
        default: {   // a cluster: a first shape in the middle, then 1 to 3 more, each centred on the edge of what is there
            auto shapeAt = [&](float ci, float cj, float size) {
                if (roll(0, 1)) circle(ci, cj, size * 0.5f);
                else {
                    const float a = size * (0.25f + 0.01f * (float)roll(0, 20)), b = size * (0.25f + 0.01f * (float)roll(0, 20));
                    rect(ci - a, cj - b, ci + a, cj + b);
                }
            };
            shapeAt(W * 0.5f, D * 0.5f, S * 0.85f);
            const int more = roll(1, 3);
            for (int k = 0; k < more; ++k) {
                std::vector<std::pair<int, int>> rim;
                for (int i = 0; i < w; ++i)
                    for (int j = 0; j < d; ++j) {
                        if (f[(size_t)i][(size_t)j] != 2) continue;
                        bool edge = false;
                        for (const auto& [di, dj] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
                            const int a = i + di, b = j + dj;
                            edge = edge || a < 0 || b < 0 || a >= w || b >= d || f[(size_t)a][(size_t)b] != 2;
                        }
                        if (edge) rim.push_back({ i, j });
                    }
                if (rim.empty()) break;
                const auto [ri, rj] = rim[(size_t)roll(0, (int)rim.size() - 1)];
                shapeAt((float)ri + 0.5f, (float)rj + 0.5f, std::max(5.0f, S * (0.4f + 0.01f * (float)roll(0, 25))));
            }
            break;
        }
        }
        // Mirrored half the time; then only its biggest joined part kept (no stray corner of a shape cut off by the box), moved up to
        // the front row (the road)
        if (roll(0, 1)) {
            for (int i = 0; i < w / 2; ++i) std::swap(f[(size_t)i], f[(size_t)(w - 1 - i)]);
        }
        std::vector<std::vector<int>> part((size_t)w, std::vector<int>((size_t)d, -1));
        int best = -1, bestSize = 0;
        for (int i0 = 0; i0 < w; ++i0)
            for (int j0 = 0; j0 < d; ++j0) {
                if (f[(size_t)i0][(size_t)j0] != 2 || part[(size_t)i0][(size_t)j0] >= 0) continue;
                const int id = i0 * d + j0;
                int size = 0;
                std::vector<std::pair<int, int>> todo{ { i0, j0 } };
                part[(size_t)i0][(size_t)j0] = id;
                while (!todo.empty()) {
                    const auto [i, j] = todo.back();
                    todo.pop_back();
                    ++size;
                    for (const auto& [di, dj] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
                        const int a = i + di, b = j + dj;
                        if (a < 0 || b < 0 || a >= w || b >= d || f[(size_t)a][(size_t)b] != 2 || part[(size_t)a][(size_t)b] >= 0) continue;
                        part[(size_t)a][(size_t)b] = id;
                        todo.push_back({ a, b });
                    }
                }
                if (size > bestSize) {
                    bestSize = size;
                    best = id;
                }
            }
        int top = d;
        for (int i = 0; i < w; ++i)
            for (int j = 0; j < d; ++j) {
                f[(size_t)i][(size_t)j] = part[(size_t)i][(size_t)j] == best && best >= 0 ? 2 : 0;
                if (f[(size_t)i][(size_t)j]) top = std::min(top, j);
            }
        if (top > 0 && top < d) {
            for (int i = 0; i < w; ++i) {
                for (int j = 0; j < d; ++j) f[(size_t)i][(size_t)j] = j + top < d ? f[(size_t)i][(size_t)(j + top)] : 0;
            }
        }
        for (int i = 0; i < w; ++i)
            for (int j = 0; j < d; ++j) f[(size_t)i][(size_t)j] = f[(size_t)i][(size_t)j] == 2 ? 1 : 0;
    } else if (shape >= 55) {
        cut(0, 0, w - 1, d - 1);
        if (shape < 70) {   // a circle, as big as the box's shorter side, at the front middle
            const float r = (float)std::min(w, d) * 0.5f;
            oval((float)w * 0.5f, r, r, r);
        } else if (shape < 85) {
            oval((float)w * 0.5f, (float)d * 0.5f, (float)w * 0.5f, (float)d * 0.5f);
        } else {   // two ovals, one at the front, one off to a side behind it
            const float ri = (float)w * 0.32f, back = (float)roll(0, 1) ? (float)w - ri : ri;
            oval((float)w * 0.5f, (float)d * 0.35f, (float)w * 0.36f, (float)d * 0.35f);
            oval(back, (float)d * 0.62f, ri, (float)d * 0.38f);
        }
        for (int i = 0; i < w; ++i)
            for (int j = 0; j < d; ++j) f[(size_t)i][(size_t)j] = f[(size_t)i][(size_t)j] == 2 ? 1 : 0;
    }
    auto in = [&](int i, int j) { return i >= 0 && j >= 0 && i < w && j < d && f[(size_t)i][(size_t)j]; };
    // Walls: the footprint's tiles beside the outside (corners too); the rest is inside
    std::vector<std::vector<char>> c((size_t)w, std::vector<char>((size_t)d, ' '));   // '#' outer wall, '|' inner wall, 'D', '.'
    for (int i = 0; i < w; ++i) {
        for (int j = 0; j < d; ++j) {
            if (!in(i, j)) continue;
            bool edge = false;
            for (int di = -1; di <= 1; ++di)
                for (int dj = -1; dj <= 1; ++dj) edge = edge || !in(i + di, j + dj);
            c[(size_t)i][(size_t)j] = edge ? '#' : '.';
        }
    }
    std::set<Tile> keep;   // kept clear while it is laid out: inside every door, round the ladders
    // Of those, by what they are kept clear for, so that the things in it are kept off only the storeys that need them clear: inside a
    // door out (the ground floor), beside an inner door (every storey), round ladder A and round ladder B (the storeys each joins)
    std::set<Tile> keepOut, keepIn, keepA, keepB;
    // Inner walls in the bigger ones: a line across, each stretch of it with a door. They go in before the doors out, so that a door
    // out always opens onto floor (a line that met the tile inside a door left it open, and where two lines crossed there, that tile
    // was walled in on three sides: a door out into a closet, shut in altogether upstairs)
    auto innerLine = [&](bool alongJ, int at) {
        const int n = alongJ ? d : w;
        std::vector<int> run;
        auto close = [&]() {
            std::vector<int> ok;
            for (int k : run) {
                const int i = alongJ ? at : k, j = alongJ ? k : at;
                const int ai = alongJ ? i - 1 : i, aj = alongJ ? j : j - 1, bi = alongJ ? i + 1 : i, bj = alongJ ? j : j + 1;
                if (c[(size_t)ai][(size_t)aj] == '.' && c[(size_t)bi][(size_t)bj] == '.' && !keep.count({ ai, aj }) && !keep.count({ bi, bj })) ok.push_back(k);
            }
            if (ok.empty()) {
                run.clear();
                return;
            }
            for (int k : run) c[(size_t)(alongJ ? at : k)][(size_t)(alongJ ? k : at)] = '|';
            const int k = ok[ok.size() / 2], i = alongJ ? at : k, j = alongJ ? k : at;
            c[(size_t)i][(size_t)j] = 'D';
            for (const Tile& t : { Tile{ alongJ ? i - 1 : i, alongJ ? j : j - 1 }, Tile{ alongJ ? i + 1 : i, alongJ ? j : j + 1 } }) {
                keep.insert(t);
                keepIn.insert(t);
            }
            run.clear();
        };
        for (int k = 0; k < n; ++k) {
            const int i = alongJ ? at : k, j = alongJ ? k : at;
            if (c[(size_t)i][(size_t)j] == '.' && !keep.count({ i, j })) run.push_back(k);
            else close();
        }
        close();
    };
    // (none in a Great Hall: it is one room, its roof held up by pillars)
    if (kind != HALL) {
        if (w >= 9) innerLine(true, w / 3);
        if (w >= 15) innerLine(true, w * 2 / 3);
        if (d >= 9) innerLine(false, d / 2);
        if (d >= 16) innerLine(false, d * 4 / 5);
    }
    // Doors out ('E'): the front one, the wall tile nearest the front middle with the outside before it and the inside behind,
    // then 1 to 3 more round the walls, more on the bigger ones
    auto outward = [&](int i, int j, int& oi, int& oj) {
        static const int N[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
        for (const auto& n : N) {
            if (!in(i + n[0], j + n[1]) && i - n[0] >= 0 && i - n[0] < w && j - n[1] >= 0 && j - n[1] < d && c[(size_t)(i - n[0])][(size_t)(j - n[1])] == '.') {
                oi = i - n[0];
                oj = j - n[1];
                return n[1] == -1 ? 2 : 1;   // 2: it faces the front
            }
        }
        return 0;
    };
    const int doorI = w / 2;
    std::vector<std::array<int, 4>> outerDoors;   // door i, j and the tile inside it
    {
        int best = INT32_MAX, bi = -1, bj = -1, ii = 0, ij = 0;
        for (int i = 0; i < w; ++i) {
            for (int j = 0; j < d; ++j) {
                int oi = 0, oj = 0;
                if (c[(size_t)i][(size_t)j] != '#' || outward(i, j, oi, oj) != 2) continue;
                const int score = std::abs(i - doorI) * 4 + j;
                if (score < best) best = score, bi = i, bj = j, ii = oi, ij = oj;
            }
        }
        if (bi >= 0) {
            c[(size_t)bi][(size_t)bj] = 'E';
            keep.insert({ ii, ij });
            keepOut.insert({ ii, ij });
            outerDoors.push_back({ bi, bj, ii, ij });
        }
        std::vector<std::array<int, 4>> sides;
        for (int i = 0; i < w; ++i) {
            for (int j = 0; j < d; ++j) {
                int oi = 0, oj = 0;
                if (c[(size_t)i][(size_t)j] == '#' && outward(i, j, oi, oj) && !keep.count({ oi, oj })) sides.push_back({ i, j, oi, oj });
            }
        }
        for (size_t k = sides.size(); k > 1; --k) std::swap(sides[k - 1], sides[rng() % k]);
        int more = 1 + (w * d) / 120;
        for (const auto& s : sides) {
            if (more <= 0) break;
            bool near = false;   // not right beside another door
            for (int di = -2; di <= 2; ++di)
                for (int dj = -2; dj <= 2; ++dj) {
                    const int ni = s[0] + di, nj = s[1] + dj;
                    near = near || (ni >= 0 && nj >= 0 && ni < w && nj < d && c[(size_t)ni][(size_t)nj] == 'E');
                }
            if (near) continue;
            c[(size_t)s[0]][(size_t)s[1]] = 'E';
            keep.insert({ s[2], s[3] });
            keepOut.insert({ s[2], s[3] });
            outerDoors.push_back(s);
            --more;
        }
    }
    // Storeys, and ladders up through them: ladder A from the ground floor up, ladder B beside it from the floor A comes up onto to the
    // next, and so on by turns, so that no ladder stands in the opening another comes up through (two storeys need only A). Against a
    // wall (not a door, so it is a wall on every storey), with a tile of open floor in front where the climb starts and ends, toward
    // the back first; failing that, in open floor with room all round
    int storeys = genes.storeys;
    if (storeys <= 0) {
        const int s = roll(0, 99);
        storeys = s < 35 ? 1 : s < 75 ? 2 : 3;
    }
    Tile la{ -1, -1 }, lb{ -1, -1 };
    if (storeys > 1) {
        const bool pair = storeys > 2;
        auto plain = [&](int i, int j) { return i >= 0 && j >= 0 && i < w && j < d && c[(size_t)i][(size_t)j] == '.' && !keep.count({ i, j }); };
        auto solid = [&](int i, int j) {
            return i >= 0 && j >= 0 && i < w && j < d && (c[(size_t)i][(size_t)j] == '#' || c[(size_t)i][(size_t)j] == '|');
        };
        static const int FRONT[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
        for (int j = d - 2; j >= 1 && la.first < 0; --j) {
            for (int i = 1; i + 1 < w && la.first < 0; ++i) {
                for (const auto& n : FRONT) {
                    const int fi = n[0], fj = n[1], ai = fj != 0 ? 1 : 0, aj = fi != 0 ? 1 : 0;   // the way it faces, and along the wall
                    if (!plain(i, j) || !plain(i + fi, j + fj) || !solid(i - fi, j - fj)) continue;
                    if (pair && (!plain(i + ai, j + aj) || !plain(i + ai + fi, j + aj + fj) || !solid(i + ai - fi, j + aj - fj))) continue;
                    la = { i, j };
                    lb = pair ? Tile{ i + ai, j + aj } : la;
                    keepA = { la, { i + fi, j + fj } };
                    if (pair) keepB = { lb, { i + ai + fi, j + aj + fj } };
                    break;
                }
            }
        }
        for (int j = d - 3; j >= 2 && la.first < 0; --j) {
            for (int i = 2; i + (pair ? 1 : 0) < w - 2 && la.first < 0; ++i) {
                auto round = [&](const Tile& t) {
                    return std::set<Tile>{ t, { t.first + 1, t.second }, { t.first - 1, t.second }, { t.first, t.second + 1 }, { t.first, t.second - 1 } };
                };
                const std::set<Tile> a = round({ i, j }), b = pair ? round({ i + 1, j }) : std::set<Tile>{};
                bool ok = true;
                for (const std::set<Tile>* ts : { &a, &b })
                    for (const Tile& t : *ts) ok = ok && plain(t.first, t.second);
                if (!ok) continue;
                la = { i, j };
                lb = pair ? Tile{ i + 1, j } : la;
                keepA = a;
                keepB = b;
            }
        }
        if (la.first < 0) storeys = 1;
        keep.insert(keepA.begin(), keepA.end());
        keep.insert(keepB.begin(), keepB.end());
    }
    out.storeys = storeys;
    // Whether a tile is kept clear of things on storey s: beside an inner door; inside a door out on the ground floor; round a ladder on
    // the storey it stands on and the one it comes up onto
    auto ladderAt = [&](int level, bool a) { return level >= 0 && level + 1 < storeys && (level % 2 == 0) == a; };
    auto clearOn = [&](int s, const Tile& t) {
        if (keepIn.count(t) || (s == 0 && keepOut.count(t))) return true;
        if (keepA.count(t) && (ladderAt(s, true) || ladderAt(s - 1, true))) return true;
        return keepB.count(t) && (ladderAt(s, false) || ladderAt(s - 1, false));
    };
    // The opening a ladder comes up through onto storey s (none on the ground floor)
    auto holeOn = [&](int s) { return s >= 1 ? ((s - 1) % 2 == 0 ? la : lb) : Tile{ -1, -1 }; };
    // Pillars, storey by storey: lone wall tiles in open floor that hold up the floor over them
    std::vector<std::set<Tile>> pillars((size_t)storeys);
    auto pillarAt = [&](int s, int i, int j) { return pillars[(size_t)s].count({ i, j }) > 0; };
    // The walls and doors stand on every storey: the outer ones (a door out on the ground floor is a wall over it) and the inner ones
    auto wallOn = [&](int s, int i, int j) {
        if (i < 0 || j < 0 || i >= w || j >= d) return false;
        const char ch = c[(size_t)i][(size_t)j];
        return ch == '#' || ch == '|' || (s >= 1 && ch == 'E') || pillarAt(s, i, j);
    };
    auto doorOn = [&](int s, int i, int j) {
        if (i < 0 || j < 0 || i >= w || j >= d) return false;
        const char ch = c[(size_t)i][(size_t)j];
        return ch == 'D' || (s == 0 && ch == 'E');
    };
    // Every floor held up: a tile of it within FLOOR_SPAN of a wall or door under it stands, the rest would fall in (collapseCheck).
    // While tiles are out of reach, the pillar that reaches the most of them goes up under them, on a tile of plain floor with plain
    // floor all round it, so that it never narrows a way through
    for (int lv = 0; lv < storeys; ++lv) {   // the floor laid over storey lv; over the top one, the roof
        const Tile hole = lv + 1 < storeys ? holeOn(lv + 1) : Tile{ -1, -1 };
        auto onFloor = [&](int i, int j) { return in(i, j) && !(i == hole.first && j == hole.second); };
        for (int round = 0; round < 64; ++round) {
            std::vector<std::vector<int>> far((size_t)w, std::vector<int>((size_t)d, -1));
            std::vector<Tile> reach;
            for (int i = 0; i < w; ++i) {
                for (int j = 0; j < d; ++j) {
                    if (!onFloor(i, j) || !(wallOn(lv, i, j) || doorOn(lv, i, j))) continue;
                    far[(size_t)i][(size_t)j] = 0;
                    reach.push_back({ i, j });
                }
            }
            for (size_t k = 0; k < reach.size(); ++k) {
                const auto [i, j] = reach[k];
                if (far[(size_t)i][(size_t)j] >= FLOOR_SPAN) continue;
                for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } }) {
                    if (!onFloor(n.first, n.second) || far[(size_t)n.first][(size_t)n.second] >= 0) continue;
                    far[(size_t)n.first][(size_t)n.second] = far[(size_t)i][(size_t)j] + 1;
                    reach.push_back(n);
                }
            }
            std::vector<Tile> unheld;
            for (int i = 0; i < w; ++i) {
                for (int j = 0; j < d; ++j) {
                    if (onFloor(i, j) && far[(size_t)i][(size_t)j] < 0) unheld.push_back({ i, j });
                }
            }
            if (unheld.empty()) break;
            Tile best{ -1, -1 };
            int bestCount = 0;
            for (int i = 1; i + 1 < w; ++i) {
                for (int j = 1; j + 1 < d; ++j) {
                    bool open = true;
                    for (int di = -1; di <= 1 && open; ++di) {
                        for (int dj = -1; dj <= 1 && open; ++dj) {
                            open = c[(size_t)(i + di)][(size_t)(j + dj)] == '.' && !keep.count({ i + di, j + dj }) && !pillarAt(lv, i + di, j + dj);
                        }
                    }
                    if (!open) continue;
                    int count = 0;
                    for (const Tile& u : unheld) count += std::abs(u.first - i) + std::abs(u.second - j) <= FLOOR_SPAN ? 1 : 0;
                    if (count > bestCount) bestCount = count, best = { i, j };
                }
            }
            if (bestCount == 0) {
                out.unheld += (int)unheld.size();
                break;
            }
            pillars[(size_t)lv].insert(best);
            ++out.pillars;
        }
    }
    for (int i = 0; i < w; ++i) {
        for (int j = 0; j < d; ++j) {
            if (c[(size_t)i][(size_t)j] == ' ') continue;
            const Tile t = map(i, j);
            put(PropKind::Foundation, t.first, t.second);
            for (int s = 0; s < storeys; ++s) {
                const Tile hole = holeOn(s);
                if (s >= 1 && !(i == hole.first && j == hole.second)) put(PropKind::UpperFloor, t.first, t.second, s - 1);   // the floor it stands on
                if (wallOn(s, i, j)) put(PropKind::WoodWall, t.first, t.second, s);
                if (doorOn(s, i, j)) {
                    put(PropKind::WoodDoor, t.first, t.second, s);
                    ++out.doors;
                }
            }
            put(PropKind::UpperFloor, t.first, t.second, storeys - 1);   // the roof: a floor over the top storey, whole
        }
    }
    for (int level = 0; level + 1 < storeys; ++level) {
        const Tile& at = level % 2 == 0 ? la : lb;
        const Tile t = map(at.first, at.second);
        put(PropKind::Ladder, t.first, t.second, level);
    }
    // The rooms of each storey, the biggest first: its floor (not walls, doors, pillars or the opening a ladder comes up through) as the
    // walls split it. A room's ring is its tiles beside a wall or door, its middle the rest; tiles kept clear (inside a door, round a
    // ladder) are in neither. roomAt gives each floor tile its room.
    struct RoomTiles {
        std::vector<Tile> tiles, ring, middle;
        float ci = 0.0f, cj = 0.0f;   // its middle
    };
    std::vector<std::vector<RoomTiles>> roomsBy((size_t)storeys);
    std::vector<std::vector<std::vector<int>>> roomAt((size_t)storeys, std::vector<std::vector<int>>((size_t)w, std::vector<int>((size_t)d, -1)));
    for (int s = 0; s < storeys; ++s) {
        const Tile hole = holeOn(s);
        auto floorTile = [&](int i, int j) {
            return i >= 0 && j >= 0 && i < w && j < d && c[(size_t)i][(size_t)j] == '.' && !pillarAt(s, i, j) && !(i == hole.first && j == hole.second);
        };
        std::vector<std::vector<char>> seen((size_t)w, std::vector<char>((size_t)d, 0));
        for (int i0 = 0; i0 < w; ++i0) {
            for (int j0 = 0; j0 < d; ++j0) {
                if (!floorTile(i0, j0) || seen[(size_t)i0][(size_t)j0]) continue;
                RoomTiles r;
                r.tiles.push_back({ i0, j0 });
                seen[(size_t)i0][(size_t)j0] = 1;
                for (size_t k = 0; k < r.tiles.size(); ++k) {
                    const auto [i, j] = r.tiles[k];
                    for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } }) {
                        if (!floorTile(n.first, n.second) || seen[(size_t)n.first][(size_t)n.second]) continue;
                        seen[(size_t)n.first][(size_t)n.second] = 1;
                        r.tiles.push_back(n);
                    }
                }
                for (const auto& [i, j] : r.tiles) {
                    r.ci += ((float)i + 0.5f) / (float)r.tiles.size();
                    r.cj += ((float)j + 0.5f) / (float)r.tiles.size();
                    if (clearOn(s, { i, j })) continue;
                    bool byWall = false;
                    for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } }) {
                        const char nc = c[(size_t)n.first][(size_t)n.second];
                        byWall = byWall || nc == '#' || nc == '|' || nc == 'E' || nc == 'D';
                    }
                    (byWall ? r.ring : r.middle).push_back({ i, j });
                }
                for (size_t k = r.ring.size(); k > 1; --k) std::swap(r.ring[k - 1], r.ring[rng() % k]);
                roomsBy[(size_t)s].push_back(std::move(r));
            }
        }
        std::stable_sort(roomsBy[(size_t)s].begin(), roomsBy[(size_t)s].end(),
                         [](const RoomTiles& a, const RoomTiles& b) { return a.tiles.size() > b.tiles.size(); });
        for (size_t k = 0; k < roomsBy[(size_t)s].size(); ++k) {
            for (const auto& [i, j] : roomsBy[(size_t)s][k].tiles) roomAt[(size_t)s][(size_t)i][(size_t)j] = (int)k;
        }
    }
    // Light: a Wall Torch in every room (one more for each 40 tiles of it), hung on a wall of it (not a pillar), facing into it
    if (torch != PropKind::Barrel) {
        for (int s = 0; s < storeys; ++s) {
            for (const RoomTiles& r : roomsBy[(size_t)s]) {
                std::vector<std::pair<Tile, Tile>> hangs;   // wall tile, the room tile it lights
                for (const auto& [i, j] : r.tiles) {
                    for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } })
                        if (wallOn(s, n.first, n.second) && !pillarAt(s, n.first, n.second)) hangs.push_back({ n, { i, j } });
                }
                for (size_t k = hangs.size(); k > 1; --k) std::swap(hangs[k - 1], hangs[rng() % k]);
                const int want = 1 + (int)r.tiles.size() / 40;
                std::vector<Tile> used;
                for (const auto& [wallT, inT] : hangs) {
                    if ((int)used.size() >= want) break;
                    bool close = false;
                    for (const Tile& u : used) close = close || std::abs(u.first - wallT.first) + std::abs(u.second - wallT.second) < 5;
                    if (close) continue;
                    const Tile a = map(wallT.first, wallT.second), b = map(inT.first, inT.second);
                    int side = 0;
                    for (int k = 0; k < 4; ++k)
                        if (a.first + SIDE_DX[k] == b.first && a.second + SIDE_DZ[k] == b.second) side = k;
                    PlanPiece p = piece(torch, a.first, a.second, s);
                    p.yaw = (float)side * 1.5707963f;
                    out.turned.push_back(p);
                    used.push_back(wallT);
                }
            }
        }
    }
    // A Wall Torch outside each door out, on the wall beside it
    if (torch != PropKind::Barrel) {
        for (const auto& dr : outerDoors) {
            const int oi = dr[0] - (dr[2] - dr[0]), oj = dr[1] - (dr[3] - dr[1]);   // the tile outside it
            const int pi = dr[3] - dr[1], pj = -(dr[2] - dr[0]);                     // along the wall
            for (int s = -1; s <= 1; s += 2) {
                const int wi = dr[0] + pi * s, wj = dr[1] + pj * s;
                if (wi < 0 || wj < 0 || wi >= w || wj >= d || c[(size_t)wi][(size_t)wj] != '#' || in(wi + (oi - dr[0]), wj + (oj - dr[1]))) continue;
                const Tile a = map(wi, wj), b = map(wi + (oi - dr[0]), wj + (oj - dr[1]));
                int side = 0;
                for (int k = 0; k < 4; ++k)
                    if (a.first + SIDE_DX[k] == b.first && a.second + SIDE_DZ[k] == b.second) side = k;
                PlanPiece p = piece(torch, a.first, a.second, 0);
                p.yaw = (float)side * 1.5707963f;
                out.turned.push_back(p);
                break;
            }
        }
    }
    // What is in it, room by room, so that each room is what the purpose needs (rooms.h names a room by what stands in it): things
    // along the walls, facing into the room; the middle kept clear to walk, but for tables and the seats round them, facing them;
    // nothing on a tile kept clear (inside a door, round a ladder)
    PropKind weaponBench = PropKind::Barrel, armorBench = PropKind::Barrel, ammoBench = PropKind::Barrel;
    propKindNamed("WeaponBench", weaponBench);
    propKindNamed("ArmorBench", armorBench);
    propKindNamed("AmmoBench", ammoBench);
    std::vector<std::set<Tile>> taken((size_t)storeys);
    auto rooms = [&](int s) { return s < storeys ? (int)roomsBy[(size_t)s].size() : 0; };
    auto room = [&](int s, int k) -> RoomTiles& { return roomsBy[(size_t)s][(size_t)k]; };
    auto inRoom = [&](int s, int k, const Tile& t) {
        return t.first >= 0 && t.second >= 0 && t.first < w && t.second < d && roomAt[(size_t)s][(size_t)t.first][(size_t)t.second] == k;
    };
    auto freeIn = [&](int s, int k, const Tile& t) { return inRoom(s, k, t) && !clearOn(s, t) && !taken[(size_t)s].count(t); };
    // The turn that points from a to b (a prop faces +z at yaw 0, turned toward (sin yaw, cos yaw)), in the tiles map gives
    auto toward = [&](const Tile& a, const Tile& b) {
        const Tile ma = map(a.first, a.second), mb = map(b.first, b.second);
        return std::atan2((float)(mb.first - ma.first), (float)(mb.second - ma.second));
    };
    // Away from the wall beside a tile, into its room (a wall before a door)
    auto faceIn = [&](int s, const Tile& t) {
        static const int N[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
        for (int pass = 0; pass < 2; ++pass) {
            for (const auto& n : N) {
                const int ni = t.first + n[0], nj = t.second + n[1];
                if (pass == 0 ? (wallOn(s, ni, nj) && !pillarAt(s, ni, nj)) : doorOn(s, ni, nj)) return toward({ ni, nj }, t);
            }
        }
        return 0.0f;
    };
    auto place = [&](PropKind k, int s, const Tile& t, float yaw) {
        const Tile at = map(t.first, t.second);
        PlanPiece p = piece(k, at.first, at.second, s);
        p.yaw = yaw;
        out.turned.push_back(p);
        taken[(size_t)s].insert(t);
        if (k == PropKind::Barrel) ++out.storeSpots;
    };
    auto freeRing = [&](int s, int k) {
        int n = 0;
        for (const Tile& t : room(s, k).ring) n += taken[(size_t)s].count(t) ? 0 : 1;
        return n;
    };
    // Up to n of a kind along the room's walls, facing in: how many went
    auto alongWalls = [&](int s, int k, PropKind kindOf, int n) {
        int went = 0;
        for (const Tile& t : room(s, k).ring) {
            if (went >= n) break;
            if (taken[(size_t)s].count(t)) continue;
            place(kindOf, s, t, faceIn(s, t));
            ++went;
        }
        return went;
    };
    // Room k of storey s first, then the other rooms of that storey (biggest first), then the other storeys' (the ground floor's first)
    auto roomsFrom = [&](int s0, int k0) {
        std::vector<std::pair<int, int>> order;
        if (k0 < rooms(s0)) order.push_back({ s0, k0 });
        for (int k = 0; k < rooms(s0); ++k)
            if (k != k0) order.push_back({ s0, k });
        for (int s = 0; s < storeys; ++s)
            for (int k = 0; k < rooms(s); ++k)
                if (s != s0) order.push_back({ s, k });
        return order;
    };
    // One of a kind the purpose can't do without, along the walls of room k of storey s, or of the next room with space: whether it went
    auto oneOf = [&](int s, int k, PropKind kindOf) {
        for (const auto& [rs, rk] : roomsFrom(s, k))
            if (alongWalls(rs, rk, kindOf, 1) > 0) return true;
        return false;
    };
    // A table with up to n seats round it, each facing it: on the free tile nearest a room's middle that has room for the seats beside
    // it (in the middle first), in room k of storey s or the next room with space; failing that, with fewer seats
    auto tableWithSeats = [&](int s0, int k0, PropKind seat, int n) {
        const std::vector<std::pair<int, int>> order = roomsFrom(s0, k0);
        for (int need = std::min(n, 2); need >= 1; --need) {
            for (const auto& [s, k] : order) {
                Tile best{ -1, -1 };
                float bestAway = 1e9f;
                for (const std::vector<Tile>* list : { &room(s, k).middle, &room(s, k).ring }) {
                    for (const Tile& t : *list) {
                        if (taken[(size_t)s].count(t)) continue;
                        int sides = 0;
                        for (const Tile& nb : { Tile{ t.first + 1, t.second }, Tile{ t.first - 1, t.second }, Tile{ t.first, t.second + 1 }, Tile{ t.first, t.second - 1 } })
                            sides += freeIn(s, k, nb) ? 1 : 0;
                        if (sides < need) continue;
                        const float away = std::hypot((float)t.first + 0.5f - room(s, k).ci, (float)t.second + 0.5f - room(s, k).cj);
                        if (away < bestAway) bestAway = away, best = t;
                    }
                    if (best.first >= 0) break;
                }
                if (best.first < 0) continue;
                place(PropKind::Table, s, best, 0.0f);
                int sat = 0;
                for (const Tile& nb : { Tile{ best.first, best.second + 1 }, Tile{ best.first, best.second - 1 }, Tile{ best.first + 1, best.second }, Tile{ best.first - 1, best.second } }) {
                    if (sat >= n) break;
                    if (!freeIn(s, k, nb)) continue;
                    place(seat, s, nb, toward(nb, best));
                    ++sat;
                }
                return;
            }
        }
    };
    // Long tables down the room's long way, a bench each side of each table facing it: up to two rows, an aisle between. A Table and
    // a Bench are 1.5 long (along their x), so they go every other tile, end to end without overlapping: at most 6 to a row, in the
    // middle of it, 2 tiles clear at each end
    auto longTables = [&](int s, int k) {
        int i0 = w, i1 = -1, j0 = d, j1 = -1;
        for (const auto& [i, j] : room(s, k).tiles) i0 = std::min(i0, i), i1 = std::max(i1, i), j0 = std::min(j0, j), j1 = std::max(j1, j);
        const bool alongI = i1 - i0 >= j1 - j0;
        const int a0 = alongI ? i0 : j0, a1 = alongI ? i1 : j1, b0 = alongI ? j0 : i0, b1 = alongI ? j1 : i1;
        const int across = b1 - b0 + 1, rows = std::clamp((across - 1) / 4, 1, 2);
        const int first = b0 + std::max(0, (across - (rows * 4 - 1)) / 2);
        const int fit = std::min(6, std::max(0, (a1 - a0 + 1 - 3) / 2));
        const int start = a0 + (a1 - a0 + 1 - (fit * 2 - 1)) / 2;
        for (int row = 0; row < rows; ++row) {
            const int bench0 = first + row * 4, mid = bench0 + 1, bench1 = bench0 + 2;
            for (int n = 0; n < fit; ++n) {
                const int a = start + n * 2;
                auto at = [&](int b) { return alongI ? Tile{ a, b } : Tile{ b, a }; };
                const Tile t = at(mid);
                if (!freeIn(s, k, t)) continue;
                // Its long side down the row, as the row runs once map has turned it
                const Tile m0 = map(t.first, t.second), m1 = alongI ? map(t.first + 1, t.second) : map(t.first, t.second + 1);
                place(PropKind::Table, s, t, m1.first != m0.first ? 0.0f : 1.5707963f);
                for (const int b : { bench0, bench1 }) {
                    if (freeIn(s, k, at(b))) place(PropKind::Bench, s, at(b), toward(at(b), t));
                }
            }
        }
    };
    // Up to n beds along the room's walls, an End Table for each three: how many beds went
    auto beds = [&](int s, int k, int n) {
        const int here = alongWalls(s, k, PropKind::Bed, n);
        if (here > 0) alongWalls(s, k, PropKind::EndTable, (here + 2) / 3);
        return here;
    };
    // The rooms in the order beds go to them: upstairs first, then the ground floor's smaller rooms, then its biggest
    std::vector<std::pair<int, int>> bedOrder;
    for (int s = storeys - 1; s >= 1; --s)
        for (int k = 0; k < rooms(s); ++k) bedOrder.push_back({ s, k });
    for (int k = rooms(0) - 1; k >= 0; --k) bedOrder.push_back({ 0, k });
    int floorTiles = 0;
    for (int s = 0; s < storeys; ++s)
        for (const RoomTiles& r : roomsBy[(size_t)s]) floorTiles += (int)r.tiles.size();
    auto eachRoom = [&](auto&& f) {
        for (int s = 0; s < storeys; ++s)
            for (int k = 0; k < rooms(s); ++k) f(s, k);
    };
    switch (kind) {
    case STORE:   // a Storehouse: barrels in every room, a Wood and a Stone Stockpile in the biggest
        if (rooms(0) > 0) {
            oneOf(0, 0, PropKind::WoodStockpile);
            oneOf(0, 0, PropKind::StoneStockpile);
        }
        eachRoom([&](int s, int k) { alongWalls(s, k, PropKind::Barrel, (int)room(s, k).ring.size() * 6 / 10); });
        break;
    case VAULT:   // loot behind a door in every room, upstairs too: a Locked Chest downstairs, barrels all round; Traps in the middle downstairs
        eachRoom([&](int s, int k) {
            if (s == 0) alongWalls(s, k, PropKind::LockedChest, 1);
            alongWalls(s, k, PropKind::Barrel, (int)room(s, k).ring.size());
            if (s == 0 && trap != PropKind::Barrel) {
                const std::vector<Tile>& mid = room(s, k).middle;
                for (size_t m = 0; m < mid.size(); m += 7)
                    if (!taken[0].count(mid[m])) place(trap, 0, mid[m], 0.0f);
            }
        });
        break;
    case ARMORY:   // Weapon Racks and Armor Stands downstairs, barrels
        eachRoom([&](int s, int k) {
            const int n = (int)room(s, k).ring.size();
            if (s == 0) {
                alongWalls(s, k, PropKind::WeaponRack, 1 + n / 8);
                alongWalls(s, k, PropKind::ArmorStand, 1 + n / 12);
                alongWalls(s, k, PropKind::Barrel, n / 5);
            } else {
                alongWalls(s, k, PropKind::Barrel, n / 3);
            }
        });
        break;
    case BARRACKS: {   // 8 to 16 beds, three or more to a room, an End Table for each three; a Weapon Rack in the biggest room downstairs
        int left = std::clamp(floorTiles / 10, 8, 16);
        for (const auto& [s, k] : bedOrder) {
            const int room3 = freeRing(s, k) * 3 / 4;
            if (left <= 0 || room3 < 3) continue;
            left -= beds(s, k, std::min(left, room3));
        }
        if (rooms(0) > 0) oneOf(0, 0, PropKind::WeaponRack);
        break;
    }
    case WORKSHOP: {   // a Forge in the biggest room, the benches in the next (or the same), a Research Table in a third (or upstairs); barrels
        const int R = rooms(0);
        if (R > 0) {
            oneOf(0, 0, PropKind::Forge);
            const int benches = R > 1 ? 1 : 0;
            for (const PropKind b : { weaponBench, armorBench, ammoBench, bombMachine })
                if (b != PropKind::Barrel) oneOf(0, benches, b);
            if (R > 2) oneOf(0, 2, PropKind::ResearchTable);
            else if (rooms(1) > 0) oneOf(1, 0, PropKind::ResearchTable);
            else oneOf(0, benches, PropKind::ResearchTable);
        }
        eachRoom([&](int s, int k) { alongWalls(s, k, PropKind::Barrel, (int)room(s, k).ring.size() / 4); });
        break;
    }
    case HALL:   // a Great Hall: long tables and benches, Standing Torches round the walls at least 5 tiles apart, a barrel; barrels upstairs
        eachRoom([&](int s, int k) {
            if (s > 0 || k > 0) {
                alongWalls(s, k, PropKind::Barrel, (int)room(s, k).ring.size() / 3);
                return;
            }
            longTables(0, 0);
            std::vector<Tile> lit;
            const int want = 2 + (int)room(0, 0).ring.size() / 10;
            for (const Tile& t : room(0, 0).ring) {
                if ((int)lit.size() >= want) break;
                if (taken[0].count(t)) continue;
                bool close = false;   // apart from each other, and with nothing beside it (not between two tables)
                for (const Tile& l : lit) close = close || std::abs(l.first - t.first) + std::abs(l.second - t.second) < 5;
                for (const Tile& nb : { Tile{ t.first + 1, t.second }, Tile{ t.first - 1, t.second }, Tile{ t.first, t.second + 1 }, Tile{ t.first, t.second - 1 } })
                    close = close || taken[0].count(nb) > 0;
                if (close) continue;
                place(PropKind::StandingTorch, 0, t, 0.0f);
                lit.push_back(t);
            }
            alongWalls(0, 0, PropKind::Barrel, 1);
        });
        break;
    case PANTRY:   // Wood and Stone Stockpiles and barrels downstairs, barrels upstairs
        eachRoom([&](int s, int k) {
            const int n = (int)room(s, k).ring.size();
            if (s == 0) {
                alongWalls(s, k, PropKind::WoodStockpile, 1 + n / 16);
                alongWalls(s, k, PropKind::StoneStockpile, 1 + n / 16);
                alongWalls(s, k, PropKind::Barrel, n / 4);
            } else {
                alongWalls(s, k, PropKind::Barrel, n / 3);
            }
        });
        break;
    case DECOY:   // nothing downstairs, barrels all round upstairs
        eachRoom([&](int s, int k) {
            if (s > 0) alongWalls(s, k, PropKind::Barrel, (int)room(s, k).ring.size());
        });
        break;
    case COTTAGE: {   // a table with two chairs and a chest in the biggest room downstairs; 2 to 4 beds, two to a room at most
        if (rooms(0) > 0) {
            tableWithSeats(0, 0, PropKind::Chair, 2);
            oneOf(0, 0, PropKind::LockedChest);
        }
        int left = std::clamp(floorTiles / 24, 2, 4);
        for (const auto& [s, k] : bedOrder) {
            if (left <= 0) break;
            left -= beds(s, k, std::min(2, left));
        }
        break;
    }
    case KITCHEN:   // a Stove and the food stores in the biggest room, a table and seats in the next (or in the kitchen); barrels elsewhere
        if (rooms(0) > 0) {
            for (const PropKind k : { PropKind::Stove, PropKind::FoodStorage, PropKind::RawFoodStorage, PropKind::WaterTank }) oneOf(0, 0, k);
            tableWithSeats(0, rooms(0) > 1 ? 1 : 0, PropKind::Chair, rooms(0) > 1 ? 4 : 2);
        }
        eachRoom([&](int s, int k) {
            if (s > 0 || k > 1) alongWalls(s, k, PropKind::Barrel, (int)room(s, k).ring.size() / 4);
        });
        break;
    case GUARDHOUSE: {   // Weapon Racks, Armor Stands and a table downstairs; 3 to 6 beds, upstairs first
        if (rooms(0) > 0) {
            for (const PropKind k : { PropKind::WeaponRack, PropKind::WeaponRack, PropKind::ArmorStand, PropKind::ArmorStand }) oneOf(0, 0, k);
            tableWithSeats(0, 0, PropKind::Chair, 2);
        }
        int left = std::clamp(floorTiles / 12, 3, 6);
        for (const auto& [s, k] : bedOrder) {
            if (left <= 0) break;
            left -= beds(s, k, std::min(left, freeRing(s, k) * 3 / 4));
        }
        break;
    }
    default: break;
    }
}

// ---- The catalog ---------------------------------------------------------------------------------------------------------------
namespace {
// Each purpose's sizes (tiles each way) and storeys, from docs/npc-bases-raid-mode-plan.md
struct PurposeSpec {
    BuildingPurpose purpose;
    const char* name;
    int lo, hi, storeysLo, storeysHi;
};
const PurposeSpec CATALOG_PURPOSES[] = {
    { BuildingPurpose::Cottage, "Cottage", 5, 11, 1, 2 },   { BuildingPurpose::Barracks, "Barracks", 9, 16, 1, 2 },
    { BuildingPurpose::Kitchen, "Kitchen", 7, 13, 1, 1 },   { BuildingPurpose::Hall, "Great Hall", 12, 20, 1, 1 },
    { BuildingPurpose::Store, "Storehouse", 7, 16, 1, 3 },  { BuildingPurpose::Vault, "Vault", 9, 16, 2, 3 },
    { BuildingPurpose::Workshop, "Workshop", 8, 14, 1, 2 }, { BuildingPurpose::Guardhouse, "Guardhouse", 6, 12, 2, 2 },
};
// Each shape: where in its purpose's sizes it falls (0 the smallest, 1 the biggest), how deep it is for its width, and the least box it
// takes (designBuilding's own limits: a smaller one would make a simpler shape)
struct ShapeSpec {
    const char* name;
    float at, deep;
    int leastW, leastD;
};
const ShapeSpec CATALOG_SHAPES[(int)BuildingShape::Count] = {
    { "Box", 0.15f, 1.0f, 5, 5 },     { "L", 0.45f, 1.0f, 8, 8 },     { "T", 0.6f, 0.75f, 11, 8 },    { "U", 0.7f, 0.7f, 13, 8 },
    { "Cross", 0.85f, 1.0f, 11, 11 }, { "Round", 0.3f, 1.0f, 7, 7 }, { "Oval", 0.55f, 0.65f, 7, 7 }, { "Twin", 1.0f, 0.7f, 12, 8 },
    { "Compound", 0.95f, 0.8f, 12, 10 },
};
constexpr int CATALOG_GAP = 4;   // tiles between buildings set out in rows
}

const std::vector<CatalogBuilding>& buildingCatalog() {
    static const std::vector<CatalogBuilding> all = [] {
        std::vector<CatalogBuilding> out;
        for (const PurposeSpec& p : CATALOG_PURPOSES) {
            for (int s = 0; s < (int)BuildingShape::Count; ++s) {
                const ShapeSpec& sh = CATALOG_SHAPES[s];
                CatalogBuilding b;
                b.shape = (BuildingShape)s;
                b.purpose = p.purpose;
                const int w = (int)std::lround((float)p.lo + (float)(p.hi - p.lo) * sh.at);
                b.w = std::max(w, sh.leastW);
                b.d = std::max((int)std::lround((float)w * sh.deep), sh.leastD);
                b.storeys = p.storeysLo + s % (p.storeysHi - p.storeysLo + 1);
                b.shapeName = sh.name;
                b.purposeName = p.name;
                b.name = "Catalog " + b.shapeName + " " + b.purposeName;
                out.push_back(b);
            }
        }
        return out;
    }();
    return all;
}

BuildPlan designPlan(BuildingPurpose purpose, BuildingShape shape, int w, int d, int storeys, unsigned seed, const std::string& name,
                     int* doorsAdded, BuildingOut* made) {
    std::mt19937 rng(seed);
    BuildPlan plan;
    plan.name = name;
    plan.w = w;
    plan.d = d;
    BuildingOut out;
    out.put = [&](PropKind k, int x, int z, int level) { plan.pieces.push_back(piece(k, x, z, level)); };
    BuildingGenes genes;
    genes.shape = (int)shape;
    genes.purpose = (int)purpose;
    genes.storeys = storeys;
    designBuilding(rng, w, d, [](int i, int j) { return std::pair<int, int>{ i, j }; }, genes, out);
    plan.pieces.insert(plan.pieces.end(), out.turned.begin(), out.turned.end());
    plan.floors = out.storeys;
    int shutIn = 0;
    const int added = connectPlanRooms(plan, shutIn);
    if (doorsAdded) *doorsAdded = added;
    if (made) {
        out.put = nullptr;   // it wrote into this plan
        *made = out;
    }
    return plan;
}

BuildPlan catalogPlan(const CatalogBuilding& b, int* doorsAdded, BuildingOut* made) {
    const unsigned seed = 0x9E3779B9u ^ (unsigned)(((int)b.purpose + 1) * 7919 + ((int)b.shape + 1) * 104729);   // its own seed
    // NPC factions take it by what they need (npc_builders.h), never by chance
    return designPlan(b.purpose, b.shape, b.w, b.d, b.storeys, seed, b.name, doorsAdded, made);
}

bool catalogPlanNamed(const std::string& name, BuildPlan& out) {
    for (const CatalogBuilding& b : buildingCatalog()) {
        if (b.name != name) continue;
        out = catalogPlan(b);
        return true;
    }
    return false;
}

namespace {
const char* const PURPOSE_NAMES[(int)BuildingPurpose::Count] = { "Storehouse", "Vault",   "Armory",  "Barracks", "Workshop",  "Great Hall",
                                                                  "Pantry",     "Decoy",   "Cottage", "Kitchen",  "Guardhouse" };
}

bool purposeSizes(BuildingPurpose p, int& lo, int& hi, int& storeysLo, int& storeysHi) {
    for (const PurposeSpec& s : CATALOG_PURPOSES) {
        if (s.purpose != p) continue;
        lo = s.lo, hi = s.hi, storeysLo = s.storeysLo, storeysHi = s.storeysHi;
        return true;
    }
    return false;
}

const char* purposeName(BuildingPurpose p) { return p >= BuildingPurpose::Store && p < BuildingPurpose::Count ? PURPOSE_NAMES[(int)p] : ""; }
const char* shapeName(BuildingShape s) { return s >= BuildingShape::Box && s < BuildingShape::Count ? CATALOG_SHAPES[(int)s].name : ""; }

bool shapeFits(BuildingShape s, int w, int d) {
    if (s < BuildingShape::Box || s >= BuildingShape::Count) return false;
    return w >= CATALOG_SHAPES[(int)s].leastW && d >= CATALOG_SHAPES[(int)s].leastD;
}

int planPurposeOf(const BuildPlan& plan) {
    int traps = 0, stores = 0, beds = 0, racks = 0, tables = 0, seats = 0;
    bool forge = false, stove = false, bench = false;
    for (const PlanPiece& p : plan.pieces) {
        const PropKind k = p.kind;
        const PropInfo& info = propInfo(k);
        traps += info.trap ? 1 : 0;
        beds += info.sleeping ? 1 : 0;
        racks += k == PropKind::WeaponRack || k == PropKind::ArmorStand ? 1 : 0;
        stores += info.use == PropUse::Storage && !info.claimsLand ? 1 : 0;
        tables += k == PropKind::Table || k == PropKind::RoundTable || k == PropKind::EndTable || k == PropKind::GameTable ? 1 : 0;
        seats += k == PropKind::Chair || k == PropKind::Bench || k == PropKind::Stool ? 1 : 0;
        forge = forge || k == PropKind::Forge;
        stove = stove || k == PropKind::Stove;
        bench = bench || k == PropKind::ResearchTable || info.key == "WeaponBench" || info.key == "ArmorBench" || info.key == "AmmoBench" ||
                info.key == "BombMachine";
    }
    if (traps > 0 && stores > 0) return (int)BuildingPurpose::Vault;
    if (forge || bench) return (int)BuildingPurpose::Workshop;
    if (stove) return (int)BuildingPurpose::Kitchen;
    if (beds >= 7) return (int)BuildingPurpose::Barracks;
    if (beds > 0) return (int)(racks > 0 ? BuildingPurpose::Guardhouse : BuildingPurpose::Cottage);
    if (tables >= 2 && seats >= 4) return (int)BuildingPurpose::Hall;
    if (racks > 0) return (int)BuildingPurpose::Armory;
    if (stores > 0) return (int)BuildingPurpose::Store;
    return -1;
}

std::string customPlanName(BuildingPurpose purpose, BuildingShape shape, int w, int d, int storeys, unsigned seed) {
    return std::string("Custom ") + shapeName(shape) + " " + purposeName(purpose) + " " + std::to_string(w) + "x" + std::to_string(d) + "x" +
           std::to_string(storeys) + " #" + std::to_string(seed);
}

bool customPlanFromName(const std::string& name, BuildPlan& out) {
    // Custom <shape> <purpose, maybe two words> <w>x<d>x<storeys> #<seed>
    std::vector<std::string> words;
    for (size_t at = 0; at < name.size();) {
        const size_t end = std::min(name.find(' ', at), name.size());
        if (end > at) words.push_back(name.substr(at, end - at));
        at = end + 1;
    }
    if (words.size() < 5 || words[0] != "Custom" || words.back().size() < 2 || words.back()[0] != '#') return false;
    int shape = -1, purpose = -1;
    for (int s = 0; s < (int)BuildingShape::Count; ++s) {
        if (words[1] == CATALOG_SHAPES[s].name) shape = s;
    }
    std::string purposeWords = words[2];
    for (size_t k = 3; k + 2 < words.size(); ++k) purposeWords += " " + words[k];
    for (int p = 0; p < (int)BuildingPurpose::Count; ++p) {
        if (purposeWords == PURPOSE_NAMES[p]) purpose = p;
    }
    int w = 0, d = 0, storeys = 0;
    char x1 = 0, x2 = 0;
    std::istringstream size(words[words.size() - 2]);
    if (shape < 0 || purpose < 0 || !(size >> w >> x1 >> d >> x2 >> storeys) || x1 != 'x' || x2 != 'x') return false;
    if (w < PLAN_SIZE_MIN || d < PLAN_SIZE_MIN || w > PLAN_SIZE_MAX || d > PLAN_SIZE_MAX || storeys < 1 || storeys > 3) return false;
    unsigned long long seed = 0;
    try {
        seed = std::stoull(words.back().substr(1));
    } catch (...) {
        return false;
    }
    out = designPlan((BuildingPurpose)purpose, (BuildingShape)shape, w, d, storeys, (unsigned)seed, name);
    return true;
}

std::vector<std::pair<int, int>> catalogLayout(int x0, int z0) {
    const std::vector<CatalogBuilding>& all = buildingCatalog();
    const int shapes = (int)BuildingShape::Count, purposes = (int)all.size() / shapes;
    std::vector<int> colW((size_t)shapes, 0), rowD((size_t)purposes, 0);
    for (size_t k = 0; k < all.size(); ++k) {
        colW[k % (size_t)shapes] = std::max(colW[k % (size_t)shapes], all[k].w);
        rowD[k / (size_t)shapes] = std::max(rowD[k / (size_t)shapes], all[k].d);
    }
    std::vector<std::pair<int, int>> out;
    int z = z0;
    for (int p = 0; p < purposes; ++p) {
        int x = x0;
        for (int s = 0; s < shapes; ++s) {
            const CatalogBuilding& b = all[(size_t)(p * shapes + s)];
            out.push_back({ x + (colW[(size_t)s] - b.w) / 2, z + (rowD[(size_t)p] - b.d) / 2 });
            x += colW[(size_t)s] + CATALOG_GAP;
        }
        z += rowD[(size_t)p] + CATALOG_GAP;
    }
    return out;
}
