#include "SceneRenderer.h"
#include "Shaders.h"
#include "core/model/Picture.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>
#ifdef __ANDROID__
#include <android/log.h>
#define TABCAD_ERROR(...) __android_log_print(ANDROID_LOG_ERROR, "TabCAD", __VA_ARGS__)
#else
#define TABCAD_ERROR(...) std::fprintf(stderr, __VA_ARGS__)
#endif

namespace tabcad {
namespace {

constexpr float kSureDistance = 6; // dp; so close to an edge the edge is meant

const char* kHeader = "#version 300 es\nprecision highp float;\nprecision highp int;\n";

const char* kFaceVert = R"(
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in uint aId;
uniform mat4 uMvp;
uniform float uBias;
out vec3 vNormal;
flat out uint vId;
#ifdef SECTION
uniform vec4 uCut;
out float vOver;
#endif
void main() {
    vNormal = aNormal; vId = aId; gl_Position = uMvp * vec4(aPos, 1.0); gl_Position.z -= uBias;
#ifdef SECTION
    vOver = dot(aPos, uCut.xyz) - uCut.w;
#endif
}
)";

const char* kFaceFrag = R"(
in vec3 vNormal;
flat in uint vId;
uniform bool uIds;
uniform vec3 uColor;
uniform vec3 uEye;
uniform vec3 uUp;
uniform float uAlpha; // below 1 the colour is flat
#ifdef SECTION
in float vOver;
#endif
out vec4 color;
void main() {
#ifdef SECTION
    if (vOver > 0.001) discard;
#endif
    if (uIds) {
        color = vec4(float(vId & 255u), float((vId >> 8) & 255u), float((vId >> 16) & 255u), 255.0) / 255.0;
        return;
    }
    if (uAlpha < 1.0) { color = vec4(uColor, uAlpha); return; }
    vec3 n = normalize(vNormal);
    float head = max(dot(n, uEye), 0.0);
    float top = max(dot(n, normalize(uEye + uUp * 1.5)), 0.0);
    color = vec4(uColor * (0.35 + 0.35 * head + 0.40 * top), 1.0);
}
)";

// A picture on a plane; its corners come as uniforms
const char* kCanvasVert = R"(
uniform mat4 uMvp;
uniform vec3 uCorners[4];
out vec2 vAt;
void main() {
    int k = gl_VertexID == 2 ? 3 : gl_VertexID == 3 ? 2 : gl_VertexID; // a strip
    vAt = vec2(k == 1 || k == 2 ? 1.0 : 0.0, k > 1 ? 0.0 : 1.0);
    gl_Position = uMvp * vec4(uCorners[k], 1.0);
    gl_Position.z -= 0.0003;
}
)";
const char* kCanvasFrag = R"(
uniform sampler2D uPicture;
uniform float uAlpha;
in vec2 vAt;
out vec4 color;
void main() { color = texture(uPicture, vAt); color.a *= uAlpha; }
)";

// Each segment is one instance expanded to a screen-space quad, because
// glLineWidth above 1 is not guaranteed on tablets.
const char* kLineVert = R"(
layout(location=0) in vec3 aA;
layout(location=1) in vec3 aB;
layout(location=2) in uint aId;
uniform mat4 uMvp;
uniform vec2 uViewport;
uniform float uWidth;
uniform float uBias;
flat out uint vId;
#ifdef SECTION
uniform vec4 uCut;
out float vOver;
#endif
void main() {
    vId = aId;
#ifdef SECTION
    vOver = dot((gl_VertexID >> 1) == 0 ? aA : aB, uCut.xyz) - uCut.w;
#endif
    vec4 a = uMvp * vec4(aA, 1.0);
    vec4 b = uMvp * vec4(aB, 1.0);
    vec2 d = (b.xy - a.xy) * uViewport;
    float len = length(d);
    d = len > 1e-6 ? d / len : vec2(1.0, 0.0);
    float end = float(gl_VertexID >> 1);
    float side = float(gl_VertexID & 1) * 2.0 - 1.0;
    vec4 p = mix(a, b, end);
    vec2 off = vec2(-d.y, d.x) * side + d * (end * 2.0 - 1.0) * 0.5;
    p.xy += off * uWidth / uViewport;
    p.z -= uBias; // pull in front of the adjacent faces
    gl_Position = p;
}
)";

const char* kLineFrag = R"(
flat in uint vId;
uniform bool uIds;
uniform vec3 uColor;
#ifdef SECTION
in float vOver;
#endif
out vec4 color;
void main() {
#ifdef SECTION
    if (vOver > 0.001) discard;
#endif
    if (uIds) color = vec4(float(vId & 255u), float((vId >> 8) & 255u), float((vId >> 16) & 255u), 255.0) / 255.0;
    else color = vec4(uColor, 1.0);
}
)";

// The whole screen projected onto the ground. With parallel projection every value
// is linear across it, so four corners are enough.
const char* kGridVert = R"(
uniform vec2 uOrigin;
uniform vec2 uDx;
uniform vec2 uDy;
uniform vec2 uDepth;
out vec2 vAt;
out float vDepth;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    vAt = uOrigin + uDx * c.x + uDy * c.y;
    vDepth = uDepth.x + uDepth.y * c.y;
    gl_Position = vec4(c, 0.0, 1.0);
}
)";

