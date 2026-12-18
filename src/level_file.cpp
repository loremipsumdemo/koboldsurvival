#include "level_file.h"
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include "bombs.h"
#include "build.h"
#include "building.h"
#include "hostility.h"
#include "game_tables.h"
#include "items.h"
#include "spatial.h"
#include "systems.h"

namespace fs = std::filesystem;

std::string levelFilePath(const std::string& name) {
    return std::string(LEVEL_FOLDER) + "/" + name + ".level";
}

namespace {
// A level of format 1 named the colored factions outright (100 to 115). Format 2 names the 15 that run themselves by number instead
// (NPC Faction 1 to 15, factions.h), so that which colors they are can wait until a game starts. Format 1's slot 0 is yours.
int fromFormat1(int faction) {
    if (faction < PALETTE_FIRST_ID || faction >= PALETTE_FIRST_ID + PALETTE_COUNT) return faction;
    const int n = faction - PALETTE_FIRST_ID;
    return n == 0 ? FACTION_PLAYER : LEVEL_NPC_CODE + n;
}
bool levelFaction(int code) { return levelNpcNumber(code) > 0 || (findFaction(code) != nullptr && !isMobFaction(code)); }
}

std::string levelToText(const LevelData& d) {
    std::ostringstream out;
    out << "format 2\nmap " << d.map << "\nnext " << d.nextId << "\n";
    char line[160];
    if (d.hasSpawn) {
        std::snprintf(line, sizeof line, "spawn %.2f %.2f\n", d.spawnX, d.spawnZ);
        out << line;
    }
    for (int i = 0; i < LEVEL_NPC_FACTIONS; ++i) {
        if (!d.npc[i].set) continue;
        std::snprintf(line, sizeof line, "npcspawn %d %.2f %.2f\n", i + 1, d.npc[i].x, d.npc[i].z);
        out << line;
    }
    for (const LevelObject& o : d.objects) {
        switch (o.type) {
        case LevelObject::Type::Unit:
            std::snprintf(line, sizeof line, "unit %d %d %.2f %.2f\n", o.id, o.kind, o.x, o.z);
            break;
        case LevelObject::Type::Prop:
            std::snprintf(line, sizeof line, "prop %d %s %.2f %.2f %.3f %d\n", o.id, propInfo((PropKind)o.kind).key.c_str(), o.x, o.z, o.yaw, o.owner);
            break;
        case LevelObject::Type::Mob:
            std::snprintf(line, sizeof line, "mob %d %s %.2f %.2f %d\n", o.id, mobInfo((MobKind)o.kind).key.c_str(), o.x, o.z, o.owner);
            break;
        case LevelObject::Type::Item:
            std::snprintf(line, sizeof line, "item %d %d %d %.2f %.2f\n", o.id, o.kind, o.count, o.x, o.z);
            break;
        }
        out << line;
        // A prop drawn apart from where it stands: its move, turn and stretch, on the line after its own
        if (o.type == LevelObject::Type::Prop && !o.visual.plain()) {
            const PropVisual& v = o.visual;
            char more[200];
            std::snprintf(more, sizeof more, "visual %.3f %.3f %.3f %.1f %.1f %.1f %.3f %.3f %.3f\n", v.dx, v.dy, v.dz, v.rx, v.ry, v.rz,
                          v.sx, v.sy, v.sz);
            out << more;
        }
    }
    return out.str();
}

