#include "model.h"
#include "pak.h"
#include "gl_util.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>

#define TINYGLTF_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE_WRITE
#include "tiny_gltf.h"

namespace {
struct Accessor {
    const unsigned char* data = nullptr;
    size_t count = 0;
    size_t stride = 0;
    int compType = 0;
};

bool getAccessor(const tinygltf::Model& g, int index, Accessor& out) {
    if (index < 0 || index >= (int)g.accessors.size()) return false;
    const tinygltf::Accessor& acc = g.accessors[index];
    if (acc.bufferView < 0 || acc.bufferView >= (int)g.bufferViews.size()) return false;
    const tinygltf::BufferView& bv = g.bufferViews[acc.bufferView];
    if (bv.buffer < 0 || bv.buffer >= (int)g.buffers.size()) return false;
    const tinygltf::Buffer& buf = g.buffers[bv.buffer];

    int comps = tinygltf::GetNumComponentsInType(acc.type);
    int bytes = tinygltf::GetComponentSizeInBytes(acc.componentType);
    out.data = buf.data.data() + bv.byteOffset + acc.byteOffset;
    out.count = acc.count;
    out.stride = bv.byteStride ? bv.byteStride : (size_t)(comps * bytes);
    out.compType = acc.componentType;
    return true;
}

GLuint readIndex(const Accessor& a, size_t i) {
    const unsigned char* p = a.data + i * a.stride;
    switch (a.compType) {
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: return *p;
    case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
        uint16_t v;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    default: {
        uint32_t v;
        std::memcpy(&v, p, sizeof(v));
        return v;
    }
    }
}
}

