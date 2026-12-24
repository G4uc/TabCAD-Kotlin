#include "View.h"
#include <algorithm>
#include <cmath>

namespace tabcad {
namespace {
constexpr float kFingerRadius = 14, kPenRadius = 6, kMouseRadius = 5; // dp
constexpr float kFingerSlop = 9, kPenSlop = 5;                        // dp
using Lock = std::lock_guard<std::mutex>;
}

// ---- content and camera -------------------------------------------------------

unsigned View::show(std::shared_ptr<Scene> scene) {
    {
        Lock l(m_mutex);
        if (scene == m_scene) return 0;
        if (m_scene) { m_scene->camera = m_camera; m_scene->cameraReady = true; }
        m_scene = std::move(scene);
        if (m_scene && m_scene->cameraReady) m_camera = m_scene->camera;
    }
    return contentChanged();
}

unsigned View::contentChanged() {
    bool first = false;
    {
        Lock l(m_mutex);
        m_hover = m_selected = 0;
        m_pick.pending = false;
        if (m_scene) {
            const auto c = m_scene->content();
            m_marksRevision = c.revision;
            first = !m_scene->cameraReady && c.mesh;
        }
    }
    return Selection | Redraw | (first ? fit() : 0u);
}

unsigned View::setStyle(SceneStyle style) {
    Lock l(m_mutex);
    m_style = style;
    return Redraw;
}

unsigned View::fit() {
    Lock l(m_mutex);
    const auto mesh = m_scene ? m_scene->content().mesh : nullptr;
    if (!mesh) return 0;
    const Vec3 lo{mesh->min[0], mesh->min[1], mesh->min[2]}, hi{mesh->max[0], mesh->max[1], mesh->max[2]};
    m_camera = Camera();
    m_camera.target = (lo + hi) * 0.5f;
    m_camera.sceneRadius = std::max(1.f, length(hi - lo) / 2);
    m_camera.halfHeight = m_camera.sceneRadius * 1.35f * std::max(1.f, m_size.y / std::max(1.f, m_size.x)); // portrait too
    m_scene->cameraReady = true;
    return Redraw;
}

unsigned View::zoomBy(float factor) { Lock l(m_mutex); m_camera.zoomAt(factor, m_size * 0.5f, m_size); return Redraw; }
unsigned View::orbitBy(Vec2 d) { Lock l(m_mutex); m_camera.orbit(d); return Redraw; }
unsigned View::setAngles(float yaw, float pitch) {
    Lock l(m_mutex);
    m_camera.yaw = yaw;
    m_camera.pitch = std::clamp(pitch, -90.f, 90.f);
    return Redraw;
}
unsigned View::clearSelection() {
    Lock l(m_mutex);
    m_selected = 0;
    return Selection | Redraw;
}
Camera View::camera() const { Lock l(m_mutex); return m_camera; }
std::uint32_t View::selected() const { Lock l(m_mutex); return m_selected; }
std::uint32_t View::hovered() const { Lock l(m_mutex); return m_hover; }
int View::selectionRevision() const { Lock l(m_mutex); return m_marksRevision; }

// ---- input ----------------------------------------------------------------------

unsigned View::request(Vec2 at, float radius, PickKind kind) {
    if (m_pick.pending && m_pick.kind == PickKind::Select && kind == PickKind::Hover) return Pick;
    m_pick = {true, at, radius, kind};
    return Pick;
}
unsigned View::setHover(std::uint32_t id) {
    if (id == m_hover) return 0;
    m_hover = id;
    return Redraw;
}
unsigned View::reset() {
    m_touchCount = 0;
    m_dragging = m_ignoreTouch = m_penContact = false;
    return StopLongPress;
}
void View::penSeen(std::int64_t ms) {
    Lock l(m_mutex);
    m_penAt = ms;
    if (m_touchCount) m_ignoreTouch = true; // the palm landed first: drop its gesture
}
unsigned View::penButton(bool down, Vec2 at) {
    const bool pressed = down && !m_penButtonDown;
    m_penButtonDown = down;
    if (!pressed) return 0;
    m_pressAt = at;
    return Menu;
}

unsigned View::touch(Action action, Tool tool, const std::vector<Vec2>& points, bool button, std::int64_t ms) {
    if (tool == Tool::Pen || tool == Tool::Eraser) penSeen(ms);
    Lock l(m_mutex);
    if (action == Action::Cancel) return reset();
    switch (tool) {
    case Tool::Finger: return finger(action, points, ms);
    case Tool::Mouse: return mouse(action, points, button);
    default: return pen(action, points, button);
    }
}

unsigned View::pen(Action action, const std::vector<Vec2>& points, bool button) {
    unsigned change = StopLongPress;
    if (action == Action::Up || points.empty()) {
        if (m_penContact && !m_dragging && !m_penButtonDown) change |= request(m_pressAt, kPenRadius, PickKind::Select);
        m_penContact = m_penButtonDown = false;
        return change;
    }
    const Vec2 at = points[0];
    if (action == Action::Down) {
        m_penContact = true;
        m_dragging = m_penButtonDown; // the menu was opened just before the tip came down
        m_pressAt = at;
    }
    if (length(at - m_pressAt) > kPenSlop) m_dragging = true;
    if (button != m_penButtonDown) { change |= penButton(button, at); m_dragging = true; }
    if (!m_penButtonDown) change |= request(at, kPenRadius, PickKind::Hover);
    return change;
}

unsigned View::hover(Tool tool, Vec2 at, bool inRange, bool button, std::int64_t ms) {
    const bool isPen = tool != Tool::Mouse;
    if (isPen && inRange) penSeen(ms);
    Lock l(m_mutex);
    if (!inRange) { m_penButtonDown = m_penButtonDown && isPen && button; m_pick.pending = m_pick.pending && m_pick.kind == PickKind::Select; return setHover(0); }
    unsigned change = 0;
    if (isPen) {
        change = penButton(button, at);
        if (m_penButtonDown) return change;
    }
    return change | request(at, isPen ? kPenRadius : kMouseRadius, PickKind::Hover);
}

unsigned View::finger(Action action, const std::vector<Vec2>& points, std::int64_t ms) {
    if (action == Action::Down && points.size() == 1) {
        m_dragging = m_longPressed = m_ignoreTouch = false;
        m_touchCount = 0;
    }
    if (penActive(ms)) m_ignoreTouch = true;
    if (m_ignoreTouch) {
        m_touchCount = points.size();
        return StopLongPress;
    }

    if (points.size() != m_touchCount) { // finger added or lifted: restart from here
        unsigned change = StopLongPress;
        if (points.empty() && m_touchCount == 1 && !m_dragging && !m_longPressed) change |= request(m_pressAt, kFingerRadius, PickKind::Select);
        if (points.size() == 1 && m_touchCount == 0) { m_pressAt = points[0]; change |= StartLongPress; }
        else m_dragging = true; // never turn a multi-finger gesture into a tap
        m_touchCount = points.size();
        if (points.size() == 1) m_lastAt = points[0];
        if (points.size() >= 2) { m_lastAt = (points[0] + points[1]) * 0.5f; m_lastSpread = length(points[1] - points[0]); }
        return change;
    }
    if (points.size() == 1) {
        unsigned change = 0;
        if (!m_dragging && length(points[0] - m_pressAt) > kFingerSlop) { m_dragging = true; m_lastAt = points[0]; change = StopLongPress; }
        if (!m_dragging || m_longPressed) return change;
        m_camera.orbit(points[0] - m_lastAt);
        m_lastAt = points[0];
        return change | Redraw;
    }
    if (points.size() >= 2) {
        const Vec2 mid = (points[0] + points[1]) * 0.5f;
        const float spread = length(points[1] - points[0]);
        m_camera.pan(mid - m_lastAt, m_size);
        if (m_lastSpread > 1 && spread > 1) m_camera.zoomAt(spread / m_lastSpread, mid, m_size);
        m_lastAt = mid;
        m_lastSpread = spread;
        return Redraw;
    }
    return 0;
}

unsigned View::mouse(Action action, const std::vector<Vec2>& points, bool button) {
    if (action == Action::Up || points.empty()) return m_dragging ? 0u : request(m_pressAt, kMouseRadius, PickKind::Select);
    const Vec2 at = points[0];
    if (action == Action::Down) {
        m_pressAt = m_lastAt = at;
        m_dragging = button; // secondary button: menu, never a click
        return button ? unsigned(Menu) : 0u;
    }
    if (button) return 0;
    if (!m_dragging && length(at - m_pressAt) > kPenSlop) { m_dragging = true; m_lastAt = at; }
    if (!m_dragging) return 0;
    m_camera.orbit(at - m_lastAt);
    m_lastAt = at;
    return Redraw;
}

unsigned View::longPress() {
    Lock l(m_mutex);
    if (m_touchCount != 1 || m_dragging || m_ignoreTouch) return 0;
    m_longPressed = true;
    return Menu;
}

// ---- drawing --------------------------------------------------------------------

void View::contextCreated() {
    Lock gl(m_gl);
    m_renderer.init();
    m_uploaded = -1;
}
void View::resize(int width, int height, float density) {
    Lock gl(m_gl);
    m_px = {float(std::max(1, width)), float(std::max(1, height))};
    m_density = density;
    Lock l(m_mutex);
    m_size = m_px * (1 / density);
}
void View::upload() {
    std::shared_ptr<Scene> scene;
    { Lock l(m_mutex); scene = m_scene; }
    if (!scene) return;
    const auto c = scene->content();
    if (!c.mesh || c.revision == m_uploaded) return;
    m_renderer.setMesh(*c.mesh);
    m_uploaded = c.revision;
}

unsigned View::pick() {
    Lock gl(m_gl);
    if (!m_renderer.ready()) return 0;
    upload();
    Request r;
    Camera camera;
    SceneStyle style;
    {
        Lock l(m_mutex);
        r = m_pick;
        m_pick.pending = false;
        if (!r.pending || m_marksRevision != m_uploaded) return 0; // the model is just changing
        camera = m_camera;
        style = m_style;
    }
    const std::uint32_t id = m_renderer.pick(camera, m_px, r.at * m_density, int(std::lround(r.radius * m_density)), m_density, style);
    Lock l(m_mutex);
    if (m_marksRevision != m_uploaded) return 0;
    if (r.kind == PickKind::Hover) return setHover(id);
    m_selected = id;
    return Selection | Redraw;
}

void View::draw() {
    Lock gl(m_gl);
    if (!m_renderer.ready()) return;
    upload();
    Camera camera;
    SceneStyle style;
    std::uint32_t hover = 0, selected = 0;
    {
        Lock l(m_mutex);
        camera = m_camera;
        style = m_style;
        if (m_marksRevision == m_uploaded) { hover = m_hover; selected = m_selected; }
    }
    m_renderer.draw(camera, m_px, m_density, hover, selected, style);
}

} // namespace tabcad