const char* kGridFrag = R"(
in vec2 vAt;
in float vDepth;
uniform vec2 uBase;  // vAt is relative to this point, which keeps it exact far from the origin
uniform vec2 uPixel; // millimetres per pixel across the lines of each direction
uniform float uStep;
uniform float uMinor;
uniform float uWidth;
uniform vec3 uColor;
out vec4 color;
float lines(float step) {
    vec2 mm = abs(fract(vAt / step - 0.5) - 0.5) * step;
    vec2 c = clamp(uWidth * 0.5 + 0.5 - mm / uPixel, 0.0, 1.0) * (1.0 - smoothstep(0.08, 0.25, uPixel / step)); // too dense at a flat angle
    return max(c.x, c.y);
}
void main() {
    float a = max(lines(uStep) * uMinor, lines(uStep * 10.0));
    vec3 rgb = uColor;
    vec2 axis = clamp(uWidth * 0.8 + 0.5 - abs(vAt + uBase) / uPixel, 0.0, 1.0);
    if (axis.y > 0.0) { rgb = vec3(0.80, 0.27, 0.25); a = axis.y; }
    else if (axis.x > 0.0) { rgb = vec3(0.30, 0.62, 0.28); a = axis.x; }
    if (a < 0.01) discard;
    color = vec4(rgb, a);
    gl_FragDepth = clamp(vDepth * 0.5 + 0.5 + 0.0002, 0.0, 1.0); // never cut off, and just behind a face lying on the ground
}
)";

// The plane of a section over the whole screen; its depth is linear there too.
const char* kFillVert = R"(
uniform vec3 uDepth;
void main() {
    vec2 c = vec2(float(gl_VertexID & 1), float(gl_VertexID >> 1)) * 2.0 - 1.0;
    gl_Position = vec4(c, uDepth.x + uDepth.y * c.x + uDepth.z * c.y, 1.0);
}
)";

const char* kFillFrag = R"(
uniform bool uIds;
uniform float uHatch; // pixels between two lines
out vec4 color;
void main() {
    float line = abs(fract((gl_FragCoord.x + gl_FragCoord.y) / uHatch) - 0.5) * uHatch;
    color = uIds ? vec4(0.0) : vec4(mix(vec3(0.62, 0.36, 0.12), vec3(0.93, 0.62, 0.30), smoothstep(0.4, 1.4, line)), 1.0);
}
)";

struct Look { Vec3 back, face, edge, grid, selectedFace, hoverFace, selected, hover, failed; float width; Vec3 frame{}, fill{}, outline{}; bool outlined = false; };
Vec3 mix(Vec3 a, Vec3 b, float t) { return a * (1 - t) + b * t; }
Vec3 rgb(int c) { return {float(c >> 16 & 255) / 255, float(c >> 8 & 255) / 255, float(c & 255) / 255}; }
float bright(Vec3 c) { return dot(c, {0.30f, 0.59f, 0.11f}); }
Look look(const SceneStyle& s) {
    static const Look light{{0.905f, 0.922f, 0.940f}, {0.66f, 0.69f, 0.73f}, {0.13f, 0.15f, 0.18f}, {0.800f, 0.827f, 0.855f}, {0.35f, 0.62f, 0.92f},
                            {0.62f, 0.76f, 0.90f}, {0.05f, 0.42f, 0.90f}, {0.25f, 0.62f, 0.98f}, {0.88f, 0.10f, 0.10f}, 1.4f};
    static const Look dark = [] { Look l = light; l.back = {0.165f, 0.188f, 0.220f}; l.grid = {0.235f, 0.262f, 0.300f}; return l; }();
    static const Look strongLight{{1, 1, 1}, {0.82f, 0.82f, 0.82f}, {0, 0, 0}, {0.55f, 0.55f, 0.55f}, {0.25f, 0.50f, 1.0f},
                                  {1.0f, 0.78f, 0.35f}, {0, 0.15f, 1.0f}, {0.90f, 0.40f, 0}, {0.85f, 0, 0}, 2.2f};
    static const Look strongDark{{0, 0, 0}, {0.40f, 0.40f, 0.40f}, {1, 1, 1}, {0.42f, 0.42f, 0.42f}, {0.10f, 0.50f, 1.0f},
                                 {0.80f, 0.62f, 0.10f}, {0.20f, 0.80f, 1.0f}, {1.0f, 0.82f, 0}, {1.0f, 0.25f, 0.25f}, 2.2f};
    Look l = s.contrast ? (s.dark ? strongDark : strongLight) : s.dark ? dark : light;
    const OwnColors& own = s.own;
    if (own.edge >= 0) l.edge = rgb(own.edge);
    if (own.back >= 0) { l.back = rgb(own.back); l.grid = mix(l.back, s.dark ? Vec3{1, 1, 1} : Vec3{0, 0, 0}, 0.42f); }
    if (own.selected >= 0) {
        l.selected = rgb(own.selected);
        l.selectedFace = mix(l.face, l.selected, 0.7f);
        l.hoverFace = mix(l.face, l.selected, 0.35f);
        l.hover = mix(l.selected, bright(l.selected) > 0.7f ? Vec3{0, 0, 0} : Vec3{1, 1, 1}, 0.3f);
    }
    if (own.failed >= 0) l.failed = rgb(own.failed);
    l.frame = own.frame >= 0 ? rgb(own.frame) : s.dark ? Vec3{0.95f, 0.68f, 0.25f} : Vec3{0.80f, 0.48f, 0.05f};
    l.outlined = own.outline >= 0;
    if (l.outlined) l.outline = rgb(own.outline);
    l.fill = l.outlined && bright(l.back) > 0.5f ? l.outline : l.selected; // a light area would not be seen on a light ground
    return l;
}

GLuint compile(GLenum type, const char* with, const char* body) {
    const char* parts[] = {kHeader, with, body};
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 3, parts, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetShaderInfoLog(s, sizeof log, nullptr, log);
        TABCAD_ERROR("shader error: %s", log);
    }
    return s;
}

const void* at(size_t offset) { return reinterpret_cast<const void*>(offset); }

} // namespace

GLuint buildProgram(const char* vertex, const char* fragment, const char* beforeVertex, const char* beforeFragment) {
    const GLuint v = compile(GL_VERTEX_SHADER, beforeVertex, vertex), f = compile(GL_FRAGMENT_SHADER, beforeFragment, fragment);
    const GLuint id = glCreateProgram();
    glAttachShader(id, v);
    glAttachShader(id, f);
    glLinkProgram(id);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (ok) return id;
    char log[1024] = "";
    glGetProgramInfoLog(id, sizeof log, nullptr, log);
    TABCAD_ERROR("link error: %s", log);
    glDeleteProgram(id);
    return 0;
}