namespace {
struct LodMesh {
    std::vector<float> verts;   // 5 floats a vertex, as the model's own
    std::vector<float> skin;    // 8 floats a vertex (4 joints, 4 weights) for a skinned model, else empty
    std::vector<GLuint> indices;
    std::vector<DrawRange> draws;
};

// The mesh with its vertices merged by a grid of cells of this size. Two things keep its shape and its picture:
//  - a merged vertex is put at the average place of EVERYTHING in its cell, whichever texture patch or draw range the original
//    came from, so vertices that sat together on a seam still sit together and no crack opens between them;
//  - vertices are only merged if they lie in the same coarse patch (1/4 by 1/4) of their texture, and a merged vertex takes the
//    average texture position of those it merges, so the picture is not smeared across seams.
// A triangle left with fewer than three different corners is dropped. Each draw range (one texture) keeps its own triangles.
// A skinned model's merged vertex is moved by the joints that move what is in its cell (the four that weigh most there, the same for
// every merged vertex of the cell, so that those sitting together still move together): the coarse copy can be posed as the model is.
LodMesh clusterMesh(const std::vector<float>& verts, const std::vector<GLuint>& indices, const std::vector<DrawRange>& draws,
                    float cell, const float lo[3], const std::vector<float>* skin) {
    struct Sum {
        float x = 0, y = 0, z = 0;
        int n = 0;
        std::array<float, Skeleton::MAX_JOINTS> weight{};   // by joint, summed over the cell (a skinned model only)
    };
    auto cellOf = [&](float x, float low) {
        return (std::uint64_t)std::min(65535.0f, std::max(0.0f, std::floor((x - low) / cell)));
    };
    auto placeKey = [&](const float* p) { return cellOf(p[0], lo[0]) | cellOf(p[1], lo[1]) << 16 | cellOf(p[2], lo[2]) << 32; };
    // Where each cell's vertices average to, over every vertex any triangle uses
    std::unordered_map<std::uint64_t, Sum> places;
    std::vector<char> seen(verts.size() / 5, 0);
    for (const GLuint v : indices) {
        if (seen[v]) continue;
        seen[v] = 1;
        const float* p = &verts[(size_t)v * 5];
        Sum& s = places[placeKey(p)];
        s.x += p[0];
        s.y += p[1];
        s.z += p[2];
        ++s.n;
        if (skin) {
            const float* sk = &(*skin)[(size_t)v * 8];
            for (int c = 0; c < 4; ++c) {
                const int joint = (int)(sk[c] + 0.5f);
                if (joint >= 0 && joint < Skeleton::MAX_JOINTS) s.weight[(size_t)joint] += sk[4 + c];
            }
        }
    }
    // The four joints that weigh most in a cell, their weights adding up to one
    auto cellSkin = [](const Sum& s, float* sk) {
        std::array<float, Skeleton::MAX_JOINTS> left = s.weight;
        float sum = 0.0f;
        for (int c = 0; c < 4; ++c) {
            int best = 0;
            for (int j = 1; j < Skeleton::MAX_JOINTS; ++j) {
                if (left[(size_t)j] > left[(size_t)best]) best = j;
            }
            sk[c] = (float)best;
            sk[4 + c] = left[(size_t)best];
            sum += sk[4 + c];
            left[(size_t)best] = -1.0f;
        }
        if (sum > 1e-6f) {
            for (int c = 0; c < 4; ++c) sk[4 + c] /= sum;
        } else {
            sk[4] = 1.0f;
        }
    };
    LodMesh out;
    for (const DrawRange& d : draws) {
        struct Made { GLuint index = 0; float u = 0, v = 0; int n = 0; };
        std::unordered_map<std::uint64_t, Made> groups;   // by place cell and texture patch, in this draw range only
        std::vector<GLuint> mapped((size_t)d.indexCount);
        std::unordered_map<GLuint, GLuint> remap;         // original vertex to merged one
        for (GLsizei i = 0; i < d.indexCount; ++i) {
            const GLuint v = indices[(size_t)(d.firstIndex + i)];
            auto known = remap.find(v);
            if (known == remap.end()) {
                const float* p = &verts[(size_t)v * 5];
                const std::uint64_t patch = ((std::uint64_t)((int)std::floor(p[3] * 4.0f) & 0xFF) << 48) |
                                            ((std::uint64_t)((int)std::floor(p[4] * 4.0f) & 0xFF) << 56);
                Made& g = groups[placeKey(p) | patch];
                if (g.n == 0) {
                    const Sum& s = places[placeKey(p)];
                    g.index = (GLuint)(out.verts.size() / 5);
                    out.verts.insert(out.verts.end(), { s.x / (float)s.n, s.y / (float)s.n, s.z / (float)s.n, 0.0f, 0.0f });
                    if (skin) {
                        float sk[8] = {};
                        cellSkin(s, sk);
                        out.skin.insert(out.skin.end(), sk, sk + 8);
                    }
                }
                g.u += p[3];
                g.v += p[4];
                ++g.n;
                known = remap.emplace(v, g.index).first;
            }
            mapped[(size_t)i] = known->second;
        }
        for (const auto& kv : groups) {
            float* uv = &out.verts[(size_t)kv.second.index * 5 + 3];
            uv[0] = kv.second.u / (float)kv.second.n;
            uv[1] = kv.second.v / (float)kv.second.n;
        }
        DrawRange made{ d.texture, 0, (GLsizei)out.indices.size() };
        for (GLsizei i = 0; i + 2 < d.indexCount; i += 3) {
            const GLuint a = mapped[(size_t)i], b = mapped[(size_t)i + 1], c = mapped[(size_t)i + 2];
            if (a == b || b == c || a == c) continue;
            out.indices.insert(out.indices.end(), { a, b, c });
        }
        made.indexCount = (GLsizei)out.indices.size() - made.firstIndex;
        if (made.indexCount > 0) out.draws.push_back(made);
    }
    return out;
}

// The coarse copy with about this many triangles, by trying cell sizes (the count falls roughly with the square of the size)
bool makeLod(const std::vector<float>& verts, const std::vector<GLuint>& indices, const std::vector<DrawRange>& draws,
             const float lo[3], float diagonal, size_t target, LodMesh& out, const std::vector<float>* skin) {
    float cell = diagonal / std::sqrt((float)target) * 0.5f;
    out = clusterMesh(verts, indices, draws, cell, lo, skin);
    for (int pass = 0; pass < 3; ++pass) {
        const float n = (float)(out.indices.size() / 3);
        if (n > (float)target * 0.8f && n < (float)target * 1.25f) break;
        cell *= std::sqrt(std::max(n, 1.0f) / (float)target);
        out = clusterMesh(verts, indices, draws, cell, lo, skin);
    }
    return !out.indices.empty() && out.indices.size() * 10 < indices.size() * 9;
}

// Each vertex's normal: the faces it is a corner of, each counted by its area. A vertex already given one (given[v]) keeps it. Vertices
// a model shares between faces get a smooth normal; the generated props have each face's corners of their own, so theirs stay flat.
std::vector<float> vertexNormals(const std::vector<float>& verts, const std::vector<GLuint>& indices, const std::vector<float>* known,
                                 const std::vector<char>* given) {
    const size_t n = verts.size() / 5;
    std::vector<float> out(n * 3, 0.0f);
    for (size_t i = 0; i + 2 < indices.size(); i += 3) {
        const GLuint a = indices[i], b = indices[i + 1], c = indices[i + 2];
        if (a >= n || b >= n || c >= n) continue;
        const float* pa = &verts[(size_t)a * 5];
        const float* pb = &verts[(size_t)b * 5];
        const float* pc = &verts[(size_t)c * 5];
        const float e1[3] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
        const float e2[3] = { pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2] };
        const float f[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
        for (GLuint v : { a, b, c }) {
            for (int k = 0; k < 3; ++k) out[(size_t)v * 3 + (size_t)k] += f[k];
        }
    }
    for (size_t v = 0; v < n; ++v) {
        float* p = &out[v * 3];
        if (known && given && v < given->size() && (*given)[v]) {
            for (int k = 0; k < 3; ++k) p[k] = (*known)[v * 3 + (size_t)k];
        }
        const float len = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
        if (len > 1e-12f) {
            for (int k = 0; k < 3; ++k) p[k] /= len;
        } else {
            p[0] = p[2] = 0.0f;
            p[1] = 1.0f;
        }
    }
    return out;
}

GLuint uploadNormals(const std::vector<float>& normals) {
    GLuint vbo = 0;
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, normals.size() * sizeof(float), normals.data(), GL_STATIC_DRAW);
    return vbo;
}

void setLodLayout(GLuint vao, GLuint vbo, GLuint ebo) {
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
}
}

int Skeleton::clipNamed(const char* name) const {
    for (size_t i = 0; i < clips.size(); ++i) {
        if (clips[i].name == name) return (int)i;
    }
    return -1;
}

