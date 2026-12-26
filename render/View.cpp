#include "View.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <unordered_map>

namespace tabcad {
namespace {
constexpr float kFingerRadius = 20, kPenRadius = 12, kMouseRadius = 8; // dp, for picking; see also SceneRenderer::pick()
constexpr float kFingerReach = 14, kPenReach = 8, kMouseReach = 7;    // dp, in a sketch
constexpr float kFreeSide = 40;                                       // dp, from the pen to a finger of the other hand
constexpr float kFingerSlop = 9, kPenSlop = 5;                        // dp
constexpr float kPenTap = 9, kQuickTap = 22;                          // dp that a tap of the pen may slip; a quick one slips more
constexpr float kBigTouch = 140;                                      // dp, 22 mm: the side of a hand
constexpr float kHandReach = 500;                                     // dp, 8 cm: from the pen tip to the resting hand
constexpr std::int64_t kRestMs = 200;     // a finger that stays this long is resting
constexpr std::int64_t kTapMs = 500;      // a longer touch is no tap
constexpr std::int64_t kTogetherMs = 300; // a hand comes down at about the same time as its pen
constexpr std::int64_t kKeepMs = 6000;    // see m_heldUntil
constexpr std::int64_t kAwayMs = 3000;    // the same after the pen has gone
constexpr std::int64_t kQuickMs = 350;

// What of the mesh lies completely between two corners on the screen, also behind something else
std::vector<std::uint32_t> inBox(const Mesh& mesh, const Camera& cam, Vec2 size, Vec2 a, Vec2 b, const SceneStyle& style, unsigned kinds) {
    const Vec2 lo{std::min(a.x, b.x), std::min(a.y, b.y)}, hi{std::max(a.x, b.x), std::max(a.y, b.y)};
    const Vec2 o = cam.project({0, 0, 0}, size), x = cam.project({1, 0, 0}, size) - o, y = cam.project({0, 1, 0}, size) - o, z = cam.project({0, 0, 1}, size) - o;
    std::unordered_map<std::uint32_t, bool> all; // false: a part of it is outside
    const auto look = [&](const float* p, std::uint32_t id, bool cut) {
        if (cut && style.section.on && dot(style.section.normal, {p[0], p[1], p[2]}) > style.section.at + 1e-3f) return;
        const Vec2 s = o + x * p[0] + y * p[1] + z * p[2];
        const bool in = s.x >= lo.x && s.x <= hi.x && s.y >= lo.y && s.y <= hi.y;
        const auto known = all.emplace(id, in);
        if (!known.second) known.first->second = known.first->second && in;
    };
    if (style.body && kinds & PickFaces) for (const auto& v : mesh.triangles) look(v.p, v.id, true);
    if (style.body && kinds & PickEdges) for (const auto& s : mesh.segments) { look(s.a, s.id, true); look(s.b, s.id, true); }
    if (kinds & PickAreas) for (size_t i = 0; i < (kinds & PickUsed ? mesh.areas.size() : size_t(mesh.freeAreas)); ++i) look(mesh.areas[i].p, mesh.areas[i].id, false);
    if (kinds & PickCurves) for (const auto& s : mesh.curves) { look(s.a, s.id, false); look(s.b, s.id, false); }
    std::vector<std::uint32_t> ids;
    for (const auto& [id, in] : all) if (id && in) ids.push_back(id);
    std::sort(ids.begin(), ids.end());
    return ids;
}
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
        m_pick.pending = false; m_taps.clear();
        if (m_scene) {
            const auto c = m_scene->content();
            m_marksRevision = c.revision;
            if (c.mesh) {
                const bool empty = c.mesh->triangles.empty() && c.mesh->curves.empty() && c.mesh->canvases.empty();
                first = !m_scene->cameraReady || (m_scene->cameraEmpty && !empty); // look at the first body
                if (!empty) include(*c.mesh);
            }
        }
    }
    return Selection | Redraw | (first ? fit() : 0u);
}

