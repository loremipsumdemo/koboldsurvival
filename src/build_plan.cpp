#include "build_plan.h"
#include <algorithm>
#include <unordered_set>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>
#include "build.h"
#include "building.h"
#include "claims.h"
#include "game_tables.h"
#include "pak.h"
#include "prop_index.h"

namespace fs = std::filesystem;

namespace {
constexpr float QUARTER = 1.5707963f;

float wrapYaw(float yaw) {
    const float turn = 6.2831853f;
    yaw = std::fmod(yaw, turn);
    return yaw < 0.0f ? yaw + turn : yaw;
}

// A piece that has a place on a foundation tile (walls, doors, ladders, stairs and the upper floors), or the foundation itself
bool isBuildingKind(PropKind k) {
    const PropInfo& info = propInfo(k);
    return info.foundation || info.onFoundation;
}
}

int planStageOf(const PlanPiece& p) {
    const PropInfo& info = propInfo(p.kind);
    if (info.foundation) return 0;
    if (info.upperFloor) return 2 * p.level + 2;
    return 2 * p.level + 1;
}

int planStageCount(const BuildPlan& plan) {
    int most = 0;
    for (const PlanPiece& p : plan.pieces) most = std::max(most, planStageOf(p));
    return most + 1;
}

std::vector<const PlanPiece*> planStagePieces(const BuildPlan& plan, int stage) {
    std::vector<const PlanPiece*> out;
    for (const PlanPiece& p : plan.pieces) {
        if (planStageOf(p) == stage) out.push_back(&p);
    }
    // Doors after the walls: a door turns to face along the walls beside it as it is put down
    std::stable_sort(out.begin(), out.end(), [](const PlanPiece* a, const PlanPiece* b) {
        return propInfo(a->kind).door < propInfo(b->kind).door;
    });
    return out;
}

BuildPlan planTurned(const BuildPlan& plan, int turns) {
    BuildPlan out = plan;
    turns = ((turns % 4) + 4) % 4;
    for (int t = 0; t < turns; ++t) {
        const int w = out.w, d = out.d;
        for (PlanPiece& p : out.pieces) {
            // A quarter turn clockwise seen from above: north goes to east. The plan's box turns with it.
            const float x = p.x, z = p.z;
            p.x = (float)d - z;
            p.z = x;
            const PropInfo& info = propInfo(p.kind);
            if (info.stairs) {
                p.yaw = wrapYaw(p.yaw + QUARTER);
            } else if (p.visual.plain()) {
                p.yaw = wrapYaw(p.yaw - QUARTER);
            } else {
                // An adjusted prop keeps its own turn and is spun about its middle with the rest
                const float dx = p.visual.dx, dz = p.visual.dz;
                p.visual.dx = -dz;
                p.visual.dz = dx;
                p.visual.ry = wrapDegrees(p.visual.ry - 90.0f);
            }
        }
        out.w = d;
        out.d = w;
    }
    return out;
}

std::vector<bool> planFootprint(const BuildPlan& plan) {
    std::vector<bool> out((size_t)plan.w * (size_t)plan.d, false);
    for (const PlanPiece& p : plan.pieces) {
        if (!propInfo(p.kind).foundation) continue;
        const int x = (int)std::floor(p.x), z = (int)std::floor(p.z);
        if (x >= 0 && z >= 0 && x < plan.w && z < plan.d) out[(size_t)x + (size_t)z * (size_t)plan.w] = true;
    }
    return out;
}

std::vector<PlanRect> planFoundationRects(const BuildPlan& plan) {
    std::vector<bool> left = planFootprint(plan);
    std::vector<PlanRect> out;
    const int w = plan.w, d = plan.d;
    auto at = [&](int x, int z) { return left[(size_t)x + (size_t)z * (size_t)w]; };
    for (;;) {
        // The biggest rectangle of what is left, by trying every top left corner and growing it
        PlanRect best;
        int bestArea = 0;
        for (int z = 0; z < d; ++z) {
            for (int x = 0; x < w; ++x) {
                if (!at(x, z)) continue;
                int maxW = w - x;
                for (int h = 1; z + h <= d && at(x, z + h - 1); ++h) {
                    int run = 0;
                    while (run < maxW && at(x + run, z + h - 1)) ++run;
                    maxW = std::min(maxW, run);
                    if (maxW <= 0) break;
                    if (maxW * h > bestArea) {
                        bestArea = maxW * h;
                        best = PlanRect{ x, z, x + maxW - 1, z + h - 1 };
                    }
                }
            }
        }
        if (bestArea == 0) break;
        for (int z = best.z0; z <= best.z1; ++z) {
            for (int x = best.x0; x <= best.x1; ++x) left[(size_t)x + (size_t)z * (size_t)w] = false;
        }
        out.push_back(best);
    }
    return out;
}