bool levelFromText(const std::string& text, LevelData& out, std::string& err) {
    LevelData d;
    std::istringstream in(text);
    std::string line;
    int number = 0, format = 0;
    while (std::getline(in, line)) {
        ++number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string key;
        if (!(ls >> key) || key[0] == '#') continue;
        bool ok = true;
        if (key == "format") {
            ok = (bool)(ls >> format);
        } else if (key == "map") {
            std::getline(ls >> std::ws, d.map);
        } else if (key == "next") {
            ok = (bool)(ls >> d.nextId);
        } else if (key == "spawn") {
            ok = (bool)(ls >> d.spawnX >> d.spawnZ);
            d.hasSpawn = ok;
        } else if (key == "prop") {
            LevelObject o;
            std::string kind;
            PropKind named = PropKind::Wagon;
            ok = (bool)(ls >> o.id >> kind >> o.x >> o.z >> o.yaw >> o.owner);
            if (format == 1) o.owner = fromFormat1(o.owner);
            kind = currentPropKey(kind);   // a prop that is gone loads as the one that took its place
            ok = ok && propKindNamed(kind, named);
            o.type = LevelObject::Type::Prop;
            o.kind = idx(named);
            d.objects.push_back(o);
        } else if (key == "visual") {
            // Of the prop on the line before
            PropVisual v;
            ok = (bool)(ls >> v.dx >> v.dy >> v.dz >> v.rx >> v.ry >> v.rz >> v.sx >> v.sy >> v.sz) && !d.objects.empty() &&
                 d.objects.back().type == LevelObject::Type::Prop;
            if (ok) d.objects.back().visual = clampPropVisual(v);
        } else if (key == "npcspawn") {
            int n = 0;
            float x = 0.0f, z = 0.0f;
            ok = (bool)(ls >> n >> x >> z) && n >= 1 && n <= LEVEL_NPC_FACTIONS;
            if (ok) d.npc[n - 1] = LevelInfo::NpcSpawn{ true, x, z };
        } else if (key == "unit") {
            LevelObject o;
            ok = (bool)(ls >> o.id >> o.kind >> o.x >> o.z);
            if (format == 1) o.kind = fromFormat1(o.kind);
            ok = ok && levelFaction(o.kind);
            o.type = LevelObject::Type::Unit;
            d.objects.push_back(o);
        } else if (key == "mob") {
            LevelObject o;
            std::string kind;
            MobKind named = MobKind::None;
            ok = (ls >> o.id >> kind >> o.x >> o.z) && mobKindNamed(kind, named);
            // Its faction, when not its own kind's; a level written before mobs had one names none
            if (ok && !(ls >> o.owner)) o.owner = -1;
            if (format == 1) o.owner = fromFormat1(o.owner);
            if (o.owner >= 0 && !levelFaction(o.owner)) o.owner = -1;
            o.type = LevelObject::Type::Mob;
            o.kind = idx(named);
            d.objects.push_back(o);
        } else if (key == "item") {
            LevelObject o;
            ok = (ls >> o.id >> o.kind >> o.count >> o.x >> o.z) && findItem(o.kind) != nullptr;
            o.type = LevelObject::Type::Item;
            d.objects.push_back(o);
        } else {
            ok = false;
        }
        if (!ok) {
            err = "line " + std::to_string(number) + ": " + line;
            return false;
        }
    }
    if (format != 1 && format != 2) { err = "not a version 1 or 2 level"; return false; }
    if (d.map.empty()) { err = "names no map"; return false; }
    out = std::move(d);
    return true;
}

bool writeLevelFile(const std::string& path, const LevelData& d, std::string& err) {
    std::error_code ec;
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out << levelToText(d);
    out.close();
    if (!out) { err = "could not write " + path; return false; }
    return true;
}

bool readLevelFile(const std::string& path, LevelData& out, std::string& err) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) { err = "could not read " + path; return false; }
    std::ostringstream all;
    all << in.rdbuf();
    return levelFromText(all.str(), out, err);
}