// Grows the visible depth, so that nothing is cut off after the model grew or the camera moved.
void View::include(const Mesh& mesh) {
    Vec3 lo{mesh.min[0], mesh.min[1], mesh.min[2]}, hi{mesh.max[0], mesh.max[1], mesh.max[2]};
    for (const auto& c : mesh.canvases) for (const auto& p : c.at) {
        lo = {std::min(lo.x, p[0]), std::min(lo.y, p[1]), std::min(lo.z, p[2])};
        hi = {std::max(hi.x, p[0]), std::max(hi.y, p[1]), std::max(hi.z, p[2])};
    }
    for (const auto& f : mesh.frames) for (const auto* p : {f.a, f.b}) {
        lo = {std::min(lo.x, p[0]), std::min(lo.y, p[1]), std::min(lo.z, p[2])};
        hi = {std::max(hi.x, p[0]), std::max(hi.y, p[1]), std::max(hi.z, p[2])};
    }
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
    style.section = m_style.section;
    style.studio = m_style.studio;
    m_style = style;
    return Redraw;
}
unsigned View::setStudio(StudioLook look) {
    Lock l(m_mutex);
    m_style.studio = look;
    return Redraw;
}
unsigned View::setSection(Section section) {
    Lock l(m_mutex);
    m_style.section = section;
    return Redraw;
}
std::pair<float, float> View::extent(Vec3 way) const {
    Lock l(m_mutex);
    const auto mesh = m_scene ? m_scene->content().mesh : nullptr;
    if (!mesh || mesh->triangles.empty()) return {0, 0};
    float low = 1e30f, high = -1e30f;
    for (int i = 0; i < 8; ++i) {
        const float d = dot(way, {i & 1 ? mesh->max[0] : mesh->min[0], i & 2 ? mesh->max[1] : mesh->min[1], i & 4 ? mesh->max[2] : mesh->min[2]});
        low = std::min(low, d);
        high = std::max(high, d);
    }
    return {low, high};
}

unsigned View::fit() {
    Lock l(m_mutex);
    const auto c = m_scene ? m_scene->content() : Scene::Content{};
    const auto mesh = c.preview && !c.preview->triangles.empty() ? c.preview : c.mesh; // what can be seen: a preview is drawn in place of the part
    if (!mesh) return 0;
    const Vec3 lo{mesh->min[0], mesh->min[1], mesh->min[2]}, hi{mesh->max[0], mesh->max[1], mesh->max[2]};
    const bool empty = mesh->triangles.empty() && mesh->curves.empty() && mesh->canvases.empty();
    m_camera = Camera();
    m_camera.target = (lo + hi) * 0.5f;
    m_camera.sceneRadius = empty ? 50.f : std::max(1.f, length(hi - lo) / 2);
    m_camera.halfHeight = m_camera.sceneRadius * 1.35f * std::max(1.f, m_size.y / std::max(1.f, m_size.x)); // portrait too
    m_scene->cameraReady = true;
    m_scene->cameraEmpty = empty;
    return Redraw | (m_editor ? Drawing : 0u);
}

unsigned View::zoomBy(float factor) { Lock l(m_mutex); m_camera.zoomAt(factor, m_size * 0.5f, m_size); return Redraw | Drawing; }
unsigned View::orbitBy(Vec2 d) { Lock l(m_mutex); m_camera.orbit(d); return Redraw | Drawing; }
unsigned View::setAngles(float yaw, float pitch) {
    Lock l(m_mutex);
    m_camera.yaw = yaw;
    m_camera.pitch = std::clamp(pitch, -90.f, 90.f);
    return Redraw | Drawing;
}
unsigned View::clearSelection() {
    Lock l(m_mutex);
    m_marks.selected.clear();
    m_marks.failed.clear();
    return Selection | Redraw;
}
unsigned View::select(std::vector<std::uint32_t> ids, std::vector<std::uint32_t> others) {
    Lock l(m_mutex);
    m_marks.selected = std::move(ids);
    m_marks.others = std::move(others);
    m_marks.failed.clear();
    return Selection | Redraw;
}
Camera View::camera() const { Lock l(m_mutex); return m_camera; }
std::uint32_t View::selected() const { Lock l(m_mutex); return m_marks.selected.empty() ? 0 : m_marks.selected.back(); }
std::vector<std::uint32_t> View::selection() const { Lock l(m_mutex); return m_marks.selected; }
std::uint32_t View::hovered() const { Lock l(m_mutex); return m_marks.hover; }
int View::selectionRevision() const { Lock l(m_mutex); return m_marksRevision; }

