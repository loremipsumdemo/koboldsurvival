#include "rooms.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <unordered_map>
#include "building.h"
#include "components.h"
#include "language.h"
#include "props.h"

namespace {
// What stands on a tile of a storey, as far as rooms care
struct Inside {
    int beds = 0, stores = 0, tables = 0, seats = 0;
    bool forge = false, stove = false, pump = false, bench = false, study = false, training = false, light = false;
};

bool isStore(PropKind k) {
    switch (k) {
    case PropKind::Barrel:
    case PropKind::WoodStockpile:
    case PropKind::StoneStockpile:
    case PropKind::IronStockpile:
    case PropKind::OreStockpile:
    case PropKind::RawFoodStorage:
    case PropKind::FoodStorage:
    case PropKind::WaterTank:
    case PropKind::WeaponRack:
    case PropKind::ArmorStand:
    case PropKind::LockedChest: return true;
    default: return false;
    }
}
}

std::vector<Room> roomsOf(World& w, int faction) {
    std::vector<Room> out;
    // The box round the faction's foundations, and its highest storey
    int bx0 = 1 << 30, bz0 = 1 << 30, bx1 = -(1 << 30), bz1 = -(1 << 30), top = 0;
    std::unordered_map<long long, Inside> inside;   // by storey and tile
    auto at = [](int s, int x, int z) { return (long long)s * 4000000000000LL + tileKey(x, z); };
    for (ObjectId e : w.view<Prop, Owner, Transform>()) {
        if (w.get<Owner>(e)->faction != faction || w.has<Blueprint>(e)) continue;
        const PropKind k = w.get<Prop>(e)->kind;
        const PropInfo& info = propInfo(k);
        const Transform* tr = w.get<Transform>(e);
        int tx = (int)std::floor(tr->x), tz = (int)std::floor(tr->z);
        const int s = storeyOf(w, e);
        if (info.foundation) {
            bx0 = std::min(bx0, tx), bz0 = std::min(bz0, tz), bx1 = std::max(bx1, tx), bz1 = std::max(bz1, tz);
            continue;
        }
        if (info.upperFloor) {
            top = std::max(top, s);
            continue;
        }
        if (info.wallDecor) {
            // On a wall tile, pushed out to one side: it faces the tile on that side
            const float dx = tr->x - ((float)tx + 0.5f), dz = tr->z - ((float)tz + 0.5f);
            if (std::abs(dx) >= std::abs(dz)) tx += dx > 0.0f ? 1 : -1;
            else tz += dz > 0.0f ? 1 : -1;
        }
        Inside& in = inside[at(s, tx, tz)];
        if (info.sleeping) ++in.beds;
        if (isStore(k)) ++in.stores;
        if (k == PropKind::Table || k == PropKind::RoundTable || k == PropKind::EndTable || k == PropKind::GameTable) ++in.tables;
        if (k == PropKind::Chair || k == PropKind::Bench || k == PropKind::Stool) ++in.seats;
        if (k == PropKind::Forge) in.forge = true;
        if (k == PropKind::Stove) in.stove = true;
        if (k == PropKind::WaterPump) in.pump = true;
        if (k == PropKind::ResearchTable) in.study = true;
        if (k == PropKind::TrainingDummy) in.training = true;
        if (info.key == "WeaponBench" || info.key == "ArmorBench" || info.key == "AmmoBench" || info.key == "BombMachine") in.bench = true;
        if (info.fire || k == PropKind::StandingTorch || info.key == "WallTorch") in.light = true;
    }
    if (bx0 > bx1) return out;
    const int W = bx1 - bx0 + 1, D = bz1 - bz0 + 1;
    for (int s = 0; s <= top; ++s) {
        // Each tile: 0 nothing (no floor), 1 floor, 2 wall, 3 door, 4 a ladder or stairs up to here from below (an opening, not open)
        std::vector<int> tile((size_t)(W * D), 0);
        for (int z = 0; z < D; ++z) {
            for (int x = 0; x < W; ++x) {
                const int gx = bx0 + x, gz = bz0 + z;
                int v = floorSurfaceAt(w, gx, gz, s, faction) ? 1 : 0;
                if (const ObjectId p = groundPieceAt(w, gx, gz, s); p != NO_OBJECT && !w.has<Blueprint>(p)) {
                    const PropInfo& info = propInfo(w.get<Prop>(p)->kind);
                    if (info.door) v = 3;
                    else if (info.wallRule) v = 2;
                }
                if (v == 0 && s > 0) {
                    if (const ObjectId p = groundPieceAt(w, gx, gz, s - 1); p != NO_OBJECT && !w.has<Blueprint>(p)) {
                        const PropInfo& info = propInfo(w.get<Prop>(p)->kind);
                        if (info.ladder || info.stairs) v = 4;
                    }
                }
                tile[(size_t)(x + z * W)] = v;
            }
        }
        std::vector<int> seen((size_t)(W * D), 0);
        int mark = 0;
        for (int start = 0; start < W * D; ++start) {
            if (tile[(size_t)start] != 1 || seen[(size_t)start]) continue;
            ++mark;
            Room r;
            r.storey = s;
            r.x0 = r.z0 = 1 << 30;
            r.x1 = r.z1 = -(1 << 30);
            bool open = false;
            Inside sum;
            std::vector<int> stack{ start };
            seen[(size_t)start] = mark;
            std::vector<int> doorsSeen;
            while (!stack.empty()) {
                const int i = stack.back();
                stack.pop_back();
                const int x = i % W, z = i / W;
                ++r.tiles;
                r.x0 = std::min(r.x0, bx0 + x), r.z0 = std::min(r.z0, bz0 + z), r.x1 = std::max(r.x1, bx0 + x), r.z1 = std::max(r.z1, bz0 + z);
                if (const auto it = inside.find(at(s, bx0 + x, bz0 + z)); it != inside.end()) {
                    const Inside& in = it->second;
                    sum.beds += in.beds, sum.stores += in.stores, sum.tables += in.tables, sum.seats += in.seats;
                    sum.forge |= in.forge, sum.stove |= in.stove, sum.pump |= in.pump, sum.bench |= in.bench, sum.study |= in.study;
                    sum.training |= in.training, sum.light |= in.light;
                }
                for (const auto& [dx, dz] : { std::pair{ 1, 0 }, std::pair{ -1, 0 }, std::pair{ 0, 1 }, std::pair{ 0, -1 } }) {
                    const int nx = x + dx, nz = z + dz;
                    if (nx < 0 || nz < 0 || nx >= W || nz >= D) {
                        open = true;
                        continue;
                    }
                    const int j = nx + nz * W;
                    const int v = tile[(size_t)j];
                    if (v == 0) open = true;
                    else if (v == 1 && !seen[(size_t)j]) {
                        seen[(size_t)j] = mark;
                        stack.push_back(j);
                    } else if ((v == 3 || v == 4) && std::find(doorsSeen.begin(), doorsSeen.end(), j) == doorsSeen.end()) {
                        doorsSeen.push_back(j);
                        // The light of a Wall Torch on the wall beside counts (it was put on the tile it faces); so does one on a door's tile
                    }
                }
            }
            // A ladder standing in the room goes up from it: a way in too
            r.doors = (int)doorsSeen.size();
            if (open || r.doors == 0) continue;
            r.beds = sum.beds;
            r.stores = sum.stores;
            r.lit = sum.light;
            const int rw = r.x1 - r.x0 + 1, rd = r.z1 - r.z0 + 1;
            if (sum.forge) r.kind = RoomKind::Forge;
            else if (sum.stove) r.kind = RoomKind::Kitchen;
            else if (sum.pump) r.kind = RoomKind::Bath;
            else if (sum.beds >= 3) r.kind = RoomKind::Barracks;
            else if (sum.beds > 0) r.kind = RoomKind::Bedroom;
            else if (sum.bench) r.kind = RoomKind::Workshop;
            else if (sum.study) r.kind = RoomKind::Study;
            else if (sum.training) r.kind = RoomKind::Training;
            else if (sum.tables > 0 && sum.seats > 0 && rw >= 5 && rd >= 5) r.kind = RoomKind::GreatHall;
            else if (sum.stores > 0) r.kind = RoomKind::Storeroom;
            else if (rw >= 5 && rd >= 5) r.kind = RoomKind::Hall;
            else if (std::min(rw, rd) == 1) r.kind = RoomKind::Hallway;
            else r.kind = RoomKind::Empty;
            out.push_back(r);
        }
    }
    return out;
}