namespace {
void mulMat(const float* a, const float* b, float* out) {   // out = a * b, column-major
    float r[16];
    for (int c = 0; c < 4; ++c) {
        for (int row = 0; row < 4; ++row) {
            r[c * 4 + row] = a[0 * 4 + row] * b[c * 4 + 0] + a[1 * 4 + row] * b[c * 4 + 1] + a[2 * 4 + row] * b[c * 4 + 2] +
                             a[3 * 4 + row] * b[c * 4 + 3];
        }
    }
    std::memcpy(out, r, sizeof r);
}

void composeTRS(const float t[3], const float q[4], const float s[3], float* m) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    m[0] = (1 - 2 * (y * y + z * z)) * s[0];
    m[1] = (2 * (x * y + z * w)) * s[0];
    m[2] = (2 * (x * z - y * w)) * s[0];
    m[3] = 0;
    m[4] = (2 * (x * y - z * w)) * s[1];
    m[5] = (1 - 2 * (x * x + z * z)) * s[1];
    m[6] = (2 * (y * z + x * w)) * s[1];
    m[7] = 0;
    m[8] = (2 * (x * z + y * w)) * s[2];
    m[9] = (2 * (y * z - x * w)) * s[2];
    m[10] = (1 - 2 * (x * x + y * y)) * s[2];
    m[11] = 0;
    m[12] = t[0];
    m[13] = t[1];
    m[14] = t[2];
    m[15] = 1;
}

// One channel at a time, wrapped round the clip's length
void sampleChannel(const Skeleton::Channel& ch, float duration, float t, float* out) {
    const int n = ch.path == 1 ? 4 : 3;
    const size_t keys = ch.times.size();
    if (keys == 0) return;
    if (duration > 0.0f) t = t - std::floor(t / duration) * duration;
    if (keys == 1 || t <= ch.times.front()) {
        std::memcpy(out, ch.values.data(), sizeof(float) * (size_t)n);
        return;
    }
    if (t >= ch.times.back()) {
        std::memcpy(out, ch.values.data() + (keys - 1) * (size_t)n, sizeof(float) * (size_t)n);
        return;
    }
    const size_t hi = (size_t)(std::upper_bound(ch.times.begin(), ch.times.end(), t) - ch.times.begin());
    const size_t lo = hi - 1;
    const float span = ch.times[hi] - ch.times[lo];
    const float k = span > 1e-6f ? (t - ch.times[lo]) / span : 0.0f;
    const float* a = ch.values.data() + lo * (size_t)n;
    const float* b = ch.values.data() + hi * (size_t)n;
    float sign = 1.0f;
    if (n == 4 && a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f) sign = -1.0f;   // the short way round
    for (int i = 0; i < n; ++i) out[i] = a[i] + (b[i] * sign - a[i]) * k;
    if (n == 4) {
        const float len = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
        if (len > 1e-6f) for (int i = 0; i < 4; ++i) out[i] /= len;
    }
}

// Every joint's own place, turn and scale in a clip at a time (the rest pose where the clip does not move it)
void localPose(const Skeleton& s, int clip, float t, std::vector<float>& T, std::vector<float>& R, std::vector<float>& S) {
    T = s.restT;
    R = s.restR;
    S = s.restS;
    if (clip < 0 || clip >= (int)s.clips.size()) return;
    const Skeleton::Clip& c = s.clips[(size_t)clip];
    for (const Skeleton::Channel& ch : c.channels) {
        float* dst = ch.path == 0 ? &T[(size_t)ch.joint * 3] : ch.path == 1 ? &R[(size_t)ch.joint * 4] : &S[(size_t)ch.joint * 3];
        sampleChannel(ch, c.duration, t, dst);
    }
}
}

void poseSkeleton(const Skeleton& s, int clipA, float ta, int clipB, float tb, float blend, float* out) {
    thread_local std::vector<float> T, R, S, T2, R2, S2;
    localPose(s, clipA, ta, T, R, S);
    if (blend > 0.0f && clipB != clipA) {
        localPose(s, clipB, tb, T2, R2, S2);
        const float k = std::min(blend, 1.0f);
        for (size_t i = 0; i < T.size(); ++i) T[i] += (T2[i] - T[i]) * k;
        for (size_t i = 0; i < S.size(); ++i) S[i] += (S2[i] - S[i]) * k;
        for (int j = 0; j < s.jointCount; ++j) {
            float* a = &R[(size_t)j * 4];
            const float* b = &R2[(size_t)j * 4];
            const float sign = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] < 0.0f ? -1.0f : 1.0f;
            for (int i = 0; i < 4; ++i) a[i] += (b[i] * sign - a[i]) * k;
            const float len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2] + a[3] * a[3]);
            if (len > 1e-6f) for (int i = 0; i < 4; ++i) a[i] /= len;
        }
    }
    thread_local std::vector<float> global;
    global.assign((size_t)s.jointCount * 16, 0.0f);
    for (int j : s.order) {
        float local[16];
        composeTRS(&T[(size_t)j * 3], &R[(size_t)j * 4], &S[(size_t)j * 3], local);
        const int p = s.parent[(size_t)j];
        if (p >= 0) mulMat(&global[(size_t)p * 16], local, &global[(size_t)j * 16]);
        else std::memcpy(&global[(size_t)j * 16], local, sizeof local);
        mulMat(&global[(size_t)j * 16], &s.invBind[(size_t)j * 16], out + (size_t)j * 16);
    }
}

