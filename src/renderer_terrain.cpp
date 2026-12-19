#include "renderer.h"
#include "frustum.h"
#include "surface_tiles.h"
#include "terrain_mesh.h"
#include "look.h"
#include "gl_util.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <future>
#include <string>
#include <vector>

namespace render_detail {
extern const char* const LIGHTS_GLSL;   // renderer_post.cpp: the moon and the fires near the camera
}

namespace {
const char* const kGroundVS = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(location = 2) in vec3 aCol;
uniform mat4 uViewProj;
uniform vec3 uEye;
uniform vec2 uOrigin;
out vec3 vNrm;
out vec3 vCol;
out float vDist;
out vec2 vXZ;
out vec3 vPos;
void main() {
    gl_Position = uViewProj * vec4(aPos, 1.0);
    vNrm = aNrm;
    vCol = aCol;
    vDist = distance(aPos, uEye);
    // Measured from a point near the camera, so the numbers stay small however far out on a big map it is
    vXZ = aPos.xz - uOrigin;
    vPos = aPos;
}
)GLSL";

// What the ground, the water and the clouds share: the noise picture, the varied look, and the clouds' shadows.
// Positions here are measured from uOrigin (a point near the camera), and every lookup has its shift worked out on the CPU
// in doubles, so nothing drifts or swims however big the map is.
const char* const kSurfaceCommon = R"GLSL(
uniform sampler2D uNoise;
uniform int uVaried;          // 1: tiles pushed by the slow macro noise, and the slow changes across the map
uniform int uSalt;            // from the world's seed
uniform vec3 uMacro;          // xy: shift, z: 1 / the size the slow changes repeat at
uniform float uCloudShadow;   // 0: no cloud shadows
uniform vec3 uShadowSun;      // towards the sun
uniform vec4 uCloudShift;     // xy: the lower layer's shift, zw: the upper's (they drift with the wind)
uniform vec2 uCloudScale;     // the size each layer repeats at
uniform vec2 uCloudHeight;
uniform vec2 uCloudOpacity;
uniform float uCloudCover;    // the noise above this is cloud
// Past this distance from the eye the ground's tile detail has faded out and isn't looked up at all
uniform float uDetailEnd;

// Whole-number hashing, so a cell gets the same value wherever it is looked up from
vec3 cellRandom(ivec2 c, int salt) {
    uvec3 v = uvec3(uint(c.x), uint(c.y), uint(salt)) * 1664525u + 1013904223u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    v ^= v >> 16u;
    v.x += v.y * v.z; v.y += v.z * v.x; v.z += v.x * v.y;
    return vec3(v >> 8u) * (1.0 / 16777216.0);
}

// A tile texel as a normal tilted in the world's x and z (back turns it from the tile's way round), its z, and its height
vec4 decodeTile(vec4 t, mat2 back) {
    return vec4(back * (t.rg * 2.0 - 1.0), t.b * 2.0 - 1.0, t.a);
}

// How far, in world units, the varied look pushes the tile from the plain grid, by the slow macro noise (see the surfaces)
const float VARY_WARP = 4.0;

vec4 macroAt(vec2 p) { return texture(uNoise, p * uMacro.z + uMacro.xy); }

float cloudAmount(float n) { return smoothstep(uCloudCover, uCloudCover + 0.18, n); }

// 1 in full sun, less under a cloud: the point on each layer between here and the sun
float cloudShade(vec2 p, float y) {
    if (uCloudShadow <= 0.0) return 1.0;
    vec2 slope = uShadowSun.xz / max(uShadowSun.y, 0.2);
    vec2 at0 = p + slope * (uCloudHeight.x - y);
    vec2 at1 = p + slope * (uCloudHeight.y - y);
    float c0 = cloudAmount(texture(uNoise, at0 / uCloudScale.x + uCloudShift.xy).r) * uCloudOpacity.x;
    float c1 = cloudAmount(texture(uNoise, at1 / uCloudScale.y + uCloudShift.zw).g) * uCloudOpacity.y;
    return 1.0 - uCloudShadow * (1.0 - (1.0 - c0) * (1.0 - c1));
}
)GLSL";

const char* const kGroundFS = R"GLSL(
uniform sampler2DArray uTile; // a layer for each kind of ground (GroundLayer in surface_tiles.h)
uniform vec2 uTileShift;      // tiles in a plain grid: where the grid falls
uniform float uTileSize;      // world units one tile covers
uniform vec3 uPatch;          // the patches of each kind of ground: xy shift, z 1 / the size their noise repeats at
uniform vec3 uRegion;         // the same for the wide regions: some lusher, some drier, some with few patches, some with many
uniform sampler2D uTiles;     // the chunk's tile colors, from uTilesOrigin (world tiles), with an apron past its edges
uniform vec2 uTilesOrigin;
uniform int uHasTiles;        // 0: the far ground, which has only its vertex colors
uniform vec4 uKindRamp;       // a test map's strip (x0, z0, x1, z1 in world tiles) where the kinds run evenly from first to last
                              // along x instead of by noise; x1 <= x0: none
uniform float uSeaY;
uniform float uDepthScale;
uniform vec3 uRockRgb;
uniform float uRockSlope;
uniform vec3 uSunDir;
uniform vec3 uSunLight;
uniform vec3 uAmbient;
uniform vec3 uUnderwater;
uniform vec3 uFogColor;
uniform float uFog;
uniform float uVoidCut;
uniform vec4 uHole;           // xy: a point; z, w: ground nearer than z or farther than w from it is not drawn (z 0: all of it is)
uniform vec3 uGroundTint;
uniform float uTintAmount;
uniform vec3 uEye;
in vec3 vNrm;
in vec3 vCol;
in float vDist;
in vec2 vXZ;
in vec3 vPos;
out vec4 fragColor;

// Families of ground (by the tile's color): grass, sand, snow, and everything else. Each has its kinds, as layers of uTile
// (GroundLayer in surface_tiles.h), lushest or softest first, four slots a family: the layer, how it tints the ground's color,
// and how its relief tints it (raised parts lighter by this much, hollows darker)
const float FAM_KINDS[4] = float[4](4.0, 2.0, 2.0, 1.0);
const float KIND_LAYER[16] = float[16](1.0, 0.0, 2.0, 3.0,   4.0, 5.0, 5.0, 5.0,   6.0, 7.0, 7.0, 7.0,   3.0, 3.0, 3.0, 3.0);
const vec3 KIND_TINT[16] = vec3[16](
    vec3(0.88, 1.04, 0.88), vec3(1.0), vec3(1.09, 1.01, 0.80), vec3(0.95, 0.77, 0.86),
    vec3(0.88, 0.87, 0.86), vec3(0.83, 0.81, 0.80), vec3(0.83, 0.81, 0.80), vec3(0.83, 0.81, 0.80),
    vec3(0.84, 0.86, 0.89), vec3(0.81, 0.84, 0.89), vec3(0.81, 0.84, 0.89), vec3(0.81, 0.84, 0.89),
    vec3(1.0), vec3(1.0), vec3(1.0), vec3(1.0));
const vec3 KIND_RELIEF[16] = vec3[16](
    vec3(0.45, 0.62, 0.38), vec3(0.45, 0.62, 0.38), vec3(0.45, 0.6, 0.4), vec3(0.4, 0.36, 0.3),
    vec3(0.17, 0.16, 0.14), vec3(0.3, 0.28, 0.25), vec3(0.3, 0.28, 0.25), vec3(0.3, 0.28, 0.25),
    vec3(0.24, 0.21, 0.12), vec3(0.28, 0.25, 0.15), vec3(0.28, 0.25, 0.15), vec3(0.28, 0.25, 0.15),
    vec3(0.3, 0.3, 0.28), vec3(0.3, 0.3, 0.28), vec3(0.3, 0.3, 0.28), vec3(0.3, 0.3, 0.28));
const vec4 FLAT_TEXEL = vec4(0.5, 0.5, 1.0, 0.5);

// One family's look at this spot: the tile texel (read only if asked), and the slot of each of the two kinds it is between and
// how far it is to the second. Each spot is one kind, read once; only near an edge between kinds are both read, the taller
// blade, ripple or pebble of either winning, so the edge is ragged rather than a smooth fade.
vec4 familyTexel(int fam, float kinds, vec2 uv, vec2 gx, vec2 gy, bool readTile, out int slotA, out int slotB, out float toB) {
    float n = FAM_KINDS[fam];
    float c = clamp(kinds * n / 4.0 - 0.5, 0.0, n - 0.501);
    int k = int(c);
    float edge = fract(c) - 0.5;
    slotA = fam * 4 + k;
    slotB = fam * 4 + min(k + 1, int(n) - 1);
    toB = smoothstep(-0.04, 0.04, edge);
    if (!readTile) return FLAT_TEXEL;
    vec4 ta = textureGrad(uTile, vec3(uv, KIND_LAYER[slotA]), gx, gy);
    if (slotB == slotA || abs(edge) >= 0.15) {
        toB = edge > 0.0 && slotB != slotA ? 1.0 : 0.0;
        return toB > 0.5 ? textureGrad(uTile, vec3(uv, KIND_LAYER[slotB]), gx, gy) : ta;
    }
    vec4 tb = textureGrad(uTile, vec3(uv, KIND_LAYER[slotB]), gx, gy);
    toB = clamp((edge + (tb.a - ta.a) * 0.3) / 0.03 + 0.5, 0.0, 1.0);
    return mix(ta, tb, toB);
}

