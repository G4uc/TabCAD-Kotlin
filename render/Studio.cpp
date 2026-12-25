#include "Studio.h"
#include "Shaders.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <string>

namespace tabcad {
namespace {

constexpr int kTile = 1024; // pixels of one shadow map; four of them lie in one texture
constexpr float kQuickWeight = 3;

const char* kDepthVert = R"(
layout(location=0) in vec3 aPos;
uniform mat4 uMvp;
#ifdef SECTION
uniform vec4 uCut;
out float vOver;
#endif
void main() {
    gl_Position = uMvp * vec4(aPos, 1.0);
#ifdef SECTION
    vOver = dot(aPos, uCut.xyz) - uCut.w;
#endif
}
)";
const char* kDepthFrag = R"(
#ifdef SECTION
in float vOver;
void main() { if (vOver > 0.001) discard; }
#else
void main() {}
#endif
)";

// The place of a point in the four shadow maps changes evenly over a triangle.
const char* kStudioVert = R"(
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
uniform mat4 uMvp;
uniform mat4 uLight[4];
uniform float uTexel; // millimetres
out vec3 vPos;
out vec3 vNormal;
out vec3 vIn0; out vec3 vIn1; out vec3 vIn2; out vec3 vIn3;
#ifdef SECTION
uniform vec4 uCut;
out float vOver;
#endif
void main() {
#ifdef SECTION
    vOver = dot(aPos, uCut.xyz) - uCut.w;
#endif
    vPos = aPos;
    vNormal = aNormal;
    vec4 p = vec4(aPos + aNormal * uTexel * 1.6, 1.0);
    vIn0 = (uLight[0] * p).xyz; vIn1 = (uLight[1] * p).xyz; vIn2 = (uLight[2] * p).xyz; vIn3 = (uLight[3] * p).xyz;
    gl_Position = uMvp * vec4(aPos, 1.0);
}
)";

const char* kLights = R"(
precision highp sampler2DShadow;
uniform sampler2DShadow uShadow; // two by two maps: the lamp, and three sides of the room
uniform vec3 uTo[4];             // towards these lights
uniform vec3 uKey;               // of the lamp, already divided by pi
uniform vec3 uSky;               // light from straight above and from straight below
uniform vec3 uGround;
uniform bool uQuick;
in vec3 vPos;
in vec3 vNormal;
in vec3 vIn0; in vec3 vIn1; in vec3 vIn2; in vec3 vIn3;
out vec4 color;
float seen(vec3 at, vec2 tile) {
    if (any(lessThan(at.xy, vec2(0.004))) || any(greaterThan(at.xy, vec2(0.996)))) return 1.0;
    return texture(uShadow, vec3((at.xy + tile) * 0.5, min(at.z, 1.0)));
}
float lamp() {
    if (!uQuick) return seen(vIn0, vec2(0.0));
    float sum = 0.0;
    for (int i = 0; i < 3; ++i) for (int k = 0; k < 3; ++k) sum += seen(vIn0 + vec3(float(i - 1), float(k - 1), 0.0) * 0.006, vec2(0.0));
    return sum / 9.0;
}
vec3 room(vec3 d) { return mix(uGround, uSky, 0.5 + 0.5 * d.z); }
)";

const char* kBodyFrag = R"(
uniform vec3 uEyeAt;
uniform vec3 uBase;
uniform vec3 uMatter; // metal, roughness, kind (1 wood, 2 glass)
uniform vec2 uTurn;   // cosine and sine of the angle of the light
uniform float uSize;  // of the part