void setSkinLayout() {
    glVertexAttribPointer(9, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(9);
    glVertexAttribPointer(10, 4, GL_FLOAT, GL_FALSE, 8 * sizeof(float), (void*)(4 * sizeof(float)));
    glEnableVertexAttribArray(10);
}

namespace {
// The rig of the glTF's first skin, with its animations. Null if there is none, or it is more than the card is given room for.
std::shared_ptr<const Skeleton> readSkeleton(const tinygltf::Model& g, float& pivotX, float& pivotZ) {
    if (g.skins.empty()) return nullptr;
    const tinygltf::Skin& skin = g.skins[0];
    const int n = (int)skin.joints.size();
    if (n <= 0) return nullptr;
    if (n > Skeleton::MAX_JOINTS) {
        // Drawn unposed, as it was made: say so, or a frozen unit goes unnoticed
        SDL_Log("A rig with %d bones is more than the %d a unit is posed with: drawn unposed", n, Skeleton::MAX_JOINTS);
        return nullptr;
    }
    auto sk = std::make_shared<Skeleton>();
    sk->jointCount = n;
    std::unordered_map<int, int> jointOfNode;
    for (int j = 0; j < n; ++j) jointOfNode[skin.joints[(size_t)j]] = j;
    std::vector<int> parentNode(g.nodes.size(), -1);
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        for (int c : g.nodes[i].children) {
            if (c >= 0 && c < (int)parentNode.size()) parentNode[(size_t)c] = (int)i;
        }
    }
    sk->parent.assign((size_t)n, -1);
    sk->restT.assign((size_t)n * 3, 0.0f);
    sk->restR.assign((size_t)n * 4, 0.0f);
    sk->restS.assign((size_t)n * 3, 1.0f);
    for (int j = 0; j < n; ++j) {
        const int nodeIndex = skin.joints[(size_t)j];
        if (nodeIndex < 0 || nodeIndex >= (int)g.nodes.size()) return nullptr;
        const tinygltf::Node& node = g.nodes[(size_t)nodeIndex];
        for (int i = 0; i < 3 && i < (int)node.translation.size(); ++i) sk->restT[(size_t)j * 3 + i] = (float)node.translation[(size_t)i];
        for (int i = 0; i < 4; ++i) sk->restR[(size_t)j * 4 + i] = i < (int)node.rotation.size() ? (float)node.rotation[(size_t)i] : (i == 3 ? 1.0f : 0.0f);
        for (int i = 0; i < 3 && i < (int)node.scale.size(); ++i) sk->restS[(size_t)j * 3 + i] = (float)node.scale[(size_t)i];
        for (int up = parentNode[(size_t)nodeIndex]; up >= 0; up = parentNode[(size_t)up]) {
            auto it = jointOfNode.find(up);
            if (it != jointOfNode.end()) {
                sk->parent[(size_t)j] = it->second;
                break;
            }
        }
    }
    // Parents before children
    std::vector<char> placed((size_t)n, 0);
    while ((int)sk->order.size() < n) {
        bool progress = false;
        for (int j = 0; j < n; ++j) {
            if (placed[(size_t)j]) continue;
            const int p = sk->parent[(size_t)j];
            if (p < 0 || placed[(size_t)p]) {
                placed[(size_t)j] = 1;
                sk->order.push_back(j);
                progress = true;
            }
        }
        if (!progress) return nullptr;   // a loop in the rig
    }
    sk->invBind.assign((size_t)n * 16, 0.0f);
    for (int j = 0; j < n; ++j) {
        float* m = &sk->invBind[(size_t)j * 16];
        m[0] = m[5] = m[10] = m[15] = 1.0f;
    }
    Accessor ib;
    if (skin.inverseBindMatrices >= 0 && getAccessor(g, skin.inverseBindMatrices, ib) && ib.compType == TINYGLTF_COMPONENT_TYPE_FLOAT &&
        ib.count >= (size_t)n) {
        for (int j = 0; j < n; ++j) std::memcpy(&sk->invBind[(size_t)j * 16], ib.data + (size_t)j * ib.stride, sizeof(float) * 16);
    }
    for (const tinygltf::Animation& anim : g.animations) {
        Skeleton::Clip clip;
        clip.name = anim.name;
        for (const tinygltf::AnimationChannel& ch : anim.channels) {
            auto joint = jointOfNode.find(ch.target_node);
            if (joint == jointOfNode.end() || ch.sampler < 0 || ch.sampler >= (int)anim.samplers.size()) continue;
            const int path = ch.target_path == "translation" ? 0 : ch.target_path == "rotation" ? 1 : ch.target_path == "scale" ? 2 : -1;
            if (path < 0) continue;
            const tinygltf::AnimationSampler& sm = anim.samplers[(size_t)ch.sampler];
            Accessor in, outA;
            if (!getAccessor(g, sm.input, in) || !getAccessor(g, sm.output, outA)) continue;
            if (in.compType != TINYGLTF_COMPONENT_TYPE_FLOAT || outA.compType != TINYGLTF_COMPONENT_TYPE_FLOAT) continue;
            const int comps = path == 1 ? 4 : 3;
            if (outA.count < in.count) continue;
            Skeleton::Channel out;
            out.joint = joint->second;
            out.path = path;
            for (size_t k = 0; k < in.count; ++k) {
                float t;
                std::memcpy(&t, in.data + k * in.stride, sizeof t);
                out.times.push_back(t);
                float v[4];
                std::memcpy(v, outA.data + k * outA.stride, sizeof(float) * (size_t)comps);
                out.values.insert(out.values.end(), v, v + comps);
                clip.duration = std::max(clip.duration, t);
            }
            clip.channels.push_back(std::move(out));
        }
        sk->clips.push_back(std::move(clip));
    }
    // Where a root joint stands in the bind pose: the model is placed by that, not by the middle of its box (its spear and tail
    // stick out). A root's inverse bind matrix moves back by where it stands.
    pivotX = pivotZ = 0.0f;
    for (int j : sk->order) {
        if (sk->parent[(size_t)j] >= 0) continue;
        pivotX = -sk->invBind[(size_t)j * 16 + 12];
        pivotZ = -sk->invBind[(size_t)j * 16 + 14];
        break;
    }
    return sk;
}
}