// ---- the open sketch --------------------------------------------------------------

unsigned View::openSketch(std::shared_ptr<SketchEditor> editor, const gp_Ax3& plane, bool fingerDraws) {
    const auto v = [](const gp_XYZ& p) { return Vec3{float(p.X()), float(p.Y()), float(p.Z())}; };
    {
        Lock l(m_mutex);
        m_editor = std::move(editor);
        m_origin = v(plane.Location().XYZ());
        m_x = v(plane.XDirection().XYZ());
        m_y = v(plane.YDirection().XYZ());
        m_fingerDraws = fingerDraws;
        m_picking = m_stroke = m_sketchBodies = false;
        m_marks = {};
    }
    return lookAtSketch() | Selection | Drawing;
}
unsigned View::closeSketch() {
    Lock l(m_mutex);
    m_editor = nullptr;
    m_picking = m_stroke = false;
    return Redraw | Drawing;
}
// Straight onto the plane, with everything that is drawn or built in sight
unsigned View::lookAtSketch() {
    Lock l(m_mutex);
    if (!m_editor) return 0;
    const Vec3 n = cross(m_x, m_y);
    const float deg = 180.f / 3.14159265f;
    m_camera.pitch = std::asin(std::clamp(n.z, -1.f, 1.f)) * deg;
    m_camera.yaw = std::abs(n.z) > 0.9999f ? std::atan2(m_x.y, m_x.x) * deg - 90.f : std::atan2(n.y, n.x) * deg;
    Vec3 lo{1e30f, 1e30f, 0}, hi{-1e30f, -1e30f, 0};
    const auto add = [&](float x, float y) { lo.x = std::min(lo.x, x); lo.y = std::min(lo.y, y); hi.x = std::max(hi.x, x); hi.y = std::max(hi.y, y); };
    for (const auto& p : m_editor->sketch().points) add(float(p.at.x), float(p.at.y));
    for (const auto& c : m_editor->sketch().curves) if (c.kind == CurveKind::Circle) { const auto m = m_editor->sketch().at(c.c); add(float(m.x - c.r), float(m.y - c.r)); add(float(m.x + c.r), float(m.y + c.r)); }
    for (const auto& c : m_editor->sketch().curves) if (isBent(c)) { const Box b = boxOf(m_editor->sketch(), c); add(float(b.low.x), float(b.low.y)); add(float(b.high.x), float(b.high.y)); }
    if (const auto mesh = m_scene ? m_scene->content().mesh : nullptr; mesh && !mesh->triangles.empty())
        for (int i = 0; i < 8; ++i) { const Vec3 q = Vec3{i & 1 ? mesh->max[0] : mesh->min[0], i & 2 ? mesh->max[1] : mesh->min[1], i & 4 ? mesh->max[2] : mesh->min[2]} - m_origin; add(dot(q, m_x), dot(q, m_y)); }
    if (hi.x - lo.x < 1 && hi.y - lo.y < 1) { lo = {-50, -50, 0}; hi = {50, 50, 0}; } // an empty sketch: 100 mm
    m_camera.target = m_origin + m_x * ((lo.x + hi.x) / 2) + m_y * ((lo.y + hi.y) / 2);
    const float aspect = m_size.x / std::max(1.f, m_size.y);
    m_camera.halfHeight = std::max({(hi.y - lo.y) / 2, (hi.x - lo.x) / 2 / std::max(0.1f, aspect), 1.f}) * 1.3f;
    m_camera.sceneRadius = std::max(m_camera.sceneRadius, m_camera.halfHeight);
    if (m_scene) m_scene->cameraReady = true;
    return Redraw | Drawing;
}
bool View::drawsAt(Vec2 at, Dot& p) const { // the camera has no perspective, so this is a plain 2 x 2 system
    const Vec2 o = m_camera.project(m_origin, m_size), x = m_camera.project(m_origin + m_x, m_size) - o, y = m_camera.project(m_origin + m_y, m_size) - o, d = at - o;
    const double k = double(x.x) * y.y - double(x.y) * y.x, scale = double(m_size.y) / (2 * m_camera.halfHeight);
    if (std::abs(k) < 0.05 * scale * scale) return false;
    p = {(double(d.x) * y.y - double(d.y) * y.x) / k, (double(x.x) * d.y - double(x.y) * d.x) / k};
    return true;
}
View::Seen View::see(Vec3 at, Vec3 way) const {
    Lock l(m_mutex);
    const float scale = float(1 / dpSize());
    return {m_camera.project(at, m_size), {dot(way, m_camera.right()) * scale, -dot(way, m_camera.up()) * scale}, scale};
}
double View::dpSize() const { return 2.0 * m_camera.halfHeight / std::max(1.f, m_size.y); }
std::vector<Mark> View::sketchMarks() const {
    Lock l(m_mutex);
    std::vector<Mark> box;
    if (m_boxing) {
        const Vec2 a = m_pressAt, b = m_boxAt;
        const std::vector<Dot> p{{a.x, a.y}, {b.x, a.y}, {b.x, b.y}, {a.x, b.y}, {a.x, a.y}};
        box = {{Mark::Area, Ink::Area, p, {}}, {Mark::Line, Ink::Selected, p, {}}};
    }
    if (!m_editor) return box;
    auto marks = m_editor->marks(dpSize());
    const Vec2 o = m_camera.project(m_origin, m_size), x = m_camera.project(m_origin + m_x, m_size) - o, y = m_camera.project(m_origin + m_y, m_size) - o;
    const double scale = std::sqrt(std::abs(double(x.x) * y.y - double(x.y) * y.x));
    for (auto& m : marks) {
        m.width *= scale;
        for (auto& p : m.points) p = {o.x + x.x * p.x + y.x * p.y, o.y + x.y * p.x + y.y * p.y};
    }
    marks.erase(std::remove_if(marks.begin(), marks.end(), [&](const Mark& m) { // nobody sees what is beside the screen
        if (m.kind == Mark::Band || m.kind == Mark::Layer) return false;
        Dot lo{1e30, 1e30}, hi{-1e30, -1e30};
        for (const auto& p : m.points) { lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)}; hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)}; }
        const double more = m.kind == Mark::Text ? 100 : 20;
        return hi.x < -more || hi.y < -more || lo.x > m_size.x + more || lo.y > m_size.y + more;
    }), marks.end());
    marks.insert(marks.end(), box.begin(), box.end());
    return marks;
}
unsigned View::sketchTap(Vec2 at, bool add, double reach) {
    Dot p;
    if (!drawsAt(at, p)) return 0;
    m_editor->setReach(reach);
    m_editor->setAreasOnly(m_penMode && reach == kFingerReach);
    m_editor->press(p, dpSize(), add);
    m_editor->release(p, dpSize());
    m_editor->setAreasOnly(false);
    m_editor->leave();
    return Drawing;
}
unsigned View::sketchPen(Action action, const std::vector<Vec2>& points, bool add, double reach) {
    Dot p;
    if (action == Action::Cancel) { if (m_stroke) m_editor->cancelStroke(); m_stroke = false; return Drawing; }
    if (points.empty() || action == Action::Up) {
        if (m_stroke && drawsAt(m_lastAt, p)) m_editor->release(p, dpSize());
        m_stroke = false;
        return Drawing;
    }
    if (!drawsAt(points[0], p)) return 0;
    m_lastAt = points[0];
    m_editor->setReach(reach);
    if (action == Action::Down) { m_stroke = true; m_editor->press(p, dpSize(), add); }
    else if (m_stroke) m_editor->move(p, dpSize());
    return Drawing;
}

