#include "SceneRenderer.h"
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

const char* kHeader = "#version 300 es\nprecision highp float;\nprecision highp int;\n";

const char* kFaceVert = R"(
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aNormal;
layout(location=2) in uint aId;
uniform mat4 uMvp;
out vec3 vNormal;
flat out uint vId;
void main() { vNormal = aNormal; vId = aId; gl_Position = uMvp * vec4(aPos, 1.0); }
)";

const char* kFaceFrag = R"(
in vec3 vNormal;
flat in uint vId;
uniform bool uIds;
uniform uint uHover;
uniform uint uSelected;
uniform vec3 uEye;
uniform vec3 uUp;
out vec4 color;
void main() {
    if (uIds) {
        color = vec4(float(vId & 255u), float((vId >> 8) & 255u), float((vId >> 16) & 255u), 255.0) / 255.0;
        return;
    }
    vec3 n = normalize(vNormal);
    float head = max(dot(n, uEye), 0.0);
    float top = max(dot(n, normalize(uEye + uUp * 1.5)), 0.0);
    vec3 base = vec3(0.66, 0.69, 0.73);
    if (vId == uSelected) base = vec3(0.35, 0.62, 0.92);
    else if (vId == uHover) base = vec3(0.62, 0.76, 0.90);
    color = vec4(base * (0.35 + 0.35 * head + 0.40 * top), 1.0);
}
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
uniform uint uHover;
uniform uint uSelected;
uniform bool uIds;
uniform float uBias;
flat out uint vId;
void main() {
    vId = aId;
    vec4 a = uMvp * vec4(aA, 1.0);
    vec4 b = uMvp * vec4(aB, 1.0);
    vec2 d = (b.xy - a.xy) * uViewport;
    float len = length(d);
    d = len > 1e-6 ? d / len : vec2(1.0, 0.0);
    float w = uWidth;
    bool marked = aId != 0u && (aId == uSelected || aId == uHover);
    if (!uIds && marked) w *= 2.4;
    float end = float(gl_VertexID >> 1);
    float side = float(gl_VertexID & 1) * 2.0 - 1.0;
    vec4 p = mix(a, b, end);
    vec2 off = vec2(-d.y, d.x) * side + d * (end * 2.0 - 1.0) * 0.5;
    p.xy += off * w / uViewport;
    p.z -= (marked && !uIds) ? uBias * 1.5 : uBias; // pull in front of the adjacent faces
    gl_Position = p;
}
)";

const char* kLineFrag = R"(
flat in uint vId;
uniform bool uIds;
uniform uint uHover;
uniform uint uSelected;
uniform vec3 uColor;
out vec4 color;
void main() {
    if (uIds) color = vec4(float(vId & 255u), float((vId >> 8) & 255u), float((vId >> 16) & 255u), 255.0) / 255.0;
    else if (vId != 0u && vId == uSelected) color = vec4(0.05, 0.42, 0.90, 1.0);
    else if (vId != 0u && vId == uHover) color = vec4(0.25, 0.62, 0.98, 1.0);
    else color = vec4(uColor, 1.0);
}
)";

GLuint compile(GLenum type, const char* body) {
    const char* parts[] = {kHeader, body};
    const GLuint s = glCreateShader(type);
    glShaderSource(s, 2, parts, nullptr);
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

SceneRenderer::Program SceneRenderer::build(const char* vertex, const char* fragment) {
    Program p;
    const GLuint v = compile(GL_VERTEX_SHADER, vertex), f = compile(GL_FRAGMENT_SHADER, fragment);
    const GLuint id = glCreateProgram();
    glAttachShader(id, v);
    glAttachShader(id, f);
    glLinkProgram(id);
    glDeleteShader(v);
    glDeleteShader(f);
    GLint ok = 0;
    glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024] = "";
        glGetProgramInfoLog(id, sizeof log, nullptr, log);
        TABCAD_ERROR("link error: %s", log);
        glDeleteProgram(id);
        return p;
    }
    p.id = id;
    p.mvp = glGetUniformLocation(id, "uMvp");
    p.ids = glGetUniformLocation(id, "uIds");
    p.hover = glGetUniformLocation(id, "uHover");
    p.selected = glGetUniformLocation(id, "uSelected");
    p.eye = glGetUniformLocation(id, "uEye");
    p.up = glGetUniformLocation(id, "uUp");
    p.viewport = glGetUniformLocation(id, "uViewport");
    p.width = glGetUniformLocation(id, "uWidth");
    p.color = glGetUniformLocation(id, "uColor");
    p.bias = glGetUniformLocation(id, "uBias");
    return p;
}

void SceneRenderer::init() {
    *this = SceneRenderer();
    m_faces = build(kFaceVert, kFaceFrag);
    m_lines = build(kLineVert, kLineFrag);
    for (Buffer* b : {&m_faceBuffer, &m_lineBuffer, &m_gridBuffer}) {
        glGenVertexArrays(1, &b->vao);
        glGenBuffers(1, &b->vbo);
    }
}