float box(vec2 q, vec2 half_, float soft) {
    vec2 e = 1.0 - smoothstep(half_ - soft * 0.6, half_ + soft, abs(q));
    return e.x * e.y;
}
// What a mirror would show in the direction d: a bright ceiling, two standing lamps and the floor
vec3 around(vec3 d, float rough) {
    d.xy = vec2(d.x * uTurn.x + d.y * uTurn.y, d.y * uTurn.x - d.x * uTurn.y);
    float blur = 0.04 + rough * 0.9;
    vec3 c = mix(uGround * 1.2 + uSky * 0.16 * (1.0 + d.x), mix(uSky * 1.7, uSky * 0.95, clamp(d.z * 1.4, 0.0, 1.0)), smoothstep(-blur * 0.6, blur * 0.6, d.z));
    float weak = 1.0 / (1.0 + rough * 2.5);
    if (d.z > 0.02) c += box(d.xy / d.z - vec2(0.15, 0.1), vec2(1.1, 0.42), blur) * 2.6 * weak;
    if (d.x > 0.02) c += box(d.yz / d.x - vec2(0.25, 0.55), vec2(0.22, 0.75), blur) * 2.0 * weak;
    if (d.x < -0.02) c += box(d.yz / -d.x - vec2(-0.1, 0.6), vec2(0.35, 0.6), blur) * 1.1 * weak;
    return c;
}
float hash(vec3 p) { p = fract(p * 0.3183099 + 0.1); p *= 17.0; return fract(p.x * p.y * p.z * (p.x + p.y + p.z)); }
float noise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
vec3 wood(vec3 base) {
    vec3 p = vPos / uSize;
    float r = length(vec2(p.y + 0.9, p.z + 0.5) + 0.05 * noise(p * vec3(1.5, 5.0, 5.0))) * 14.0 + 0.5 * noise(p * vec3(1.0, 3.0, 3.0));
    float ring = fract(r);
    ring = smoothstep(0.0, 0.75, ring) * (1.0 - smoothstep(0.85, 1.0, ring));
    float fibre = noise(p * vec3(6.0, 170.0, 170.0));
    return base * mix(1.05, 0.62, ring) * mix(0.88, 1.08, fibre);
}
#ifdef SECTION
in float vOver;
#endif
void main() {
#ifdef SECTION
    if (vOver > 0.001) discard;
#endif
    vec3 n = normalize(vNormal), v = normalize(uEyeAt - vPos);
    float nv = clamp(dot(n, v), 0.02, 1.0), metal = uMatter.x, rough = uMatter.y;
    vec3 base = uMatter.z == 1.0 ? wood(uBase) : uBase;
    vec3 f0 = mix(vec3(0.04), base, metal);

    // The lamp: matt light and its highlight
    vec3 l = uTo[0], h = normalize(l + v);
    float nl = max(dot(n, l), 0.0), nh = max(dot(n, h), 0.0), a = rough * rough + 0.002, a2 = a * a;
    float lit = nl > 0.0 ? nl * lamp() : 0.0;
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float g = 0.25 / max(0.01, mix(nl * nv, 1.0, a * 0.5));
    vec3 f = f0 + (1.0 - f0) * pow(1.0 - max(dot(h, v), 0.0), 5.0);
    vec3 shine = f * min(a2 / (d * d) * g, 12.0) * uKey * lit;

    // The room, from three sides at a time
    vec3 even = 0.5 * (uSky + uGround) + n.z * 0.3333 * (uSky - uGround);
    float open = 1.0;
    if (!uQuick) {
        vec3 c = max(vec3(dot(n, uTo[1]), dot(n, uTo[2]), dot(n, uTo[3])), 0.0);
        vec3 s = c * vec3(seen(vIn1, vec2(1.0, 0.0)), seen(vIn2, vec2(0.0, 1.0)), seen(vIn3, vec2(1.0, 1.0)));
        even = (room(uTo[1]) * s.x + room(uTo[2]) * s.y + room(uTo[3]) * s.z) * 1.3333;
        float all = c.x + c.y + c.z;
        open = all > 0.0 ? (s.x + s.y + s.z) / all : 1.0;
    }
    vec4 r = rough * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
    float a004 = min(r.x * r.x, exp2(-9.28 * nv)) * r.x + r.y;
    vec2 ab = vec2(-1.04, 1.04) * a004 + r.zw;
    vec3 mirrored = around(reflect(-v, n), rough) * (f0 * ab.x + ab.y);
    if (uMatter.z == 2.0) {
        float edge = 0.04 + 0.96 * pow(1.0 - nv, 4.0);
        color = vec4(mirrored * 1.4 + shine + base * even * 0.10, 0.0);
        color.a = clamp(0.16 + (1.0 - min(base.r, min(base.g, base.b))) * 0.45 + edge * 0.5, 0.0, 0.95);
        color.rgb += base * 0.12 * color.a;
        return;
    }
    color = vec4(base * (1.0 - metal) * (uKey * lit + even) + shine + mirrored * mix(1.0, open, 0.8), 1.0);
}
)";