void main() {
    // Over a void, ground far below sea level isn't there. Where it stops wanders up and down smoothly, like a broken-off
    // underside, and the last pixel is blended into what is behind so the edge doesn't stair-step.
    if (uHole.z > 0.0) {
        float away = distance(vPos.xz, uHole.xy);
        if (away < uHole.z || away > uHole.w) discard;
    }
    vec2 dx = dFdx(vXZ), dy = dFdy(vXZ);
    float dYx = dFdx(vPos.y), dYy = dFdy(vPos.y);
    float cover = 1.0;
    float cutY = -1.0e9;
    if (uVoidCut > -1.0e5) {
        // 64 and 16 divide the 64-tile step uOrigin moves in, so the line doesn't jump when it moves
        float wide = texture(uNoise, vXZ / 64.0).b;
        float fine = texture(uNoise, vXZ / 16.0 + vec2(0.37, 0.61)).a;
        cutY = uVoidCut - 9.0 * wide - 4.0 * fine;
        float above = vPos.y - cutY;
        cover = clamp(above / max(fwidth(above), 1e-4) + 0.5, 0.0, 1.0);
        if (cover <= 0.0) discard;
    }
    // The fine grain fades out with distance so far ground does not shimmer.
    float grain = 1.0 - smoothstep(40.0, 220.0, vDist);

    // The face's own slope (the vertex normals are smoothed over several tiles, so a one-tile-wide wall gets an up-facing
    // one). Walls take the tile from the side rather than from above, so it isn't smeared down them.
    vec3 face = normalize(cross(vec3(dx.x, dYx, dx.y), vec3(dy.x, dYy, dy.y)));
    if (dot(face, uEye - vPos) < 0.0) face = -face;
    // The fourth power of each part, by squaring twice
    vec3 aw = face * face;
    aw *= aw;
    aw /= aw.x + aw.y + aw.z;
    float side = 1.0 - aw.y;

    // Ground detail from the tile: its normal tilts the lighting, and its height darkens the color a little
    vec4 t = vec4(0.0);
    float bumpBy = 0.35, shadeBy = 1.0;
    // Past uDetailEnd the grain is 0, so nothing the tile gives is seen and it isn't looked up
    bool detailed = vDist < uDetailEnd;
    // The slow macro noise, read once: it pushes the tile a little (so no stretch of ground repeats the same way) and
    // shades the ground
    vec4 m = uVaried == 1 ? macroAt(vXZ) : vec4(0.5);
    vec2 warp = uVaried == 1 ? (m.rg - 0.5) * 2.0 * VARY_WARP : vec2(0.0);
    // How much this is grass, by its color: grass is about as green as it is red and much less blue; sand is redder, snow bluer.
    // The tile's blades are grass: on other ground they are only a light grain.
    // The ground's color. A vertex takes one tile's color, so between two kinds of ground it would change along the tiles' grid in
    // stair steps. Instead the four tiles round the point (pushed about by noise, so the line wanders as it would in nature) each
    // count for the share of the point that their color covers: a tile alone in a corner of three others only wins close to its
    // own middle, so steps round off into curves (as marching squares would), and a straight edge stays straight. Each side keeps
    // its own color up to a narrow blend, widened with distance so it doesn't flicker.
    vec3 groundCol = vCol;
    if (uHasTiles == 1 && max(vCol.r, max(vCol.g, vCol.b)) > 0.0) {
        vec2 wander = (texture(uNoise, vXZ / 32.0 + vec2(0.31, 0.77)).rg - 0.5) * 1.4 +
                      (texture(uNoise, vXZ / 8.0 + vec2(0.53, 0.19)).ba - 0.5) * 0.5;
        vec2 q = vPos.xz + wander - uTilesOrigin - 0.5;
        vec2 cell = floor(q);
        vec2 f = q - cell;
        f = f * f * (3.0 - 2.0 * f);
        ivec2 b = clamp(ivec2(cell), ivec2(0), textureSize(uTiles, 0) - 2);
        vec3 c[4] = vec3[4](texelFetch(uTiles, b, 0).rgb, texelFetch(uTiles, b + ivec2(1, 0), 0).rgb,
                            texelFetch(uTiles, b + ivec2(0, 1), 0).rgb, texelFetch(uTiles, b + ivec2(1, 1), 0).rgb);
        float w[4] = float[4]((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
        float soft = clamp(max(fwidth(q.x), fwidth(q.y)), 0.0, 1.0);
        float sharp = mix(14.0, 2.0, smoothstep(0.05, 0.6, soft));
        vec3 sum = vec3(0.0);
        float total = 0.0;
        for (int i = 0; i < 4; ++i) {
            float share = 0.0;
            for (int j = 0; j < 4; ++j) {
                vec3 d = abs(c[i] - c[j]);
                share += max(d.r, max(d.g, d.b)) < 0.02 ? w[j] : 0.0;
            }
            float k = pow(share, sharp);
            sum += c[i] * k;
            total += k;
        }
        groundCol = sum / max(total, 1e-6);
    }
    float grassy = smoothstep(-0.03, 0.0, groundCol.g - groundCol.r) * (1.0 - smoothstep(0.7, 0.85, groundCol.b / max(groundCol.g, 1e-3)));
    // Snow is bright and as blue as it is green; sand bright, yellow and not green. The rest (rock, clay, gravel, dark soil) is
    // the fourth family.
    float lum = dot(groundCol, vec3(0.3, 0.5, 0.2));
    float blueness = groundCol.b / max(groundCol.g, 1e-3);
    float snowy = smoothstep(0.92, 0.99, blueness) * smoothstep(0.62, 0.75, lum);
    float sandy = (1.0 - grassy) * (1.0 - snowy) * smoothstep(0.50, 0.58, lum) * smoothstep(0.58, 0.64, blueness) *
                  (1.0 - smoothstep(0.84, 0.90, blueness));
    vec4 famW = vec4(grassy, sandy, snowy, max(1.0 - grassy - sandy - snowy, 0.0));
    int famA = 0;
    for (int i = 1; i < 4; ++i) if (famW[i] > famW[famA]) famA = i;
    int famB = famA == 0 ? 1 : 0;
    for (int i = 0; i < 4; ++i) if (i != famA && famW[i] > famW[famB]) famB = i;
    bumpBy *= mix(0.6, 1.0, max(grassy, max(sandy, snowy)));

    // Patches of different ground, as a map made of several kinds of tile: slow noise (two sizes, so they don't repeat, and a fine
    // one for ragged edges) runs each family from its lushest or softest kind to its barest (lush grass, grass, dry grass, dirt;
    // rippled sand, coarse sand; soft snow, crust). Wide regions much bigger than a patch lean the whole stretch one way and make
    // its patches fewer and bigger or more and smaller, so far off the ground isn't an even scatter of the same blobs.
    float kinds = 1.5;
    float fine = 0.5;
    if (uVaried == 1) {
        vec4 region = texture(uNoise, vXZ * uRegion.z + uRegion.xy);
        float patchNoise = texture(uNoise, vXZ * uPatch.z + uPatch.xy).r;
        fine = texture(uNoise, vXZ / 16.0 + vec2(0.13, 0.71)).a;
        // Where patches are many, the small noise counts for more; where few, the big one
        float many = smoothstep(0.3, 0.7, region.a);
        float mixed = mix(0.7 * m.b + 0.2 * patchNoise, 0.3 * m.b + 0.6 * patchNoise, many) + 0.1 * fine;
        float lean = (smoothstep(0.25, 0.75, region.g) - 0.5) * 2.6;
        kinds = clamp((mixed - 0.5) * mix(7.0, 13.0, many) + 1.5 + lean, 0.0, 4.0);
    }
    if (uKindRamp.z > uKindRamp.x && all(greaterThanEqual(vPos.xz, uKindRamp.xy)) && all(lessThan(vPos.xz, uKindRamp.zw))) {
        kinds = clamp(4.0 * (vPos.x - uKindRamp.x) / (uKindRamp.z - uKindRamp.x) + (fine - 0.5) * 0.25, 0.0, 4.0);
    }
    // Between two families (where the tile colors change) the line is made ragged by the fine noise, and the taller of the two
    // tiles wins near it, as between kinds
    float famEdge = famW[famB] - famW[famA] + (fine - 0.5) * 0.5;
    bool readTile = aw.y > 0.02 && detailed;
    vec2 uv = (vXZ + warp) / uTileSize + uTileShift;
    vec2 gx = dx / uTileSize, gy = dy / uTileSize;
    int slotA, slotB, slotC, slotD;
    float toB, toD;
    vec4 raw = familyTexel(famA, kinds, uv, gx, gy, readTile, slotA, slotB, toB);
    vec3 kindTint = mix(KIND_TINT[slotA], KIND_TINT[slotB], toB);
    vec3 relief = mix(KIND_RELIEF[slotA], KIND_RELIEF[slotB], toB);
    float toFamB = smoothstep(-0.04, 0.04, famEdge);
    float snowAmount = famA == 2 ? 1.0 : 0.0;
    if (famEdge > -0.15) {
        vec4 rawB = familyTexel(famB, kinds, uv, gx, gy, readTile, slotC, slotD, toD);
        if (readTile) toFamB = clamp((famEdge + (rawB.a - raw.a) * 0.3) / 0.04 + 0.5, 0.0, 1.0);
        raw = mix(raw, rawB, toFamB);
        kindTint = mix(kindTint, mix(KIND_TINT[slotC], KIND_TINT[slotD], toD), toFamB);
        relief = mix(relief, mix(KIND_RELIEF[slotC], KIND_RELIEF[slotD], toD), toFamB);
        snowAmount = mix(snowAmount, famB == 2 ? 1.0 : 0.0, toFamB);
    }
    if (readTile) {
        t = decodeTile(raw, mat2(1.0));
        t.xyw *= aw.y;
    }
    vec3 bump = vec3(t.x, 0.0, t.y);
    if (side > 0.02 && detailed) {
        // Facing along z: the tile laid on x and y. Facing along x: on z and y. Its tilt goes along the wall and up it.
        float vy = vPos.y / uTileSize;
        vec4 tz = decodeTile(textureGrad(uTile, vec3((vXZ.x + warp.x) / uTileSize + uTileShift.x, vy, 0.0),
                                         vec2(dx.x, dYx) / uTileSize, vec2(dy.x, dYy) / uTileSize), mat2(1.0));
        vec4 tx = decodeTile(textureGrad(uTile, vec3((vXZ.y + warp.y) / uTileSize + uTileShift.y, vy + 0.5, 0.0),
                                         vec2(dx.y, dYx) / uTileSize, vec2(dy.y, dYy) / uTileSize), mat2(1.0));
        bump += vec3(tz.x, tz.y, 0.0) * aw.z + vec3(0.0, tx.y, tx.x) * aw.x;
        t.w += tz.w * aw.z + tx.w * aw.x;
    }
    if (uVaried == 1) {
        // Slow changes across the map: some ground a little lighter or darker, some rougher or smoother
        shadeBy = mix(0.86, 1.12, m.b);
        bumpBy *= mix(0.55, 1.35, m.a);
    }
    bump *= grain;
    // On walls the face's own slope lights them, so they shade by which way they face
    vec3 nrm = normalize(vNrm);
    float wall = smoothstep(0.5, 0.9, side);
    vec3 nBase = nrm;
    if (wall > 0.0) nBase = normalize(mix(nrm, face, wall));
    vec3 n = normalize(nBase + bump * bumpBy);
    // uSunDir comes in already of length 1
    float diff = max(dot(n, uSunDir), 0.0) * cloudShade(vXZ, vPos.y);

    // Steep faces turn to bare rock.
    float steep = max(1.0 - clamp(nrm.y, 0.0, 1.0), smoothstep(0.6, 0.9, side));
    // Where it turns to rock wanders too, and the taller blades and pebbles reach a little further up
    float rock = smoothstep(uRockSlope, uRockSlope + 0.12, steep + (fine - 0.5) * 0.3 - (t.w - 0.45) * 0.12);
    vec3 base = mix(groundCol, uRockRgb, rock);
    float grey = dot(groundCol, vec3(0.333));
    base = mix(base, mix(grey * uGroundTint * 2.0, uRockRgb, rock), uTintAmount);
    base *= mix(vec3(1.0), kindTint, 1.0 - rock);
    if (max(vCol.r, max(vCol.g, vCol.b)) <= 0.0) base = vec3(0.0);   // no ground (the void, a walled-in map's curtain): black, steep or not
    // The tile's relief: raised parts (blades, ripple crests, pebbles) lighter, hollows darker, by each kind's own amount and
    // color. Centred on the tile's middle height, so the ground keeps the same brightness overall as the detail fades out with
    // distance.
    base *= 1.0 + grain * (1.0 - rock) * (t.w - 0.4) * relief;
    // Steep faces take more of the sky's light, so they read as rock rather than black. The moon lights what faces it, more
    // softly than the sun, and the fires near the camera light the ground round them.
    vec3 lit = base * shadeBy * mix(1.0, 0.85 + 0.3 * t.w, grain) *
               (uAmbient * (1.0 + 0.8 * steep) + uSunLight * diff + moonLight(n) * cloudShade(vXZ, vPos.y) + pointLights(vPos, n));
    // Snow glints: its tiny facets catch the sun towards the eye
    if (snowAmount > 0.0 && diff > 0.0) {
        vec3 toEye = normalize(uEye - vPos);
        float glint = pow(max(dot(n, normalize(uSunDir + toEye)), 0.0), 90.0);
        lit += uSunLight * glint * snowAmount * grain * (1.0 - rock) * 0.8;
    }
    // Lava (its ground color alone is that bright orange-red): it lights itself, molten yellow-orange with a dark crust drifting on it
    float lava = smoothstep(0.85, 0.92, groundCol.r) * (1.0 - smoothstep(0.12, 0.2, groundCol.b)) *
                 (1.0 - smoothstep(0.4, 0.5, groundCol.g / max(groundCol.r, 0.01))) * (1.0 - rock);
    if (lava > 0.0) {
        float n1 = texture(uNoise, vXZ / 8.0 + vec2(0.17, 0.61)).r, n2 = texture(uNoise, vXZ / 32.0 + vec2(0.71, 0.23)).g;
        float crust = smoothstep(0.40, 0.52, n1 * 0.6 + n2 * 0.4);
        vec3 molten = mix(vec3(0.85, 0.22, 0.03), vec3(1.0, 0.62, 0.14), smoothstep(0.38, 0.2, n1 * 0.6 + n2 * 0.4)) * 0.95;
        lit = mix(lit, mix(molten, lit * 0.25 + vec3(0.10, 0.03, 0.02), crust), lava);
    }

    // Under the sea, the water between the eye and the ground absorbs light and tints
    // it. The deeper the ground, the more of the water it has been seen through.
    // No ground (pure black, as a walled-in map's curtain) stays black: it isn't under any water
    float depth = max(uSeaY - vPos.y, 0.0) * uDepthScale;
    if (depth > 0.0 && max(vCol.r, max(vCol.g, vCol.b)) > 0.0) {
        float absorb = 1.0 - exp(-depth * 0.25);
        vec3 underwater = uUnderwater * (uAmbient + uSunLight * 0.5);
        lit = mix(lit, underwater, absorb);
    }
    // A void wall darkens towards where it stops, so the broken edge is a dim fringe rather than a hard line
    if (uVoidCut > -1.0e5) lit *= mix(0.18, 1.0, smoothstep(cutY, cutY + 10.0, vPos.y));

    float d = vDist * uFog * 0.004;
    float f = clamp(1.0 - exp(-d * d), 0.0, 1.0);
    fragColor = vec4(mix(lit, uFogColor, f), cover);
}
)GLSL";

const char* const kSeaVS = R"GLSL(
#version 330 core
uniform mat4 uViewProj;
uniform vec3 uCenter;
uniform float uHalf;
out vec3 vWorld;
const vec2 kCorner[6] = vec2[6](
    vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
    vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
void main() {
    vec2 c = kCorner[gl_VertexID];
    vec3 p = vec3(uCenter.x + c.x * uHalf, uCenter.y, uCenter.z + c.y * uHalf);
    vWorld = p;
    gl_Position = uViewProj * vec4(p, 1.0);
}
)GLSL";

const char* const kSeaFS = R"GLSL(
in vec3 vWorld;
uniform vec2 uOrigin;
uniform vec4 uTileShift;      // tiles in a plain grid: where each layer's grid falls
uniform vec2 uTileSizes;      // world units one tile of each layer covers
uniform vec3 uEye;
uniform vec3 uSunDir;
uniform vec3 uSunLight;
uniform vec3 uAmbient;
uniform vec3 uColor;
uniform vec3 uFogColor;
uniform float uFog;
uniform float uTime;
uniform float uOpacity;
uniform float uPattern;
uniform float uSpeed;
uniform float uFadeStart;
uniform float uFadeEnd;
uniform float uGlitter;
uniform float uGlow;
uniform float uMapSize;
uniform vec2 uFar;            // from x to y from the eye the ripples even out into the tile's average, and past y aren't looked up
uniform sampler2D uTile;
out vec4 fragColor;
void main() {
    if (uMapSize > 0.0 && (vWorld.x < 0.0 || vWorld.z < 0.0 || vWorld.x > uMapSize || vWorld.z > uMapSize)) discard;
    // Two drifting copies of the tile, at different scales and directions. Nothing here reflects the sky: the light only
    // changes the shading and the bright caustic bands.
    vec2 local = vWorld.xz - uOrigin;
    vec2 p = vWorld.xz;
    float tm = uTime * uSpeed;
    vec2 drift1 = vec2(tm * 0.20, tm * 0.13), drift2 = -vec2(tm * 0.102, tm * 0.15);
    vec2 dx = dFdx(local), dy = dFdy(local);
    float dist = distance(vWorld, uEye);
    // The varied look: two layers, each read once from the plain grid and pushed by the macro noise, the second the other
    // way. Far off, where a whole tile falls in a pixel or two, the ripples are the tile's average (its smallest mip).
    vec4 m = macroAt(local);
    float tone = uVaried == 1 ? mix(0.92, 1.08, m.b) : 1.0;
    vec2 warp = uVaried == 1 ? (m.rg - 0.5) * 2.0 * VARY_WARP : vec2(0.0);
    float evened = smoothstep(uFar.x, uFar.y, dist);
    vec4 t = vec4(0.0);
    if (evened < 1.0) {
        vec4 t1 = decodeTile(textureGrad(uTile, (local + drift1 + warp) / uTileSizes.x + uTileShift.xy, dx / uTileSizes.x, dy / uTileSizes.x), mat2(1.0));
        vec4 t2 = decodeTile(textureGrad(uTile, (local + drift2 - warp) / uTileSizes.y + uTileShift.zw, dx / uTileSizes.y, dy / uTileSizes.y), mat2(1.0));
        t = mix(t1, t2, 0.5);
    }
    if (evened > 0.0) t = mix(t, decodeTile(textureLod(uTile, vec2(0.5), 16.0), mat2(1.0)), evened);
    vec3 n = normalize(vec3(t.x * 1.4, 1.0, t.y * 1.4));
    vec3 sun = normalize(uSunDir);
    float shade = cloudShade(local, vWorld.y);
    float ndl = max(dot(n, sun), 0.0) * shade;

    // Caustic-like light play: thin bright bands along the height ridges, brightest
    // when the sun is high.
    float ridge = 1.0 - abs(2.0 * t.w - 1.0);
    float caustic = pow(ridge, 4.0) * max(sun.y, 0.0) * uPattern * shade;

    vec3 base = uColor * tone * (0.85 + 0.3 * t.w);
    vec3 lit = base * (uAmbient + uSunLight * ndl * 0.6) + uSunLight * caustic * 0.35;

    // Fairly see-through, a little more opaque where the ripples are high.
    float alpha = clamp((0.42 + 0.10 * t.w) * uOpacity, 0.0, 1.0);

    // Sun glint: a bright spot where the sun's reflection points at the eye. Only the
    // sun is reflected, never the sky, so the surface stays non-reflective.
    vec3 viewDir = normalize(uEye - vWorld);
    vec3 halfV = normalize(sun + viewDir);
    float glint = pow(max(dot(n, halfV), 0.0), 180.0) * max(sun.y, 0.0) * shade;
    lit += uSunLight * glint * 2.0 * uPattern;

    // Glow: the water gives its own light. Glitter: small points that flash at their own times, none of it reflecting anything.
    lit = mix(lit, base, uGlow);
    alpha = mix(alpha, 1.0, uGlow * 0.5);
    if (uGlitter > 0.0) {
        float near = 1.0 - smoothstep(60.0, 420.0, dist);
        for (int i = 0; i < 2; ++i) {
            float size = i == 0 ? 0.55 : 1.3;
            vec2 at = (p + (i == 0 ? vec2(tm * 0.3, tm * 0.2) : vec2(-tm * 0.2, tm * 0.25))) / size;
            vec2 cell = floor(at);
            float h = cellRandom(ivec2(cell), 11 + i).x;
            float round_ = smoothstep(0.5, 0.05, length(at - cell - 0.5));
            float flash = pow(0.5 + 0.5 * sin(uTime * (1.5 + 3.0 * h) + h * 300.0), 10.0);
            float sparkle = step(1.0 - 0.22 * uGlitter, h) * round_ * flash * mix(0.35, 1.0, near);
            lit += mix(uColor, vec3(1.0), 0.6) * sparkle * 2.2;
            alpha = max(alpha, sparkle);
        }
    }

    float d = dist * uFog * 0.004;
    float f = clamp(1.0 - exp(-d * d), 0.0, 1.0);

    // Far out the sea fades into the horizon color and becomes opaque, so the edge
    // of the drawn water is never visible and the sea looks endless.
    float far = smoothstep(uFadeStart, uFadeEnd, dist);
    vec3 col = mix(mix(lit, uFogColor, f), uFogColor, far);
    fragColor = vec4(col, mix(alpha, 1.0, far));
}
)GLSL";

