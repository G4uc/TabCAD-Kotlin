#pragma once
#include "Camera.h"
#include "Mesh.h"
#include <GLES3/gl3.h>
#include <chrono>
#include <vector>

namespace tabcad {

// Section Analysis: what lies above this plane is not shown.
struct Section { bool on = false; Vec3 normal{0, 0, 1}; float at = 0; };

// The picture of the Render mode. The first one is quick; as long as nothing moves, more light from other
// sides and slightly moved pixels are added to it, which makes soft shadows, dark corners and smooth edges.
// Nothing here traces rays: each step draws the part from the side of four lights and then once from the eye.
class Studio {
public:
    struct View {
        Camera camera;
        Vec2 px;
        StudioLook look;
        Section section;
        const std::vector<MeshBody>* bodies = nullptr;
        GLuint faces = 0;      // vertex array with TriVertex
        Vec3 min, max;         // of the part
        int content = 0;       // changes with the part and its paints
    };
    enum class Next { Nothing, Now, Later }; // whether another picture would be better: at once, or when nothing moved for a while
    void forget() { *this = Studio(); }      // the OpenGL context is gone
    void close();                            // gives the memory back
    Next draw(const View& v, GLuint target);
    // The finished picture, RGBA rows from the top; transparent without a backdrop. It takes a while, so each call
    // does only a part of it, always for the view of the first one, and the last call fills `out`.
    enum class Made { Failed, More, Done };
    Made picture(const View& v, int width, int height, unsigned char* out);

    static constexpr int kSteps = 48;
    static constexpr int kStillMs = 130;

private:
    struct Target { GLuint fbo = 0, color = 0, depth = 0; int width = 0, height = 0; };
    struct Surface { GLuint id = 0; GLint mvp, light, texel, to, key, sky, ground, eye, base, matter, turn, quick, size, cut; };
    bool ready();
    static Surface surface(const char* fragment, bool cut);
    bool readyToCut(); // the programs that leave out what is above a section
    bool fits(Target& t, int width, int height, bool depth) const;
    static void drop(Target& t);
    void step(const View& v, Target& into, int index); // index 0: the quick one
    void add(const Target& from, Target& to, float share);
    void resolve(const View& v, const Target& from, bool screen, bool turned);
    static bool same(const View& a, const View& b);

    bool m_failed = false, m_float = true;
    Surface m_body{}, m_floor{}, m_bodyCut{};
    GLuint m_depth = 0, m_depthCut = 0, m_add = 0, m_resolve = 0, m_empty = 0, m_ground = 0, m_corners = 0;
    GLint m_depthCutMvp = -1, m_depthCutPlane = -1;
    GLint m_depthMvp = -1, m_resolveAspect = -1, m_resolveBack = -1, m_resolveScreen = -1, m_resolveTurned = -1;
    GLuint m_shadowFbo = 0, m_shadow = 0;
    Target m_one, m_sum;
    View m_last;
    int m_steps = -1; // that m_sum has; -1: none
    float m_weight = 0;
    Target m_shotOne, m_shotSum;
    View m_shot;
    int m_shotSteps = 0; // of the picture that is being made
    std::chrono::steady_clock::time_point m_changed;
};

} // namespace tabcad