SceneRenderer::Program SceneRenderer::build(const char* vertex, const char* fragment, const char* with) {
    Program p;
    const GLuint id = p.id = buildProgram(vertex, fragment, with, with);
    if (!id) return p;
    p.mvp = glGetUniformLocation(id, "uMvp");
    p.ids = glGetUniformLocation(id, "uIds");
    p.alpha = glGetUniformLocation(id, "uAlpha");
    p.eye = glGetUniformLocation(id, "uEye");
    p.up = glGetUniformLocation(id, "uUp");
    p.viewport = glGetUniformLocation(id, "uViewport");
    p.width = glGetUniformLocation(id, "uWidth");
    p.color = glGetUniformLocation(id, "uColor");
    p.bias = glGetUniformLocation(id, "uBias");
    p.origin = glGetUniformLocation(id, "uOrigin");
    p.dx = glGetUniformLocation(id, "uDx");
    p.dy = glGetUniformLocation(id, "uDy");
    p.depth = glGetUniformLocation(id, "uDepth");
    p.base = glGetUniformLocation(id, "uBase");
    p.pixel = glGetUniformLocation(id, "uPixel");
    p.step = glGetUniformLocation(id, "uStep");
    p.minor = glGetUniformLocation(id, "uMinor");
    p.cut = glGetUniformLocation(id, "uCut");
    p.hatch = glGetUniformLocation(id, "uHatch");
    return p;
}

// The program for this frame, ready to use. The ones for a section are slower, so they are apart.
const SceneRenderer::Program& SceneRenderer::use(const Frame& f, Program& plain, Program& cut, const char* vertex, const char* fragment) {
    if (f.section.on && !cut.id) cut = build(vertex, fragment, "#define SECTION\n");
    const Program& p = f.section.on && cut.id ? cut : plain;
    glUseProgram(p.id);
    if (&p == &plain) return p;
    const Vec3 n = f.section.normal;
    glUniform4f(p.cut, n.x, n.y, n.z, f.section.at);
    return p;
}

