#include "View.h"
#include <algorithm>
#include <cmath>

namespace tabcad {
namespace {
constexpr float kFingerRadius = 14, kPenRadius = 6, kMouseRadius = 5; // dp
constexpr float kFingerSlop = 9, kPenSlop = 5;                        // dp
constexpr float kBigTouch = 140;                                      // dp, 22 mm: the side of a hand
constexpr float kHandReach = 500;                                     // dp, 8 cm: from the pen tip to the resting hand
constexpr std::int64_t kRestMs = 200;     // a finger that stays this long is resting
constexpr std::int64_t kTapMs = 500;      // a longer touch is no tap
constexpr std::int64_t kTogetherMs = 300; // a hand comes down at about the same time as its pen
constexpr std::int64_t kKeepMs = 6000;    // see m_heldUntil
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
        m_marks = {};
        m_pick.pending = false;
        if (m_scene) {
            const auto c = m_scene->content();
            m_marksRevision = c.revision;
            if (c.mesh) {
                const bool empty = c.mesh->triangles.empty();
                first = !m_scene->cameraReady || (m_scene->cameraEmpty && !empty); // look at the first body
                if (!empty) include(*c.mesh);
            }
        }
    }
    return Selection | Redraw | (first ? fit() : 0u);
}

// Grows the visible depth, so that nothing is cut off after the model grew or the camera moved.
void View::include(const Mesh& mesh) {
    const Vec3 lo{mesh.min[0], mesh.min[1], mesh.min[2]}, hi{mesh.max[0], mesh.max[1], mesh.max[2]};
    m_camera.sceneRadius = std::max(m_camera.sceneRadius, std::max(length(hi - lo) / 2, length((lo + hi) * 0.5f - m_camera.target) / 4));
}

unsigned View::previewChanged(std::vector<std::uint32_t> failed) {
    Lock l(m_mutex);
    m_marks.failed = std::move(failed);
    if (m_scene) if (const auto c = m_scene->content(); c.preview) include(*c.preview);
    return Redraw;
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
    const bool empty = mesh->triangles.empty();
    m_camera = Camera();
    m_camera.target = (lo + hi) * 0.5f;
    m_camera.sceneRadius = empty ? 50.f : std::max(1.f, length(hi - lo) / 2);
    m_camera.halfHeight = m_camera.sceneRadius * 1.35f * std::max(1.f, m_size.y / std::max(1.f, m_size.x)); // portrait too
    m_scene->cameraReady = true;
    m_scene->cameraEmpty = empty;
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
    m_marks.selected.clear();
    m_marks.failed.clear();
    return Selection | Redraw;
}
Camera View::camera() const { Lock l(m_mutex); return m_camera; }
std::uint32_t View::selected() const { Lock l(m_mutex); return m_marks.selected.empty() ? 0 : m_marks.selected.back(); }
std::vector<std::uint32_t> View::selection() const { Lock l(m_mutex); return m_marks.selected; }
std::uint32_t View::hovered() const { Lock l(m_mutex); return m_marks.hover; }
int View::selectionRevision() const { Lock l(m_mutex); return m_marksRevision; }

// ---- input ----------------------------------------------------------------------

