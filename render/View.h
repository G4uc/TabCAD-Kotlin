#pragma once
#include "SceneRenderer.h"
#include "core/document/Document.h"
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace tabcad {

enum class Tool { Finger = 0, Pen = 1, Eraser = 2, Mouse = 3 };
enum class Action { Down = 0, Move = 1, Up = 2, Cancel = 3 };

// The 3D view: camera, selection and input. Input comes from the UI thread in dp,
// drawing and picking from the OpenGL thread.
class View {
public:
    enum Change : unsigned {
        Redraw = 1,           // draw a frame
        Pick = 2,             // call pick() on the OpenGL thread
        Menu = 4,             // open the marking menu at menuAt()
        StartLongPress = 8,   // call longPress() after half a second
        StopLongPress = 16,
        Selection = 32,       // the selected item is different
    };

    // ---- UI thread; every call returns what has to happen next
    unsigned show(std::shared_ptr<Scene> scene);
    unsigned contentChanged();
    unsigned setStyle(SceneStyle style);
    unsigned fit();
    unsigned zoomBy(float factor);
    unsigned orbitBy(Vec2 d);
    unsigned setAngles(float yaw, float pitch);
    unsigned clearSelection();
    // `points` are the ones still touching; none after the last one is lifted.
    unsigned touch(Action action, Tool tool, const std::vector<Vec2>& points, bool button, std::int64_t ms);
    unsigned hover(Tool tool, Vec2 at, bool inRange, bool button, std::int64_t ms);
    void penSeen(std::int64_t ms); // the pen is near, wherever it is: the hand must not draw
    unsigned longPress();

    Vec2 menuAt() const { return m_pressAt; }
    Camera camera() const;
    std::uint32_t selected() const;
    std::uint32_t hovered() const;
    int selectionRevision() const;

    // ---- OpenGL thread
    void contextCreated();
    void resize(int width, int height, float density);
    unsigned pick();
    void draw();

private:
    enum class PickKind { Hover, Select };
    struct Request { bool pending = false; Vec2 at; float radius = 0; PickKind kind = PickKind::Hover; };
    unsigned request(Vec2 at, float radius, PickKind kind);
    unsigned setHover(std::uint32_t id);
    unsigned pen(Action action, const std::vector<Vec2>& points, bool button);
    unsigned mouse(Action action, const std::vector<Vec2>& points, bool button);
    unsigned finger(Action action, const std::vector<Vec2>& points, std::int64_t ms);
    unsigned penButton(bool down, Vec2 at);
    unsigned reset();
    bool penActive(std::int64_t ms) const { return m_penContact || ms - m_penAt < kPenHoldMs; }
    void upload();

    static constexpr std::int64_t kPenHoldMs = 600; // the palm stays ignored this long after the pen leaves

    mutable std::mutex m_mutex;
    std::shared_ptr<Scene> m_scene;
    Camera m_camera;
    SceneStyle m_style;
    std::uint32_t m_hover = 0, m_selected = 0;
    int m_marksRevision = -1; // the model that m_hover and m_selected belong to
    Request m_pick;
    Vec2 m_size{1, 1}; // dp

    // input
    Vec2 m_pressAt, m_lastAt;
    float m_lastSpread = 0;
    size_t m_touchCount = 0;
    std::int64_t m_penAt = -1000000;
    bool m_dragging = false, m_longPressed = false, m_ignoreTouch = false, m_penContact = false, m_penButtonDown = false;

    // OpenGL thread only; two of them can overlap for a moment when Android replaces the window
    std::mutex m_gl;
    SceneRenderer m_renderer;
    Vec2 m_px{1, 1};
    float m_density = 1;
    int m_uploaded = -1;
};

} // namespace tabcad
