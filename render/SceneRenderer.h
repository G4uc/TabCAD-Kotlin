#pragma once
#include "Camera.h"
#include "Mesh.h"
#include "Studio.h"
#include <GLES3/gl3.h>
#include <map>
#include <memory>
#include <unordered_map>

namespace tabcad {

// Only for looking: what lies above the plane is not drawn and not picked, and the cut is filled.
struct OwnColors { // 0xRRGGBB, or -1 for the usual colour
    int back = -1, edge = -1, selected = -1, failed = -1;
    int outline = -1; // around selected lines, when their colour alone would not be seen everywhere
    int frame = -1;   // construction planes and axes
};
struct SceneStyle {
    bool dark = false, body = true, grid = true;
    bool endless = false;  // the grid has no border and its spacing follows the zoom
    bool contrast = false; // strong colours and thicker lines
    Section section = {};
    StudioLook studio = {};
    OwnColors own = {};
};
struct GridPlane { Vec3 origin, x{1, 0, 0}, y{0, 1, 0}; bool sketch = false; }; // the ground, or an open sketch
// What a tap may find
enum Pickable : unsigned { PickFaces = 1, PickEdges = 2, PickAreas = 4, PickCurves = 8, PickAll = 15,
    PickUsed = 16, // also areas that already became a body; otherwise they are neither shown nor found
    PickPlanes = 64, // construction planes; where edges can be picked as well, a face in front of or behind one is meant
    PickFlat = 256, // of all these only what is flat, and no line or corner: a tap on an edge means the face there
    PickOrigin = 128, // the planes through the origin, which are shown with this; a face before or behind one is meant
    PickPoints = 32 }; // corners, when one of their edges can be seen there
// Highlighted items of the model, which stay visible above the preview of a command.
struct Marks {
    std::uint32_t hover = 0;
    std::vector<std::uint32_t> selected, failed; // `failed` are red: the command cannot use them like this
    std::vector<std::uint32_t> others;           // picked for another field of the command
};

// Draws the model, and draws it again as ids into a small offscreen buffer around
// the pointer to answer "what is under this point". Whatever is visible can be picked.
// Sizes are in physical pixels. Every call needs the current OpenGL ES 3 context.
class SceneRenderer {
public:
    void init();        // new context; whatever an old one held is gone with it
    bool ready() const { return m_faces.id != 0; }
    void setMesh(const Mesh& mesh);
    void setBodies(const std::vector<MeshBody>& bodies); // the same mesh with other paints
    void setPreview(const Mesh* mesh); // drawn in place of the model, but never picked
    void draw(const Camera& cam, Vec2 px, float density, const Marks& marks, SceneStyle style, const GridPlane& plane = {}, bool usedAreas = false, bool origin = false);
    // The Render mode in place of draw()
    Studio::Next drawStudio(const Camera& cam, Vec2 px, float density, const Marks& marks, SceneStyle style);
    Studio::Made picture(const Camera& cam, const StudioLook& look, const Section& section, int width, int height, unsigned char* out);
    void closeStudio() { m_studio.close(); }
    // The nearest edge or curve inside `radius` wins, otherwise the area or face right under the point.
    // Between edges that are close together only a tap right on one of them finds it.
    std::uint32_t pick(const Camera& cam, Vec2 px, Vec2 at, int radius, float density, SceneStyle style, unsigned kinds = PickAll);

private:
    struct Program {
        GLuint id = 0;
        GLint mvp = -1, ids = -1, alpha = -1, eye = -1, up = -1, viewport = -1, width = -1, color = -1, bias = -1;
        GLint origin = -1, dx = -1, dy = -1, depth = -1, base = -1, pixel = -1, step = -1, minor = -1; // endless grid
        GLint cut = -1, hatch = -1;                    // section
    };
    struct Buffer { GLuint vao = 0, vbo = 0; int count = 0; };
    struct Range { int first = 0, count = 0; };
    using Ranges = std::unordered_map<std::uint32_t, Range>; // where each face or edge is in its buffer
    struct Frame { Mat4 mvp; Vec2 px; Vec3 eye, up; bool ids = false; Section section; float depth = 1, density = 1, aspect = 1; Vec2 scale{1, 1}, shift{}; }; // the last two: a part of the screen
    static Program build(const char* vertex, const char* fragment, const char* with = "");
    const Program& use(const Frame& f, Program& plain, Program& cut, const char* vertex, const char* fragment);
    static void uploadFaces(Buffer& b, const std::vector<TriVertex>& triangles);
    static void uploadLines(Buffer& b, const std::vector<Segment>& segments);
    static void pointLines(int first);
    void drawFaces(const Frame& f, Vec3 color, const Buffer& b, Range r, float alpha = 1, float bias = 0);
    void drawAreas(const Frame& f, Vec3 color, Range r, float alpha) { drawFlat(f, color, m_areaBuffer, r, alpha); }
    void drawFlat(const Frame& f, Vec3 color, const Buffer& b, Range r, float alpha);
    void drawLines(const Frame& f, Vec3 color, float width, float bias, const Buffer& b, Range r);
    void drawWalls(const Camera& cam, const Frame& f, Vec3 color, const Buffer& faces, const std::vector<MeshBody>& bodies);
    Studio::View studioView(const Camera& cam, Vec2 px, const StudioLook& look, const Section& section) const;
    void fillCut(const Camera& cam, const Frame& f);
    void drawBody(const Camera& cam, const Frame& f, Vec3 face, Vec3 edge, float lineWidth, const Buffer& faces, const Buffer& lines, const std::vector<MeshBody>& bodies);
    void drawMarks(const Frame& f, float density, const Marks& marks, SceneStyle style);
    void useCanvases(std::vector<CanvasMark>& own, const std::vector<CanvasMark>& now);
    void drawCanvases(const Frame& f, const std::vector<CanvasMark>& all);
    void placeOrigin(const Camera& cam, Vec2 px, float density);
    void drawEndlessGrid(const Camera& cam, const Frame& f, float density, Vec3 color, const GridPlane& plane);
    static void begin(const Frame& f);
    static Frame whole(Frame f);
    Program m_faces, m_lines, m_grid, m_cutFaces, m_cutLines, m_fill; // the last three are made when they are needed
    Buffer m_faceBuffer, m_lineBuffer, m_gridBuffer, m_previewFaces, m_previewLines, m_areaBuffer, m_curveBuffer, m_pointBuffer, m_planeBuffer, m_frameBuffer, m_previewPlanes, m_previewFrames, m_originPlanes, m_originFrames;
    float m_originSide = 0; // 0: they are not shown
    Vec3 m_originWay;       // to which side of the origin they lie
    GLuint m_emptyVao = 0;
    GLuint m_canvas = 0; // the program; made when there is a picture
    std::vector<CanvasMark> m_canvases, m_previewCanvases;
    std::map<std::shared_ptr<const Picture>, GLuint> m_textures;
    Ranges m_faceRanges, m_edgeRanges, m_areaRanges, m_curveRanges, m_planeRanges, m_frameRanges;
    bool m_preview = false;
    std::vector<MeshBody> m_bodies, m_previewBodies;
    bool m_previewThrough = false;
    Vec3 m_min, m_max;
    int m_content = 0;
    Studio m_studio;
    GLuint m_pickFbo = 0, m_pickColor = 0, m_pickDepth = 0;
    std::vector<PointMark> m_points;
    int m_pickSize = 0, m_freeAreas = 0;
};

} // namespace tabcad