// One layer of cloud: a flat sheet high over the map, drawn from the same noise as its shadows below
const char* const kCloudFS = R"GLSL(
in vec3 vWorld;
uniform vec2 uOrigin;
uniform vec3 uEye;
uniform int uLayer;           // 0 the lower layer (the noise's red), 1 the upper (green)
uniform vec3 uLit;            // the cloud's color in the light
uniform vec3 uFogColor;
uniform float uFog;
uniform float uFadeStart;     // from here out the clouds even out into a haze of their average cover...
uniform float uFadeEnd;
uniform float uEdge;          // ...and from here they thin away, so the sheet's edge never shows against the sky
out vec4 fragColor;
void main() {
    vec2 p = vWorld.xz - uOrigin;
    vec4 nz = texture(uNoise, p / uCloudScale[uLayer] + (uLayer == 0 ? uCloudShift.xy : uCloudShift.zw));
    float n = uLayer == 0 ? nz.r : nz.g;
    // The soft edge is never narrower than a pixel, so it can't crawl or stair-step
    float soft = max(0.18, 1.5 * fwidth(n));
    float amount = smoothstep(uCloudCover, uCloudCover + soft, n);
    // Thicker cloud is darker underneath
    float thick = smoothstep(uCloudCover, 1.0, n);
    vec3 col = uLit * mix(1.0, 0.62, thick);

    float dist = distance(vWorld, uEye);
    float flat_ = distance(vWorld.xz, uEye.xz);
    // Far off, many clouds fall in one pixel: they become an even haze of how much of the sky they cover
    amount = mix(amount, 0.30, smoothstep(uFadeStart, uFadeEnd, dist));
    amount *= 1.0 - smoothstep(uEdge * 0.55, uEdge, flat_);
    // Near the sheet itself (a high camera), it fades, so it never hides the ground
    amount *= smoothstep(15.0, 80.0, abs(vWorld.y - uEye.y));
    amount *= uCloudOpacity[uLayer];
    if (amount <= 0.002) discard;

    float d = dist * uFog * 0.004;
    float f = clamp(1.0 - exp(-d * d), 0.0, 1.0);
    fragColor = vec4(mix(col, uFogColor, f), amount);
}
)GLSL";