unsigned View::request(Vec2 at, float radius, PickKind kind, bool add) {
    if (m_pick.pending && m_pick.kind == PickKind::Select && kind == PickKind::Hover) return Pick;
    m_pick = {true, at, radius, kind, add};
    return Pick;
}
unsigned View::setHover(std::uint32_t id) {
    if (id == m_marks.hover) return 0;
    m_marks.hover = id;
    return Redraw;
}
void View::penSeen(std::int64_t ms) {
    Lock l(m_mutex);
    if (!penActive(ms)) m_penCame = ms;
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

// One finger that stays in place, on purpose and not as a part of the hand with the pen.
bool View::resting(std::int64_t ms) const {
    return (m_touchCount == 1 || m_second) && !m_dragging && !m_isHand && ms - m_downSince >= kRestMs;
}
bool View::handNear(Vec2 pen) const {
    const Vec2 d = m_downAt - pen;
    return m_penCame - m_downSince < kTogetherMs && d.y > 0 && length(d) < kHandReach;
}
unsigned View::updateHold(std::int64_t ms) {
    const bool rests = resting(ms);
    const bool kept = ms < m_heldUntil;
    unsigned change = 0;
    if (kept) { m_laterDelay = int(m_heldUntil - ms); change = Later; }
    else if (!rests && m_touchCount == 1 && !m_dragging && ms - m_downSince < kRestMs) { m_laterDelay = int(kRestMs - (ms - m_downSince)); change = Later; }
    if ((rests || kept) == m_holdShown) return change;
    m_holdShown = !m_holdShown;
    return change | Holding;
}
unsigned View::later(std::int64_t ms) {
    Lock l(m_mutex);
    return updateHold(ms);
}

void View::cancel(std::int64_t ms) {
    m_cancelledAt = resting(ms) ? ms : kLongAgo;
    m_touchCount = 0;
    m_dragging = m_second = m_ignoreTouch = false;
}

unsigned View::touch(Action action, Tool tool, const std::vector<Vec2>& points, Extra extra, std::int64_t ms) {
    const bool isPen = tool == Tool::Pen || tool == Tool::Eraser;
    if (isPen) penSeen(ms);
    Lock l(m_mutex);
    unsigned change = 0;
    if (action == Action::Cancel && isPen) m_penContact = m_penDragging = m_penButtonDown = false;
    else if (action == Action::Cancel) cancel(ms);
    else if (isPen) change = pen(action, points, extra, ms);
    else if (tool == Tool::Finger) change = finger(action, points, extra, ms);
    else change = mouse(action, points, extra);
    return change | updateHold(ms);
}

unsigned View::pen(Action action, const std::vector<Vec2>& points, Extra extra, std::int64_t ms) {
    unsigned change = 0;
    if (action == Action::Up || points.empty()) {
        if (m_penContact && !m_penDragging && !m_penButtonDown) {
            change = request(m_pressAt, kPenRadius, PickKind::Select, m_penAdds || extra.add);
            if (m_heldUntil > ms) m_heldUntil = ms + kKeepMs;
        }
        m_penContact = m_penButtonDown = false;
        return change;
    }
    const Vec2 at = points[0];
    if (m_touchCount && handNear(at)) m_isHand = true;
    if (action == Action::Down) {
        m_penContact = true;
        m_penDragging = m_penButtonDown; // the menu was opened just before the tip came down
        m_pressAt = at;
        const bool taken = ms - m_cancelledAt < 150 && !handNear(at);
        m_cancelledAt = kLongAgo;
        if (taken) m_heldUntil = ms + kKeepMs;
        m_penAdds = ms < m_heldUntil || resting(ms);
        m_holdUsed = m_holdUsed || m_penAdds;
    }
    if (length(at - m_pressAt) > kPenSlop) m_penDragging = true;
    if (extra.button != m_penButtonDown) { change |= penButton(extra.button, at); m_penDragging = true; }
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
        if (m_touchCount && handNear(at)) m_isHand = true;
        change = penButton(button, at) | updateHold(ms);
        if (m_penButtonDown) return change;
    }
    return change | request(at, isPen ? kPenRadius : kMouseRadius, PickKind::Hover);
}