// Whoever sees the inside of a wall looks into a body through the cut. drawBody() marks these places,
// here the plane is drawn there, also into the depth, so that it hides what is behind it.
void SceneRenderer::fillCut(const Camera& cam, const Frame& f) {
    const Vec3 n = f.section.normal, d = cam.direction();
    const float towards = dot(n, d);
    if (!m_fill.id) m_fill = build(kFillVert, kFillFrag);
    const float hy = cam.halfHeight, hx = hy * f.aspect;
    // Along the view from the point c of the whole screen to the plane, in depths: middle, and for each step of c
    const float middle = -(f.section.at - dot(n, cam.target)) / towards / f.depth, x = dot(n, cam.right()) * hx / towards / f.depth, y = dot(n, cam.up()) * hy / towards / f.depth;
    glUseProgram(m_fill.id);
    glUniform3f(m_fill.depth, middle - x * f.shift.x / f.scale.x - y * f.shift.y / f.scale.y, x / f.scale.x, y / f.scale.y);
    glUniform1i(m_fill.ids, f.ids);
    glUniform1f(m_fill.hatch, 9 * f.density);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_EQUAL, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glDepthFunc(GL_ALWAYS);
    glBindVertexArray(m_emptyVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glDepthFunc(GL_LEQUAL);
    glDisable(GL_STENCIL_TEST);
}

void SceneRenderer::init() {
    *this = SceneRenderer();
    m_faces = build(kFaceVert, kFaceFrag);
    m_lines = build(kLineVert, kLineFrag);
    m_grid = build(kGridVert, kGridFrag);
    for (Buffer* b : {&m_faceBuffer, &m_lineBuffer, &m_gridBuffer, &m_previewFaces, &m_previewLines, &m_areaBuffer, &m_curveBuffer, &m_pointBuffer, &m_planeBuffer, &m_frameBuffer, &m_previewPlanes, &m_previewFrames, &m_originPlanes, &m_originFrames}) {
        glGenVertexArrays(1, &b->vao);
        glGenBuffers(1, &b->vbo);
    }
    glGenVertexArrays(1, &m_emptyVao);
}

void SceneRenderer::setMesh(const Mesh& mesh) {
    uploadFaces(m_faceBuffer, mesh.triangles);
    uploadLines(m_lineBuffer, mesh.segments);
    uploadFaces(m_areaBuffer, mesh.areas);
    m_freeAreas = mesh.freeAreas;
    uploadLines(m_curveBuffer, mesh.curves);
    uploadFaces(m_planeBuffer, mesh.planes);
    uploadLines(m_frameBuffer, mesh.frames);
    m_points = mesh.points;
    setBodies(mesh.bodies);
    useCanvases(m_canvases, mesh.canvases);
    m_min = {mesh.min[0], mesh.min[1], mesh.min[2]};
    m_max = {mesh.max[0], mesh.max[1], mesh.max[2]};
    std::vector<Segment> dots; // a line without a length is as long as it is wide
    for (const auto& p : m_points) dots.push_back({{p.p[0], p.p[1], p.p[2]}, {p.p[0], p.p[1], p.p[2]}, p.id});
    uploadLines(m_pointBuffer, dots);
    const auto index = [](const auto& items, Ranges& ranges) { // items with the same id follow each other
        ranges.clear();
        for (size_t i = 0; i < items.size(); ++i) {
            Range& r = ranges[items[i].id];
            if (!r.count) r.first = int(i);
            ++r.count;
        }
    };
    index(mesh.triangles, m_faceRanges);
    index(mesh.segments, m_edgeRanges);
    index(mesh.areas, m_areaRanges);
    index(mesh.curves, m_curveRanges);
    index(mesh.planes, m_planeRanges);
    index(mesh.frames, m_frameRanges);

    // Ground grid on the XY plane, about ten times the size of the part.
    const float size = std::max({std::abs(mesh.min[0]), std::abs(mesh.max[0]), std::abs(mesh.min[1]), std::abs(mesh.max[1])});
    const float reach = mesh.triangles.empty() ? 50.f : std::max(size, 1.f);
    const float step = std::pow(10.f, std::floor(std::log10(reach * 0.7f)));
    const int n = 10 * int(std::ceil(reach * 1.5f / (step * 10.f)));
    std::vector<Segment> grid;
    for (int i = -n; i <= n; ++i) {
        const float a = i * step, b = n * step;
        grid.push_back({{a, -b, 0}, {a, b, 0}, 0});
        grid.push_back({{-b, a, 0}, {b, a, 0}, 0});
    }
    uploadLines(m_gridBuffer, grid);
}

void SceneRenderer::setBodies(const std::vector<MeshBody>& bodies) {
    m_bodies = bodies;
    ++m_content;
}

void SceneRenderer::setPreview(const Mesh* mesh) {
    m_preview = mesh;
    m_previewThrough = mesh && mesh->through;
    m_previewBodies = mesh ? mesh->bodies : std::vector<MeshBody>();
    uploadFaces(m_previewFaces, mesh ? mesh->triangles : std::vector<TriVertex>());
    uploadLines(m_previewLines, mesh ? mesh->segments : std::vector<Segment>());
    uploadFaces(m_previewPlanes, mesh ? mesh->planes : std::vector<TriVertex>());
    uploadLines(m_previewFrames, mesh ? mesh->frames : std::vector<Segment>());
    useCanvases(m_previewCanvases, mesh ? mesh->canvases : std::vector<CanvasMark>());
}

void SceneRenderer::useCanvases(std::vector<CanvasMark>& own, const std::vector<CanvasMark>& now) {
    own = now;
    for (const auto& c : now) {
        if (!c.picture || m_textures.count(c.picture)) continue;
        GLuint t = 0;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, c.picture->width, c.picture->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, c.picture->rgba.data());
        glGenerateMipmap(GL_TEXTURE_2D);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        m_textures[c.picture] = t;
    }
    for (auto t = m_textures.begin(); t != m_textures.end();) { // of steps and parts that are gone
        const auto same = [&](const CanvasMark& c) { return c.picture == t->first; };
        if (std::any_of(m_canvases.begin(), m_canvases.end(), same) || std::any_of(m_previewCanvases.begin(), m_previewCanvases.end(), same)) { ++t; continue; }
        glDeleteTextures(1, &t->second);
        t = m_textures.erase(t);
    }
}
void SceneRenderer::drawCanvases(const Frame& f, const std::vector<CanvasMark>& all) {
    if (all.empty()) return;
    if (!m_canvas) m_canvas = buildProgram(kCanvasVert, kCanvasFrag, "", "");
    glUseProgram(m_canvas);
    glUniformMatrix4fv(glGetUniformLocation(m_canvas, "uMvp"), 1, GL_FALSE, f.mvp.m);
    glUniform1i(glGetUniformLocation(m_canvas, "uPicture"), 0);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    glBindVertexArray(m_emptyVao);
    for (const auto& c : all) {
        const auto t = m_textures.find(c.picture);
        if (t == m_textures.end()) continue;
        glBindTexture(GL_TEXTURE_2D, t->second);
        glUniform3fv(glGetUniformLocation(m_canvas, "uCorners"), 4, &c.at[0][0]);
        glUniform1f(glGetUniformLocation(m_canvas, "uAlpha"), c.alpha);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void SceneRenderer::uploadFaces(Buffer& b, const std::vector<TriVertex>& triangles) {
    glBindVertexArray(b.vao);
    glBindBuffer(GL_ARRAY_BUFFER, b.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(triangles.size() * sizeof(TriVertex)), triangles.data(), GL_STATIC_DRAW);
    b.count = int(triangles.size());
    for (GLuint i = 0; i < 3; ++i) glEnableVertexAttribArray(i);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), at(offsetof(TriVertex, p)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), at(offsetof(TriVertex, n)));
    glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(TriVertex), at(offsetof(TriVertex, id)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

// OpenGL ES 3.0 cannot start at a later instance, so the pointers move instead.
void SceneRenderer::pointLines(int first) {
    const size_t start = size_t(first) * sizeof(Segment);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Segment), at(start + offsetof(Segment, a)));
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Segment), at(start + offsetof(Segment, b)));
    glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(Segment), at(start + offsetof(Segment, id)));
}