const char* const kFloorFS = R"GLSL(
#version 330 core
in vec3 vWorld;
uniform vec3 uEye;
uniform vec3 uAmbient;
uniform vec3 uSunLight;
uniform vec3 uUnderwater;
uniform vec3 uFogColor;
uniform float uFog;
uniform float uMapSize;
out vec4 fragColor;
void main() {
    if (uMapSize > 0.0 && (vWorld.x < 0.0 || vWorld.z < 0.0 || vWorld.x > uMapSize || vWorld.z > uMapSize)) discard;
    vec3 lit = uUnderwater * (uAmbient + uSunLight * 0.5);
    float d = distance(vWorld, uEye) * uFog * 0.004;
    float f = clamp(1.0 - exp(-d * d), 0.0, 1.0);
    fragColor = vec4(mix(lit, uFogColor, f), 1.0);
}
)GLSL";

constexpr float kWaterDrop = 0.05f;
constexpr float kVoidCutY = -5.0f;   // over a void (no water drawn), ground under this height is cut off (kGroundFS's uVoidCut)
constexpr float kWaterBiasSlope = 0.0f;
constexpr float kWaterBiasUnits = 4.0f;
constexpr float kFarPlane = CAMERA_FAR;
constexpr int MAX_BUILDS_PER_FRAME = 8;
// The coarse far ground lies under everything past this far from the point the camera turns about, so that wherever a chunk is not
// ready (not loaded yet, or not built yet) the far ground shows instead of a gap
constexpr float FAR_HOLE_TILES = 160.0f;

// The far ground is a window of the map that follows the camera (Renderer::updateFarWindow) when its corners can be closer together than one
// mesh of the whole map has them (Terrain::farFieldRes across it). They are as close as the window's FAR_WINDOW_CELLS can put them while it
// reaches one and a half view distances either way of the camera: a power of two, 4 tiles at the least. This is that distance, or 0 where one
// mesh of the whole map is as fine.
int farWindowSpacing(int mapSize, float viewDistance) {
    int spacing = 4;
    while ((float)spacing * (float)FAR_WINDOW_CELLS < 3.0f * viewDistance) spacing *= 2;
    const float whole = (float)mapSize / (float)(Terrain::farFieldRes(mapSize) - 1);
    return (float)spacing < whole ? spacing : 0;
}

bool chunkVisible(const FrustumPlanes& f, const ChunkBounds& b) {
    for (const auto& p : f.p) {
        const float px = p[0] >= 0.0f ? b.x1 : b.x0;
        const float py = p[1] >= 0.0f ? b.maxY : b.minY;
        const float pz = p[2] >= 0.0f ? b.z1 : b.z0;
        if (p[0] * px + p[1] * py + p[2] * pz + p[3] < 0.0f) return false;
    }
    return true;
}

// How the surfaces are laid, in world units
constexpr double GROUND_TILE = 8.0;
constexpr double WATER_TILE_1 = 10.0;
constexpr double WATER_TILE_2 = 6.0;
constexpr float GROUND_DETAIL_END = 220.0f;   // where kGroundFS's grain reaches 0
constexpr float WATER_EVEN_START = 600.0f, WATER_EVEN_END = 900.0f;
constexpr float NO_BAND = 1.0e9f;
constexpr double MACRO_SIZE = 173.0;      // the slow changes across the ground repeat this far apart
constexpr double PATCH_SIZE = 97.0;       // the second noise the patches of each kind of ground come from repeats this far apart
constexpr double REGION_SIZE = 1531.0;    // the wide regions that lean lusher or drier repeat this far apart
constexpr double ORIGIN_STEP = 64.0;      // the point positions are measured from moves with the camera in steps this big
// The two layers of cloud: how far each repeats, how high it floats, which way and how fast (world units a second) the
// wind takes it, and how solid it is
constexpr double CLOUD_SCALE[2] = { 1100.0, 1700.0 };
constexpr float CLOUD_HEIGHT[2] = { 260.0f, 380.0f };
constexpr double CLOUD_WIND[2][2] = { { 3.2, 1.4 }, { 5.5, -2.3 } };
constexpr float CLOUD_OPACITY[2] = { 0.85f, 0.55f };
constexpr float CLOUD_COVER = 0.52f;
constexpr float CLOUD_SHADOW = 0.45f;     // how much of the sun a full cloud takes

GLuint makeSurfaceTexture(const std::vector<uint8_t>& pixels, int side) {
    const GLuint tex = makeTexture2D(side, side, GL_RGBA8, GL_RGBA, pixels.data(), GL_LINEAR, GL_REPEAT);
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    // Ground and clouds seen at a low angle stay sharp without shimmering, where the card can
    if (GLEW_EXT_texture_filter_anisotropic) {
        GLfloat most = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &most);
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(most, 4.0f));
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return tex;
}

// The ground's tiles, one layer for each kind of ground: the map's own grass tile, then the others made from its seed
GLuint makeGroundTexture(const std::vector<uint8_t>& grass, uint32_t seed) {
    constexpr int S = SURFACE_TILE_SIZE;
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D_ARRAY, tex);
    glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_RGBA8, S, S, GROUND_LAYERS, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, 0, S, S, 1, GL_RGBA, GL_UNSIGNED_BYTE, grass.data());
    for (int layer = 1; layer < GROUND_LAYERS; ++layer) {
        const std::vector<uint8_t> pixels = groundLayerPixels((GroundLayer)layer, seed);
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, layer, S, S, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    }
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
    if (GLEW_EXT_texture_filter_anisotropic) {
        GLfloat most = 1.0f;
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &most);
        glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(most, 4.0f));
    }
    glBindTexture(GL_TEXTURE_2D_ARRAY, 0);
    return tex;
}

float SecondsSinceStart() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count();
}

double SecondsSinceStartExact() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// Where a lookup that repeats every size falls, from the origin: only the part past whole repeats, so it stays small
float wrapShift(double v, double size) {
    const double r = v / size;
    return (float)(r - std::floor(r));
}

std::string withCommon(const char* body) {
    return std::string("#version 330 core\n") + kSurfaceCommon + body;
}
}

void Renderer::SurfaceUniforms::find(GLuint prog) {
    origin = glGetUniformLocation(prog, "uOrigin");
    noise = glGetUniformLocation(prog, "uNoise");
    varied = glGetUniformLocation(prog, "uVaried");
    salt = glGetUniformLocation(prog, "uSalt");
    macro = glGetUniformLocation(prog, "uMacro");
    cloudShadow = glGetUniformLocation(prog, "uCloudShadow");
    shadowSun = glGetUniformLocation(prog, "uShadowSun");
    cloudShift = glGetUniformLocation(prog, "uCloudShift");
    cloudScale = glGetUniformLocation(prog, "uCloudScale");
    cloudHeight = glGetUniformLocation(prog, "uCloudHeight");
    cloudOpacity = glGetUniformLocation(prog, "uCloudOpacity");
    cloudCover = glGetUniformLocation(prog, "uCloudCover");
    bands = glGetUniformLocation(prog, "uDetailEnd");
}

// Binds the noise to texture unit 1 and leaves unit 0 active
void Renderer::setSurfaceUniforms(const SurfaceUniforms& u) const {
    const SurfaceFrame& F = surfaceFrame_;
    glUniform2f(u.origin, (float)F.originX, (float)F.originZ);
    glUniform1i(u.noise, 1);
    glUniform1i(u.varied, variedSurfaces_ ? 1 : 0);
    glUniform1i(u.salt, (int)(surfaceSeed_ & 0x7FFFFFFFu));
    glUniform3fv(u.macro, 1, F.macro);
    glUniform1f(u.cloudShadow, F.cloudShadow);
    glUniform3fv(u.shadowSun, 1, F.sun);
    glUniform4fv(u.cloudShift, 1, F.cloudShift);
    glUniform2fv(u.cloudScale, 1, F.cloudScale);
    glUniform2fv(u.cloudHeight, 1, F.cloudHeight);
    glUniform2fv(u.cloudOpacity, 1, F.cloudOpacity);
    glUniform1f(u.cloudCover, F.cloudCover);
    // The plain look: no ground texture at any distance, only each tile's own color
    glUniform1f(u.bands, plainUnits_ ? 0.0f : surfaceBands_ ? GROUND_DETAIL_END : NO_BAND);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, noiseTex_);
    glActiveTexture(GL_TEXTURE0);
}

void Renderer::updateSurfaceFrame(const Camera& cam, const SkyLight& sky) {
    SurfaceFrame& F = surfaceFrame_;
    float ex, ey, ez;
    cam.eye(ex, ey, ez);
    const double ox = std::floor((double)ex / ORIGIN_STEP) * ORIGIN_STEP;
    const double oz = std::floor((double)ez / ORIGIN_STEP) * ORIGIN_STEP;
    F.originX = ox;
    F.originZ = oz;
    F.groundShift[0] = wrapShift(ox, GROUND_TILE);
    F.groundShift[1] = wrapShift(oz, GROUND_TILE);
    F.waterShift[0] = wrapShift(ox, WATER_TILE_1);
    F.waterShift[1] = wrapShift(oz, WATER_TILE_1);
    F.waterShift[2] = wrapShift(ox, WATER_TILE_2);
    F.waterShift[3] = wrapShift(oz, WATER_TILE_2);
    F.macro[0] = wrapShift(ox, MACRO_SIZE);
    F.macro[1] = wrapShift(oz, MACRO_SIZE);
    F.macro[2] = (float)(1.0 / MACRO_SIZE);
    F.patch[0] = wrapShift(ox, PATCH_SIZE);
    F.patch[1] = wrapShift(oz, PATCH_SIZE);
    F.patch[2] = (float)(1.0 / PATCH_SIZE);
    F.region[0] = wrapShift(ox, REGION_SIZE);
    F.region[1] = wrapShift(oz, REGION_SIZE);
    F.region[2] = (float)(1.0 / REGION_SIZE);

    const double now = cloudClock_;
    for (int k = 0; k < 2; ++k) {
        F.cloudShift[2 * k] = wrapShift(ox - CLOUD_WIND[k][0] * now, CLOUD_SCALE[k]);
        F.cloudShift[2 * k + 1] = wrapShift(oz - CLOUD_WIND[k][1] * now, CLOUD_SCALE[k]);
        F.cloudScale[k] = (float)CLOUD_SCALE[k];
        F.cloudHeight[k] = CLOUD_HEIGHT[k];
        F.cloudOpacity[k] = CLOUD_OPACITY[k];
    }
    F.cloudCover = CLOUD_COVER;
    const bool themeClouds = !hasTheme_ || theme_.cloudsShown != 0;
    F.clouds = cloudsOn_ && themeClouds && noiseTex_ != 0;
    const float sunUp = std::clamp((sky.sunDir.y - 0.05f) / 0.30f, 0.0f, 1.0f);
    F.cloudShadow = cloudShadowsOn_ && themeClouds && noiseTex_ != 0 ? CLOUD_SHADOW * sunUp * sunUp * (3.0f - 2.0f * sunUp) : 0.0f;
    F.sun[0] = sky.sunDir.x;
    F.sun[1] = sky.sunDir.y;
    F.sun[2] = sky.sunDir.z;
    const float up = std::max(sky.sunDir.y, 0.0f);
    const float lit[3] = { sky.ambientLight.x * 1.4f + sky.sunLight.x * 0.85f * up + 0.04f,
                           sky.ambientLight.y * 1.4f + sky.sunLight.y * 0.85f * up + 0.04f,
                           sky.ambientLight.z * 1.4f + sky.sunLight.z * 0.85f * up + 0.04f };
    for (int i = 0; i < 3; ++i) F.cloudLit[i] = std::min(lit[i], 1.0f);
    F.fogColor[0] = sky.fogColor.x;
    F.fogColor[1] = sky.fogColor.y;
    F.fogColor[2] = sky.fogColor.z;
    F.fog = sky.fog;
}