// ---- input ----------------------------------------------------------------------

unsigned View::request(Vec2 at, float radius, PickKind kind, bool add, bool assumed) {
    if (m_editor && !m_picking) return kind == PickKind::Select ? sketchTap(at, add, radius == kFingerRadius ? kFingerReach : kPenReach) : 0;
    const Request r{true, at, radius, kind, add || m_adding, assumed && !m_adding};
    if (kind == PickKind::Select) {
        if (m_taps.size() < 8) m_taps.push_back(r);
        m_pick.pending = false;
    } else if (m_taps.empty()) m_pick = r;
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
    if (pressed && m_editor && !m_picking && m_editor->tool() == SketchTool::Spline && m_editor->placed() > 1) { // it ends the spline
        if (m_stroke) m_editor->cancelStroke();
        m_stroke = false;
        m_editor->sizesDone();
        return Drawing;
    }
    if (!pressed) return 0;
    m_pressAt = at;
    return Menu;
}

// One finger that stays in place, on purpose and not as a part of the hand with the pen.
bool View::resting(std::int64_t ms) const {
    if (m_isFree && m_touchCount) return !m_dragging;
    return (m_touchCount == 1 || m_second) && !m_dragging && !m_isHand && ms - m_downSince >= kRestMs;
}
bool View::handNear(Vec2 pen) const {
    const Vec2 d = m_downAt - pen;
    return m_penCame - m_downSince < kTogetherMs && d.y > 0 && length(d) < kHandReach;
}
// The hand that writes lies below the pen and on its own side. A finger that rests anywhere else is of the other hand.
bool View::onFreeSide(Vec2 pen) const {
    if ((m_leftHanded ? m_downAt.x - pen.x : pen.x - m_downAt.x) > kFreeSide) return true;
    return std::abs(m_penCame - m_downSince) >= kTogetherMs && !m_isHand && (pen.y - m_downAt.y > kFreeSide || length(m_downAt - pen) > kHandReach);
}
void View::penNear(Vec2 pen, std::int64_t ms) {
    if (m_touchCount && !m_isHand && !m_isFree) { if (onFreeSide(pen)) m_isFree = true; else if (handNear(pen)) m_isHand = true; }
    // Android drops the fingers when the pen comes. One on the free side is most likely still there.
    if (m_goneAt == kLongAgo || !onFreeSide(pen)) return;
    if (m_goneByAndroid ? ms - m_goneAt < 400 : ms - m_goneAt < 150 && std::abs(m_goneAt - m_penCame) < 150) { m_heldUntil = ms + kKeepMs; m_restedAt = m_downAt; m_droppedAt = ms; }
    if (ms > m_goneAt) m_goneAt = kLongAgo;
}
unsigned View::updateHold(std::int64_t ms) {
    const bool rests = resting(ms), kept = ms < m_heldUntil;
    const int now = rests ? 1 : kept ? 2 : 0;
    unsigned change = 0;
    if (m_editor) m_editor->setStraight(now != 0);
    if (kept) { m_laterDelay = int(m_heldUntil - ms); change = Later; }
    else if (!rests && m_touchCount == 1 && !m_dragging && ms - m_downSince < kRestMs) { m_laterDelay = int(kRestMs - (ms - m_downSince)); change = Later; }
    if (now == m_holdShown) return change;
    m_holdShown = now;
    return change | Holding | (m_editor ? unsigned(Drawing) : 0u);
}
unsigned View::later(std::int64_t ms) {
    Lock l(m_mutex);
    return updateHold(ms);
}

