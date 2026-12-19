#include "renderer_internal.h"

// What is done to the world's picture once it is drawn, and the lights the ground and the models are lit by.
//
// The world is drawn into a half-float picture (sceneTex_), in the same color space the game has always drawn in, except that light
// may now go past white: a fire, the sun's glint. resolveScene then:
//  - takes the light over white down into ever smaller pictures and back up, which spreads it into a soft glow (bloom);
//  - puts the picture through a tone curve that leaves everything up to a little under white as it was and rolls brighter light off
//    toward white, so a fire turns from orange to a hot yellow-white rather than clipping;
//  - grades the colors by the time of day (cooler and a little bluer at night), and darkens the corners a little.
// The result goes to ldrTex_, the 8-bit picture the selection rings are drawn into and that is put on the window.

namespace render_detail {
const char* const LIGHTS_GLSL = R"GLSL(
uniform vec3 uMoonDir;
uniform vec3 uMoonLight;
uniform int uLightCount;
uniform vec4 uLightPos[32];   // xyz: where, w: how far it reaches
uniform vec4 uLightCol[32];   // rgb: its color and strength
// The light the fires near the camera give a point facing n. Each falls off smoothly to nothing at its reach, and lights a little
// even what faces away from it, as light that has bounced about a camp would.
vec3 pointLights(vec3 p, vec3 n) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < uLightCount; ++i) {
        vec3 d = uLightPos[i].xyz - p;
        float dist = length(d);
        float reach = uLightPos[i].w;
        if (dist >= reach) continue;
        float k = 1.0 - dist / reach;
        float fall = k * k;
        float face = max(dot(n, d / max(dist, 1e-3)), 0.0) * 0.8 + 0.2;
        sum += uLightCol[i].rgb * (fall * face);
    }
    return sum;
}
vec3 moonLight(vec3 n) { return uMoonLight * max(dot(n, uMoonDir), 0.0); }
)GLSL";
}

using namespace render_detail;

namespace {
const char* POST_VS = R"(
#version 330 core
out vec2 vUV;
void main() {
    // One triangle that covers the screen
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    vUV = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// A picture half the size of the last, each pixel the average of a 4 by 4 patch (four bilinear reads). The first one also turns
// the world's colors into light (squaring them, near enough) and keeps only what is over the threshold, with a soft knee.
const char* BLOOM_DOWN_FS = R"(
#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform vec2 uTexel;        // one pixel of uSrc
uniform int uFirst;
uniform float uThreshold;
out vec4 FragColor;
vec3 pick(vec2 at) {
    vec3 c = max(texture(uSrc, at).rgb, vec3(0.0));
    if (uFirst == 1) {
        c = pow(c, vec3(2.2));
        float b = max(c.r, max(c.g, c.b));
        float knee = uThreshold * 0.5;
        float soft = clamp(b - uThreshold + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 1e-4);
        float over = max(soft, b - uThreshold) / max(b, 1e-4);
        c *= over;
    }
    return c;
}
void main() {
    vec2 o = uTexel;
    vec3 c = pick(vUV + vec2(-o.x, -o.y)) + pick(vUV + vec2(o.x, -o.y)) + pick(vUV + vec2(-o.x, o.y)) + pick(vUV + vec2(o.x, o.y));
    FragColor = vec4(c * 0.25, 1.0);
}
)";

// The smaller picture spread back over the bigger one with a 3 by 3 tent, added to what it holds
const char* BLOOM_UP_FS = R"(
#version 330 core
in vec2 vUV;
uniform sampler2D uSrc;
uniform vec2 uTexel;        // one pixel of uSrc
out vec4 FragColor;
void main() {
    vec2 o = uTexel;
    vec3 c = texture(uSrc, vUV).rgb * 4.0;
    c += (texture(uSrc, vUV + vec2(-o.x, 0.0)).rgb + texture(uSrc, vUV + vec2(o.x, 0.0)).rgb +
          texture(uSrc, vUV + vec2(0.0, -o.y)).rgb + texture(uSrc, vUV + vec2(0.0, o.y)).rgb) * 2.0;
    c += texture(uSrc, vUV + vec2(-o.x, -o.y)).rgb + texture(uSrc, vUV + vec2(o.x, -o.y)).rgb +
         texture(uSrc, vUV + vec2(-o.x, o.y)).rgb + texture(uSrc, vUV + vec2(o.x, o.y)).rgb;
    FragColor = vec4(c / 16.0, 1.0);
}
)";