void Renderer::drawClouds(const Camera& cam) {
    const SurfaceFrame& F = surfaceFrame_;
    if (!F.clouds || !cloudShader_.prog) return;
    float ex, ey, ez;
    cam.eye(ex, ey, ez);
    passTimerBegin(cloudTimer_);
    glUseProgram(cloudShader_.prog);
    setSurfaceUniforms(cloudShader_.common);
    glUniformMatrix4fv(cloudShader_.viewProj, 1, GL_FALSE, viewProj_.m);
    glUniform1f(cloudShader_.half, kFarPlane * 1.2f);
    glUniform3f(cloudShader_.eye, ex, ey, ez);
    glUniform3fv(cloudShader_.lit, 1, F.cloudLit);
    glUniform3fv(cloudShader_.fogColor, 1, F.fogColor);
    glUniform1f(cloudShader_.fog, F.fog);
    glUniform1f(cloudShader_.fadeStart, 1500.0f);
    glUniform1f(cloudShader_.fadeEnd, 4500.0f);
    glUniform1f(cloudShader_.edge, kFarPlane * 1.15f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glBindVertexArray(emptyVao_);
    // The upper layer first: from below, it is the farther one
    for (int layer = 1; layer >= 0; --layer) {
        glUniform1i(cloudShader_.layer, layer);
        glUniform3f(cloudShader_.center, ex, F.cloudHeight[layer], ez);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    passTimerEnd(cloudTimer_);
}

// Times a pass on the graphics card. The answer comes a frame or more later, so a pass is only timed again once its last
// time has been read: nothing here ever waits for the card.
void Renderer::passTimerBegin(PassTimer& t) {
    if (!passTimersOn_ || t.running) return;
    if (!t.query) glGenQueries(1, &t.query);
    if (t.waiting) {
        GLint ready = 0;
        glGetQueryObjectiv(t.query, GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready) return;
        GLuint64 ns = 0;
        glGetQueryObjectui64v(t.query, GL_QUERY_RESULT, &ns);
        const float ms = (float)((double)ns / 1.0e6);
        t.ms = t.ms <= 0.0f ? ms : t.ms + (ms - t.ms) * 0.1f;
        t.waiting = false;
    }
    glBeginQuery(GL_TIME_ELAPSED, t.query);
    t.running = true;
}

void Renderer::passTimerEnd(PassTimer& t) {
    if (!t.running) return;
    glEndQuery(GL_TIME_ELAPSED);
    t.running = false;
    t.waiting = true;
}

std::string Renderer::surfaceBandsText() const {
    char text[160];
    if (!surfaceBands_) return "distance bands off (detail at every distance)";
    const float range = (float)std::max(detailRange_, 0);
    (void)range;
    std::snprintf(text, sizeof text, "varied ground and water: one lookup each, ground detail to %.0f, water ripples even out %.0f-%.0f",
                  GROUND_DETAIL_END, WATER_EVEN_START, WATER_EVEN_END);
    return text;
}

bool Renderer::initTerrainGl() {
    const std::string groundFs = std::string(render_detail::LIGHTS_GLSL) + kGroundFS;
    groundShader_.prog = linkProgram("terrain", kGroundVS, withCommon(groundFs.c_str()).c_str());
    if (!groundShader_.prog) return false;
    GLuint g = groundShader_.prog;
    groundShader_.common.find(g);
    groundShader_.tileShift = glGetUniformLocation(g, "uTileShift");
    groundShader_.tileSize = glGetUniformLocation(g, "uTileSize");
    groundShader_.patch = glGetUniformLocation(g, "uPatch");
    groundShader_.region = glGetUniformLocation(g, "uRegion");
    groundShader_.kindRamp = glGetUniformLocation(g, "uKindRamp");
    groundShader_.tiles = glGetUniformLocation(g, "uTiles");
    groundShader_.tilesOrigin = glGetUniformLocation(g, "uTilesOrigin");
    groundShader_.hasTiles = glGetUniformLocation(g, "uHasTiles");
    groundShader_.viewProj = glGetUniformLocation(g, "uViewProj");
    groundShader_.eye = glGetUniformLocation(g, "uEye");
    groundShader_.seaY = glGetUniformLocation(g, "uSeaY");
    groundShader_.depthScale = glGetUniformLocation(g, "uDepthScale");
    groundShader_.rockRgb = glGetUniformLocation(g, "uRockRgb");
    groundShader_.rockSlope = glGetUniformLocation(g, "uRockSlope");
    groundShader_.sunDir = glGetUniformLocation(g, "uSunDir");
    groundShader_.sunLight = glGetUniformLocation(g, "uSunLight");
    groundShader_.ambient = glGetUniformLocation(g, "uAmbient");
    groundShader_.underwater = glGetUniformLocation(g, "uUnderwater");
    groundShader_.fogColor = glGetUniformLocation(g, "uFogColor");
    groundShader_.fog = glGetUniformLocation(g, "uFog");
    groundShader_.tile = glGetUniformLocation(g, "uTile");
    groundShader_.voidCut = glGetUniformLocation(g, "uVoidCut");
    groundShader_.hole = glGetUniformLocation(g, "uHole");
    groundShader_.groundTint = glGetUniformLocation(g, "uGroundTint");
    groundShader_.tintAmount = glGetUniformLocation(g, "uTintAmount");

    seaShader_.prog = linkProgram("sea", kSeaVS, withCommon(kSeaFS).c_str());
    if (!seaShader_.prog) return false;
    GLuint s = seaShader_.prog;
    seaShader_.common.find(s);
    seaShader_.tileShift = glGetUniformLocation(s, "uTileShift");
    seaShader_.tileSizes = glGetUniformLocation(s, "uTileSizes");
    seaShader_.evenOut = glGetUniformLocation(s, "uFar");
    seaShader_.viewProj = glGetUniformLocation(s, "uViewProj");
    seaShader_.center = glGetUniformLocation(s, "uCenter");
    seaShader_.half = glGetUniformLocation(s, "uHalf");
    seaShader_.eye = glGetUniformLocation(s, "uEye");
    seaShader_.sunDir = glGetUniformLocation(s, "uSunDir");
    seaShader_.sunLight = glGetUniformLocation(s, "uSunLight");
    seaShader_.ambient = glGetUniformLocation(s, "uAmbient");
    seaShader_.color = glGetUniformLocation(s, "uColor");
    seaShader_.fogColor = glGetUniformLocation(s, "uFogColor");
    seaShader_.fog = glGetUniformLocation(s, "uFog");
    seaShader_.time = glGetUniformLocation(s, "uTime");
    seaShader_.opacity = glGetUniformLocation(s, "uOpacity");
    seaShader_.pattern = glGetUniformLocation(s, "uPattern");
    seaShader_.speed = glGetUniformLocation(s, "uSpeed");
    seaShader_.fadeStart = glGetUniformLocation(s, "uFadeStart");
    seaShader_.fadeEnd = glGetUniformLocation(s, "uFadeEnd");
    seaShader_.tile = glGetUniformLocation(s, "uTile");
    seaShader_.glitter = glGetUniformLocation(s, "uGlitter");
    seaShader_.glow = glGetUniformLocation(s, "uGlow");
    seaShader_.mapSize = glGetUniformLocation(s, "uMapSize");

    floorShader_.prog = linkProgram("seabed", kSeaVS, kFloorFS);
    if (!floorShader_.prog) return false;
    GLuint f = floorShader_.prog;
    floorShader_.viewProj = glGetUniformLocation(f, "uViewProj");
    floorShader_.center = glGetUniformLocation(f, "uCenter");
    floorShader_.half = glGetUniformLocation(f, "uHalf");
    floorShader_.eye = glGetUniformLocation(f, "uEye");
    floorShader_.ambient = glGetUniformLocation(f, "uAmbient");
    floorShader_.sunLight = glGetUniformLocation(f, "uSunLight");
    floorShader_.underwater = glGetUniformLocation(f, "uUnderwater");
    floorShader_.fogColor = glGetUniformLocation(f, "uFogColor");
    floorShader_.fog = glGetUniformLocation(f, "uFog");
    floorShader_.mapSize = glGetUniformLocation(f, "uMapSize");

    cloudShader_.prog = linkProgram("clouds", kSeaVS, withCommon(kCloudFS).c_str());
    if (!cloudShader_.prog) return false;
    GLuint c = cloudShader_.prog;
    cloudShader_.common.find(c);
    cloudShader_.viewProj = glGetUniformLocation(c, "uViewProj");
    cloudShader_.center = glGetUniformLocation(c, "uCenter");
    cloudShader_.half = glGetUniformLocation(c, "uHalf");
    cloudShader_.eye = glGetUniformLocation(c, "uEye");
    cloudShader_.layer = glGetUniformLocation(c, "uLayer");
    cloudShader_.lit = glGetUniformLocation(c, "uLit");
    cloudShader_.fogColor = glGetUniformLocation(c, "uFogColor");
    cloudShader_.fog = glGetUniformLocation(c, "uFog");
    cloudShader_.fadeStart = glGetUniformLocation(c, "uFadeStart");
    cloudShader_.fadeEnd = glGetUniformLocation(c, "uFadeEnd");
    cloudShader_.edge = glGetUniformLocation(c, "uEdge");

    glGenVertexArrays(1, &emptyVao_);
    return true;
}

void Renderer::releaseTerrainGl() {
    releaseTerrain();
    releaseScene();
    glDeleteProgram(groundShader_.prog);
    glDeleteProgram(seaShader_.prog);
    glDeleteProgram(floorShader_.prog);
    glDeleteProgram(cloudShader_.prog);
    glDeleteTextures(1, &groundTex_);
    glDeleteTextures(1, &seaTex_);
    glDeleteTextures(1, &noiseTex_);
    glDeleteVertexArrays(1, &emptyVao_);
    for (PassTimer* t : { &groundTimer_, &waterTimer_, &cloudTimer_, &modelTimer_, &fireTimer_, &uiTimer_ }) {
        if (t->query) glDeleteQueries(1, &t->query);
        *t = PassTimer{};
    }
    groundShader_ = TerrainShader{};
    seaShader_ = SeaShader{};
    floorShader_ = FloorShader{};
    cloudShader_ = CloudShader{};
    groundTex_ = seaTex_ = noiseTex_ = 0;
    emptyVao_ = 0;
    surfaceVersion_ = 0;
}

void Renderer::uploadSurfaceTiles(const Terrain& t) {
    glDeleteTextures(1, &groundTex_);
    glDeleteTextures(1, &seaTex_);
    groundTex_ = makeGroundTexture(t.surface().ground, t.surface().seed);
    seaTex_ = makeSurfaceTexture(t.surface().water, SURFACE_TILE_SIZE);
    // The noise is the same for the same seed, so it is only made again for a new one
    if (!noiseTex_ || surfaceSeed_ != t.surface().seed) {
        glDeleteTextures(1, &noiseTex_);
        surfaceSeed_ = t.surface().seed;
        noiseTex_ = makeSurfaceTexture(skyNoisePixels(surfaceSeed_), SKY_NOISE_SIZE);
    }
    surfaceVersion_ = t.surfaceVersion();
}

void Renderer::releaseChunk(TerrainChunk& c) {
    if (c.tiles) glDeleteTextures(1, &c.tiles);
    if (c.ebo) glDeleteBuffers(1, &c.ebo);
    if (c.vbo) glDeleteBuffers(1, &c.vbo);
    if (c.vao) glDeleteVertexArrays(1, &c.vao);
    c = TerrainChunk{};
}

void Renderer::releaseFar() {
    if (farVao_) glDeleteVertexArrays(1, &farVao_);
    if (farVbo_) glDeleteBuffers(1, &farVbo_);
    if (farEbo_) glDeleteBuffers(1, &farEbo_);
    farVao_ = farVbo_ = farEbo_ = 0;
    farIndexCount_ = 0;
    farFor_ = nullptr;
    farWindowHeld_ = FarWindow{};
    farPatches_.clear();
}

float Renderer::farWaterLevel(const Terrain& t) const {
    const bool hasWater = !hasTheme_ || theme_.waterShown;
    return hasWater ? -kWaterDrop * t.heightScale() : kVoidCutY + 0.1f;
}

// A far ground mesh goes to the card
void Renderer::uploadFarMesh(const FarMesh& mesh, float waterY) {
    releaseFar();
    farWaterY_ = waterY;
    farPatches_ = mesh.patches;
    glGenVertexArrays(1, &farVao_);
    glGenBuffers(1, &farVbo_);
    glGenBuffers(1, &farEbo_);
    glBindVertexArray(farVao_);
    glBindBuffer(GL_ARRAY_BUFFER, farVbo_);
    const GLsizei stride = sizeof(TerrainVertex);
    glBufferData(GL_ARRAY_BUFFER, mesh.verts.size() * sizeof(TerrainVertex), mesh.verts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, farEbo_);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh.idx.size() * sizeof(uint32_t), mesh.idx.data(), GL_STATIC_DRAW);
    glBindVertexArray(0);
    farIndexCount_ = (GLsizei)mesh.idx.size();
}

// The coarse ground of the whole world as one mesh, set a little below where it really is (what is near is drawn over it by the chunks)
void Renderer::buildFar(const Terrain::FarField& f, const Terrain& t) {
    const float waterY = farWaterLevel(t);
    uploadFarMesh(buildFarMesh(f.heights, f.rgb, f.res, f.spacing, 0.0f, 0.0f, t.heightScale(), 0, waterY), waterY);
    farFor_ = &f;
}

// Stops the window being made, if one is, and waits for it to stop
void Renderer::cancelFarWindow() {
    if (farWindowCancel_) *farWindowCancel_ = true;
    if (farWindowJob_.valid()) farWindowJob_.wait();
    farWindowJob_ = {};
    farWindowCancel_.reset();
}

// A window of the far ground, centred on the camera's focus, is asked of the map's source and made into a mesh on another thread. Its
// corners are on the map's lattice of every spacing tiles, and it is centred on a patch's width, so a new window's ground is the old one's
// where they overlap.
void Renderer::startFarWindow(const Terrain& t, const Camera& cam, int spacing) {
    const int patch = FAR_PATCH_CELLS * spacing, half = FAR_WINDOW_CELLS / 2 * spacing;
    FarWindow want;
    want.spacing = spacing;
    want.originX = (int)std::lround(cam.focusX / (float)patch) * patch - half;
    want.originZ = (int)std::lround(cam.focusZ / (float)patch) * patch - half;
    farWindowCancel_ = std::make_shared<std::atomic<bool>>(false);
    farWindowJob_ = std::async(std::launch::async, [source = t.source(), want, hs = t.heightScale(), size = t.size(), waterY = farWaterLevel(t),
                                                    cancel = farWindowCancel_]() -> std::shared_ptr<FarWindowMesh> {
        std::vector<float> heights;
        std::vector<uint8_t> rgb;
        if (!source->farFieldWindow(want.originX, want.originZ, want.spacing, FAR_WINDOW_CELLS + 1, heights, rgb, *cancel)) return nullptr;
        auto made = std::make_shared<FarWindowMesh>();
        made->window = want;
        made->waterY = waterY;
        made->mesh = buildFarMesh(heights, rgb, FAR_WINDOW_CELLS + 1, (float)want.spacing, (float)want.originX, (float)want.originZ, hs, size, waterY);
        return made;
    });
}

bool Renderer::updateFarWindow(const Terrain& t, const Camera& cam, int spacing) {
    if (farFor_) releaseFar();   // the whole map's mesh is no use here
    // A window that is ready goes to the card
    if (farWindowJob_.valid() && farWindowJob_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const std::shared_ptr<FarWindowMesh> made = farWindowJob_.get();
        farWindowJob_ = {};
        farWindowCancel_.reset();
        if (made) {
            uploadFarMesh(made->mesh, made->waterY);
            farWindowHeld_ = made->window;
        } else {
            farWindowFailed_ = true;
        }
    }
    if (!farWindowJob_.valid() && !farWindowFailed_) {
        // The held window is asked for again when its corners should be another distance apart, when the water it was made for has moved (the
        // map's theme was changed), or once the focus has drifted half as far as it can before the view distance would reach past the window
        bool fine = farWindowHeld_.spacing == spacing && farWaterY_ == farWaterLevel(t);
        if (fine) {
            const float half = (float)(FAR_WINDOW_CELLS / 2 * spacing);
            const float drift = std::max(std::fabs(cam.focusX - ((float)farWindowHeld_.originX + half)),
                                         std::fabs(cam.focusZ - ((float)farWindowHeld_.originZ + half)));
            fine = drift <= std::max(0.0f, half - (float)viewDistance_) * 0.5f;
        }
        if (!fine) startFarWindow(t, cam, spacing);
    }
    return farVao_ != 0 && farWindowHeld_.spacing != 0;
}

void Renderer::releaseTerrain() {
    cancelFarWindow();
    farWindowFailed_ = false;
    releaseFar();
    for (auto& entry : chunks_) releaseChunk(entry.second);
    chunks_.clear();
    terrainSize_ = 0;
    chunksPerSide_ = 0;
}

void Renderer::setMapTheme(const MapTheme& theme) {
    hasTheme_ = true;
    theme_ = theme;
    themeLook_ = themeLook(theme);
    themeSky_ = themeSkyColors(theme);
    // The sky is baked into six 1024 x 1024 pictures: once one exists, a run of edits (a slider dragged) bakes it a few times
    // a second, not on every one
    if (skyCube_ && !skyBakeWanted_) skyBakeNotBefore_ = SDL_GetTicks() + 250;
    skyBakeWanted_ = true;
}

void Renderer::uploadTerrain(const Terrain& t) {
    releaseTerrain();
    unitFacing_.clear();
    if (overviewTex_) {
        glDeleteTextures(1, &overviewTex_);
        overviewTex_ = 0;
    }
    overviewSize_ = 0.0f;
    const std::shared_ptr<const ChunkSource> source = t.source();
    hasTheme_ = source->theme() != nullptr;
    weatherSnap_ = true;
    seaBounded_ = source->walledIn();
    if (hasTheme_) setMapTheme(*source->theme());
    overview_.start(t.size(), [source](int cx, int cz, ChunkData& c) { return source->fill(cx, cz, c); },
                    [source](int px, std::vector<uint8_t>& rgba, const std::atomic<bool>& cancel) { return source->picture(px, rgba, cancel); },
                    t.streamed());
    terrainSize_ = t.size();
    chunksPerSide_ = t.chunksPerSide();
}

void Renderer::buildChunk(const Terrain& t, const ChunkData& c, int id, int step, const int* nbStep) {
    TerrainChunk& slot = chunks_[id];
    if (!slot.vao) {
        // New here: the chunks round it took their tile colors' aprons without it, so they are made again
        const int ncx = id % chunksPerSide_, ncz = id / chunksPerSide_;
        for (const int other : { ncx > 0 ? id - 1 : -1, ncx < chunksPerSide_ - 1 ? id + 1 : -1, ncz > 0 ? id - chunksPerSide_ : -1,
                                 ncz < chunksPerSide_ - 1 ? id + chunksPerSide_ : -1 }) {
            if (other < 0) continue;
            if (auto it = chunks_.find(other); it != chunks_.end() && it->second.vao) it->second.stale = true;
        }
        glGenVertexArrays(1, &slot.vao);
        glGenBuffers(1, &slot.vbo);
        glGenBuffers(1, &slot.ebo);
        glBindVertexArray(slot.vao);
        glBindBuffer(GL_ARRAY_BUFFER, slot.vbo);
        const GLsizei stride = sizeof(TerrainVertex);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void*)0);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void*)(3 * sizeof(float)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, stride, (void*)(6 * sizeof(float)));
        glEnableVertexAttribArray(2);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, slot.ebo);
        glBindVertexArray(0);
    }
    buildChunkMesh(t, c, step, chunkScratch_, nbStep);
    glBindVertexArray(slot.vao);
    glBindBuffer(GL_ARRAY_BUFFER, slot.vbo);
    glBufferData(GL_ARRAY_BUFFER, chunkScratch_.verts.size() * sizeof(TerrainVertex),
                 chunkScratch_.verts.data(), GL_DYNAMIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, slot.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, chunkScratch_.idx.size() * sizeof(uint32_t),
                 chunkScratch_.idx.data(), GL_DYNAMIC_DRAW);
    slot.indexCount = (GLsizei)chunkScratch_.idx.size();

    // The tile colors, with the apron taken from the neighbouring chunks where they are held (else this chunk's edge tiles again)
    constexpr int A = CHUNK_TILE_APRON, SIDE = CHUNK_TILES + 2 * A;
    static std::vector<uint8_t> tilePixels;
    tilePixels.assign((size_t)SIDE * SIDE * 4, 255);
    for (int j = 0; j < SIDE; ++j) {
        for (int i = 0; i < SIDE; ++i) {
            const int gx = c.cx * CHUNK_TILES + i - A, gz = c.cz * CHUNK_TILES + j - A;
            const int ncx = (int)std::floor((float)gx / CHUNK_TILES), ncz = (int)std::floor((float)gz / CHUNK_TILES);
            const ChunkData* from = (ncx == c.cx && ncz == c.cz) ? &c : t.chunkAt(ncx, ncz);
            int tx = gx - ncx * CHUNK_TILES, tz = gz - ncz * CHUNK_TILES;
            if (!from) {
                from = &c;
                tx = std::clamp(gx - c.cx * CHUNK_TILES, 0, CHUNK_TILES - 1);
                tz = std::clamp(gz - c.cz * CHUNK_TILES, 0, CHUNK_TILES - 1);
            }
            const float h = from->heights[(size_t)tz * CHUNK_CORNERS + tx];
            chunkTileColor(*from, tx, tz, h, &tilePixels[((size_t)j * SIDE + i) * 4]);
        }
    }
    if (!slot.tiles) {
        glGenTextures(1, &slot.tiles);
        glBindTexture(GL_TEXTURE_2D, slot.tiles);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    } else {
        glBindTexture(GL_TEXTURE_2D, slot.tiles);
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, SIDE, SIDE, 0, GL_RGBA, GL_UNSIGNED_BYTE, tilePixels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);

    slot.step = step;
    slot.stale = false;
    for (int k = 0; k < 4; ++k) slot.nbStep[k] = nbStep[k];
    glBindVertexArray(0);
}

