#pragma once
#include "SceneRenderer.h"
#include "core/document/Document.h"
#include "core/sketch/Editor.h"
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace tabcad {

enum class Tool { Finger = 0, Pen = 1, Eraser = 2, Mouse = 3 };
enum class Action { Down = 0, Move = 1, Up = 2, Cancel = 3 };

// The 3D view: camera, selection and input. Input comes from the UI thread in dp,
// drawing and picking from the OpenGL thread.
//
// A tap selects one item. While one finger rests on the glass, taps of the pen or of
// another finger add and remove items instead.
class View {
public:
    enum Change : unsigned {
        Redraw = 1,           // draw a frame
        Pick = 2,             // call pick() on the OpenGL thread
        Menu = 4,             // open the marking menu at menuAt()
        Later = 8,            // call later() after laterDelay(), in place of an earlier request
        Selection = 16,       // other items are selected
        Holding = 32,         // holding() is different
        Drawing = 64,         // the open sketch looks different, or has a message
    };

    // ---- UI thread; every call returns what has to happen next
    unsigned show(std::shared_ptr<Scene> scene);
    unsigned contentChanged();
    unsigned previewChanged(std::vector<std::uint32_t> failed); // these items are shown red
    unsigned setStyle(SceneStyle style);
    unsigned setStudio(StudioLook look);  // the same
    unsigned setSection(Section section); // stays when the style changes
    // The first and last place of the part along this direction
    std::pair<float, float> extent(Vec3 way) const;
    unsigned fit();
    unsigned zoomBy(float factor);
    unsigned orbitBy(Vec2 d);
    unsigned setAngles(float yaw, float pitch);
    unsigned clearSelection();
    // For the fields of a command: `others` belong to a different field and are only shown.
    unsigned select(std::vector<std::uint32_t> ids, std::vector<std::uint32_t> others);
    void setAdding(bool on) { Lock l(m_mutex); m_adding = on; } // every tap adds, also without a resting finger
    // While a sketch is open the pen draws in it, and so does one finger with `fingerDraws`.
    // Fingers turn and move the view as always. Picks of the body still work with `picking`.
    unsigned openSketch(std::shared_ptr<SketchEditor> editor, const gp_Ax3& plane, bool fingerDraws);
    unsigned closeSketch();
    unsigned lookAtSketch();
    void setPickable(unsigned kinds) { Lock l(m_mutex); m_pickable = kinds; } // of Pickable
    // The resting finger belongs to the hand without the pen: left of the pen, or right of it for left-handers.
    void setLeftHanded(bool on) { Lock l(m_mutex); m_leftHanded = on; }
    void setBoxes(bool on) { Lock l(m_mutex); m_boxes = on; } // a stroke of the pen selects all that lies completely in its box
    bool boxing() const { Lock l(m_mutex); return m_boxing; }
    void setPenMode(bool on) { Lock l(m_mutex); m_penMode = on; } // the pen selects lines, a finger only faces and areas
    void setPicking(bool on) { Lock l(m_mutex); m_picking = on; }
    void showBodies(bool on) { Lock l(m_mutex); m_sketchBodies = on; } // while a sketch is open; otherwise they are out of the way
    SketchEditor* editor() const { return m_editor.get(); } // null when no sketch is open
    std::vector<Mark> sketchMarks() const; // points in dp; also the box of a selection
    double dpSize() const;                 // of one dp in the plane, in millimetres
    struct Extra { bool button = false, add = false; float contact = 0; }; // Ctrl or Shift is down; size of the largest touch
    // `points` are the ones still touching; none after the last one is lifted.
    unsigned touch(Action action, Tool tool, const std::vector<Vec2>& points, Extra extra, std::int64_t ms);
    unsigned hover(Tool tool, Vec2 at, bool inRange, bool button, std::int64_t ms);
    void penSeen(std::int64_t ms); // the pen is near, wherever it is: the hand must not draw
    unsigned later(std::int64_t ms);
    int laterDelay() const { return m_laterDelay; }

    // A point of the part in dp, and how far one millimetre along `way` goes on the screen
    struct Seen { Vec2 at, step; float scale; }; // scale: dp for a millimetre that is seen from the side
    Seen see(Vec3 at, Vec3 way) const;

    Vec2 menuAt() const { return m_pressAt; }
    Camera camera() const;
    std::vector<std::uint32_t> selection() const;
    std::uint32_t selected() const; // the last one, 0 = nothing
    int holding() const { return m_holdShown; } // 1: a finger rests on the glass; 2: it did when the pen came, and nobody tells when it is lifted
    std::uint32_t hovered() const;
    int selectionRevision() const;

    // ---- OpenGL thread
    void contextCreated();
    void resize(int width, int height, float density);
    unsigned pick();
    // Whether another picture would be better: at once, or when nothing moved for a while. Only in the Render mode.
    Studio::Next draw();
    Studio::Made picture(int width, int height, unsigned char* out); // see Studio::picture()

private:
    using Lock = std::lock_guard<std::mutex>;
    enum class PickKind { Hover, Select, Box };
    struct Request { bool pending = false; Vec2 at; float radius = 0; PickKind kind = PickKind::Hover; bool add = false, assumed = false; Vec2 to = {}; };
    unsigned answerBox(const Request& r, const std::vector<std::uint32_t>& ids);
    unsigned answer(const Request& r, std::uint32_t id);
    unsigned request(Vec2 at, float radius, PickKind kind, bool add = false, bool assumed = false);
    unsigned setHover(std::uint32_t id);
    unsigned pen(Action action, const std::vector<Vec2>& points, Extra extra, std::int64_t ms);
    unsigned mouse(Action action, const std::vector<Vec2>& points, Extra extra);
    unsigned finger(Action action, const std::vector<Vec2>& points, Extra extra, std::int64_t ms);
    unsigned penButton(bool down, Vec2 at);
    void cancel(std::int64_t ms);
    bool drawsAt(Vec2 at, Dot& p) const; // false when the view looks along the plane
    unsigned sketchTap(Vec2 at, bool add, double reach);
    unsigned sketchPen(Action action, const std::vector<Vec2>& points, bool add, double reach);
    bool resting(std::int64_t ms) const;
    bool handNear(Vec2 pen) const;
    bool onFreeSide(Vec2 pen) const;
    void penNear(Vec2 pen, std::int64_t ms); // whose finger is it?
    unsigned updateHold(std::int64_t ms);
    bool penActive(std::int64_t ms) const { return m_penContact || ms - m_penAt < kPenHoldMs; }
    void upload();
    void include(const Mesh& mesh);

    static constexpr std::int64_t kPenHoldMs = 600; // the palm stays ignored this long after the pen leaves
    static constexpr std::int64_t kLongAgo = -1000000;

    mutable std::mutex m_mutex;
    std::shared_ptr<Scene> m_scene;
    Camera m_camera;
    SceneStyle m_style;
    Marks m_marks;
    int m_marksRevision = -1; // the model that m_marks belong to
    Request m_pick;               // where the pen hovers
    std::vector<Request> m_taps;  // each one counts, also when they come faster than the graphics chip answers
    unsigned m_pickable = PickAll | PickPlanes;
    bool m_adding = false;
    Vec2 m_size{1, 1}; // dp

    // sketch
    std::shared_ptr<SketchEditor> m_editor;
    Vec3 m_origin, m_x{1, 0, 0}, m_y{0, 1, 0};
    bool m_penMode = false, m_fingerDraws = false, m_picking = false, m_stroke = false, m_sketchBodies = false;

    // pen and mouse
    Vec2 m_pressAt;
    std::int64_t m_penAt = kLongAgo, m_penCame = kLongAgo; // last seen, and since when it is near
    bool m_boxes = false, m_boxing = false; // from m_pressAt
    Vec2 m_boxAt;
    bool m_penDragging = false, m_penContact = false, m_penButtonDown = false, m_penAdds = false, m_penAssumes = false, m_penMenu = false;
    float m_penFar = 0;                    // how far it went since it came down
    std::int64_t m_penSince = kLongAgo;
    // fingers
    Vec2 m_downAt, m_lastAt, m_secondAt;
    float m_lastSpread = 0;
    size_t m_touchCount = 0;
    std::int64_t m_downSince = kLongAgo, m_secondSince = kLongAgo;
    std::int64_t m_goneAt = kLongAgo;      // the finger went away, maybe only because Android drops it when the pen comes
    bool m_goneByAndroid = false, m_isFree = false, m_leftHanded = false; // m_isFree: a finger of the hand without the pen
    std::int64_t m_heldUntil = kLongAgo;   // that finger counts as still there, because nobody tells when it is lifted
    bool m_dragging = false, m_ignoreTouch = false, m_isHand = false, m_second = false, m_holdUsed = false;
    int m_holdShown = 0;
    Vec2 m_restedAt;                       // where the finger was that Android has dropped
    std::int64_t m_droppedAt = kLongAgo;
    int m_laterDelay = 0;

    // OpenGL thread only; two of them can overlap for a moment when Android replaces the window
    std::mutex m_gl;
    SceneRenderer m_renderer;
    Vec2 m_px{1, 1};
    float m_density = 1;
    int m_uploaded = -1;
    std::shared_ptr<const Mesh> m_uploadedPreview;
    std::shared_ptr<const std::vector<MeshBody>> m_uploadedBodies;
    bool m_studioOpen = false;
};

} // namespace tabcad
