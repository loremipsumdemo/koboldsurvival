#include "building_designs.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>
#include "build.h"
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

// The town's kinds of building, in BuildingPurpose's order; it rolls one of the first TOWN_KINDS
enum Kind { STORE, VAULT, ARMORY, BARRACKS, WORKSHOP, HALL, PANTRY, DECOY };
constexpr int TOWN_KINDS = 8;
// A fixed shape as the roll that picks it (the town rolls 0 to 99: box 0-4, L 5-16, T 17-28, U 29-40, cross 41-54, circle 55-69,
// oval 70-84, two ovals 85-99)
constexpr int SHAPE_ROLL[(int)BuildingShape::Count] = { 0, 5, 17, 29, 41, 55, 70, 85 };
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
    int shape = genes.shape >= 0 ? SHAPE_ROLL[genes.shape] : roll(0, 99);
    if (shape >= 85 && !(w >= 12 && d >= 8)) shape = 70;            // two ovals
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
    std::set<Tile> keep;   // kept clear: inside every door, round the ladders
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
            outerDoors.push_back(s);
            --more;
        }
    }
    // Inner walls in the bigger ones: a line across, each stretch of it with a door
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
            keep.insert({ alongJ ? i - 1 : i, alongJ ? j : j - 1 });
            keep.insert({ alongJ ? i + 1 : i, alongJ ? j : j + 1 });
            run.clear();
        };
        for (int k = 0; k < n; ++k) {
            const int i = alongJ ? at : k, j = alongJ ? k : at;
            if (c[(size_t)i][(size_t)j] == '.' && !keep.count({ i, j })) run.push_back(k);
            else close();
        }
        close();
    };
    if (w >= 9) innerLine(true, w / 3);
    if (w >= 15) innerLine(true, w * 2 / 3);
    if (d >= 9) innerLine(false, d / 2);
    if (d >= 16) innerLine(false, d * 4 / 5);
    // Storeys, and a ladder up through them: two tiles side by side, each with room round it
    int storeys = genes.storeys;
    if (storeys <= 0) {
        const int s = roll(0, 99);
        storeys = s < 35 ? 1 : s < 75 ? 2 : 3;
    }
    Tile la{ -1, -1 }, lb{ -1, -1 };
    if (storeys > 1) {
        for (int j = d - 3; j >= 2 && la.first < 0; --j) {
            for (int i = 2; i + 1 < w - 2 && la.first < 0; ++i) {
                bool ok = true;
                for (const Tile& t : { Tile{ i, j }, Tile{ i + 1, j } }) {
                    for (const Tile& n : { t, Tile{ t.first + 1, t.second }, Tile{ t.first - 1, t.second }, Tile{ t.first, t.second + 1 }, Tile{ t.first, t.second - 1 } })
                        ok = ok && c[(size_t)n.first][(size_t)n.second] == '.' && !keep.count(n);
                }
                if (!ok) continue;
                la = { i, j };
                lb = { i + 1, j };
                for (const Tile& t : { la, lb }) {
                    keep.insert(t);
                    keep.insert({ t.first + 1, t.second });
                    keep.insert({ t.first - 1, t.second });
                    keep.insert({ t.first, t.second + 1 });
                    keep.insert({ t.first, t.second - 1 });
                }
            }
        }
        if (la.first < 0) storeys = 1;
    }
    out.storeys = storeys;
    for (int i = 0; i < w; ++i) {
        for (int j = 0; j < d; ++j) {
            const char ch = c[(size_t)i][(size_t)j];
            if (ch == ' ') continue;
            const Tile t = map(i, j);
            put(PropKind::Foundation, t.first, t.second);
            if (ch == '#' || ch == '|') put(PropKind::WoodWall, t.first, t.second);
            if (ch == 'D' || ch == 'E') {
                put(PropKind::WoodDoor, t.first, t.second);
                ++out.doors;
            }
            for (int level = 1; level < storeys; ++level) {
                const Tile hole = (level - 1) % 2 == 0 ? la : lb;
                if (!(i == hole.first && j == hole.second)) put(PropKind::UpperFloor, t.first, t.second, level - 1);
                if (ch == '#' || ch == 'E') put(PropKind::WoodWall, t.first, t.second, level);
            }
            put(PropKind::UpperFloor, t.first, t.second, storeys - 1);   // the roof: a floor over the top storey, whole
        }
    }
    for (int level = 0; level + 1 < storeys; ++level) {
        const Tile t = map(level % 2 == 0 ? la.first : lb.first, la.second);
        put(PropKind::Ladder, t.first, t.second, level);
    }
    // Light: a Wall Torch in every room (one more for each 40 tiles of it), on the ground floor each part the inner walls make,
    // upstairs the whole floor; hung on a wall tile, facing into the room
    if (torch != PropKind::Barrel) {
        for (int level = 0; level < storeys; ++level) {
            std::vector<std::vector<int>> room((size_t)w, std::vector<int>((size_t)d, -1));
            auto floorAt = [&](int i, int j) {
                if (i < 0 || j < 0 || i >= w || j >= d) return false;
                const char ch = c[(size_t)i][(size_t)j];
                return level == 0 ? ch == '.' : (ch == '.' || ch == '|' || ch == 'D');
            };
            auto wallAt = [&](int i, int j) {
                if (i < 0 || j < 0 || i >= w || j >= d) return false;
                const char ch = c[(size_t)i][(size_t)j];
                return ch == '#' || (level == 0 && ch == '|');
            };
            int rooms = 0;
            for (int i0 = 0; i0 < w; ++i0) {
                for (int j0 = 0; j0 < d; ++j0) {
                    if (!floorAt(i0, j0) || room[(size_t)i0][(size_t)j0] >= 0) continue;
                    // This room's tiles
                    std::vector<Tile> tiles{ { i0, j0 } };
                    room[(size_t)i0][(size_t)j0] = rooms;
                    for (size_t k = 0; k < tiles.size(); ++k) {
                        const auto [i, j] = tiles[k];
                        for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } }) {
                            if (!floorAt(n.first, n.second) || room[(size_t)n.first][(size_t)n.second] >= 0) continue;
                            room[(size_t)n.first][(size_t)n.second] = rooms;
                            tiles.push_back(n);
                        }
                    }
                    ++rooms;
                    std::vector<std::pair<Tile, Tile>> hangs;   // wall tile, the room tile it lights
                    for (const auto& [i, j] : tiles) {
                        for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } })
                            if (wallAt(n.first, n.second)) hangs.push_back({ n, { i, j } });
                    }
                    for (size_t k = hangs.size(); k > 1; --k) std::swap(hangs[k - 1], hangs[rng() % k]);
                    const int want = 1 + (int)tiles.size() / 40;
                    std::vector<Tile> used;
                    for (const auto& [wallT, inT] : hangs) {
                        if ((int)used.size() >= want) break;
                        bool close = false;
                        for (const Tile& u : used) close = close || std::abs(u.first - wallT.first) + std::abs(u.second - wallT.second) < 5;
                        if (close) continue;
                        const Tile a = map(wallT.first, wallT.second), b = map(inT.first, inT.second);
                        int side = 0;
                        for (int s = 0; s < 4; ++s)
                            if (a.first + SIDE_DX[s] == b.first && a.second + SIDE_DZ[s] == b.second) side = s;
                        PlanPiece p = piece(torch, a.first, a.second, level);
                        p.yaw = (float)side * 1.5707963f;
                        out.turned.push_back(p);
                        used.push_back(wallT);
                    }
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
    // What is in it: things along the walls, the middle kept clear to walk
    const int kind = genes.purpose >= 0 ? genes.purpose : roll(0, TOWN_KINDS - 1);
    for (int level = 0; level < storeys; ++level) {
        std::vector<Tile> ring, middle;
        for (int i = 1; i + 1 < w; ++i) {
            for (int j = 1; j + 1 < d; ++j) {
                const char ch = c[(size_t)i][(size_t)j];
                const bool floor = level == 0 ? ch == '.' : (ch == '.' || ch == '|' || ch == 'D');
                if (!floor || keep.count({ i, j })) continue;
                bool byWall = false;
                for (const Tile& n : { Tile{ i + 1, j }, Tile{ i - 1, j }, Tile{ i, j + 1 }, Tile{ i, j - 1 } }) {
                    const char nc = c[(size_t)n.first][(size_t)n.second];
                    byWall = byWall || nc == '#' || nc == 'E' || (level == 0 && nc == '|');
                }
                (byWall ? ring : middle).push_back({ i, j });
            }
        }
        for (size_t i = ring.size(); i > 1; --i) std::swap(ring[i - 1], ring[rng() % i]);
        size_t next = 0;
        std::vector<PropKind> seatKinds;
        std::vector<Tile> seats, tables;   // in the town's tiles: seats turn to face a table (or the way in) once all are down
        auto add = [&](PropKind k, int n) {
            for (int i = 0; i < n && next < ring.size(); ++i, ++next) {
                const Tile t = map(ring[next].first, ring[next].second);
                if (k == PropKind::Chair || k == PropKind::Bench) {
                    seats.push_back(t);
                    seatKinds.push_back(k);
                    continue;
                }
                put(k, t.first, t.second, level);
                if (k == PropKind::Barrel) ++out.storeSpots;
                if (k == PropKind::Table || k == PropKind::RoundTable || k == PropKind::EndTable) tables.push_back(t);
            }
        };
        // Each seat faces the nearest table on its floor; with none, the nearest door out (upstairs, the ladder)
        auto turnSeats = [&]() {
            std::vector<Tile> ways;
            for (const auto& dr : outerDoors) ways.push_back(map(dr[0], dr[1]));
            if (level > 0 && la.first >= 0) ways.push_back(map(la.first, la.second));
            for (size_t si = 0; si < seats.size(); ++si) {
                const Tile s = seats[si];
                const std::vector<Tile>& to = !tables.empty() ? tables : ways;
                float best = 1e9f, yaw = 0.0f;
                for (const Tile& t : to) {
                    const float dx = (float)(t.first - s.first), dz = (float)(t.second - s.second), dd = dx * dx + dz * dz;
                    if (dd < best && dd > 0.0f) best = dd, yaw = std::atan2(dx, dz);
                }
                PlanPiece p = piece(seatKinds[si], s.first, s.second, level);
                p.yaw = yaw;   // a chair faces +z at yaw 0 (its back is at -z), turned toward (sin yaw, cos yaw)
                out.turned.push_back(p);
            }
        };
        const int n = (int)ring.size();
        if (level > 0) {
            if (kind == BARRACKS) add(PropKind::Bed, std::max(1, n / 4));
            add(PropKind::Barrel, kind == VAULT || kind == DECOY ? n : n / 3);
            continue;
        }
        switch (kind) {
        case STORE: add(PropKind::Barrel, n * 6 / 10); break;
        case VAULT:
            add(PropKind::LockedChest, 1 + n / 20);
            add(PropKind::Barrel, n);
            for (size_t m = 0; m < middle.size(); m += 7) {
                const Tile t = map(middle[m].first, middle[m].second);
                put(trap, t.first, t.second, 0);
            }
            break;
        case ARMORY: add(PropKind::WeaponRack, 1 + n / 8); add(PropKind::ArmorStand, 1 + n / 12); add(PropKind::Barrel, n / 5); break;
        case BARRACKS: add(PropKind::Bed, std::max(1, n / 3)); add(PropKind::EndTable, 1 + n / 10); add(PropKind::Barrel, 1 + n / 10); break;
        case WORKSHOP: add(PropKind::Forge, 1); add(bombMachine, 1); add(PropKind::Stove, 1); add(PropKind::Barrel, n / 4); break;
        case HALL:
            if (!middle.empty()) {   // a table in the middle, the one nearest the room's middle
                float cx = 0.0f, cz = 0.0f;
                for (const Tile& m : middle) cx += (float)m.first / (float)middle.size(), cz += (float)m.second / (float)middle.size();
                Tile mid = middle[0];
                for (const Tile& m : middle)
                    if (std::hypot(m.first - cx, m.second - cz) < std::hypot(mid.first - cx, mid.second - cz)) mid = m;
                const Tile t = map(mid.first, mid.second);
                put(PropKind::RoundTable, t.first, t.second, 0);
                tables.push_back(t);
            }
            add(PropKind::StandingTorch, 2 + n / 10);
            add(PropKind::Bench, 1 + n / 10);
            add(PropKind::Chair, 2 + n / 8);
            add(PropKind::Barrel, 1);
            break;
        case PANTRY: add(PropKind::WoodStockpile, 1 + n / 16); add(PropKind::StoneStockpile, 1 + n / 16); add(PropKind::Barrel, n / 4); break;
        default: break;   // a decoy: nothing on the ground floor
        }
        turnSeats();
    }
}