const char* TONE_FS = R"(
#version 330 core
in vec2 vUV;
uniform sampler2D uScene;
uniform sampler2D uBloom;
uniform float uBloomAmount;
uniform float uExposure;
uniform vec3 uGrade;        // a multiplier on the light: the color of the hour
uniform float uSaturation;
uniform float uContrast;
uniform float uVignette;
out vec4 FragColor;
// Up to the knee the light is as it was; past it, it rolls off toward 1
vec3 tone(vec3 x) {
    const float knee = 0.72;
    vec3 over = max(x - knee, 0.0);
    vec3 rolled = knee + (1.0 - knee) * (1.0 - exp(-over / (1.0 - knee)));
    return mix(x, rolled, step(knee, x));
}
void main() {
    vec3 c = pow(max(texture(uScene, vUV).rgb, vec3(0.0)), vec3(2.2));
    c += texture(uBloom, vUV).rgb * uBloomAmount;
    c *= uExposure * uGrade;
    // A hot light turns toward white as it goes past it, the way film and eyes see it
    float peak = max(c.r, max(c.g, c.b));
    c = mix(c, vec3(peak), clamp((peak - 1.0) * 0.25, 0.0, 0.6));
    c = tone(c);
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = max(mix(vec3(l), c, uSaturation), 0.0);
    c = pow(c, vec3(1.0 / 2.2));
    c = clamp((c - 0.5) * uContrast + 0.5, 0.0, 1.0);
    vec2 q = vUV - 0.5;
    c *= 1.0 - uVignette * smoothstep(0.25, 0.85, dot(q, q) * 2.2);
    // A little noise below what an 8-bit color can show, so the dark sky does not band
    float n = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
    c += (n - 0.5) / 255.0;
    FragColor = vec4(c, 1.0);
}
)";

constexpr float BLOOM_THRESHOLD = 1.0f;
constexpr float BLOOM_AMOUNT = 0.4f;
}

void Renderer::initPost() {
    glGenVertexArrays(1, &postVao_);
    bloomDownProgram_ = linkProgram("bloom down", POST_VS, BLOOM_DOWN_FS);
    bloomUpProgram_ = linkProgram("bloom up", POST_VS, BLOOM_UP_FS);
    toneProgram_ = linkProgram("tone", POST_VS, TONE_FS);
    for (GLuint p : { bloomDownProgram_, bloomUpProgram_ }) {
        if (!p) continue;
        glUseProgram(p);
        glUniform1i(glGetUniformLocation(p, "uSrc"), 0);
    }
    if (toneProgram_) {
        glUseProgram(toneProgram_);
        glUniform1i(glGetUniformLocation(toneProgram_, "uScene"), 0);
        glUniform1i(glGetUniformLocation(toneProgram_, "uBloom"), 1);
    }
    glUseProgram(0);
}

void Renderer::releasePost() {
    for (int i = 0; i < BLOOM_LEVELS; ++i) {
        if (bloomFbo_[i]) glDeleteFramebuffers(1, &bloomFbo_[i]);
        if (bloomTex_[i]) glDeleteTextures(1, &bloomTex_[i]);
        bloomFbo_[i] = bloomTex_[i] = 0;
        bloomW_[i] = bloomH_[i] = 0;
    }
}