PlanCost planCost(const BuildPlan& plan) {
    PlanCost cost;
    for (const PlanPiece& p : plan.pieces) {
        const PropInfo& info = propInfo(p.kind);
        if (info.materials <= 0.0) continue;
        const int n = std::max(1, (int)std::ceil(info.materials - 1e-9));
        if (takesMaterial(p.kind)) cost.material += n;
        else cost.logs += n;
    }
    return cost;
}

std::string planProblem(const BuildPlan& plan) {
    const std::vector<PlanRect> rects = planFoundationRects(plan);
    if (rects.empty()) return "MISC_BLUEPRINT_NO_FOUNDATION";
    const PlanRect& big = rects.front();
    if (big.x1 - big.x0 < FOUNDATION_MIN - 1 || big.z1 - big.z0 < FOUNDATION_MIN - 1) return "MISC_BLUEPRINT_NO_FOUNDATION";
    // A door is not needed: a plan is saved with or without one
    return std::string();
}

// ---- Files

std::string planFilePath(const std::string& name) {
    return std::string(PLAN_FOLDER) + "/" + name + ".blueprint";
}

std::string planToText(const BuildPlan& plan) {
    std::ostringstream out;
    char line[200];
    out << "format 1\nname " << plan.name << "\n";
    out << "npcs " << (plan.npcAllowed ? 1 : 0) << "\n";
    std::snprintf(line, sizeof line, "size %d %d %d\n", plan.w, plan.d, plan.floors);
    out << line;
    // Foundation and upper floor tiles go in runs along a row; everything else one to a line, with its adjusting after it
    struct Run {
        PropKind kind;
        int level, z, x0, x1;
    };
    std::vector<const PlanPiece*> single;
    std::map<std::tuple<int, int, int>, std::vector<int>> rows;   // (kind, level, z) to the x of each tile
    for (const PlanPiece& p : plan.pieces) {
        const PropInfo& info = propInfo(p.kind);
        if (info.foundation || info.upperFloor) rows[{ idx(p.kind), p.level, (int)std::floor(p.z) }].push_back((int)std::floor(p.x));
        else single.push_back(&p);
    }
    for (auto& [key, xs] : rows) {
        std::sort(xs.begin(), xs.end());
        xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
        size_t i = 0;
        while (i < xs.size()) {
            size_t j = i;
            while (j + 1 < xs.size() && xs[j + 1] == xs[j] + 1) ++j;
            std::snprintf(line, sizeof line, "fill %s %d %d %d %d\n", propInfo((PropKind)std::get<0>(key)).key.c_str(), xs[i], xs[j],
                          std::get<2>(key), std::get<1>(key));
            out << line;
            i = j + 1;
        }
    }
    for (const PlanPiece* p : single) {
        std::snprintf(line, sizeof line, "piece %s %.3f %.3f %d %.4f\n", propInfo(p->kind).key.c_str(), p->x, p->z, p->level, p->yaw);
        out << line;
        if (!p->visual.plain()) {
            const PropVisual& v = p->visual;
            std::snprintf(line, sizeof line, "visual %.3f %.3f %.3f %.1f %.1f %.1f %.3f %.3f %.3f\n", v.dx, v.dy, v.dz, v.rx, v.ry, v.rz,
                          v.sx, v.sy, v.sz);
            out << line;
        }
        // How the piece on the line before is set: a bed open to anyone, a lock left open. Left out, a bed is its faction's
        // and a lock is shut, as the game makes them.
        if (p->bedPublic) out << "public\n";
        if (p->unlocked) out << "unlocked\n";
    }
    return out.str();
}