void SceneRenderer::setMesh(const Mesh& mesh) {
    glBindVertexArray(m_faceBuffer.vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_faceBuffer.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(mesh.triangles.size() * sizeof(TriVertex)), mesh.triangles.data(), GL_STATIC_DRAW);
    m_faceBuffer.count = int(mesh.triangles.size());
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), at(offsetof(TriVertex, p)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TriVertex), at(offsetof(TriVertex, n)));
    glEnableVertexAttribArray(2);
    glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(TriVertex), at(offsetof(TriVertex, id)));
    uploadLines(m_lineBuffer, mesh.segments);

    // Ground grid on the XY plane, about ten times the size of the part.
    const float reach = std::max({std::abs(mesh.min[0]), std::abs(mesh.max[0]), std::abs(mesh.min[1]), std::abs(mesh.max[1]), 1.f});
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

void SceneRenderer::uploadLines(Buffer& b, const std::vector<Segment>& segments) {
    glBindVertexArray(b.vao);
    glBindBuffer(GL_ARRAY_BUFFER, b.vbo);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(segments.size() * sizeof(Segment)), segments.data(), GL_STATIC_DRAW);
    b.count = int(segments.size());
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Segment), at(offsetof(Segment, a)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Segment), at(offsetof(Segment, b)));
    glEnableVertexAttribArray(2);
    glVertexAttribIPointer(2, 1, GL_UNSIGNED_INT, sizeof(Segment), at(offsetof(Segment, id)));
    for (GLuint i = 0; i < 3; ++i) glVertexAttribDivisor(i, 1);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void SceneRenderer::drawLines(const Mat4& mvp, Vec2 px, float width, bool ids, std::uint32_t hover, std::uint32_t selected,
                              Vec3 color, float bias, const Buffer& b) {
    if (!b.count) return;
    glUseProgram(m_lines.id);
    glUniformMatrix4fv(m_lines.mvp, 1, GL_FALSE, mvp.m);
    glUniform1i(m_lines.ids, ids);
    glUniform2f(m_lines.viewport, px.x, px.y);
    glUniform1f(m_lines.width, width);
    glUniform3f(m_lines.color, color.x, color.y, color.z);
    glUniform1f(m_lines.bias, bias);
    glUniform1ui(m_lines.hover, hover);
    glUniform1ui(m_lines.selected, selected);
    glBindVertexArray(b.vao);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, b.count);
    glBindVertexArray(0);
}

void SceneRenderer::drawBody(const Camera& cam, const Mat4& mvp, Vec2 px, float lineWidth, bool ids, std::uint32_t hover,
                             std::uint32_t selected, bool body) {
    glViewport(0, 0, GLsizei(px.x), GLsizei(px.y));
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (!body) return;
    const Vec3 eye = cam.direction(), up = cam.up();
    glUseProgram(m_faces.id);
    glUniformMatrix4fv(m_faces.mvp, 1, GL_FALSE, mvp.m);
    glUniform1i(m_faces.ids, ids);
    glUniform1ui(m_faces.hover, hover);
    glUniform1ui(m_faces.selected, selected);
    glUniform3f(m_faces.eye, eye.x, eye.y, eye.z);
    glUniform3f(m_faces.up, up.x, up.y, up.z);
    glBindVertexArray(m_faceBuffer.vao);
    glDrawArrays(GL_TRIANGLES, 0, m_faceBuffer.count);
    drawLines(mvp, px, lineWidth, ids, hover, selected, {0.13f, 0.15f, 0.18f}, 0.0008f, m_lineBuffer);
}

void SceneRenderer::draw(const Camera& cam, Vec2 px, float density, std::uint32_t hover, std::uint32_t selected, SceneStyle style) {
    if (style.dark) glClearColor(0.165f, 0.188f, 0.220f, 1.f);
    else glClearColor(0.905f, 0.922f, 0.940f, 1.f);
    const Mat4 mvp = cam.viewProjection(px);
    drawBody(cam, mvp, px, 1.4f * density, false, hover, selected, style.body);
    if (style.grid)
        drawLines(mvp, px, 0.7f * density, false, 0, 0, style.dark ? Vec3{0.235f, 0.262f, 0.300f} : Vec3{0.800f, 0.827f, 0.855f}, 0.f, m_gridBuffer);
}

std::uint32_t SceneRenderer::pick(const Camera& cam, Vec2 px, Vec2 at, int radius, float density, SceneStyle style) {
    if (!style.body || at.x < 0 || at.y < 0 || at.x >= px.x || at.y >= px.y) return 0;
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
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, n, n);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_pickColor);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, m_pickDepth);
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
    drawBody(cam, crop * cam.viewProjection(px), {float(n), float(n)}, 2.f * density, true, 0, 0, true);
    std::vector<unsigned char> buf(size_t(n) * n * 4);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, n, n, GL_RGBA, GL_UNSIGNED_BYTE, buf.data());
    glEnable(GL_DITHER);
    glBindFramebuffer(GL_FRAMEBUFFER, GLuint(previous));

    std::uint32_t face = 0, edge = 0;
    int best = radius * radius + 1;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const unsigned char* p = &buf[(size_t(y) * n + x) * 4];
            const std::uint32_t id = p[0] | (p[1] << 8) | (p[2] << 16);
            const int dx = x - radius, dy = y - radius, d = dx * dx + dy * dy;
            if ((id & kEdgeBit) && d < best) { best = d; edge = id; }
            if (d == 0 && !(id & kEdgeBit)) face = id;
        }
    return edge ? edge : face;
}

} // namespace tabcad