std::vector<std::string> listLevelFiles(const std::string& map) {
    std::vector<std::string> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(fs::u8path(LEVEL_FOLDER), ec)) {
        if (entry.path().extension() != ".level") continue;
        LevelData d;
        std::string err;
        if (readLevelFile(entry.path().u8string(), d, err) && d.map == map) out.push_back(entry.path().stem().u8string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

ObjectId placeLevelObject(World& w, const Terrain& t, Rng& rng, const LevelObject& o) {
    ObjectId e = NO_OBJECT;
    const Transform at{ o.x, t.heightAt(o.x, o.z) + storeyBaseHeight(o.storey), o.z };
    // A unit or mob put on an upper floor stands on it, over the foundation tile there
    const auto standUpstairs = [&](ObjectId u) {
        Transform* tr = u != NO_OBJECT ? w.get<Transform>(u) : nullptr;
        if (!tr || o.storey <= 0) return;
        tr->y = at.y;
        const BuildingMap& m = cachedBuildingMap(w);
        const auto f = m.foundation.find(tileKey((int)std::floor(o.x), (int)std::floor(o.z)));
        w.add(u, Upstairs{ f != m.foundation.end() ? f->second : NO_OBJECT, o.storey });
    };
    switch (o.type) {
    case LevelObject::Type::Unit:
        e = spawnUnit(w, t, rng, resolveLevelFaction(o.kind), o.x, o.z);
        standUpstairs(e);
        break;
    case LevelObject::Type::Prop: {
        const PropKind kind = (PropKind)o.kind;
        const int owner = o.owner >= 0 ? resolveLevelFaction(o.owner) : -1;
        if (propInfo(kind).bomb) {
            // A bomb (the Developer panel's, a level's) goes down as a planted one does: on its tile's middle, one to a tile, only
            // where a unit could plant it, its fuse lit
            e = placeBomb(w, t, owner, std::floor(o.x) + 0.5f, std::floor(o.z) + 0.5f, o.storey, kind);
        } else if (propInfo(kind).built && owner >= 0) {
            e = placeBuiltProp(w, t, kind, o.x, o.z, o.yaw, owner, o.storey);
        } else {
            e = makeProp(w, kind, at, o.yaw);
            if (o.storey > 0) w.add(e, Storey{ o.storey });
            if (owner >= 0) w.add(e, Owner{ owner });
        }
        if (e != NO_OBJECT && !o.visual.plain()) w.add(e, o.visual);
        break;
    }
    case LevelObject::Type::Mob:
        e = spawnMob(w, t, rng, (MobKind)o.kind, o.owner >= 0 ? resolveLevelFaction(o.owner) : o.owner, o.x, o.z);   // -1 or Factionless: wild
        standUpstairs(e);
        break;
    case LevelObject::Type::Item:
        e = spawnGroundItem(w, at, o.kind, o.count, o.storey);
        break;
    }
    if (e != NO_OBJECT && o.id > 0) w.add(e, LevelId{ o.id });   // 0: placed in a game, for no level file
    return e;
}

void applyLevel(World& w, const Terrain& t, Rng& rng, const LevelData& d) {
    w = World{};
    LevelInfo& info = w.resource<LevelInfo>();
    info.spawnSet = d.hasSpawn;
    info.spawnX = d.spawnX;
    info.spawnZ = d.spawnZ;
    for (int i = 0; i < LEVEL_NPC_FACTIONS; ++i) info.npc[i] = d.npc[i];
    info.nextId = d.nextId;
    for (const LevelObject& o : d.objects) placeLevelObject(w, t, rng, o);
}

LevelData captureLevel(World& w, const std::string& map) {
    LevelData d;
    d.map = map;
    LevelInfo& info = w.resource<LevelInfo>();
    d.hasSpawn = info.spawnSet;
    d.spawnX = info.spawnX;
    d.spawnZ = info.spawnZ;
    for (int i = 0; i < LEVEL_NPC_FACTIONS; ++i) d.npc[i] = info.npc[i];
    const auto idOf = [&](ObjectId e) {
        if (const LevelId* id = w.get<LevelId>(e)) return id->id;
        return w.add(e, LevelId{ info.nextId++ }).id;
    };
    std::vector<ObjectId> props = w.view<Prop, Transform>();
    std::sort(props.begin(), props.end());
    for (ObjectId e : props) {
        LevelObject o;
        o.type = LevelObject::Type::Prop;
        o.id = idOf(e);
        o.kind = idx(w.get<Prop>(e)->kind);
        o.yaw = w.get<Prop>(e)->yaw;
        o.x = w.get<Transform>(e)->x;
        o.z = w.get<Transform>(e)->z;
        if (const Owner* own = w.get<Owner>(e)) o.owner = levelFactionCode(own->faction);
        if (const PropVisual* pv = w.get<PropVisual>(e)) o.visual = *pv;
        d.objects.push_back(o);
    }
    std::vector<ObjectId> units = w.view<Entity, Transform>();
    std::sort(units.begin(), units.end());
    for (ObjectId e : units) {
        if (!isUnit(w, e)) continue;
        LevelObject o;
        o.type = LevelObject::Type::Unit;
        o.id = idOf(e);
        o.kind = levelFactionCode(w.get<Faction>(e)->id);
        o.x = w.get<Transform>(e)->x;
        o.z = w.get<Transform>(e)->z;
        d.objects.push_back(o);
    }
    std::vector<ObjectId> mobs = w.view<Mob, Transform>();
    std::sort(mobs.begin(), mobs.end());
    for (ObjectId e : mobs) {
        LevelObject o;
        o.type = LevelObject::Type::Mob;
        o.id = idOf(e);
        o.kind = idx(w.get<Mob>(e)->kind);
        const int faction = factionOf(w, e);
        o.owner = faction != mobFaction(w.get<Mob>(e)->kind) ? levelFactionCode(faction) : -1;
        o.x = w.get<Transform>(e)->x;
        o.z = w.get<Transform>(e)->z;
        d.objects.push_back(o);
    }
    std::vector<ObjectId> items = w.view<GroundItem, Transform>();
    std::sort(items.begin(), items.end());
    for (ObjectId e : items) {
        LevelObject o;
        o.type = LevelObject::Type::Item;
        o.id = idOf(e);
        o.kind = w.get<GroundItem>(e)->item;
        o.count = w.get<GroundItem>(e)->count;
        o.x = w.get<Transform>(e)->x;
        o.z = w.get<Transform>(e)->z;
        d.objects.push_back(o);
    }
    d.nextId = info.nextId;
    return d;
}