void View::cancel(std::int64_t ms) {
    m_goneAt = m_touchCount && !m_dragging && !m_isHand ? ms : kLongAgo;
    m_goneByAndroid = true;
    m_touchCount = 0;
    m_dragging = m_second = m_ignoreTouch = false;
}

unsigned View::touch(Action action, Tool tool, const std::vector<Vec2>& points, Extra extra, std::int64_t ms) {
    const bool isPen = tool == Tool::Pen || tool == Tool::Eraser;
    if (isPen) penSeen(ms);
    Lock l(m_mutex);
    if (m_editor) m_editor->setTime(ms);
    unsigned change = 0;
    if (action == Action::Cancel && isPen) { m_penContact = m_penDragging = m_penMenu = m_penButtonDown = false; if (m_boxing) change = Drawing; m_boxing = false; if (m_editor) change |= sketchPen(action, points, false, kPenReach); }
    else if (action == Action::Cancel) { cancel(ms); if (m_editor && m_stroke && !m_penContact) change = sketchPen(action, points, false, kFingerReach); }
    else if (isPen) change = pen(action, points, extra, ms);
    else if (tool == Tool::Finger) change = finger(action, points, extra, ms);
    else change = mouse(action, points, extra);
    return change | updateHold(ms);
}

unsigned View::pen(Action action, const std::vector<Vec2>& points, Extra extra, std::int64_t ms) {
    unsigned change = 0;
    const bool draws = m_editor && !m_picking;
    if (action == Action::Up || points.empty()) {
        if (draws && m_stroke) {
            change = sketchPen(action, points, false, kPenReach);
            if (m_heldUntil > ms) m_heldUntil = ms + kKeepMs;
        } else if (m_penContact && !m_penMenu && !m_penButtonDown && m_penFar <= (ms - m_penSince < kQuickMs ? kQuickTap : kPenTap)) { // the pen moves nothing here, so it may slip
            change = request(m_pressAt, kPenRadius, PickKind::Select, m_penAdds || extra.add, m_penAssumes && !extra.add);
            if (m_heldUntil > ms) m_heldUntil = ms + kKeepMs;
        } else if (m_boxing && !m_penMenu) {
            m_taps.push_back({true, m_pressAt, 0, PickKind::Box, m_penAdds || extra.add || m_adding, false, m_boxAt});
            m_pick.pending = false;
            change = Pick;
            if (m_heldUntil > ms) m_heldUntil = ms + kKeepMs;
        }
        if (m_boxing) change |= Drawing;
        m_boxing = false;
        m_penContact = m_penButtonDown = false;
        return change;
    }
    const Vec2 at = points[0];
    penNear(at, ms);
    if (action == Action::Down) {
        if (m_stroke && !m_penContact) { m_editor->cancelStroke(); m_stroke = false; } // the hand came down before the pen
        m_penContact = true;
        m_penDragging = m_penMenu = m_penButtonDown; // the menu was opened just before the tip came down
        m_pressAt = at;
        m_penFar = 0;
        m_penSince = ms;
        m_penAdds = ms < m_heldUntil || resting(ms);
        m_penAssumes = m_penAdds && !resting(ms);
        m_holdUsed = m_holdUsed || m_penAdds;
    }
    m_penFar = std::max(m_penFar, length(at - m_pressAt));
    if (extra.button != m_penButtonDown) { change |= penButton(extra.button, at); m_penDragging = m_penMenu = true; if (m_boxing) change |= Drawing; m_boxing = false; }
    if (m_penButtonDown) return change;
    if (draws && m_penAssumes) m_heldUntil = ms + kKeepMs; // for the whole stroke
    if (draws) return change | sketchPen(action, points, m_penAdds || extra.add, kPenReach);
    if (m_boxes && !m_penMenu && m_penFar > kPenTap) {
        m_boxing = true;
        m_boxAt = at;
        m_pick.pending = false;
        return change | setHover(0) | Drawing;
    }
    return change | request(at, kPenRadius, PickKind::Hover);
}