bool planFromText(const std::string& text, BuildPlan& out, std::string& err) {
    BuildPlan plan;
    std::istringstream in(text);
    std::string line;
    int number = 0, format = 0;
    bool sized = false;
    while (std::getline(in, line)) {
        ++number;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string key;
        if (!(ls >> key) || key[0] == '#') continue;
        bool ok = true;
        if (key == "format") {
            ok = (bool)(ls >> format);
        } else if (key == "name") {
            std::getline(ls >> std::ws, plan.name);
        } else if (key == "npcs") {
            int allowed = 1;
            ok = (bool)(ls >> allowed);
            plan.npcAllowed = allowed != 0;
        } else if (key == "size") {
            ok = (bool)(ls >> plan.w >> plan.d >> plan.floors) && plan.w >= PLAN_SIZE_MIN && plan.w <= PLAN_SIZE_MAX &&
                 plan.d >= PLAN_SIZE_MIN && plan.d <= PLAN_SIZE_MAX && plan.floors >= 1 && plan.floors <= PLAN_FLOORS_MAX;
            sized = ok;
        } else if (key == "piece" || key == "fill") {
            std::string kindKey;
            ok = sized && (bool)(ls >> kindKey);
            PropKind kind = PropKind::Foundation;
            ok = ok && propKindNamed(currentPropKey(kindKey), kind);
            if (ok && key == "piece") {
                PlanPiece p;
                p.kind = kind;
                ok = (bool)(ls >> p.x >> p.z >> p.level >> p.yaw) && p.x >= 0.0f && p.z >= 0.0f && p.x < (float)plan.w && p.z < (float)plan.d &&
                     p.level >= 0 && p.level < plan.floors;
                if (ok) plan.pieces.push_back(p);
            } else if (ok) {
                int x0 = 0, x1 = 0, z = 0, level = 0;
                ok = (bool)(ls >> x0 >> x1 >> z >> level) && x0 >= 0 && x1 >= x0 && x1 < plan.w && z >= 0 && z < plan.d && level >= 0 &&
                     level < plan.floors;
                for (int x = x0; ok && x <= x1; ++x) {
                    PlanPiece p;
                    p.kind = kind;
                    p.x = (float)x + 0.5f;
                    p.z = (float)z + 0.5f;
                    p.level = level;
                    plan.pieces.push_back(p);
                }
            }
        } else if (key == "visual") {
            // Of the piece on the line before
            PropVisual v;
            ok = (bool)(ls >> v.dx >> v.dy >> v.dz >> v.rx >> v.ry >> v.rz >> v.sx >> v.sy >> v.sz) && !plan.pieces.empty();
            if (ok) plan.pieces.back().visual = clampPropVisual(v);
        } else if (key == "public" || key == "unlocked") {
            // Of the piece on the line before
            ok = !plan.pieces.empty();
            if (ok) (key == "public" ? plan.pieces.back().bedPublic : plan.pieces.back().unlocked) = true;
        } else {
            ok = false;
        }
        if (!ok) {
            err = "line " + std::to_string(number) + ": " + line;
            return false;
        }
    }
    if (format != 1) { err = "not a version 1 plan"; return false; }
    if (!sized) { err = "has no size"; return false; }
    out = std::move(plan);
    return true;
}

bool writePlanFile(const std::string& path, const BuildPlan& plan, std::string& err) {
    std::error_code ec;
    fs::create_directories(fs::u8path(path).parent_path(), ec);
    std::ofstream out(fs::u8path(path), std::ios::binary);
    out << planToText(plan);
    out.close();
    if (!out) { err = "could not write " + path; return false; }
    return true;
}

bool readPlanFile(const std::string& path, BuildPlan& out, std::string& err) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) { err = "could not read " + path; return false; }
    std::stringstream text;
    text << in.rdbuf();
    return planFromText(text.str(), out, err);
}

