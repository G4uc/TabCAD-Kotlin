#pragma once
#include "Camera.h"
#include "Mesh.h"
#include <GLES3/gl3.h>
#include <memory>

namespace tabcad {

struct SceneStyle { bool dark = false; bool body = true; bool grid = true; };

// Draws the model, and draws it again as ids into a small offscreen buffer around
// the pointer to answer "what is under this point". Whatever is visible can be picked.
// Sizes are in physical pixels. Every call needs the current OpenGL ES 3 context.
class SceneRenderer {
public:
    void init();        // new context; whatever an old one held is gone with it
    bool ready() const { return m_faces.id != 0; }
    void setMesh(const Mesh& mesh);
    void draw(const Camera& cam, Vec2 px, float density, std::uint32_t hover, std::uint32_t selected, SceneStyle style);
    // The nearest edge inside `radius` wins, otherwise the face right under the point.
    std::uint32_t pick(const Camera& cam, Vec2 px, Vec2 at, int radius, float density, SceneStyle style);

private:
    struct Program {
        GLuint id = 0;
        GLint mvp = -1, ids = -1, hover = -1, selected = -1, eye = -1, up = -1, viewport = -1, width = -1, color = -1, bias = -1;
    };
    struct Buffer { GLuint vao = 0, vbo = 0; int count = 0; };
    static Program build(const char* vertex, const char* fragment);
    static void uploadLines(Buffer& b, const std::vector<Segment>& segments);
    void drawLines(const Mat4& mvp, Vec2 px, float width, bool ids, std::uint32_t hover, std::uint32_t selected, Vec3 color, float bias, const Buffer& b);
    void drawBody(const Camera& cam, const Mat4& mvp, Vec2 px, float lineWidth, bool ids, std::uint32_t hover, std::uint32_t selected, bool body);
    Program m_faces, m_lines;
    Buffer m_faceBuffer, m_lineBuffer, m_gridBuffer;
    GLuint m_pickFbo = 0, m_pickColor = 0, m_pickDepth = 0;
    int m_pickSize = 0;
};

} // namespace tabcad