void SceneRenderer::uploadLines(Buffer& b, const std::vector<Segment>& segments) {
    glBindVertexArray(b.vao);
    glBindBuffer(GL_ARRAY_BUFFER, b.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(segments.size() * sizeof(Segment)), segments.data(), GL_STATIC_DRAW);
    b.count = int(segments.size());
    for (GLuint i = 0; i < 3; ++i) { glEnableVertexAttribArray(i); glVertexAttribDivisor(i, 1); }
    pointLines(0);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void SceneRenderer::drawFaces(const Frame& f, Vec3 color, const Buffer& b, Range r, float alpha, float bias) {
    if (r.count <= 0) return;
    const Program& p = use(f, m_faces, m_cutFaces, kFaceVert, kFaceFrag);
    glUniformMatrix4fv(p.mvp, 1, GL_FALSE, f.mvp.m);
    glUniform1i(p.ids, f.ids);
    glUniform3f(p.color, color.x, color.y, color.z);
    glUniform1f(p.alpha, alpha);
    glUniform1f(p.bias, bias);
    glUniform3f(p.eye, f.eye.x, f.eye.y, f.eye.z);
    glUniform3f(p.up, f.up.x, f.up.y, f.up.z);
    glBindVertexArray(b.vao);
    glDrawArrays(GL_TRIANGLES, r.first, r.count);
    glBindVertexArray(0);
}

// Sketches and the grid are never cut.
SceneRenderer::Frame SceneRenderer::whole(Frame f) { f.section.on = false; return f; }

// Areas of sketches: see-through, and in front of a face that they lie on
void SceneRenderer::drawFlat(const Frame& f, Vec3 color, const Buffer& b, Range r, float alpha) {
    if (f.ids) { drawFaces(whole(f), color, b, r, 1, 0.0006f); return; }
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    drawFaces(whole(f), color, b, r, alpha, 0.0006f);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void SceneRenderer::drawLines(const Frame& f, Vec3 color, float width, float bias, const Buffer& b, Range r) {
    if (!r.count) return;
    const Program& p = use(f, m_lines, m_cutLines, kLineVert, kLineFrag);
    glUniformMatrix4fv(p.mvp, 1, GL_FALSE, f.mvp.m);
    glUniform1i(p.ids, f.ids);
    glUniform2f(p.viewport, f.px.x, f.px.y);
    glUniform1f(p.width, width);
    glUniform3f(p.color, color.x, color.y, color.z);
    glUniform1f(p.bias, bias);
    glBindVertexArray(b.vao);
    if (r.first) { glBindBuffer(GL_ARRAY_BUFFER, b.vbo); pointLines(r.first); }
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, r.count);
    if (r.first) { pointLines(0); glBindBuffer(GL_ARRAY_BUFFER, 0); }
    glBindVertexArray(0);
}

void SceneRenderer::begin(const Frame& f) {
    glViewport(0, 0, GLsizei(f.px.x), GLsizei(f.px.y));
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (f.section.on ? GL_STENCIL_BUFFER_BIT : 0));
}

