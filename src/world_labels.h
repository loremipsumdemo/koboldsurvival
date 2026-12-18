#pragma once
#include <string>
#include <vector>
#include "ecs.h"
#include "game_log.h"

constexpr float FLOAT_LIFE = 1.0f;

struct FloatingNumber {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    int amount = 0;
    Tint tint = Tint::Gray;
    float age = 0.0f;
};

constexpr float TRADE_LABEL_LIFE = 2.0f;
struct TradeLabel {
    ObjectId unit = NO_OBJECT;
    std::string text;
    float age = 0.0f;
    bool red = false;
};

// A puff at a spot: smoke (the Wandering Trader coming and going), a little dark smoke on something struck (a wall, door or Altar
// taking damage: at most one a HIT_SMOKE_GAP real seconds on each), or a Bomb's blast (fire, sparks, then smoke)
enum class PuffKind { Smoke, Hit, Blast };
constexpr float PUFF_LIFE = 1.4f;
constexpr float HIT_SMOKE_LIFE = 1.0f;
constexpr float HIT_SMOKE_GAP = 0.8f;
constexpr float BLAST_LIFE = 2.4f;
struct Puff {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float age = 0.0f;
    PuffKind kind = PuffKind::Smoke;
    ObjectId on = NO_OBJECT;   // a Hit puff: what was struck
    float scale = 1.0f;        // a Blast or Hit puff: how big (a Mega or Omega Bomb's are bigger, and last a little longer)
};
inline float puffLife(const Puff& p) {
    const float longer = 0.5f + 0.5f * p.scale;
    return p.kind == PuffKind::Hit ? HIT_SMOKE_LIFE * longer : p.kind == PuffKind::Blast ? BLAST_LIFE * longer : PUFF_LIFE;
}
void queuePuff(World& w, float x, float y, float z, PuffKind kind = PuffKind::Smoke, float scale = 1.0f);
// Dark smoke over something taking damage (a prop: its middle, a bit up), this big
void queueHitSmoke(World& w, ObjectId e, float scale = 1.0f);

void queueUnitLabel(World& w, ObjectId unit, const std::string& text, bool red = false);
void queueFloatingNumber(World& w, const FloatingNumber& number);
// Items moved from one inventory to another (a unit, a prop's storage, a blueprint): -items over from, +items over to.
// Either may be NO_OBJECT, for items that came from or went to nowhere (made, used up).
void queueItemMove(World& w, ObjectId from, ObjectId to, int item, int count);
std::string itemGainLabel(int count, const std::string& itemName);
std::string itemLossLabel(int count, const std::string& itemName);
std::string itemGainLabelFor(int count, int item);
std::string itemLossLabelFor(int count, int item);