// Only darkens what is behind it: by the part of the light that does not arrive
const char* kFloorFrag = R"(
uniform vec3 uEyeAt; // here the middle of the floor
uniform float uSize;
void main() {
    vec3 all = uKey * uTo[0].z, some = all * lamp();
    if (uQuick) { vec3 e = 0.5 * (uSky + uGround) + 0.3333 * (uSky - uGround); all += e; some += e; }
    else {
        vec3 c = max(vec3(uTo[1].z, uTo[2].z, uTo[3].z), 0.0) * 1.3333;
        vec3 s = c * vec3(seen(vIn1, vec2(1.0, 0.0)), seen(vIn2, vec2(0.0, 1.0)), seen(vIn3, vec2(1.0, 1.0)));
        all += room(uTo[1]) * c.x + room(uTo[2]) * c.y + room(uTo[3]) * c.z;
        some += room(uTo[1]) * s.x + room(uTo[2]) * s.y + room(uTo[3]) * s.z;
    }
    float far = length(vPos.xy - uEyeAt.xy) / uSize;
    color = vec4(0.0, 0.0, 0.0, (1.0 - some.g / all.g) * (1.0 - smoothstep(2.0, 5.0, far)));
}
)";

const char* kScreenVert = R"(
out vec2 vAt;
uniform bool uTurned;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1));
    vAt = uTurned ? vec2(c.x, 1.0 - c.y) : c;
    gl_Position = vec4(c * 2.0 - 1.0, 0.0, 1.0);
}
)";
const char* kAddFrag = R"(
in vec2 vAt;
uniform sampler2D uPicture;
out vec4 color;
void main() { color = texture(uPicture, vAt); }
)";
const char* kResolveFrag = R"(
in vec2 vAt;
uniform sampler2D uPicture;
uniform float uAspect;
uniform int uBack;
uniform bool uScreen;
out vec4 color;
// Bright light becomes white softly, and the colours stay what they are (the "PBR Neutral" curve of Khronos)
vec3 soft(vec3 c) {
    float x = min(c.r, min(c.g, c.b)), o = x < 0.08 ? x - 6.25 * x * x : 0.04;
    c -= o;
    float p = max(c.r, max(c.g, c.b));
    if (p < 0.76) return c;
    float q = 1.0 - 0.0576 / (p - 0.52);
    c *= q / p;
    return mix(c, vec3(q), 1.0 - 1.0 / (0.15 * (p - q) + 1.0));
}
vec3 back() { // as it is seen, not as light
    float d = length((vAt - vec2(0.5, 0.55)) * vec2(min(uAspect, 1.6) * 0.8, 1.0));
    if (uBack == 0) return mix(vec3(0.90, 0.91, 0.925), vec3(0.62, 0.64, 0.67), smoothstep(0.1, 1.0, d));
    if (uBack == 1) return vec3(1.0);
    if (uBack == 2) return mix(vec3(0.25, 0.26, 0.29), vec3(0.06, 0.06, 0.08), smoothstep(0.0, 0.9, d));
    if (uBack == 3) return mix(vec3(0.86, 0.92, 0.97), vec3(0.36, 0.56, 0.78), smoothstep(0.0, 1.0, vAt.y));
    if (uBack == 4) return mix(vec3(0.97, 0.90, 0.80), vec3(0.80, 0.62, 0.47), smoothstep(0.1, 1.0, d));
    vec2 c = floor(gl_FragCoord.xy / 16.0);
    return vec3(mod(c.x + c.y, 2.0) < 0.5 ? 0.80 : 0.92);
}
void main() {
    vec4 p = texture(uPicture, vAt);
    vec3 c = p.a > 0.001 ? max(soft(p.rgb / p.a), 0.0) : vec3(0.0);
    if (uBack == 5 && !uScreen) { color = vec4(pow(c, vec3(1.0 / 2.2)) * p.a, p.a); return; }
    c = mix(pow(back(), vec3(2.2)), c, p.a);
    float grain = fract(52.9829189 * fract(dot(floor(gl_FragCoord.xy), vec2(0.06711056, 0.00583715)))) - 0.5; // hides steps in slow changes
    color = vec4(pow(c, vec3(1.0 / 2.2)) + grain / 255.0, 1.0);
}
)";