namespace {
// A model with vertex colors and no picture (COLOR_0, a color to every triangle's corners, as the low-poly props are made) is given a
// small palette texture of the colors it uses instead, each vertex pointing at its color's texel: the card still draws every model from
// a position and a texture position. Triangles are one color each, so nothing is blended between palette entries. The colors are
// linear in the file, and the palette is sRGB like the game's pictures.
constexpr int PALETTE_W = 64, PALETTE_H = 32;
constexpr GLuint PALETTE_DRAW = 0xFFFFFFFFu;   // a draw's placeholder texture until the palette is made

unsigned char srgbByte(float linear) {
    linear = std::max(0.0f, std::min(1.0f, linear));
    const float s = linear <= 0.0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
    return (unsigned char)std::lround(std::max(0.0f, std::min(1.0f, s)) * 255.0f);
}

struct VertexColors {
    Accessor acc;
    int components = 0;   // 3 or 4; 0 for none
    bool read(const tinygltf::Model& g, const tinygltf::Primitive& prim, size_t count) {
        auto it = prim.attributes.find("COLOR_0");
        if (it == prim.attributes.end() || !getAccessor(g, it->second, acc) || acc.count < count) return false;
        const tinygltf::Accessor& a = g.accessors[(size_t)it->second];
        components = a.type == TINYGLTF_TYPE_VEC3 ? 3 : a.type == TINYGLTF_TYPE_VEC4 ? 4 : 0;
        return components > 0 && (acc.compType == TINYGLTF_COMPONENT_TYPE_FLOAT || acc.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
                                  acc.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT);
    }
    float at(size_t v, int c) const {
        const unsigned char* p = acc.data + v * acc.stride;
        if (acc.compType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
            float f;
            std::memcpy(&f, p + (size_t)c * 4, sizeof f);
            return f;
        }
        if (acc.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) return (float)p[c] / 255.0f;
        uint16_t u;
        std::memcpy(&u, p + (size_t)c * 2, sizeof u);
        return (float)u / 65535.0f;
    }
};
}