void Renderer::resolveScene() {
    if (!sceneActive_ || sceneResolved_ || !toneProgram_ || !ldrFbo_) return;
    sceneResolved_ = true;

    GLint program = 0, texture = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &program);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
    const GLboolean depthTest = glIsEnabled(GL_DEPTH_TEST), blend = glIsEnabled(GL_BLEND), cull = glIsEnabled(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_FALSE);
    glBindVertexArray(postVao_);

    // The bloom pictures: half the scene, a quarter, and so on, made again when the scene's size changes
    const bool bloomOn = bloomDownProgram_ && bloomUpProgram_ && !plainUnits_;   // the plain look has no glow
    if (bloomOn && (bloomW_[0] != std::max(1, sceneW_ / 2) || bloomH_[0] != std::max(1, sceneH_ / 2) || !bloomFbo_[0])) {
        releasePost();
        int w = sceneW_, h = sceneH_;
        for (int i = 0; i < BLOOM_LEVELS; ++i) {
            w = std::max(1, w / 2);
            h = std::max(1, h / 2);
            bloomW_[i] = w;
            bloomH_[i] = h;
            bloomTex_[i] = makeTexture2D(w, h, GL_RGBA16F, GL_RGBA, nullptr, GL_LINEAR, GL_CLAMP_TO_EDGE);
            glGenFramebuffers(1, &bloomFbo_[i]);
            glBindFramebuffer(GL_FRAMEBUFFER, bloomFbo_[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloomTex_[i], 0);
        }
    }
    glActiveTexture(GL_TEXTURE0);
    if (bloomOn) {
        glUseProgram(bloomDownProgram_);
        const GLint texel = glGetUniformLocation(bloomDownProgram_, "uTexel");
        const GLint first = glGetUniformLocation(bloomDownProgram_, "uFirst");
        glUniform1f(glGetUniformLocation(bloomDownProgram_, "uThreshold"), BLOOM_THRESHOLD);
        int srcW = sceneW_, srcH = sceneH_;
        GLuint src = sceneTex_;
        for (int i = 0; i < BLOOM_LEVELS; ++i) {
            glBindFramebuffer(GL_FRAMEBUFFER, bloomFbo_[i]);
            glViewport(0, 0, bloomW_[i], bloomH_[i]);
            glBindTexture(GL_TEXTURE_2D, src);
            glUniform2f(texel, 1.0f / (float)srcW, 1.0f / (float)srcH);
            glUniform1i(first, i == 0 ? 1 : 0);
            glDrawArrays(GL_TRIANGLES, 0, 3);
            src = bloomTex_[i];
            srcW = bloomW_[i];
            srcH = bloomH_[i];
        }
        // Back up, each smaller picture added over the one bigger than it
        glUseProgram(bloomUpProgram_);
        const GLint upTexel = glGetUniformLocation(bloomUpProgram_, "uTexel");
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        for (int i = BLOOM_LEVELS - 1; i > 0; --i) {
            glBindFramebuffer(GL_FRAMEBUFFER, bloomFbo_[i - 1]);
            glViewport(0, 0, bloomW_[i - 1], bloomH_[i - 1]);
            glBindTexture(GL_TEXTURE_2D, bloomTex_[i]);
            glUniform2f(upTexel, 1.0f / (float)bloomW_[i], 1.0f / (float)bloomH_[i]);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }
        glDisable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    }

    // The grade: the hour's color, from how high the sun is
    const float sunY = skySun_[1];
    auto smooth = [](float e0, float e1, float x) {
        const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    const float day = smooth(-0.12f, 0.25f, sunY);
    const float dusk = (1.0f - smooth(0.0f, 0.35f, std::fabs(sunY))) * smooth(-0.15f, 0.0f, sunY);
    float grade[3] = { 1.0f, 1.0f, 1.0f };
    const float night[3] = { 0.86f, 0.95f, 1.18f };   // moonlit blue
    const float warm[3] = { 1.10f, 0.98f, 0.86f };    // the low sun's gold
    for (int i = 0; i < 3; ++i) {
        grade[i] = night[i] + (1.0f - night[i]) * day;
        grade[i] *= 1.0f + (warm[i] - 1.0f) * dusk;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, ldrFbo_);
    glViewport(0, 0, sceneW_, sceneH_);
    glUseProgram(toneProgram_);
    glUniform1f(glGetUniformLocation(toneProgram_, "uBloomAmount"), bloomOn ? BLOOM_AMOUNT : 0.0f);
    glUniform1f(glGetUniformLocation(toneProgram_, "uExposure"), 1.0f);
    glUniform3f(glGetUniformLocation(toneProgram_, "uGrade"), grade[0], grade[1], grade[2]);
    glUniform1f(glGetUniformLocation(toneProgram_, "uSaturation"), 1.08f - 0.18f * (1.0f - day));
    glUniform1f(glGetUniformLocation(toneProgram_, "uContrast"), 1.06f);
    glUniform1f(glGetUniformLocation(toneProgram_, "uVignette"), 0.22f);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, bloomOn ? bloomTex_[0] : 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, sceneTex_);
    glDrawArrays(GL_TRIANGLES, 0, 3);

    // What follows (the selection rings) is drawn into the finished picture, over the scene's depth
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    if (depthTest) glEnable(GL_DEPTH_TEST);
    if (blend) glEnable(GL_BLEND);
    if (cull) glEnable(GL_CULL_FACE);
    glBindTexture(GL_TEXTURE_2D, (GLuint)texture);
    glUseProgram((GLuint)program);
}