float halton(int i, int base) {
    float f = 1, r = 0;
    for (; i > 0; i /= base) { f /= float(base); r += f * float(i % base); }
    return r;
}
constexpr float kPi = 3.14159265f;
Vec3 unit(Vec3 v) { return v * (1 / std::max(1e-6f, length(v))); }
float linear(float c) { return std::pow(c, 2.2f); }
struct Room { Vec3 key, sky, ground; };
Room room(const StudioLook& look) {
    Vec3 ground{0.42f, 0.42f, 0.43f};
    if (look.backdrop == Backdrop::White || look.backdrop == Backdrop::None) ground = {0.55f, 0.55f, 0.55f};
    if (look.backdrop == Backdrop::Dark) ground = {0.13f, 0.13f, 0.15f};
    if (look.backdrop == Backdrop::Sky) ground = {0.38f, 0.42f, 0.47f};
    if (look.backdrop == Backdrop::Warm) ground = {0.52f, 0.44f, 0.36f};
    const float b = look.bright;
    return {Vec3{0.78f, 0.76f, 0.73f} * b, Vec3{0.60f, 0.62f, 0.65f} * b, ground * b};
}
} // namespace

Studio::Surface Studio::surface(const char* fragment, bool cut) {
    Surface s{};
    const char* section = "#define SECTION\n";
    s.id = buildProgram(kStudioVert, fragment, cut ? section : "", cut ? (std::string(section) + kLights).c_str() : kLights);
    const auto at = [&](const char* name) { return glGetUniformLocation(s.id, name); };
    s.mvp = at("uMvp"); s.light = at("uLight"); s.texel = at("uTexel"); s.to = at("uTo"); s.key = at("uKey"); s.sky = at("uSky"); s.ground = at("uGround");
    s.cut = at("uCut"); s.eye = at("uEyeAt"); s.base = at("uBase"); s.matter = at("uMatter"); s.turn = at("uTurn"); s.quick = at("uQuick"); s.size = at("uSize");
    return s;
}
bool Studio::readyToCut() {
    if (!m_bodyCut.id) m_bodyCut = surface(kBodyFrag, true);
    if (!m_depthCut) {
        m_depthCut = buildProgram(kDepthVert, kDepthFrag, "#define SECTION\n", "#define SECTION\n");
        m_depthCutMvp = glGetUniformLocation(m_depthCut, "uMvp");
        m_depthCutPlane = glGetUniformLocation(m_depthCut, "uCut");
    }
    return m_bodyCut.id && m_depthCut;
}
bool Studio::ready() {
    if (m_failed) return false;
    if (m_body.id) return true;
    m_body = surface(kBodyFrag, false);
    m_floor = surface(kFloorFrag, false);
    m_depth = buildProgram(kDepthVert, kDepthFrag);
    m_add = buildProgram(kScreenVert, kAddFrag);
    m_resolve = buildProgram(kScreenVert, kResolveFrag);
    if (!m_body.id || !m_floor.id || !m_depth || !m_add || !m_resolve) { m_failed = true; return false; }
    m_depthMvp = glGetUniformLocation(m_depth, "uMvp");
    m_resolveAspect = glGetUniformLocation(m_resolve, "uAspect");
    m_resolveBack = glGetUniformLocation(m_resolve, "uBack");
    m_resolveScreen = glGetUniformLocation(m_resolve, "uScreen");
    m_resolveTurned = glGetUniformLocation(m_resolve, "uTurned");
    glGenVertexArrays(1, &m_empty);
    glGenVertexArrays(1, &m_ground);
    glGenBuffers(1, &m_corners);

    GLint many = 0; // light that is brighter than white needs more than 8 bits
    glGetIntegerv(GL_NUM_EXTENSIONS, &many);
    m_float = false;
    for (GLint i = 0; i < many; ++i) {
        const char* name = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, GLuint(i)));
        if (name && (!std::strcmp(name, "GL_EXT_color_buffer_float") || !std::strcmp(name, "GL_EXT_color_buffer_half_float"))) m_float = true;
    }

    glGenTextures(1, &m_shadow);
    glBindTexture(GL_TEXTURE_2D, m_shadow);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_DEPTH_COMPONENT24, 2 * kTile, 2 * kTile);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glBindTexture(GL_TEXTURE_2D, 0);
    glGenFramebuffers(1, &m_shadowFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, m_shadow, 0);
    const GLenum none = GL_NONE;
    glDrawBuffers(1, &none);
    glReadBuffer(GL_NONE);
    m_failed = glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE;
    return !m_failed;
}