unsigned View::hover(Tool tool, Vec2 at, bool inRange, bool button, std::int64_t ms) {
    const bool isPen = tool != Tool::Mouse;
    if (isPen && inRange) penSeen(ms);
    Lock l(m_mutex);
    if (!inRange && isPen && !m_penContact) m_heldUntil = std::min(m_heldUntil, ms + kAwayMs);
    if (!inRange) { m_penButtonDown = m_penButtonDown && isPen && button; m_pick.pending = false; if (m_editor) { m_editor->leave(); return setHover(0) | Drawing; } return setHover(0); }
    unsigned change = 0;
    if (isPen) {
        penNear(at, ms);
        change = penButton(button, at) | updateHold(ms);
        if (m_penButtonDown) return change;
    }
    if (Dot p; m_editor && !m_picking) {
        if (!drawsAt(at, p)) return change;
        m_editor->setReach(isPen ? kPenReach : kMouseReach);
        m_editor->hover(p, dpSize());
        return change | Drawing;
    }
    return change | request(at, isPen ? kPenRadius : kMouseRadius, PickKind::Hover);
}

unsigned View::finger(Action action, const std::vector<Vec2>& points, Extra extra, std::int64_t ms) {
    if (action == Action::Down && points.size() == 1) {
        m_dragging = m_ignoreTouch = m_second = m_holdUsed = m_isHand = m_isFree = false;
        m_touchCount = 0;
        m_goneAt = kLongAgo;
        if (!penActive(ms)) m_heldUntil = kLongAgo; // otherwise it may be the hand with the pen
        m_downAt = points[0];
        m_downSince = ms;
        // When the pen has gone, Android tells of the finger that has rested there all the time as if it were a new one.
        if (ms - m_droppedAt < kKeepMs && length(points[0] - m_restedAt) < 2 * kFingerSlop && ms - m_penAt < 1000 && extra.contact <= kBigTouch) { m_downSince = ms - kRestMs; m_holdUsed = m_isFree = true; }
    }
    m_isHand = m_isHand || extra.contact > kBigTouch;
    if (extra.contact > kBigTouch && points.size() == 1) m_isFree = false;
    if (penActive(ms)) m_ignoreTouch = true;
    if (m_ignoreTouch) { // never turns or selects, but it can still rest while the pen taps
        if (points.empty() && m_touchCount == 1 && !m_dragging && !m_isHand) { m_goneAt = ms; m_goneByAndroid = false; }
        m_touchCount = points.size();
        if (points.empty() || points.size() == 1 || !m_isFree) // the hand with the pen may land beside the finger that holds
            if (points.size() != 1 || length(points[0] - m_downAt) > (m_isFree ? 3 : 2) * kFingerSlop) m_dragging = true;
        m_second = false;
        return 0;
    }

    if (m_editor && !m_picking && m_fingerDraws) { // one finger draws, a second one takes over the view
        if (action == Action::Down && points.size() == 1) { m_touchCount = 1; return sketchPen(action, points, extra.add, kFingerReach); }
        if (m_stroke && points.size() <= 1) { if (points.empty()) m_touchCount = 0; return sketchPen(points.empty() ? Action::Up : Action::Move, points, false, kFingerReach); }
        if (m_stroke) { m_editor->cancelStroke(); m_stroke = false; m_dragging = true; m_touchCount = 0; }
        else if (points.size() <= 1) { m_touchCount = points.size(); return 0; } // what is left of a gesture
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
        return Redraw | Drawing;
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
        return Redraw | Drawing;
    }
    return 0;
}