// The fires nearest the camera, as lights, each with the flicker its flames have
void Renderer::gatherPointLights() {
    pointLightCount_ = 0;
    if (fires_.empty()) return;
    const float now = (float)(SDL_GetTicks() % 3600000u) / 1000.0f;
    std::vector<std::pair<float, size_t>> near;
    near.reserve(fires_.size());
    for (size_t i = 0; i < fires_.size(); ++i) {
        const FireSpot& f = fires_[i];
        const float dx = f.x - eyeX_, dy = f.y - eyeY_, dz = f.z - eyeZ_;
        near.push_back({ dx * dx + dy * dy + dz * dz, i });
    }
    const size_t keep = std::min(near.size(), (size_t)MAX_POINT_LIGHTS);
    std::partial_sort(near.begin(), near.begin() + (std::ptrdiff_t)keep, near.end());
    for (size_t k = 0; k < keep; ++k) {
        const FireSpot& f = fires_[near[k].second];
        if (f.kind != 0) {
            // A glow: a steady light of its color, gentler than a fire's
            const float breathe = 0.85f + 0.15f * std::sin(now * 1.3f + f.seed * 3.0f);
            const float strength = (0.25f + 0.9f * std::min(f.size, 1.2f)) * breathe;
            float* p = &pointLightPos_[(size_t)pointLightCount_ * 4];
            p[0] = f.x;
            p[1] = f.y;
            p[2] = f.z;
            p[3] = std::clamp(2.5f + 6.0f * f.size, 2.5f, 9.0f);
            float* c = &pointLightCol_[(size_t)pointLightCount_ * 4];
            c[0] = f.rgb[0] * strength;
            c[1] = f.rgb[1] * strength;
            c[2] = f.rgb[2] * strength;
            c[3] = 0.0f;
            ++pointLightCount_;
            continue;
        }
        const float flicker = 0.85f + 0.09f * std::sin(now * 9.0f + f.seed * 5.0f) + 0.06f * std::sin(now * 23.0f + f.seed * 11.0f);
        const float reach = std::clamp(3.0f + 7.0f * f.size, 3.0f, 8.0f) * (1.3f + 0.5f * f.energy);
        // At most about 1.6 times white right beside the biggest fire, so what stands next to it is bright but keeps its color
        const float strength = (0.55f + 0.75f * std::min(f.size, 1.0f)) * (1.0f + 0.25f * std::min(f.energy, 1.0f)) * flicker;
        float* p = &pointLightPos_[(size_t)pointLightCount_ * 4];
        p[0] = f.x;
        p[1] = f.y + f.size * 0.6f;
        p[2] = f.z;
        p[3] = reach;
        float* c = &pointLightCol_[(size_t)pointLightCount_ * 4];
        c[0] = 1.0f * strength;
        c[1] = 0.56f * strength;
        c[2] = 0.24f * strength;
        c[3] = 0.0f;
        ++pointLightCount_;
    }
}

void Renderer::setLightUniforms(GLuint program) const {
    const SkyLight& sky = frameSky_;
    glUniform3f(glGetUniformLocation(program, "uMoonDir"), sky.moonDir.x, sky.moonDir.y, sky.moonDir.z);
    glUniform3f(glGetUniformLocation(program, "uMoonLight"), sky.moonLight.x, sky.moonLight.y, sky.moonLight.z);
    glUniform1i(glGetUniformLocation(program, "uLightCount"), pointLightCount_);
    if (pointLightCount_ > 0) {
        glUniform4fv(glGetUniformLocation(program, "uLightPos"), pointLightCount_, pointLightPos_);
        glUniform4fv(glGetUniformLocation(program, "uLightCol"), pointLightCount_, pointLightCol_);
    }
}