// What the frame is lit by, worked out once before anything of the world is drawn: the weather as it is shown now, the light on the
// ground and the water (frameSky_), where the surfaces' tiles and the clouds fall (surfaceFrame_), and the light on props and units
// (worldTint_). The props and units are drawn before the ground, so this can't wait for drawTerrain.
void Renderer::prepareSurfaces(const Terrain& t, const Camera& cam) {
    if (t.size() != terrainSize_ || chunksPerSide_ == 0) uploadTerrain(t);
    if (t.surfaceVersion() != surfaceVersion_) uploadSurfaceTiles(t);

    {
        const double clockNow = SecondsSinceStartExact();
        const float dtW = (float)std::clamp(clockNow - weatherAt_, 0.0, 0.25);
        weatherAt_ = clockNow;
        const WeatherLook target = hasTheme_ ? weatherLookOf(theme_) : WeatherLook{};
        weatherShown_ = weatherSnap_ ? target : weatherApproach(weatherShown_, target, dtW / 8.0f);
        weatherSnap_ = false;
        cloudClock_ += (double)dtW * (double)weatherShown_.wind;
    }
    Look shownLook = hasTheme_ ? themeLook_ : t.surface().look;
    applyWeather(shownLook, weatherShown_);
    frameSky_ = skyLightFor(shownLook, Vec3{ skySun_[0], skySun_[1], skySun_[2] });
    const SkyLight& sky = frameSky_;
    updateSurfaceFrame(cam, sky);
    // The light on what is drawn as a flat picture (the far trees, the beasts drawn as pictures, items on the ground): the sky's light on
    // something upright. The models are lit by the light itself (see the model shader), so this is not used on them.
    {
        const float up = std::max(sky.sunDir.y, 0.0f);
        const float moonUp = std::max(sky.moonDir.y, 0.0f) * 0.8f;
        const float reach[3] = { sky.ambientLight.x * 1.4f + sky.sunLight.x * up + sky.moonLight.x * moonUp,
                                 sky.ambientLight.y * 1.4f + sky.sunLight.y * up + sky.moonLight.y * moonUp,
                                 sky.ambientLight.z * 1.4f + sky.sunLight.z * up + sky.moonLight.z * moonUp };
        for (int i = 0; i < 3; ++i) worldTint_[i] = std::clamp(reach[i], 0.0f, 1.0f);
    }
}