bool loadGLBModel(const char* path, Model& m) {
    tinygltf::Model gltf;
    tinygltf::TinyGLTF loader;
    std::string err, warn;

    const unsigned char* bytes = nullptr;
    size_t size = 0;
    if (!pakFind(path, bytes, size)) {
        SDL_Log("Not in data.pak: %s", path);
        return false;
    }
    if (!loader.LoadBinaryFromMemory(&gltf, &err, &warn, bytes, (unsigned int)size)) {
        SDL_Log("Could not load %s: %s", path, err.c_str());
        return false;
    }

    std::vector<GLuint> imageTex(gltf.images.size(), 0);
    // Only the pictures a material paints with are sent to the card (a rigged model also carries a normal map and the like)
    std::vector<char> pictureUsed(gltf.images.size(), 0);
    for (const tinygltf::Material& mat : gltf.materials) {
        const int ti = mat.pbrMetallicRoughness.baseColorTexture.index;
        if (ti < 0 || ti >= (int)gltf.textures.size()) continue;
        const int src = gltf.textures[(size_t)ti].source;
        if (src >= 0 && src < (int)pictureUsed.size()) pictureUsed[(size_t)src] = 1;
    }
    for (size_t i = 0; i < gltf.images.size(); ++i) {
        if (!pictureUsed[i]) continue;
        const tinygltf::Image& img = gltf.images[i];
        if (img.image.empty() || (img.component != 3 && img.component != 4)) continue;
        GLenum fmt = img.component == 4 ? GL_RGBA : GL_RGB;
        imageTex[i] = makeTexture2D(img.width, img.height, fmt, fmt, img.image.data(), GL_LINEAR, GL_REPEAT);
        m.textures.push_back(imageTex[i]);
    }

    auto solid = [&](unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
        unsigned char px[4] = { r, g, b, a };
        GLuint t = makeTexture2D(1, 1, GL_RGBA, GL_RGBA, px, GL_LINEAR, GL_REPEAT);
        m.textures.push_back(t);
        return t;
    };
    auto toByte = [](double v) { return (unsigned char)(std::max(0.0, std::min(1.0, v)) * 255.0); };

    std::vector<float> verts;
    std::vector<GLuint> indices;
    std::vector<float> skinVerts;   // joints then weights, 4 floats each, for every vertex of verts
    std::vector<float> fileNormals;   // 3 floats a vertex: the file's own normal where it has one
    std::vector<char> hasFileNormal;
    std::vector<unsigned char> palette((size_t)PALETTE_W * PALETTE_H * 4, 255);
    std::unordered_map<uint32_t, int> paletteOf;   // color (rgba bytes) to its place in the palette
    bool paletteUsed = false;
    auto pictureOf = [&](const tinygltf::Primitive& prim) -> GLuint {
        if (prim.material < 0 || prim.material >= (int)gltf.materials.size()) return 0;
        const int ti = gltf.materials[(size_t)prim.material].pbrMetallicRoughness.baseColorTexture.index;
        if (ti < 0 || ti >= (int)gltf.textures.size()) return 0;
        const int src = gltf.textures[(size_t)ti].source;
        return src >= 0 && src < (int)imageTex.size() ? imageTex[(size_t)src] : 0;
    };
    bool skinnedAll = !gltf.skins.empty();
    const float inf = std::numeric_limits<float>::infinity();
    float minX = inf, minY = inf, minZ = inf, maxX = -inf, maxY = -inf, maxZ = -inf;

    for (const tinygltf::Mesh& mesh : gltf.meshes) {
        for (const tinygltf::Primitive& prim : mesh.primitives) {
            if (prim.mode != TINYGLTF_MODE_TRIANGLES) continue;

            auto posIt = prim.attributes.find("POSITION");
            if (posIt == prim.attributes.end()) continue;
            Accessor pos;
            if (!getAccessor(gltf, posIt->second, pos) || pos.compType != TINYGLTF_COMPONENT_TYPE_FLOAT) continue;

            Accessor uv;
            bool hasUV = false;
            auto uvIt = prim.attributes.find("TEXCOORD_0");
            if (uvIt != prim.attributes.end() && getAccessor(gltf, uvIt->second, uv)
                && uv.compType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
                hasUV = true;
            }

            Accessor joints, weights;
            bool hasSkin = false;
            auto jointIt = prim.attributes.find("JOINTS_0");
            auto weightIt = prim.attributes.find("WEIGHTS_0");
            if (jointIt != prim.attributes.end() && weightIt != prim.attributes.end() && getAccessor(gltf, jointIt->second, joints) &&
                getAccessor(gltf, weightIt->second, weights) && joints.count >= pos.count && weights.count >= pos.count &&
                (joints.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE || joints.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT) &&
                (weights.compType == TINYGLTF_COMPONENT_TYPE_FLOAT || weights.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE ||
                 weights.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)) {
                hasSkin = true;
            }
            if (!hasSkin) skinnedAll = false;

            Accessor nrm;
            bool hasNormal = false;
            auto nrmIt = prim.attributes.find("NORMAL");
            if (nrmIt != prim.attributes.end() && getAccessor(gltf, nrmIt->second, nrm) && nrm.compType == TINYGLTF_COMPONENT_TYPE_FLOAT &&
                nrm.count >= pos.count) {
                hasNormal = true;
            }

            VertexColors colors;
            const bool usePalette = pictureOf(prim) == 0 && colors.read(gltf, prim, pos.count);
            if (usePalette) paletteUsed = true;

            GLuint base = (GLuint)(verts.size() / 5);
            for (size_t v = 0; v < pos.count; ++v) {
                float sk[8] = {};
                if (hasSkin) {
                    float sum = 0.0f;
                    for (int c = 0; c < 4; ++c) {
                        if (joints.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
                            sk[c] = (float)joints.data[v * joints.stride + (size_t)c];
                        } else {
                            uint16_t j;
                            std::memcpy(&j, joints.data + v * joints.stride + (size_t)c * 2, sizeof j);
                            sk[c] = (float)j;
                        }
                        float wv;
                        if (weights.compType == TINYGLTF_COMPONENT_TYPE_FLOAT) {
                            std::memcpy(&wv, weights.data + v * weights.stride + (size_t)c * 4, sizeof wv);
                        } else if (weights.compType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE) {
                            wv = (float)weights.data[v * weights.stride + (size_t)c] / 255.0f;
                        } else {
                            uint16_t w16;
                            std::memcpy(&w16, weights.data + v * weights.stride + (size_t)c * 2, sizeof w16);
                            wv = (float)w16 / 65535.0f;
                        }
                        sk[4 + c] = std::max(0.0f, wv);
                        sum += sk[4 + c];
                    }
                    if (sum > 1e-6f) for (int c = 0; c < 4; ++c) sk[4 + c] /= sum;
                    else sk[4] = 1.0f;
                }
                skinVerts.insert(skinVerts.end(), sk, sk + 8);
                float p[3];
                std::memcpy(p, pos.data + v * pos.stride, sizeof(p));
                float t[2] = { 0.0f, 0.0f };
                if (hasUV) std::memcpy(t, uv.data + v * uv.stride, sizeof(t));
                if (usePalette) {
                    const unsigned char rgb[4] = { srgbByte(colors.at(v, 0)), srgbByte(colors.at(v, 1)), srgbByte(colors.at(v, 2)),
                                                   colors.components == 4 ? (unsigned char)std::lround(std::max(0.0f, std::min(1.0f, colors.at(v, 3))) * 255.0f) : (unsigned char)255 };
                    const uint32_t key = (uint32_t)rgb[0] | (uint32_t)rgb[1] << 8 | (uint32_t)rgb[2] << 16 | (uint32_t)rgb[3] << 24;
                    auto known = paletteOf.find(key);
                    if (known == paletteOf.end()) {
                        const int at = std::min((int)paletteOf.size(), PALETTE_W * PALETTE_H - 1);   // past the end the last color is shared
                        std::memcpy(&palette[(size_t)at * 4], rgb, 4);
                        known = paletteOf.emplace(key, at).first;
                    }
                    t[0] = ((float)(known->second % PALETTE_W) + 0.5f) / (float)PALETTE_W;
                    t[1] = ((float)(known->second / PALETTE_W) + 0.5f) / (float)PALETTE_H;
                }

                verts.insert(verts.end(), { p[0], p[1], p[2], t[0], t[1] });
                float nv[3] = { 0.0f, 0.0f, 0.0f };
                if (hasNormal) std::memcpy(nv, nrm.data + v * nrm.stride, sizeof(nv));
                fileNormals.insert(fileNormals.end(), nv, nv + 3);
                hasFileNormal.push_back(hasNormal ? 1 : 0);
                minX = std::min(minX, p[0]); maxX = std::max(maxX, p[0]);
                minY = std::min(minY, p[1]); maxY = std::max(maxY, p[1]);
                minZ = std::min(minZ, p[2]); maxZ = std::max(maxZ, p[2]);
            }

            GLsizei firstIndex = (GLsizei)indices.size();
            Accessor idx;
            if (prim.indices >= 0 && getAccessor(gltf, prim.indices, idx)) {
                for (size_t i = 0; i < idx.count; ++i) indices.push_back(base + readIndex(idx, i));
            } else {
                for (size_t v = 0; v < pos.count; ++v) indices.push_back(base + (GLuint)v);
            }
            GLsizei count = (GLsizei)indices.size() - firstIndex;

            GLuint tex = 0;
            if (usePalette) {
                tex = PALETTE_DRAW;
            } else if (prim.material >= 0 && prim.material < (int)gltf.materials.size()) {
                const tinygltf::Material& mat = gltf.materials[prim.material];
                int ti = mat.pbrMetallicRoughness.baseColorTexture.index;
                if (ti >= 0 && ti < (int)gltf.textures.size()) {
                    int src = gltf.textures[ti].source;
                    if (src >= 0 && src < (int)imageTex.size()) tex = imageTex[src];
                }
                if (!tex) {
                    const std::vector<double>& f = mat.pbrMetallicRoughness.baseColorFactor;
                    if (f.size() == 4) {
                        tex = solid(toByte(f[0]), toByte(f[1]), toByte(f[2]), toByte(f[3]));
                    }
                }
            }
            if (!tex) tex = solid(255, 255, 255, 255);

            m.draws.push_back({ tex, count, firstIndex });
        }
    }

    if (paletteUsed) {
        const GLuint tex = makeTexture2D(PALETTE_W, PALETTE_H, GL_RGBA, GL_RGBA, palette.data(), GL_NEAREST, GL_CLAMP_TO_EDGE);
        m.textures.push_back(tex);
        for (DrawRange& d : m.draws) {
            if (d.texture == PALETTE_DRAW) d.texture = tex;
        }
    }

    if (verts.empty() || indices.empty()) {
        SDL_Log("%s has no triangle geometry", path);
        destroyModel(m);
        return false;
    }

    m.minX = minX; m.minY = minY; m.minZ = minZ;
    m.maxX = maxX; m.maxY = maxY; m.maxZ = maxZ;
    m.positions.reserve(verts.size() / 5 * 3);
    for (size_t i = 0; i + 4 < verts.size(); i += 5) m.positions.insert(m.positions.end(), { verts[i], verts[i + 1], verts[i + 2] });
    m.triangles = indices;

    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(GLuint), indices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    m.normalVbo = uploadNormals(vertexNormals(verts, indices, &fileNormals, &hasFileNormal));
    float pivotX = 0.0f, pivotZ = 0.0f;
    if (skinnedAll && skinVerts.size() == verts.size() / 5 * 8) {
        if (std::shared_ptr<const Skeleton> sk = readSkeleton(gltf, pivotX, pivotZ)) {
            m.skeleton = sk;
            m.hasPivot = true;
            m.pivotX = pivotX;
            m.pivotZ = pivotZ;
            glGenBuffers(1, &m.skinVbo);
            glBindBuffer(GL_ARRAY_BUFFER, m.skinVbo);
            glBufferData(GL_ARRAY_BUFFER, skinVerts.size() * sizeof(float), skinVerts.data(), GL_STATIC_DRAW);
            setSkinLayout();
        }
    }
    glBindVertexArray(0);

    // A model with this many triangles (the units and the big beasts) is too much to draw whole unless it is near: coarser copies with
    // about a quarter, a sixteenth and a sixty-fourth of the triangles, each for further off than the last (the renderer picks one by
    // how far the unit is). A skinned model's copies are skinned too, so they are posed as it is.
    constexpr size_t LOD_FROM_TRIANGLES = 2500;
    constexpr size_t LOD_LEAST_TRIANGLES = 40;
    constexpr int LOD_MOST_COPIES = 3;
    const size_t triangleCount = indices.size() / 3;
    if (triangleCount > LOD_FROM_TRIANGLES) {
        const float lo[3] = { minX, minY, minZ };
        const float diagonal = std::sqrt((maxX - minX) * (maxX - minX) + (maxY - minY) * (maxY - minY) + (maxZ - minZ) * (maxZ - minZ));
        const std::vector<float>* skin = m.skeleton ? &skinVerts : nullptr;
        size_t before = indices.size();
        size_t target = triangleCount / 4;
        for (int copy = 0; copy < LOD_MOST_COPIES && target >= LOD_LEAST_TRIANGLES; ++copy, target /= 4) {
            LodMesh mesh;
            // Each is made from the model itself, and is only kept if it is lighter than the copy before it
            if (!makeLod(verts, indices, m.draws, lo, diagonal, target, mesh, skin) || mesh.indices.size() * 10 >= before * 9) break;
            before = mesh.indices.size();
            Model lod;
            lod.minX = minX; lod.minY = minY; lod.minZ = minZ;
            lod.maxX = maxX; lod.maxY = maxY; lod.maxZ = maxZ;
            lod.draws = mesh.draws;
            lod.triangles = mesh.indices;
            glGenVertexArrays(1, &lod.vao);
            glGenBuffers(1, &lod.vbo);
            glGenBuffers(1, &lod.ebo);
            glBindBuffer(GL_ARRAY_BUFFER, lod.vbo);
            glBufferData(GL_ARRAY_BUFFER, mesh.verts.size() * sizeof(float), mesh.verts.data(), GL_STATIC_DRAW);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lod.ebo);
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, mesh.indices.size() * sizeof(GLuint), mesh.indices.data(), GL_STATIC_DRAW);
            setLodLayout(lod.vao, lod.vbo, lod.ebo);
            lod.normalVbo = uploadNormals(vertexNormals(mesh.verts, mesh.indices, nullptr, nullptr));
            if (skin && mesh.skin.size() == mesh.verts.size() / 5 * 8) {
                // The same rig and the same place to stand as the model: posed with the model's own joint matrices
                lod.skeleton = m.skeleton;
                lod.hasPivot = m.hasPivot;
                lod.pivotX = m.pivotX;
                lod.pivotZ = m.pivotZ;
                glBindVertexArray(lod.vao);
                glGenBuffers(1, &lod.skinVbo);
                glBindBuffer(GL_ARRAY_BUFFER, lod.skinVbo);
                glBufferData(GL_ARRAY_BUFFER, mesh.skin.size() * sizeof(float), mesh.skin.data(), GL_STATIC_DRAW);
                setSkinLayout();
                glBindVertexArray(0);
            }
            m.lods.push_back(std::move(lod));
        }
    }
    return true;
}