void Studio::close() {
    if (!m_body.id) return;
    drop(m_one);
    drop(m_sum);
    drop(m_shotOne);
    drop(m_shotSum);
    glDeleteFramebuffers(1, &m_shadowFbo);
    glDeleteTextures(1, &m_shadow);
    glDeleteVertexArrays(1, &m_empty);
    glDeleteVertexArrays(1, &m_ground);
    glDeleteBuffers(1, &m_corners);
    for (const GLuint p : {m_body.id, m_floor.id, m_depth, m_add, m_resolve, m_bodyCut.id, m_depthCut}) if (p) glDeleteProgram(p);
    forget();
}
void Studio::drop(Target& t) {
    if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
    if (t.color) glDeleteTextures(1, &t.color);
    if (t.depth) glDeleteRenderbuffers(1, &t.depth);
    t = {};
}
bool Studio::fits(Target& t, int width, int height, bool depth) const {
    if (t.fbo && t.width == width && t.height == height) return true;
    drop(t);
    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glGenTextures(1, &t.color);
    glBindTexture(GL_TEXTURE_2D, t.color);
    glTexStorage2D(GL_TEXTURE_2D, 1, m_float ? GL_RGBA16F : GL_SRGB8_ALPHA8, width, height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.color, 0);
    if (depth) {
        glGenRenderbuffers(1, &t.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, t.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, t.depth);
    }
    t.width = width;
    t.height = height;
    while (glGetError() != GL_NO_ERROR) {}
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) return true;
    drop(t);
    return false;
}

bool Studio::same(const View& a, const View& b) {
    const Camera &c = a.camera, &d = b.camera;
    const Section &s = a.section, &t = b.section;
    return a.content == b.content && a.look == b.look && s.on == t.on && s.at == t.at && s.normal.x == t.normal.x && s.normal.y == t.normal.y && s.normal.z == t.normal.z && a.px.x == b.px.x && a.px.y == b.px.y && c.yaw == d.yaw && c.pitch == d.pitch && c.halfHeight == d.halfHeight &&
           c.sceneRadius == d.sceneRadius && c.target.x == d.target.x && c.target.y == d.target.y && c.target.z == d.target.z;
}