void SceneRenderer::drawWalls(const Camera& cam, const Frame& f, Vec3 color, const Buffer& faces, const std::vector<MeshBody>& bodies) {
    GLint bits = 0;
    if (f.section.on) glGetIntegerv(GL_STENCIL_BITS, &bits);
    const bool fill = bits > 0 && dot(f.section.normal, f.eye) > 1e-3f; // from the other side the cut is not seen
    if (fill) {
        glEnable(GL_STENCIL_TEST);
        glStencilFuncSeparate(GL_FRONT, GL_ALWAYS, 0, 0xFF);
        glStencilFuncSeparate(GL_BACK, GL_ALWAYS, 1, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    }
    int next = 0; // bodies without a paint of their own are drawn together
    if (!f.ids) for (const auto& b : bodies) if (b.paint.material != Material::None) {
        drawFaces(f, color, faces, {next, b.first - next});
        drawFaces(f, {b.paint.color[0], b.paint.color[1], b.paint.color[2]}, faces, {b.first, b.count});
        next = b.first + b.count;
    }
    drawFaces(f, color, faces, {next, faces.count - next});
    if (fill) { glDisable(GL_STENCIL_TEST); fillCut(cam, f); }
}
void SceneRenderer::drawBody(const Camera& cam, const Frame& f, Vec3 face, Vec3 edge, float lineWidth, const Buffer& faces, const Buffer& lines, const std::vector<MeshBody>& bodies) {
    drawWalls(cam, f, face, faces, bodies);
    drawLines(f, edge, lineWidth, 0.0008f, lines, {0, lines.count});
}

// The planes through the origin are squares, always as large on the screen, or larger where the part would hide them.
// They lie on the side of the viewer, where none hides another, and stay there while the view turns.
void SceneRenderer::placeOrigin(const Camera& cam, Vec2 px, float density) {
    if (!m_originSide) { const Vec3 d = cam.direction(); m_originWay = {d.x < -0.001f ? -1.f : 1.f, d.y < -0.001f ? -1.f : 1.f, d.z < -0.001f ? -1.f : 1.f}; }
    const auto reach = [](float way, float low, float high) { return way > 0 ? high : -low; };
    const float dp = 2 * cam.halfHeight * density / std::max(1.f, px.y);
    float far[3] = {reach(m_originWay.x, m_min.x, m_max.x), reach(m_originWay.y, m_min.y, m_max.y), reach(m_originWay.z, m_min.z, m_max.z)};
    std::sort(far, far + 3);
    const float part = m_faceBuffer.count ? 2.5f * far[1] : 0.f; // so far they are seen beside it, also when it lies around the origin
    const float s = std::min(std::max(150 * dp, part), cam.depth() * 0.5f);
    if (s == m_originSide) return;
    m_originSide = s;
    std::vector<TriVertex> faces;
    std::vector<Segment> lines;
    const Vec3 x{m_originWay.x, 0, 0}, y{0, m_originWay.y, 0}, z{0, 0, m_originWay.z};
    const Vec3 way[3][2] = {{x, y}, {x, z}, {y, z}};
    for (std::uint32_t i = 0; i < 3; ++i) {
        const Vec3 u = way[i][0], v = way[i][1], n = cross(u, v), c[4] = {{0, 0, 0}, u * s, (u + v) * s, v * s};
        const std::uint32_t id = kOriginBits | (i + 1);
        for (int k : {0, 1, 2, 0, 2, 3}) faces.push_back({{c[k].x, c[k].y, c[k].z}, {n.x, n.y, n.z}, id});
        for (int k = 0; k < 4; ++k) { const Vec3 a = c[k], b = c[(k + 1) % 4]; lines.push_back({{a.x, a.y, a.z}, {b.x, b.y, b.z}, id}); }
    }
    uploadFaces(m_originPlanes, faces);
    uploadLines(m_originFrames, lines);
}

void SceneRenderer::drawMarks(const Frame& f, float density, const Marks& marks, SceneStyle style) {
    const Look l = look(style);
    const auto range = [](const Ranges& r, std::uint32_t id) { const auto i = r.find(id); return i == r.end() ? Range() : i->second; };
    const auto line = [&](const Frame& to, Vec3 color, float width, float bias, auto& buffer, Range r, bool own) {
        if (own && l.outlined) { glDepthMask(GL_FALSE); drawLines(to, l.outline, width + 2.8f * density, bias - 0.0001f, buffer, r); glDepthMask(GL_TRUE); } // must never hide the line itself
        drawLines(to, color, width, bias, buffer, r);
    };
    const auto mark = [&](std::uint32_t id, Vec3 face, Vec3 edge, float width, float bias, bool own = true) {
        const Vec3 fill = own && l.outlined ? l.fill : edge;
        if (isOriginId(id)) {
            const int i = int(id & 3) - 1;
            if (i < 0 || !m_originSide) return;
            drawFlat(f, fill, m_originPlanes, {6 * i, 6}, 0.45f);
            line(whole(f), edge, width * density, bias, m_originFrames, {4 * i, 4}, own);
            return;
        }
        if (id & (kCurveBit | kPlaneBit)) line(whole(f), edge, width * density, bias, m_frameBuffer, range(m_frameRanges, id), own);
        if (id & kEdgeBit) line(f, edge, width * density, bias, m_lineBuffer, range(m_edgeRanges, id), own);
        else if (id & kCurveBit) line(whole(f), edge, width * density, bias, m_curveBuffer, range(m_curveRanges, id), own);
        else if (id & kAreaBit) drawAreas(f, fill, range(m_areaRanges, id), 0.45f);
        else if (id & kPointBit) { if (const int i = int(id & 0xFFFFF); i >= 1 && i <= m_pointBuffer.count) line(f, edge, 9 * density, bias + 0.001f, m_pointBuffer, {i - 1, 1}, own); }
        else if (isPlaneId(id)) drawFlat(f, fill, m_planeBuffer, range(m_planeRanges, id), 0.35f);
        else if (id && !m_preview) drawFaces(f, face, m_faceBuffer, range(m_faceRanges, id)); // the previewed body has other faces
    };
    const float thick = l.width * 2.4f;
    for (const auto id : marks.others) mark(id, l.hoverFace, l.hover, l.width * 1.7f, 0.0011f);
    for (const auto id : marks.selected) mark(id, l.selectedFace, l.selected, m_preview ? l.width : thick, 0.0012f);
    for (const auto id : marks.failed) mark(id, l.failed, l.failed, thick, 0.0014f, false);
    const bool known = std::find(marks.selected.begin(), marks.selected.end(), marks.hover) != marks.selected.end();
    if (known && !m_preview) return;
    if (m_preview) glDisable(GL_DEPTH_TEST); // the edge may be inside the new shape now
    mark(marks.hover, l.hoverFace, l.hover, m_preview ? l.width * 1.4f : thick, 0.0016f);
    glEnable(GL_DEPTH_TEST);
}

void SceneRenderer::drawEndlessGrid(const Camera& cam, const Frame& f, float density, Vec3 color, const GridPlane& plane) {
    // Everything as seen from the plane: x and y along it, z away from it
    const Vec3 n = cross(plane.x, plane.y);
    const auto local = [&](Vec3 v) { return Vec3{dot(v, plane.x), dot(v, plane.y), dot(v, n)}; };
    const Vec3 d = local(cam.direction()), r = local(cam.right()), u = local(cam.up()), target = local(cam.target - plane.origin);
    if (std::abs(d.z) < 0.01f) return; // seen from the side the plane is only a line
    const float hy = cam.halfHeight, hx = hy * f.px.x / std::max(1.f, f.px.y);
    const float back = -target.z / d.z, perY = -u.z * hy / d.z; // along the view, from the target to the ground
    const Vec3 middle = target + d * back, dx = r * hx, dy = u * hy + d * perY;
    const float mm = 2 * hy / std::max(1.f, f.px.y), closest = 10 * density * mm; // lines are at least 10 dp apart
    const float step = std::pow(10.f, std::ceil(std::log10(closest) - 1e-4f));
    const float block = step * 10, bx = std::round(middle.x / block) * block, by = std::round(middle.y / block) * block;
    glUseProgram(m_grid.id);
    glUniform2f(m_grid.origin, middle.x - bx, middle.y - by);
    glUniform2f(m_grid.dx, dx.x, dx.y);
    glUniform2f(m_grid.dy, dy.x, dy.y);
    glUniform2f(m_grid.depth, -back / cam.depth() - (plane.sketch ? 0.0014f : 0.f), -perY / cam.depth());
    glUniform2f(m_grid.base, bx, by);
    glUniform2f(m_grid.pixel, 2 * std::hypot(dx.x / f.px.x, dy.x / f.px.y), 2 * std::hypot(dx.y / f.px.x, dy.y / f.px.y));
    glUniform1f(m_grid.step, step);
    glUniform1f(m_grid.minor, std::clamp(std::log10(step / closest), 0.f, 1.f)); // fades in, so zooming never jumps
    glUniform1f(m_grid.width, density);
    glUniform3f(m_grid.color, color.x, color.y, color.z);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    glBindVertexArray(m_emptyVao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

void SceneRenderer::draw(const Camera& cam, Vec2 px, float density, const Marks& marks, SceneStyle style, const GridPlane& plane, bool usedAreas, bool origin) {
    const Look l = look(style);
    const Frame f{cam.viewProjection(px), px, cam.direction(), cam.up(), false, style.section, cam.depth(), density, px.x / std::max(1.f, px.y)};
    glClearColor(l.back.x, l.back.y, l.back.z, 1.f);
    begin(f);
    if (style.body) {
        drawBody(cam, f, l.face, l.edge, l.width * density, m_preview ? m_previewFaces : m_faceBuffer, m_preview ? m_previewLines : m_lineBuffer, m_preview ? m_previewBodies : m_bodies);
    }
    drawCanvases(f, m_canvases);
    drawCanvases(f, m_previewCanvases);
    drawAreas(f, l.fill, {0, usedAreas ? m_areaBuffer.count : m_freeAreas}, 0.16f);
    if (l.outlined) { glDepthMask(GL_FALSE); drawLines(whole(f), l.outline, (l.width + 2.2f) * density, 0.0009f, m_curveBuffer, {0, m_curveBuffer.count}); glDepthMask(GL_TRUE); } // must never hide the line itself
    drawLines(whole(f), l.selected, l.width * density, 0.001f, m_curveBuffer, {0, m_curveBuffer.count});
    if (!plane.sketch) { // construction planes and axes
        const Vec3 color = l.frame;
        drawFlat(f, color, m_planeBuffer, {0, m_planeBuffer.count}, 0.14f);
        drawLines(whole(f), color, l.width * density, 0.001f, m_frameBuffer, {0, m_frameBuffer.count});
        if (m_previewThrough) glDisable(GL_DEPTH_TEST);
        drawFlat(f, l.fill, m_previewPlanes, {0, m_previewPlanes.count}, 0.3f);
        if (l.outlined) { glDepthMask(GL_FALSE); drawLines(whole(f), l.outline, (l.width * 1.4f + 2.2f) * density, 0.0011f, m_previewFrames, {0, m_previewFrames.count}); glDepthMask(GL_TRUE); } // must never hide the line itself
        drawLines(whole(f), l.selected, l.width * 1.4f * density, 0.0012f, m_previewFrames, {0, m_previewFrames.count});
        if (m_previewThrough) glEnable(GL_DEPTH_TEST);
    }
    if (!origin) m_originSide = 0;
    else {
        placeOrigin(cam, px, density);
        const Vec3 color = l.frame;
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        glDepthMask(GL_FALSE);
        drawFaces(whole(f), color, m_originPlanes, {0, m_originPlanes.count}, 0.22f, -0.0004f); // a face in the same plane stays as it is
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
        drawLines(whole(f), color, l.width * 1.4f * density, 0.0006f, m_originFrames, {0, m_originFrames.count});
    }
    if (style.body) drawMarks(f, density, marks, style);
    else if (origin && isOriginId(marks.hover)) { Marks only; only.hover = marks.hover; drawMarks(f, density, only, style); }
    if (plane.sketch || (style.grid && style.endless)) drawEndlessGrid(cam, f, density, l.grid, plane);
    else if (style.grid) drawLines(whole(f), l.grid, 0.7f * density, -0.0004f, m_gridBuffer, {0, m_gridBuffer.count});
}

Studio::View SceneRenderer::studioView(const Camera& cam, Vec2 px, const StudioLook& look, const Section& section) const {
    Studio::View v;
    v.camera = cam;
    v.px = px;
    v.look = look;
    v.section = section;
    v.bodies = &m_bodies;
    v.faces = m_faceBuffer.vao;
    v.min = m_min;
    v.max = m_max;
    v.content = m_content;
    return v;
}
Studio::Next SceneRenderer::drawStudio(const Camera& cam, Vec2 px, float density, const Marks& marks, SceneStyle style) {
    GLint target = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &target);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    const auto next = m_studio.draw(studioView(cam, px, style.studio, style.section), GLuint(target));
    // The outlines of the selected bodies, where nothing is in front of them
    const Look l = look(style);
    const Frame f{cam.viewProjection(px), px, cam.direction(), cam.up(), false, {}, cam.depth(), density, px.x / std::max(1.f, px.y)};
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    bool first = true;
    for (const auto& b : m_bodies) {
        const auto of = [&](std::uint32_t id) { const auto r = m_faceRanges.find(id); return r != m_faceRanges.end() && r->second.first >= b.first && r->second.first < b.first + b.count; };
        if (std::none_of(marks.selected.begin(), marks.selected.end(), of)) continue;
        if (first) {
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            drawFaces(f, {}, m_faceBuffer, {0, m_faceBuffer.count});
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            first = false;
        }
        if (l.outlined) { glDepthMask(GL_FALSE); drawLines(f, l.outline, (l.width * 1.4f + 2.2f) * density, 0.0007f, m_lineBuffer, {b.line, b.lines}); glDepthMask(GL_TRUE); } // must never hide the line itself
        drawLines(f, l.selected, l.width * 1.4f * density, 0.0008f, m_lineBuffer, {b.line, b.lines});
    }
    return next;
}
Studio::Made SceneRenderer::picture(const Camera& cam, const StudioLook& look, const Section& section, int width, int height, unsigned char* out) {
    return m_studio.picture(studioView(cam, {float(width), float(height)}, look, section), width, height, out);
}

std::uint32_t SceneRenderer::pick(const Camera& cam, Vec2 px, Vec2 at, int radius, float density, SceneStyle style, unsigned kinds) {
    if (!style.body) kinds &= PickOrigin; // nothing else is shown
    const bool flat = kinds & PickFlat, facesFirst = kinds & PickEdges;
    if (flat) kinds &= ~unsigned(PickFlat | PickEdges | PickCurves | PickPoints);
    if (!kinds || at.x < 0 || at.y < 0 || at.x >= px.x || at.y >= px.y) return 0;
    const int n = 2 * radius + 1;
    GLint previous = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &previous);
    if (!m_pickFbo) {
        glGenFramebuffers(1, &m_pickFbo);
        glGenRenderbuffers(1, &m_pickColor);
        glGenRenderbuffers(1, &m_pickDepth);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_pickFbo);
    if (n > m_pickSize) { // no samples: ids must not blend
        glBindRenderbuffer(GL_RENDERBUFFER, m_pickColor);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, n, n);
        glBindRenderbuffer(GL_RENDERBUFFER, m_pickDepth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, n, n);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_pickColor);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_pickDepth);
        m_pickSize = n;
    }
    // Stretch the n x n pixels around the pointer over the whole small buffer.
    const float cx = 2.f * (std::floor(at.x) + 0.5f) / px.x - 1.f, cy = 1.f - 2.f * (std::floor(at.y) + 0.5f) / px.y;
    Mat4 crop;
    crop.m[0] = px.x / float(n);
    crop.m[5] = px.y / float(n);
    crop.m[12] = -cx * crop.m[0];
    crop.m[13] = -cy * crop.m[5];
    glDisable(GL_DITHER);
    glClearColor(0, 0, 0, 0);
    const Frame f{crop * cam.viewProjection(px), {float(n), float(n)}, cam.direction(), cam.up(), true, style.section, cam.depth(), density, px.x / std::max(1.f, px.y), {crop.m[0], crop.m[5]}, {crop.m[12], crop.m[13]}};
    const auto idAt = [](const unsigned char* p) { return std::uint32_t(p[0] | (p[1] << 8) | (p[2] << 16)); };
    glPixelStorei(GL_PACK_ALIGNMENT, 4);

    // First what lies right under the point. Areas are only looked for here, so that they never hide an edge.
    std::uint32_t face = 0;
    begin(f);
    if (style.body) drawWalls(cam, f, {}, m_faceBuffer, m_bodies); // always: they hide what is behind them
    if (kinds & (PickAreas | PickFaces | PickPlanes | PickOrigin)) {
        if (kinds & PickAreas) drawAreas(f, {}, {0, kinds & PickUsed ? m_areaBuffer.count : m_freeAreas}, 1);
        const auto middle = [&] { unsigned char p[4]; glReadPixels(radius, radius, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p); return idAt(p); };
        face = middle();
        if (!(face & kAreaBit) && !(kinds & PickFaces)) face = 0;
        if (kinds & PickPlanes && !(face && facesFirst)) {
            drawFlat(f, {}, m_planeBuffer, {0, m_planeBuffer.count}, 1);
            if (const auto id = middle(); isPlaneId(id)) face = id;
        }
        if (kinds & PickOrigin && !face) {
            placeOrigin(cam, px, density);
            drawFlat(f, {}, m_originPlanes, {0, m_originPlanes.count}, 1);
            if (const auto id = middle(); isOriginId(id)) face = id;
        }
        if (kinds & (PickAreas | PickPlanes | PickOrigin)) { begin(f); if (style.body) drawWalls(cam, f, {}, m_faceBuffer, m_bodies); }
    }
    if (kinds & PickEdges) drawLines(f, {}, 2.f * density, 0.0008f, m_lineBuffer, {0, m_lineBuffer.count});
    if (kinds & PickCurves) drawLines(whole(f), {}, 2.f * density, 0.001f, m_curveBuffer, {0, m_curveBuffer.count});
    if (kinds & (PickCurves | PickPlanes) && !flat) drawLines(whole(f), {}, 2.f * density, 0.001f, m_frameBuffer, {0, m_frameBuffer.count});
    if (kinds & PickOrigin) drawLines(whole(f), {}, 2.f * density, -0.0004f, m_originFrames, {0, m_originFrames.count});
    std::vector<unsigned char> buf(size_t(n) * n * 4);
    glReadPixels(0, 0, n, n, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
    glEnable(GL_DITHER);
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(previous));

    if (kinds & PickPoints) { // the nearest corner, a little closer than an edge has to be
        const float reach = radius * 0.7f;
        const int around = int(std::ceil(1.5f * density));
        std::uint32_t corner = 0;
        float nearest = reach * reach;
        for (const auto& p : m_points) {
            const Vec2 s = cam.project({p.p[0], p.p[1], p.p[2]}, px);
            const float dx = s.x - at.x, dy = s.y - at.y, d = dx * dx + dy * dy;
            if (!(d < nearest)) continue;
            const int cx = radius + int(std::lround(dx)), cy = radius - int(std::lround(dy));
            bool seen = false; // hidden corners have no visible edge right beside them
            for (int y = std::max(0, cy - around); y <= std::min(n - 1, cy + around) && !seen; ++y)
                for (int x = std::max(0, cx - around); x <= std::min(n - 1, cx + around) && !seen; ++x)
                    seen = std::find(p.on.begin(), p.on.end(), idAt(&buf[(size_t(y) * n + x) * 4])) != p.on.end();
            if (seen) { nearest = d; corner = p.id; }
        }
        if (corner) return corner;
    }

    struct Near { std::uint32_t id; int d, dx, dy; };
    std::vector<Near> lines; // the nearest point of each
    Near border{0, radius * radius + 1, 0, 0}; // of a plane: only when there is nothing else
    Near rim{0, int(25 * density * density) + 1, 0, 0}; // the border of a plane through the origin, right under the point: it is meant and not the face behind
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const std::uint32_t id = idAt(&buf[(size_t(y) * n + x) * 4]);
            const int dx = x - radius, dy = y - radius, d = dx * dx + dy * dy;
            if (isOriginId(id)) { if (d < rim.d) rim = {id, d, dx, dy}; continue; }
            if (isPlaneId(id) && kinds & PickPlanes && d < border.d) border = {id, d, dx, dy};
            if (!(id & (kEdgeBit | kCurveBit)) || d > radius * radius || (id & kCurveBit && !(kinds & PickCurves))) continue;
            const auto known = std::find_if(lines.begin(), lines.end(), [&](const Near& l) { return l.id == id; });
            if (known == lines.end()) lines.push_back({id, d, dx, dy});
            else if (d < known->d) *known = {id, d, dx, dy};
        }
    if (rim.id && !isOriginId(face)) return rim.id;
    if (lines.empty()) return face ? face : border.id;
    const Near best = *std::min_element(lines.begin(), lines.end(), [](const Near& a, const Near& b) { return a.d < b.d; });
    const float sure = kSureDistance * density;
    if (face && float(best.d) > sure * sure) // between two edges the face is meant
        for (const auto& l : lines) if (l.id != best.id && l.d < 4 * best.d && l.dx * best.dx + l.dy * best.dy < 0) return face;
    return best.id;
}

} // namespace tabcad