unsigned View::finger(Action action, const std::vector<Vec2>& points, Extra extra, std::int64_t ms) {
    if (action == Action::Down && points.size() == 1) {
        m_dragging = m_ignoreTouch = m_second = m_holdUsed = m_isHand = false;
        m_touchCount = 0;
        m_heldUntil = m_cancelledAt = kLongAgo;
        m_downAt = points[0];
        m_downSince = ms;
    }
    m_isHand = m_isHand || extra.contact > kBigTouch;
    if (penActive(ms)) m_ignoreTouch = true;
    if (m_ignoreTouch) { // never turns or selects, but it can still rest while the pen taps
        m_touchCount = points.size();
        if (points.size() != 1 || length(points[0] - m_downAt) > 2 * kFingerSlop) m_dragging = true;
        m_second = false;
        return 0;
    }

    if (points.size() != m_touchCount) { // finger added or lifted: restart from here
        unsigned change = 0;
        if (points.empty() && m_touchCount == 1 && !m_dragging && !m_holdUsed && ms - m_downSince < kTapMs) change = request(m_downAt, kFingerRadius, PickKind::Select, extra.add);
        else if (points.size() == 2 && m_touchCount == 1 && resting(ms)) { // the other one may only tap
            m_second = true;
            m_secondAt = length(points[0] - m_downAt) > length(points[1] - m_downAt) ? points[0] : points[1];
            m_secondSince = ms;
        } else if (points.size() == 1 && m_second && length(points[0] - m_downAt) < 2 * kFingerSlop) {
            m_second = false;
            m_holdUsed = true;
            if (ms - m_secondSince < kTapMs) change = request(m_secondAt, kFingerRadius, PickKind::Select, true);
        } else if (points.size() != 1 || m_touchCount != 0) { // never turn a multi-finger gesture into a tap
            m_dragging = true;
            m_second = false;
        }
        m_touchCount = points.size();
        if (points.size() == 1) m_lastAt = points[0];
        if (points.size() >= 2) { m_lastAt = (points[0] + points[1]) * 0.5f; m_lastSpread = length(points[1] - points[0]); }
        return change;
    }
    if (points.size() == 1) {
        if (!m_dragging && length(points[0] - m_downAt) > (m_holdUsed ? 3 : 1) * kFingerSlop) { m_dragging = true; m_lastAt = points[0]; }
        if (!m_dragging) return 0;
        m_camera.orbit(points[0] - m_lastAt);
        m_lastAt = points[0];
        return Redraw;
    }
    if (points.size() >= 2) {
        const Vec2 mid = (points[0] + points[1]) * 0.5f;
        const float spread = length(points[1] - points[0]);
        if (m_second) {
            const auto still = [&](Vec2 p) { return std::min(length(p - m_downAt), length(p - m_secondAt)) < kFingerSlop; };
            if (still(points[0]) && still(points[1])) return 0;
            m_second = false;
            m_dragging = true;
        }
        m_camera.pan(mid - m_lastAt, m_size);
        if (m_lastSpread > 1 && spread > 1) m_camera.zoomAt(spread / m_lastSpread, mid, m_size);
        m_lastAt = mid;
        m_lastSpread = spread;
        return Redraw;
    }
    return 0;
}

unsigned View::mouse(Action action, const std::vector<Vec2>& points, Extra extra) {
    if (action == Action::Up || points.empty()) return m_penDragging ? 0u : request(m_pressAt, kMouseRadius, PickKind::Select, extra.add);
    const Vec2 at = points[0];
    if (action == Action::Down) {
        m_pressAt = m_lastAt = at;
        m_penDragging = extra.button; // secondary button: menu, never a click
        return extra.button ? unsigned(Menu) : 0u;
    }
    if (extra.button) return 0;
    if (!m_penDragging && length(at - m_pressAt) > kPenSlop) { m_penDragging = true; m_lastAt = at; }
    if (!m_penDragging) return 0;
    m_camera.orbit(at - m_lastAt);
    m_lastAt = at;
    return Redraw;
}

// ---- drawing --------------------------------------------------------------------

void View::contextCreated() {
    Lock gl(m_gl);
    m_renderer.init();
    m_uploaded = -1;
    m_uploadedPreview = nullptr;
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
    if (!c.mesh) return;
    if (c.revision != m_uploaded) {
        m_renderer.setMesh(*c.mesh);
        m_uploaded = c.revision;
    }
    if (c.preview != m_uploadedPreview) {
        m_renderer.setPreview(c.preview.get());
        m_uploadedPreview = c.preview;
    }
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
    auto& picked = m_marks.selected;
    if (!r.add) { picked.clear(); m_marks.failed.clear(); }
    if (id) {
        const auto known = std::find(picked.begin(), picked.end(), id);
        if (known == picked.end()) picked.push_back(id);
        else picked.erase(known);
        m_marks.failed.erase(std::remove(m_marks.failed.begin(), m_marks.failed.end(), id), m_marks.failed.end());
    } else if (r.add) return 0; // a missed tap must not lose the others
    return Selection | Redraw;
}

void View::draw() {
    Lock gl(m_gl);
    if (!m_renderer.ready()) return;
    upload();
    Camera camera;
    SceneStyle style;
    Marks marks;
    {
        Lock l(m_mutex);
        camera = m_camera;
        style = m_style;
        if (m_marksRevision == m_uploaded) marks = m_marks;
    }
    m_renderer.draw(camera, m_px, m_density, marks, style);
}

} // namespace tabcad