void Studio::step(const View& v, Target& into, int index) {
    const bool quick = index == 0, cut = v.section.on && readyToCut();
    const Vec3 n = v.section.normal;
    const Surface& shape = cut ? m_bodyCut : m_body;
    const Vec3 middle = (v.min + v.max) * 0.5f;
    const float radius = std::max(1e-3f, length(v.max - v.min) / 2) * 1.02f;

    // Where the light comes from in this step: from a part of the lamp, and from three places of the room
    Vec3 to[4];
    const float angle = (v.look.light - 25) * kPi / 180, high = 52 * kPi / 180;
    const Vec3 lamp{std::cos(high) * std::cos(angle), std::cos(high) * std::sin(angle), std::sin(high)};
    const Vec3 side = unit(cross(lamp, {0, 0, 1})), over = cross(side, lamp);
    const float r = quick ? 0 : 0.13f * std::sqrt(halton(index, 2)), w = 2 * kPi * halton(index, 3);
    to[0] = unit(lamp + side * (r * std::cos(w)) + over * (r * std::sin(w)));
    for (int k = 1; k < 4; ++k) {
        const int i = 3 * index + k;
        const float z = 1 - 2 * halton(i, 2), flat = std::sqrt(std::max(0.f, 1 - z * z)), turn = 2 * kPi * halton(i, 3);
        to[k] = {flat * std::cos(turn), flat * std::sin(turn), z};
    }

    // The part as each light sees it
    float light[4][16];
    glBindFramebuffer(GL_FRAMEBUFFER, m_shadowFbo);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glClear(GL_DEPTH_BUFFER_BIT);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 2);
    glUseProgram(cut ? m_depthCut : m_depth);
    if (cut) glUniform4f(m_depthCutPlane, n.x, n.y, n.z, v.section.at);
    glBindVertexArray(v.faces);
    const auto glass = [](const MeshBody& b) { return b.paint.material == Material::Glass; };
    for (int k = 0; k < 4; ++k) {
        const Vec3 d = to[k], x = unit(std::abs(d.z) > 0.99f ? cross({0, 1, 0}, d) : cross({0, 0, 1}, d)), y = cross(d, x);
        const Vec3 rows[3] = {x * (1 / radius), y * (1 / radius), d * (-1 / radius)};
        Mat4 m;
        for (int i = 0; i < 3; ++i) { m.m[i] = rows[i].x; m.m[4 + i] = rows[i].y; m.m[8 + i] = rows[i].z; m.m[12 + i] = -dot(rows[i], middle); }
        for (int i = 0; i < 16; ++i) light[k][i] = i % 4 == 3 ? m.m[i] : m.m[i] * 0.5f + (i >= 12 ? 0.5f : 0.f); // from -1..1 to 0..1
        if (quick && k) continue;
        glViewport(k % 2 * kTile, k / 2 * kTile, kTile, kTile);
        glUniformMatrix4fv(cut ? m_depthCutMvp : m_depthMvp, 1, GL_FALSE, m.m);
        for (const auto& b : *v.bodies) if (b.count && !(glass(b) && index % 3)) glDrawArrays(GL_TRIANGLES, b.first, b.count);
    }
    glDisable(GL_POLYGON_OFFSET_FILL);

    glBindFramebuffer(GL_FRAMEBUFFER, into.fbo);
    glViewport(0, 0, into.width, into.height);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (cut ? GL_STENCIL_BUFFER_BIT : 0));
    const Vec2 size{float(into.width), float(into.height)};
    Mat4 moved; // by a part of a pixel, so that edges become smooth
    if (!quick) { moved.m[12] = (halton(index, 5) - 0.5f) * 2 / size.x; moved.m[13] = (halton(index, 7) - 0.5f) * 2 / size.y; }
    const Mat4 mvp = moved * v.camera.viewProjection(size);
    const Room light_ = room(v.look);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_shadow);
    const auto use = [&](const Surface& s) {
        glUseProgram(s.id);
        glUniformMatrix4fv(s.mvp, 1, GL_FALSE, mvp.m);
        glUniformMatrix4fv(s.light, 4, GL_FALSE, light[0]);
        glUniform3fv(s.to, 4, &to[0].x);
        glUniform1f(s.texel, 2 * radius / kTile * (quick ? 6 : 1)); // the quick lamp is blurred over some pixels
        glUniform3f(s.key, light_.key.x, light_.key.y, light_.key.z);
        glUniform3f(s.sky, light_.sky.x, light_.sky.y, light_.sky.z);
        glUniform3f(s.ground, light_.ground.x, light_.ground.y, light_.ground.z);
        glUniform1i(s.quick, quick);
        glUniform1f(s.size, radius);
    };
    use(shape);
    if (cut) glUniform4f(shape.cut, n.x, n.y, n.z, v.section.at);
    const Vec3 eye = v.camera.target + v.camera.direction() * (std::max(radius, v.camera.halfHeight) * 5); // nearer than it is drawn: flat faces shine more lively
    glUniform3f(shape.eye, eye.x, eye.y, eye.z);
    glUniform2f(shape.turn, std::cos(angle), std::sin(angle));
    // A rectangle; the points go along two of its sides
    const auto flat = [&](Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 up) {
        TriVertex at[4]{};
        const Vec3 p[4] = {a, b, c, d};
        for (int i = 0; i < 4; ++i) at[i] = {{p[i].x, p[i].y, p[i].z}, {up.x, up.y, up.z}, 0};
        glBindVertexArray(m_ground);
        glBindBuffer(GL_ARRAY_BUFFER, m_corners);
        glBufferData(GL_ARRAY_BUFFER, sizeof at, at, GL_DYNAMIC_DRAW);
        for (GLuint i = 0; i < 2; ++i) { glEnableVertexAttribArray(i); glVertexAttribPointer(i, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), reinterpret_cast<const void*>(i ? offsetof(TriVertex, n) : offsetof(TriVertex, p))); }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    };
    // The plane of the section where the stencil allows it. It gets the material of the body, so that one looks at solid matter.
    const bool fill = cut && dot(n, v.camera.direction()) > 1e-3f; // from the other side the cut is not seen
    const auto plane = [&] {
        const Vec3 x = unit(std::abs(n.z) > 0.9f ? cross({0, 1, 0}, n) : cross({0, 0, 1}, n)) * (radius * 1.1f), y = cross(n, x), o = middle + n * (v.section.at - dot(n, middle));
        flat(o - x - y, o + x - y, o - x + y, o + x + y, n);
        glBindVertexArray(v.faces);
    };
    const auto matter = [&](const MeshBody& b) {
        const Substance& s = substance(b.paint.material);
        glUniform3f(shape.base, linear(b.paint.color[0]), linear(b.paint.color[1]), linear(b.paint.color[2]));
        glUniform3f(shape.matter, s.metal, s.rough, b.paint.material == Material::Wood ? 1.f : glass(b) ? 2.f : 0.f);
    };
    const auto body = [&](const MeshBody& b) { matter(b); glDrawArrays(GL_TRIANGLES, b.first, b.count); };
    bool clear = false;
    if (fill) { // whoever sees the inside of a wall looks into its body through the cut
        glEnable(GL_STENCIL_TEST);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }
    std::vector<const MeshBody*> kinds; // one for each paint
    for (const auto& b : *v.bodies) if (glass(b)) clear = true; else if (b.count) {
        if (fill) {
            const auto like = [&](const MeshBody* k) { return k->paint == b.paint; };
            size_t i = size_t(std::find_if(kinds.begin(), kinds.end(), like) - kinds.begin());
            if (i == kinds.size() && i < 255) kinds.push_back(&b);
            i = std::min<size_t>(i, 254);
            glStencilFuncSeparate(GL_FRONT, GL_ALWAYS, 0, 0xFF);
            glStencilFuncSeparate(GL_BACK, GL_ALWAYS, GLint(i + 1), 0xFF);
        }
        body(b);
    }
    if (fill) {
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
        for (size_t i = 0; i < kinds.size(); ++i) { glStencilFunc(GL_EQUAL, GLint(i + 1), 0xFF); matter(*kinds[i]); plane(); }
        glDisable(GL_STENCIL_TEST);
    }

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    if (v.look.floor && v.camera.direction().z > 0.02f) {
        const float low = cut && n.z < -0.999f ? std::clamp(-v.section.at, v.min.z, v.max.z) : v.min.z; // the part stands on what is left of it
        const float z = low - radius * 0.0005f, reach = radius * 5;
        use(m_floor);
        glUniform3f(m_floor.eye, middle.x, middle.y, middle.z);
        flat({middle.x - reach, middle.y - reach, z}, {middle.x + reach, middle.y - reach, z}, {middle.x - reach, middle.y + reach, z}, {middle.x + reach, middle.y + reach, z}, {});
    }
    if (clear) { // first the walls at the back
        glBindVertexArray(v.faces);
        glUseProgram(shape.id);
        glEnable(GL_CULL_FACE);
        for (const GLenum hidden : {GL_FRONT, GL_BACK}) { glCullFace(hidden); for (const auto& b : *v.bodies) if (glass(b) && b.count) body(b); }
        glDisable(GL_CULL_FACE);
        if (fill) for (const auto& b : *v.bodies) if (glass(b) && b.count) { // here the look goes on through the walls: it came in through the cut where it leaves the body once more than it enters it
            glClear(GL_STENCIL_BUFFER_BIT);
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(GL_ALWAYS, 0, 0xFF);
            glStencilOpSeparate(GL_BACK, GL_KEEP, GL_KEEP, GL_INCR_WRAP);
            glStencilOpSeparate(GL_FRONT, GL_KEEP, GL_KEEP, GL_DECR_WRAP);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDisable(GL_DEPTH_TEST);
            body(b);
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glEnable(GL_DEPTH_TEST);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
            glStencilFunc(GL_NOTEQUAL, 0, 0xFF);
            plane();
            glDisable(GL_STENCIL_TEST);
        }
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Studio::add(const Target& from, Target& to, float share) {
    glBindFramebuffer(GL_FRAMEBUFFER, to.fbo);
    glViewport(0, 0, to.width, to.height);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(m_add);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, from.color);
    if (share < 1) { glEnable(GL_BLEND); glBlendColor(0, 0, 0, share); glBlendFunc(GL_CONSTANT_ALPHA, GL_ONE_MINUS_CONSTANT_ALPHA); }
    glBindVertexArray(m_empty);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Studio::resolve(const View& v, const Target& from, bool screen, bool turned) {
    glViewport(0, 0, from.width, from.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glUseProgram(m_resolve);
    glUniform1f(m_resolveAspect, float(from.width) / float(from.height));
    glUniform1i(m_resolveBack, int(v.look.backdrop));
    glUniform1i(m_resolveScreen, screen);
    glUniform1i(m_resolveTurned, turned);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, from.color);
    glBindVertexArray(m_empty);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

Studio::Next Studio::draw(const View& v, GLuint target) {
    using Clock = std::chrono::steady_clock;
    const int width = int(v.px.x), height = int(v.px.y);
    if (!ready() || !fits(m_one, width, height, true) || !fits(m_sum, width, height, false)) { glBindFramebuffer(GL_FRAMEBUFFER, target); return Next::Nothing; }
    if (m_steps < 0 || !same(v, m_last)) {
        step(v, m_one, 0);
        add(m_one, m_sum, 1);
        m_steps = 0;
        m_weight = kQuickWeight;
        m_changed = Clock::now();
    } else if (m_steps < kSteps && m_float && Clock::now() - m_changed > std::chrono::milliseconds(kStillMs)) {
        for (int k = 0; k < 2 && m_steps < kSteps; ++k) {
            step(v, m_one, ++m_steps);
            m_weight += 1;
            add(m_one, m_sum, 1 / m_weight);
        }
    }
    m_last = v;
    m_last.bodies = nullptr;
    glBindFramebuffer(GL_FRAMEBUFFER, target);
    resolve(v, m_sum, true, false);
    return m_steps >= kSteps || !m_float ? Next::Nothing : m_steps ? Next::Now : Next::Later;
}

Studio::Made Studio::picture(const View& v, int width, int height, unsigned char* out) {
    using Clock = std::chrono::steady_clock;
    GLint before = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &before);
    const auto stop = [&](Made made) {
        drop(m_shotOne);
        drop(m_shotSum);
        m_shotSteps = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(before));
        return made;
    };
    if (!m_shotSteps || m_shot.content != v.content || m_shotSum.width != width || m_shotSum.height != height) { m_shot = v; m_shotSteps = 0; }
    m_shot.bodies = v.bodies;
    m_shot.faces = v.faces;
    if (!ready() || !fits(m_shotOne, width, height, true) || !fits(m_shotSum, width, height, false)) return stop(Made::Failed);
    const int steps = m_float ? kSteps + 16 : 1;
    for (const auto begin = Clock::now(); m_shotSteps < steps;) {
        step(m_shot, m_shotOne, m_float ? m_shotSteps + 1 : 0);
        add(m_shotOne, m_shotSum, 1 / float(++m_shotSteps));
        glFinish(); // otherwise the time says nothing
        if (m_shotSteps < steps && Clock::now() - begin > std::chrono::milliseconds(60)) { glBindFramebuffer(GL_FRAMEBUFFER, GLuint(before)); return Made::More; }
    }
    drop(m_shotOne); // its memory is needed for the next one
    Target last;
    bool done = false;
    glGenFramebuffers(1, &last.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, last.fbo);
    GLuint pixels = 0;
    glGenRenderbuffers(1, &pixels);
    glBindRenderbuffer(GL_RENDERBUFFER, pixels);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, pixels);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    while (glGetError() != GL_NO_ERROR) {}
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        resolve(m_shot, m_shotSum, false, true);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, out);
        done = glGetError() == GL_NO_ERROR;
    }
    glDeleteRenderbuffers(1, &pixels);
    drop(last);
    return stop(done ? Made::Done : Made::Failed);
}

} // namespace tabcad