unsigned View::mouse(Action action, const std::vector<Vec2>& points, Extra extra) {
    if (m_editor && !m_picking && (m_stroke || (action == Action::Down && !extra.button))) return sketchPen(action, points, extra.add, kMouseReach);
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
    return Redraw | Drawing;
}

// ---- drawing --------------------------------------------------------------------

void View::contextCreated() {
    Lock gl(m_gl);
    m_renderer.init();
    m_uploaded = -1;
    m_uploadedPreview = nullptr;
    m_uploadedBodies = nullptr;
    m_studioOpen = false;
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
    if (c.bodies != m_uploadedBodies) {
        if (c.bodies) m_renderer.setBodies(*c.bodies);
        m_uploadedBodies = c.bodies;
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
    std::vector<Request> wanted;
    Camera camera;
    SceneStyle style;
    unsigned kinds;
    bool flat;
    Vec2 size;
    std::shared_ptr<Scene> scene;
    {
        Lock l(m_mutex);
        kinds = m_pickable;
        flat = m_penMode;
        size = m_size;
        scene = m_scene;
        wanted.swap(m_taps);
        if (wanted.empty() && m_pick.pending) wanted.push_back(m_pick);
        m_pick.pending = false;
        if (wanted.empty() || m_marksRevision != m_uploaded) return 0; // the model is just changing
        camera = m_camera;
        style = m_style;
    }
    unsigned change = 0;
    for (const Request& r : wanted) {
        if (r.kind == PickKind::Box) {
            const auto c = scene ? scene->content() : Scene::Content{};
            if (c.mesh && c.revision == m_uploaded) change |= answerBox(r, inBox(*c.mesh, camera, size, r.at, r.to, style, kinds));
            continue;
        }
        const bool finger = flat && r.radius == kFingerRadius;
        if (finger && !(kinds & (PickFaces | PickAreas | PickPlanes | PickOrigin))) continue; // only lines are wanted: that is for the pen, and what it chose stays
        const auto look = [&](unsigned what) { return m_renderer.pick(camera, m_px, r.at * m_density, int(std::lround(r.radius * m_density)), m_density, style, what); };
        const std::uint32_t id = look(kinds | (finger ? PickFlat : 0u));
        Request asked = r;
        if (r.assumed && r.kind == PickKind::Select && !id && !look(PickAll | PickPlanes)) { // beside everything: this is the end of selecting several
            asked.add = false;
            Lock l(m_mutex);
            m_heldUntil = kLongAgo;
            if (m_holdShown == 2) { m_holdShown = 0; change |= Holding; }
        }
        change |= answer(asked, id);
    }
    return change;
}
unsigned View::answerBox(const Request& r, const std::vector<std::uint32_t>& ids) {
    Lock l(m_mutex);
    if (m_marksRevision != m_uploaded || (r.add && ids.empty())) return 0;
    auto& picked = m_marks.selected;
    if (!r.add) { picked.clear(); m_marks.failed.clear(); }
    const std::set<std::uint32_t> known(picked.begin(), picked.end());
    for (std::uint32_t id : ids) if (!known.count(id)) picked.push_back(id);
    return Selection | Redraw;
}
unsigned View::answer(const Request& r, std::uint32_t id) {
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

Studio::Next View::draw() {
    Lock gl(m_gl);
    if (!m_renderer.ready()) return Studio::Next::Nothing;
    upload();
    Camera camera;
    SceneStyle style;
    Marks marks;
    GridPlane plane;
    bool usedAreas, origin;
    {
        Lock l(m_mutex);
        usedAreas = m_pickable & PickUsed;
        origin = m_pickable & PickOrigin && !m_editor;
        camera = m_camera;
        style = m_style;
        if (m_editor) { plane = {m_origin, m_x, m_y, true}; style.body = style.body && (m_picking || m_sketchBodies); }
        if (m_marksRevision == m_uploaded) marks = m_marks;
    }
    if (style.studio.on) { m_studioOpen = true; return m_renderer.drawStudio(camera, m_px, m_density, marks, style); }
    if (m_studioOpen) { m_renderer.closeStudio(); m_studioOpen = false; }
    m_renderer.draw(camera, m_px, m_density, marks, style, plane, usedAreas, origin);
    return Studio::Next::Nothing;
}
Studio::Made View::picture(int width, int height, unsigned char* out) {
    Lock gl(m_gl);
    if (!m_renderer.ready()) return Studio::Made::Failed;
    upload();
    Camera camera;
    StudioLook look;
    Section section;
    { Lock l(m_mutex); camera = m_camera; look = m_style.studio; section = m_style.section; }
    return m_renderer.picture(camera, look, section, width, height, out);
}

} // namespace tabcad