bool makeModelFromMesh(const std::vector<float>& verts, const std::vector<unsigned>& indices, GLuint texture, Model& m) {
    if (verts.size() < 15 || indices.size() < 3) return false;
    const float inf = std::numeric_limits<float>::infinity();
    float minX = inf, minY = inf, minZ = inf, maxX = -inf, maxY = -inf, maxZ = -inf;
    m.positions.clear();
    for (size_t i = 0; i + 4 < verts.size(); i += 5) {
        minX = std::min(minX, verts[i]); maxX = std::max(maxX, verts[i]);
        minY = std::min(minY, verts[i + 1]); maxY = std::max(maxY, verts[i + 1]);
        minZ = std::min(minZ, verts[i + 2]); maxZ = std::max(maxZ, verts[i + 2]);
        m.positions.insert(m.positions.end(), { verts[i], verts[i + 1], verts[i + 2] });
    }
    m.minX = minX; m.minY = minY; m.minZ = minZ;
    m.maxX = maxX; m.maxY = maxY; m.maxZ = maxZ;
    m.triangles.assign(indices.begin(), indices.end());
    m.draws.clear();
    m.draws.push_back({ texture, (GLsizei)indices.size(), 0 });
    glGenVertexArrays(1, &m.vao);
    glGenBuffers(1, &m.vbo);
    glGenBuffers(1, &m.ebo);
    glBindVertexArray(m.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m.vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(float), verts.data(), GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m.ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(GLuint), indices.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindVertexArray(0);
    std::vector<GLuint> idx(indices.begin(), indices.end());
    m.normalVbo = uploadNormals(vertexNormals(verts, idx, nullptr, nullptr));
    return true;
}

void destroyModel(Model& m) {
    for (Model& lod : m.lods) {   // their textures are this model's; the buffers are their own
        if (lod.ebo) glDeleteBuffers(1, &lod.ebo);
        if (lod.vbo) glDeleteBuffers(1, &lod.vbo);
        if (lod.skinVbo) glDeleteBuffers(1, &lod.skinVbo);
        if (lod.normalVbo) glDeleteBuffers(1, &lod.normalVbo);
        if (lod.vao) glDeleteVertexArrays(1, &lod.vao);
        if (lod.instVao) glDeleteVertexArrays(1, &lod.instVao);
    }
    for (GLuint t : m.textures) {
        if (t) glDeleteTextures(1, &t);
    }
    if (m.ebo) glDeleteBuffers(1, &m.ebo);
    if (m.vbo) glDeleteBuffers(1, &m.vbo);
    if (m.skinVbo) glDeleteBuffers(1, &m.skinVbo);
    if (m.normalVbo) glDeleteBuffers(1, &m.normalVbo);
    if (m.vao) glDeleteVertexArrays(1, &m.vao);
    if (m.instVao) glDeleteVertexArrays(1, &m.instVao);
    m = Model{};
}