std::vector<std::string> listPlanFiles() {
    std::vector<std::string> out;
    std::error_code ec;
    for (const fs::directory_entry& e : fs::directory_iterator(fs::u8path(PLAN_FOLDER), ec)) {
        if (e.path().extension() == ".blueprint") out.push_back(e.path().stem().u8string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool setPlanNpcAllowed(const std::string& name, bool allowed, std::string& err) {
    BuildPlan plan;
    if (!readPlanFile(planFilePath(name), plan, err)) return false;
    plan.npcAllowed = allowed;
    if (!writePlanFile(planFilePath(name), plan, err)) return false;
    reloadPlanLibrary();
    return true;
}

bool deletePlanFile(const std::string& name, std::string& err) {
    std::error_code ec;
    const bool gone = fs::remove(fs::u8path(planFilePath(name)), ec);
    if (ec || !gone) {
        err = "could not delete " + planFilePath(name);
        return false;
    }
    return true;
}

namespace {
std::vector<BuildPlan>& libraryStore() {
    static std::vector<BuildPlan> plans;
    return plans;
}
bool& libraryLoaded() {
    static bool loaded = false;
    return loaded;
}
}

// The game's own premade buildings: data/prefab/<name>.blueprint, packed in data.pak, so they are there whatever happens to the
// MAP folder beside the exe. A file of the same name in MAP/BLUEPRINT is used in its place.
void reloadPlanLibrary() {
    libraryStore().clear();
    std::unordered_set<std::string> named;
    for (const std::string& name : listPlanFiles()) {
        BuildPlan plan;
        std::string err;
        if (!readPlanFile(planFilePath(name), plan, err) || !planProblem(plan).empty()) continue;
        plan.name = name;
        named.insert(name);
        libraryStore().push_back(std::move(plan));
    }
    const std::string folder = PREFAB_PAK_FOLDER, ext = ".blueprint";
    for (const std::string& entry : pakNames(folder, ext)) {
        const std::string name = entry.substr(folder.size(), entry.size() - folder.size() - ext.size());
        const unsigned char* bytes = nullptr;
        size_t size = 0;
        if (named.count(name) || !pakFind(entry, bytes, size)) continue;
        BuildPlan plan;
        std::string err;
        if (!planFromText(std::string((const char*)bytes, size), plan, err) || !planProblem(plan).empty()) continue;
        plan.name = name;
        libraryStore().push_back(std::move(plan));
    }
    std::sort(libraryStore().begin(), libraryStore().end(), [](const BuildPlan& a, const BuildPlan& b) { return a.name < b.name; });
    libraryLoaded() = true;
}

const std::vector<BuildPlan>& planLibrary() {
    if (!libraryLoaded()) reloadPlanLibrary();
    return libraryStore();
}

// ---- Reading a plan off the world, and putting one on it

BuildPlan capturePlan(World& w, const std::string& name, int boxW, int boxD, int floors, int x, int z) {
    BuildPlan plan;
    plan.name = name;
    plan.w = boxW;
    plan.d = boxD;
    plan.floors = floors;
    for (ObjectId e : w.view<Prop, Transform>()) {
        const Transform* tr = w.get<Transform>(e);
        const PropKind kind = w.get<Prop>(e)->kind;
        const PropInfo& info = propInfo(kind);
        const float px = tr->x - (float)x, pz = tr->z - (float)z;
        if (px < 0.0f || pz < 0.0f || px >= (float)boxW || pz >= (float)boxD) continue;
        if (info.claimsLand || info.debris || info.group == BuildGroup::Nature) continue;
        const int storey = storeyOf(w, e);
        const int level = info.upperFloor ? std::max(0, storey - 1) : storey;
        if (storey >= floors) continue;
        PlanPiece p;
        p.kind = kind;
        p.x = px;
        p.z = pz;
        p.level = level;
        if (isBuildingKind(kind)) {
            // A building piece is on its tile's middle. Its turn is the game's to work out, but stairs keep theirs.
            p.x = std::floor(px) + 0.5f;
            p.z = std::floor(pz) + 0.5f;
            p.yaw = info.stairs ? (float)dirOfYaw(w.get<Prop>(e)->yaw) * QUARTER : 0.0f;
        } else {
            p.yaw = w.get<Prop>(e)->yaw;
            if (const PropVisual* v = w.get<PropVisual>(e); v && !v->plain()) p.visual = *v;
        }
        p.bedPublic = isBed(kind) && w.has<BedPublic>(e);
        if (const Lock* lock = w.get<Lock>(e)) p.unlocked = !lock->locked;
        plan.pieces.push_back(p);
    }
    // The same plan is always written the same way
    std::sort(plan.pieces.begin(), plan.pieces.end(), [](const PlanPiece& a, const PlanPiece& b) {
        const int sa = planStageOf(a), sb = planStageOf(b);
        if (sa != sb) return sa < sb;
        if (a.z != b.z) return a.z < b.z;
        if (a.x != b.x) return a.x < b.x;
        return idx(a.kind) < idx(b.kind);
    });
    return plan;
}

int planPiecesOutside(World& w, int boxW, int boxD, int x, int z) {
    int outside = 0;
    for (ObjectId e : w.view<Prop, Transform>()) {
        const Transform* tr = w.get<Transform>(e);
        const PropInfo& info = propInfo(w.get<Prop>(e)->kind);
        if (info.claimsLand || info.debris || info.group == BuildGroup::Nature) continue;
        const float px = tr->x - (float)x, pz = tr->z - (float)z;
        if (px < 0.0f || pz < 0.0f || px >= (float)boxW || pz >= (float)boxD) ++outside;
    }
    return outside;
}

bool planPieceFits(World& w, const Terrain& t, const PlanPiece& p, int x, int z, int owner) {
    const PropInfo& info = propInfo(p.kind);
    if (info.foundation) return true;   // laid as a whole, by placePlanFoundation
    if (info.onFoundation) {
        const int tx = x + (int)std::floor(p.x), tz = z + (int)std::floor(p.z);
        return checkPiece(w, p.kind, tx, tz, owner, p.level, info.stairs ? dirOfYaw(p.yaw) : 0) == PieceCheck::Ok;
    }
    return checkBuildSpot(w, t, p.kind, (float)x + p.x, (float)z + p.z, p.level, owner) == BuildCheck::Ok;
}

namespace {
// How the plan has a piece set, put on the prop made for it (a blueprint or a ghost yet, perhaps): a bed open to anyone, a
// lock left open. A lock that is not made until later (a door's, when it is built) opens then, by StartsUnlocked.
void applyPieceSettings(World& w, ObjectId e, const PlanPiece& p) {
    if (e == NO_OBJECT) return;
    if (p.bedPublic && isBed(p.kind)) w.add(e, BedPublic{});
    if (p.unlocked) {
        w.add(e, StartsUnlocked{});
        if (Lock* lock = w.get<Lock>(e)) lock->locked = false;
    }
}
}

ObjectId placePlanPiece(World& w, const Terrain& t, const PlanPiece& p, int x, int z, int owner, BuildMaterial material) {
    const PropInfo& info = propInfo(p.kind);
    if (info.foundation || !planPieceFits(w, t, p, x, z, owner)) return NO_OBJECT;
    if (info.onFoundation) {
        const int tx = x + (int)std::floor(p.x), tz = z + (int)std::floor(p.z);
        const ObjectId piece = placePiece(w, t, p.kind, tx, tz, owner, takesMaterial(p.kind) ? material : BuildMaterial::Wood, p.level,
                                          info.stairs ? dirOfYaw(p.yaw) : 0);
        applyPieceSettings(w, piece, p);
        return piece;
    }
    const ObjectId e = placeCostedProp(w, t, p.kind, (float)x + p.x, (float)z + p.z, p.yaw, owner, p.level);
    if (e != NO_OBJECT && !p.visual.plain()) w.add(e, p.visual);
    applyPieceSettings(w, e, p);
    return e;
}

ObjectId placePlanAll(World& w, const Terrain& t, const BuildPlan& turned, const std::vector<PlanRect>& rects, int x, int z, int owner,
                      BuildMaterial material) {
    const ObjectId anchor = placePlanFoundation(w, t, rects, x, z, owner, material);
    if (anchor == NO_OBJECT) return NO_OBJECT;
    // The foundation tiles just laid are Auto Placed Blueprints of stage 0
    for (const PlanRect& r : rects) {
        for (int tz = z + r.z0; tz <= z + r.z1; ++tz) {
            for (int tx = x + r.x0; tx <= x + r.x1; ++tx) {
                const ObjectId f = foundationAt(w, tx, tz);
                if (Blueprint* bp = f != NO_OBJECT ? w.get<Blueprint>(f) : nullptr) bp->autoPlaced = true;
            }
        }
    }
    // The props round the plan's box, found once for all its pieces and kept up as they are added (prop_index.h), and the claims once
    const std::vector<Claim> claims = claimsOf(w);
    std::vector<ObjectId> nearby;
    propsNear(w, (float)x + (float)turned.w * 0.5f, (float)z + (float)turned.d * 0.5f,
              (float)(turned.w + turned.d) * 0.5f + propIndex(w).widestReach + 1.0f, nearby);
    // Everything else as ghosts, a stage at a time, doors after the walls they go between (a door lies along them)
    const int stages = planStageCount(turned);
    for (int stage = 1; stage < stages; ++stage) {
        const std::vector<const PlanPiece*> pieces = planStagePieces(turned, stage);
        for (int pass = 0; pass < 2; ++pass) {
            for (const PlanPiece* p : pieces) {
                const PropInfo& info = propInfo(p->kind);
                if (info.foundation || info.door != (pass == 1)) continue;
                if (info.onFoundation) {
                    const int tx = x + (int)std::floor(p->x), tz = z + (int)std::floor(p->z);
                    const ObjectId ghost = placeGhostPiece(w, t, p->kind, tx, tz, owner, takesMaterial(p->kind) ? material : BuildMaterial::Wood,
                                                           p->level, info.stairs ? dirOfYaw(p->yaw) : 0, stage);
                    applyPieceSettings(w, ghost, *p);
                    if (ghost != NO_OBJECT) nearby.push_back(ghost);
                    continue;
                }
                // A prop that costs nothing is put down when its stage comes (npcBuilderSystem); one that costs is a ghost too. On the
                // ground it still needs room: nothing stands in its way as the game checks it now.
                if (info.materials <= 0.0) continue;
                if (p->level == 0 && checkBuildSpot(w, t, p->kind, (float)x + p->x, (float)z + p->z, 0, owner, &claims, 0.0f, &nearby) != BuildCheck::Ok) continue;
                const ObjectId e = placeCostedProp(w, t, p->kind, (float)x + p->x, (float)z + p->z, p->yaw, owner, p->level);
                if (e == NO_OBJECT) continue;
                nearby.push_back(e);
                if (Blueprint* bp = w.get<Blueprint>(e)) {
                    bp->autoPlaced = true;
                    bp->ghost = true;
                    bp->stage = stage;
                }
                if (!p->visual.plain()) w.add(e, p->visual);
                applyPieceSettings(w, e, *p);
            }
        }
    }
    return anchor;
}

bool planFoundationFits(World& w, const Terrain& t, const BuildPlan& plan, int x, int z, int owner) {
    return planFoundationFits(w, t, planFoundationRects(plan), x, z, owner);
}

bool planFoundationFits(World& w, const Terrain& t, const std::vector<PlanRect>& rects, int x, int z, int owner) {
    if (rects.empty()) return false;
    const PlanRect& r = rects.front();
    return checkFoundation(w, t, x + r.x0, z + r.z0, x + r.x1, z + r.z1, owner) == PieceCheck::Ok;
}

ObjectId placePlanFoundation(World& w, const Terrain& t, const BuildPlan& plan, int x, int z, int owner, BuildMaterial material) {
    return placePlanFoundation(w, t, planFoundationRects(plan), x, z, owner, material);
}

ObjectId placePlanFoundation(World& w, const Terrain& t, const std::vector<PlanRect>& rects, int x, int z, int owner, BuildMaterial material) {
    ObjectId first = NO_OBJECT;
    for (size_t i = 0; i < rects.size(); ++i) {
        const PlanRect& r = rects[i];
        if (checkFoundation(w, t, x + r.x0, z + r.z0, x + r.x1, z + r.z1, owner) != PieceCheck::Ok) {
            if (i == 0) return NO_OBJECT;   // without its biggest part there is no building to add to
            continue;
        }
        const ObjectId laid = placeFoundation(w, t, x + r.x0, z + r.z0, x + r.x1, z + r.z1, owner, material);
        if (first == NO_OBJECT) first = laid;
    }
    return first;
}

void placePlanInstant(World& w, Terrain& t, const BuildPlan& plan, int x, int z, int owner, BuildMaterial material) {
    const int stages = planStageCount(plan);
    for (int stage = 0; stage < stages; ++stage) {
        if (stage == 0) {
            placePlanFoundation(w, t, plan, x, z, owner, material);
        } else {
            // A piece that needs one before it (a wall for a floor's edge) is tried again after the rest
            std::vector<const PlanPiece*> todo = planStagePieces(plan, stage);
            for (int pass = 0; pass < 3 && !todo.empty(); ++pass) {
                std::vector<const PlanPiece*> again;
                for (const PlanPiece* p : todo) {
                    const BuildingMapMark mark = markBuildingMap(w);
                    const ObjectId laid = placePlanPiece(w, t, *p, x, z, owner, material);
                    if (laid == NO_OBJECT) again.push_back(p);
                    else addToBuildingMap(w, laid, mark);
                }
                finishAllBlueprints(w, t);
                todo.swap(again);
            }
        }
        finishAllBlueprints(w, t);
    }
}