const char* roomKindKey(RoomKind k) {
    switch (k) {
    case RoomKind::Hallway: return "UILABEL_ROOM_HALLWAY";
    case RoomKind::Hall: return "UILABEL_ROOM_HALL";
    case RoomKind::GreatHall: return "UILABEL_ROOM_GREAT_HALL";
    case RoomKind::Storeroom: return "UILABEL_ROOM_STOREROOM";
    case RoomKind::Bedroom: return "UILABEL_ROOM_BEDROOM";
    case RoomKind::Barracks: return "UILABEL_ROOM_BARRACKS";
    case RoomKind::Kitchen: return "UILABEL_ROOM_KITCHEN";
    case RoomKind::Forge: return "UILABEL_ROOM_FORGE";
    case RoomKind::Bath: return "UILABEL_ROOM_BATH";
    case RoomKind::Workshop: return "UILABEL_ROOM_WORKSHOP";
    case RoomKind::Study: return "UILABEL_ROOM_STUDY";
    case RoomKind::Training: return "UILABEL_ROOM_TRAINING";
    default: return "UILABEL_ROOM_EMPTY";
    }
}

std::string roomSummary(const std::vector<Room>& rooms) {
    std::map<int, int> count;
    int lit = 0;
    for (const Room& r : rooms) {
        ++count[(int)r.kind];
        if (r.lit) ++lit;
    }
    std::string out = std::to_string(rooms.size()) + " rooms (" + std::to_string(lit) + " lit)";
    for (const auto& [k, n] : count) out += ", " + std::to_string(n) + " " + lang(roomKindKey((RoomKind)k));
    return out;
}