// The ground, the sky where there is none, the sea floor and the water. prepareSurfaces has been called for the frame.
void Renderer::drawTerrain(const Terrain& t, const Camera& cam) {
    const SkyLight& sky = frameSky_;
    const SurfaceFrame& frame = surfaceFrame_;
    const bool hasWater = !hasTheme_ || theme_.waterShown;
    const float seaEnd = hasTheme_ && seaBounded_ ? (float)t.size() : 0.0f;
    const float hs = t.heightScale();
    const float seaY = 0.0f;
    const float waterY = seaY - kWaterDrop * hs;
    float ex, ey, ez;
    cam.eye(ex, ey, ez);

    glEnable(GL_DEPTH_TEST);

    passTimerBegin(groundTimer_);
    // Drawn in this order, so that the card skips the pixels a nearer thing has covered before it works them out: the ground (nearest
    // chunk first), then the sky where there is none, then the sea floor over the sky, then the water over it all.
    // Over a void the ground's edge blends into the sky behind it, so there the sky comes first (drawFrame).
    glUseProgram(groundShader_.prog);
    glUniformMatrix4fv(groundShader_.viewProj, 1, GL_FALSE, viewProj_.m);
    glUniform3f(groundShader_.eye, ex, ey, ez);
    {
        const float sunLen = std::sqrt(sky.sunDir.x * sky.sunDir.x + sky.sunDir.y * sky.sunDir.y + sky.sunDir.z * sky.sunDir.z);
        const float k = sunLen > 1e-6f ? 1.0f / sunLen : 1.0f;
        glUniform3f(groundShader_.sunDir, sky.sunDir.x * k, sky.sunDir.y * k, sky.sunDir.z * k);
    }
    glUniform3f(groundShader_.sunLight, sky.sunLight.x, sky.sunLight.y, sky.sunLight.z);
    glUniform3f(groundShader_.ambient, sky.ambientLight.x, sky.ambientLight.y, sky.ambientLight.z);
    setLightUniforms(groundShader_.prog);
    glUniform3f(groundShader_.underwater, sky.underwaterRgb.x, sky.underwaterRgb.y, sky.underwaterRgb.z);
    glUniform3f(groundShader_.fogColor, sky.fogColor.x, sky.fogColor.y, sky.fogColor.z);
    glUniform1f(groundShader_.fog, sky.fog);
    glUniform3f(groundShader_.rockRgb, sky.rockRgb.x, sky.rockRgb.y, sky.rockRgb.z);
    glUniform1f(groundShader_.rockSlope, sky.rockSlope);
    glUniform1f(groundShader_.seaY, seaY);
    glUniform1f(groundShader_.depthScale, hasWater ? 1.0f / hs : 0.0f);
    glUniform1f(groundShader_.voidCut, hasWater ? -1000000.0f : kVoidCutY);
    float groundTint[3] = { 1.0f, 1.0f, 1.0f };
    if (hasTheme_) themeRgb(theme_.groundTint, groundTint);
    glUniform3fv(groundShader_.groundTint, 1, groundTint);
    glUniform1f(groundShader_.tintAmount, hasTheme_ ? (float)theme_.groundTintAmount / 100.0f : 0.0f);
    setSurfaceUniforms(groundShader_.common);
    glUniform2fv(groundShader_.tileShift, 1, frame.groundShift);
    glUniform1f(groundShader_.tileSize, (float)GROUND_TILE);
    glUniform3fv(groundShader_.patch, 1, surfaceFrame_.patch);
    glUniform3fv(groundShader_.region, 1, surfaceFrame_.region);
    glUniform4fv(groundShader_.kindRamp, 1, kindRamp_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D_ARRAY, groundTex_);
    glUniform1i(groundShader_.tile, 0);

    // Over a void the ground's broken-off edge blends its last pixel into the sky behind it; everywhere else it's opaque
    const bool blendEdge = !hasWater;
    if (blendEdge) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }
    const FrustumPlanes planes = framePlanes(viewProj_);
    int builds = 0;
    static std::vector<std::pair<float, int>> drawOrder;   // distance from the eye, chunk
    drawOrder.clear();
    struct BuildWant {
        float focusDist2;
        int id, step;
        float dist;     // from the eye
        bool visible;   // in the frustum
    };
    static std::vector<BuildWant> toBuild;   // the chunks in range, to be made as they are wanted
    toBuild.clear();
    // A chunk that is let go gives its buffers back. The slots are only of chunks that have been held, so this looks at about as many as are.
    for (auto it = chunks_.begin(); it != chunks_.end();) {
        if (t.chunkAt(it->first % chunksPerSide_, it->first / chunksPerSide_)) {
            ++it;
            continue;
        }
        releaseChunk(it->second);
        it = chunks_.erase(it);
    }
    // Only the chunks that are held are looked at, so a frame costs what is held, whatever the map's size
    for (const int id : t.drawnChunks()) {
        const ChunkData* c = t.chunkAt(id % chunksPerSide_, id / chunksPerSide_);
        if (!c) continue;
        TerrainChunk& slot = chunks_[id];
        if (slot.version != c->version) {
            slot.version = c->version;
            slot.bounds = chunkBounds(t, *c);
            slot.stale = true;   // its old mesh is drawn until the new one is made, so an edit never leaves a hole
        }
        const bool visible = chunkVisible(planes, slot.bounds);

        const float mx = 0.5f * (slot.bounds.x0 + slot.bounds.x1);
        const float my = 0.5f * (slot.bounds.minY + slot.bounds.maxY);
        const float mz = 0.5f * (slot.bounds.z0 + slot.bounds.z1);
        // Past the view distance from the view's centre, a chunk is not drawn at all (the half diagonal keeps a chunk
        // that reaches into range)
        {
            const float reach = viewDistance_ + 0.5f * std::hypot(slot.bounds.x1 - slot.bounds.x0, slot.bounds.z1 - slot.bounds.z0);
            const float fx = mx - cam.focusX, fz = mz - cam.focusZ;
            if (fx * fx + fz * fz > reach * reach) continue;
        }
        const float dx = mx - ex, dy = my - ey, dz = mz - ez;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        int step = dist < LOD_NEAR_TILES ? 1 : dist < LOD_MID_TILES ? 2 : dist < LOD_FAR_TILES ? 4 : dist < LOD_FARTHEST_TILES ? 8 : dist < LOD_VAST_TILES ? 16 : 64;
        // A chunk keeps its level until it is clearly past the edge of it, so one near a limit does not change level (and have its
        // neighbours remade) on every small move of the camera
        {
            static const float limits[5] = { LOD_NEAR_TILES, LOD_MID_TILES, LOD_FAR_TILES, LOD_FARTHEST_TILES, LOD_VAST_TILES };
            static const int steps[6] = { 1, 2, 4, 8, 16, 64 };
            int now = -1;
            for (int k = 0; k < 6; ++k) {
                if (steps[k] == slot.step) now = k;
            }
            if (now >= 0 && steps[now] != step) {
                const float lo = now == 0 ? 0.0f : limits[now - 1] * 0.93f;
                const float hi = now == 5 ? 1.0e9f : limits[now] * 1.07f;
                if (dist >= lo && dist < hi) step = steps[now];
            }
        }

        // Every chunk in range is made ready, whether or not the camera is looking at it, nearest first to the point the camera
        // turns about, so that turning never waits on the ground
        const float fdx = mx - cam.focusX, fdz = mz - cam.focusZ;
        toBuild.push_back({ fdx * fdx + fdz * fdz, id, step, dist, visible });
    }
    std::sort(toBuild.begin(), toBuild.end(), [](const BuildWant& a, const BuildWant& b) { return a.focusDist2 < b.focusDist2; });
    for (const BuildWant& want : toBuild) {
        if (builds >= MAX_BUILDS_PER_FRAME) break;
        TerrainChunk& slot = chunks_[want.id];
        const ChunkData* c = t.chunkAt(want.id % chunksPerSide_, want.id / chunksPerSide_);
        if (!c) continue;
        const int cx = want.id % chunksPerSide_, cz = want.id / chunksPerSide_;
        // The level a neighbour is at (0: it has no mesh, or is not held)
        const auto stepOf = [&](int id) {
            const auto found = chunks_.find(id);
            return found == chunks_.end() ? 0 : found->second.step;
        };
        int nb[4] = { 0, 0, 0, 0 };
        if (cx > 0) nb[0] = stepOf(want.id - 1);
        if (cx < chunksPerSide_ - 1) nb[1] = stepOf(want.id + 1);
        if (cz > 0) nb[2] = stepOf(want.id - chunksPerSide_);
        if (cz < chunksPerSide_ - 1) nb[3] = stepOf(want.id + chunksPerSide_);
        if (!slot.stale && slot.step == want.step && std::memcmp(nb, slot.nbStep, sizeof nb) == 0) continue;
        buildChunk(t, *c, want.id, want.step, nb);
        ++builds;
    }
    // What is drawn is worked out after the chunks are made, so one made this frame is drawn this frame
    for (const BuildWant& want : toBuild) {
        if (want.visible && chunks_.at(want.id).step != 0) drawOrder.push_back({ want.dist, want.id });
    }
    // Over a void the ground blends, so it keeps the far-to-near order that needs; otherwise the nearest goes first
    if (blendEdge) std::sort(drawOrder.begin(), drawOrder.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    else std::sort(drawOrder.begin(), drawOrder.end());
    glUniform4f(groundShader_.hole, 0.0f, 0.0f, 0.0f, 0.0f);
    glUniform1i(groundShader_.tiles, 2);
    glUniform1i(groundShader_.hasTiles, 1);
    glActiveTexture(GL_TEXTURE2);
    for (const auto& [distance, id] : drawOrder) {
        const TerrainChunk& slot = chunks_.at(id);
        const int cx = id % chunksPerSide_, cz = id / chunksPerSide_;
        glBindTexture(GL_TEXTURE_2D, slot.tiles);
        glUniform2f(groundShader_.tilesOrigin, (float)(cx * CHUNK_TILES - CHUNK_TILE_APRON), (float)(cz * CHUNK_TILES - CHUNK_TILE_APRON));
        glBindVertexArray(slot.vao);
        glDrawElements(GL_TRIANGLES, slot.indexCount, GL_UNSIGNED_INT, nullptr);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(groundShader_.hasTiles, 0);
    // Past the chunks that are held, the coarse ground, from the edge of what is held out to the view distance: one mesh of the whole map, or a
    // window of it that follows the camera, whichever is finer (farWindowSpacing)
    if (t.streamed() && viewDistance_ > std::min(heldReach_, FAR_HOLE_TILES)) {
        bool haveFar = false;
        const int windowSpacing = farWindowSpacing(t.size(), (float)viewDistance_);
        if (windowSpacing > 0) {
            haveFar = updateFarWindow(t, cam, windowSpacing);
        } else {
            // The view distance is down to where the whole map's mesh is as fine as a window: one held or being made is let go
            if (farWindowHeld_.spacing != 0 || farWindowJob_.valid()) {
                cancelFarWindow();
                releaseFar();
            }
            if (const Terrain::FarField* far = t.farField(); far && far->res > 1) {
                if (farFor_ != far || farWaterY_ != farWaterLevel(t)) buildFar(*far, t);
                haveFar = farVao_ != 0;
            }
        }
        if (haveFar) {
            const float inner = std::min(heldReach_, FAR_HOLE_TILES), outer = (float)viewDistance_;
            glUniform4f(groundShader_.hole, cam.focusX, cam.focusZ, inner, outer);
            glBindVertexArray(farVao_);
            // Only the patches the shader would keep any of (in the ring from inner to outer round the focus) and that are in
            // view. Patches that follow one another in the index buffer go in one draw.
            GLsizei runFirst = 0, runCount = 0;
            auto flushRun = [&]() {
                if (runCount > 0) glDrawElements(GL_TRIANGLES, runCount, GL_UNSIGNED_INT, (void*)((size_t)runFirst * sizeof(uint32_t)));
                runCount = 0;
            };
            for (const FarPatch& p : farPatches_) {
                const float nearX = std::clamp(cam.focusX, p.x0, p.x1) - cam.focusX, nearZ = std::clamp(cam.focusZ, p.z0, p.z1) - cam.focusZ;
                const float farX = std::max(std::fabs(p.x0 - cam.focusX), std::fabs(p.x1 - cam.focusX));
                const float farZ = std::max(std::fabs(p.z0 - cam.focusZ), std::fabs(p.z1 - cam.focusZ));
                const bool wanted = nearX * nearX + nearZ * nearZ <= outer * outer && farX * farX + farZ * farZ >= inner * inner &&
                                    boxVisible(planes, p.x0, p.minY, p.z0, p.x1, p.maxY, p.z1);
                if (!wanted) {
                    flushRun();
                    continue;
                }
                if (runCount == 0) runFirst = p.first;
                runCount += p.count;
            }
            flushRun();
            glUniform4f(groundShader_.hole, 0.0f, 0.0f, 0.0f, 0.0f);
        }
    }
    glBindVertexArray(0);
    if (blendEdge) glDisable(GL_BLEND);
    if (hasWater) {
        // The sky fills what the ground left. The sea floor then goes over it where it reaches (it is a plane out past the far
        // plane, and writes no depth, as before); the ground's pixels fail its depth test before it works them out.
        if (skyLater_) {
            skyLater_();
            skyLater_ = nullptr;
        }
        glDepthMask(GL_FALSE);
        glUseProgram(floorShader_.prog);
        glUniformMatrix4fv(floorShader_.viewProj, 1, GL_FALSE, viewProj_.m);
        glUniform3f(floorShader_.eye, ex, ey, ez);
        glUniform3f(floorShader_.center, ex, t.floorY(), ez);
        glUniform1f(floorShader_.half, kFarPlane * 1.2f);
        glUniform3f(floorShader_.ambient, sky.ambientLight.x, sky.ambientLight.y, sky.ambientLight.z);
        glUniform3f(floorShader_.sunLight, sky.sunLight.x, sky.sunLight.y, sky.sunLight.z);
        glUniform3f(floorShader_.underwater, sky.underwaterRgb.x, sky.underwaterRgb.y, sky.underwaterRgb.z);
        glUniform3f(floorShader_.fogColor, sky.fogColor.x, sky.fogColor.y, sky.fogColor.z);
        glUniform1f(floorShader_.fog, sky.fog);
        glUniform1f(floorShader_.mapSize, seaEnd);
        glBindVertexArray(emptyVao_);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
        glDepthMask(GL_TRUE);
    }
    passTimerEnd(groundTimer_);
    if (!hasWater) return;

    passTimerBegin(waterTimer_);
    const float fadeEnd = kFarPlane * 0.9f;
    const float fadeStart = fadeEnd * 0.6f;
    glUseProgram(seaShader_.prog);
    glUniformMatrix4fv(seaShader_.viewProj, 1, GL_FALSE, viewProj_.m);
    glUniform3f(seaShader_.center, ex, waterY, ez);
    glUniform1f(seaShader_.half, kFarPlane * 1.2f);
    glUniform3f(seaShader_.eye, ex, ey, ez);
    glUniform3f(seaShader_.sunDir, sky.sunDir.x, sky.sunDir.y, sky.sunDir.z);
    glUniform3f(seaShader_.sunLight, sky.sunLight.x, sky.sunLight.y, sky.sunLight.z);
    glUniform3f(seaShader_.ambient, sky.ambientLight.x, sky.ambientLight.y, sky.ambientLight.z);
    glUniform3f(seaShader_.color, sky.waterRgb.x, sky.waterRgb.y, sky.waterRgb.z);
    glUniform3f(seaShader_.fogColor, sky.fogColor.x, sky.fogColor.y, sky.fogColor.z);
    glUniform1f(seaShader_.fog, sky.fog);
    glUniform1f(seaShader_.time, SecondsSinceStart());
    glUniform1f(seaShader_.opacity, sky.waterOpacity);
    glUniform1f(seaShader_.pattern, sky.waterPattern);
    glUniform1f(seaShader_.speed, sky.waterSpeed);
    glUniform1f(seaShader_.fadeStart, fadeStart);
    glUniform1f(seaShader_.fadeEnd, fadeEnd);
    glUniform1f(seaShader_.glitter, hasTheme_ ? (float)theme_.waterGlitter / 100.0f : 0.0f);
    glUniform1f(seaShader_.glow, hasTheme_ ? (float)theme_.waterGlow / 100.0f : 0.0f);
    glUniform1f(seaShader_.mapSize, seaEnd);
    if (plainUnits_) glUniform2f(seaShader_.evenOut, 0.0f, 0.01f);   // the plain look: no ripples, the tile's average
    else if (surfaceBands_) glUniform2f(seaShader_.evenOut, WATER_EVEN_START, WATER_EVEN_END);
    else glUniform2f(seaShader_.evenOut, NO_BAND, 2.0f * NO_BAND);
    setSurfaceUniforms(seaShader_.common);
    glUniform4fv(seaShader_.tileShift, 1, frame.waterShift);
    glUniform2f(seaShader_.tileSizes, (float)WATER_TILE_1, (float)WATER_TILE_2);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, seaTex_);
    glUniform1i(seaShader_.tile, 0);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(kWaterBiasSlope, kWaterBiasUnits);
    glBindVertexArray(emptyVao_);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
    passTimerEnd(waterTimer_);
}
