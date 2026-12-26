#include "Editor.h"
#include "Bent.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kJoinReach = 14;  // dp; ends of freehand lines that are closer become one point
constexpr double kSlop = 7;        // dp; a shorter stroke is a tap
constexpr std::int64_t kTwiceMs = 500; // two taps on a size within this time open it
constexpr size_t kMaxUndo = 100;
constexpr size_t kMaxCurves = 4000; // more would make the tablet slow
bool has(const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); }
Dot unit(Dot d) { const double l = size(d); return l > 1e-12 ? d * (1 / l) : Dot{1, 0}; }
Dot normal(Dot d) { return {-d.y, d.x}; }
Dot around(Dot c, double r, double a) { return {c.x + r * std::cos(a), c.y + r * std::sin(a)}; }
std::string number(double v) { char b[40]; std::snprintf(b, sizeof b, "%.6g", v); return b; }
const char* glyph(Rule r) { // the name of its icon
    static const char* const names[] = {"coincident", "coincident", "horizontal", "vertical", "parallel", "perpendicular", "equal", "tangent", "midpoint", "symmetric", "collinear", "concentric", "fix"};
    return isDimension(r) ? "" : names[int(r)];
}
}

SketchEditor::SketchEditor(Sketch s, Parameters parameters) : m_sketch(std::move(s)), m_parameters(std::move(parameters)) {
    std::vector<int> bare;
    for (const auto& t : m_sketch.texts) if (!t.framed()) bare.push_back(t.id); // of an older version
    for (int id : bare) m_sketch.frame(id);
    changed();
}

void SketchEditor::changed() {
    ++m_version;
    m_free = m_sketch.movable(&m_freedoms);
    std::sort(m_free.begin(), m_free.end());
    if (!m_sketch.texts.empty()) m_full = m_sketch.full();
    m_regions = findRegions(full());
    m_selected.erase(std::remove_if(m_selected.begin(), m_selected.end(), [&](int id) { return !m_sketch.point(id) && !m_sketch.curve(id) && !m_sketch.rule(id); }), m_selected.end());
    m_areas.erase(std::remove_if(m_areas.begin(), m_areas.end(), [&](const std::string& k) { return std::none_of(m_regions.begin(), m_regions.end(), [&](const Region& r) { return r.key == k; }); }), m_areas.end());
    if (m_axis && !m_sketch.curve(m_axis)) m_axis = 0;
    m_hoverId = 0;
    m_hoverArea.clear();
    findJoints();
    std::map<int, int> uses; // points that hold something else, too, are always there
    for (const auto& c : m_sketch.curves) { for (int id : {c.a, c.b, c.c}) uses[id] += 2; for (size_t i = isClosed(c) ? 1 : 0; i < c.through.size(); ++i) ++uses[c.through[i]]; }
    for (const auto& r : m_sketch.rules) for (int id : r.items) uses[id] += 2;
    for (const auto& t : m_sketch.texts) uses[t.at] += 2;
    m_dense.clear();
    for (const auto& c : m_sketch.curves) if (c.kind == CurveKind::Spline && c.through.size() > 12) {
        double way = 0;
        for (size_t i = 1; i < c.through.size(); ++i) way += size(m_sketch.at(c.through[i]) - m_sketch.at(c.through[i - 1]));
        for (int id : c.through) if (uses[id] == 1 && id != Sketch::kOrigin) m_dense.push_back({id, way / double(c.through.size() - 1)});
    }
    std::sort(m_dense.begin(), m_dense.end());
    m_dense.erase(std::unique(m_dense.begin(), m_dense.end()), m_dense.end());
    if (m_tool == SketchTool::Freehand) selectStrokes();
}
void SketchEditor::findJoints() {
    struct End { const SketchCurve* curve; Dot way; }; // the direction away from the point
    std::map<int, std::vector<End>> ends;
    std::map<int, const SketchCurve*> centres;
    std::set<int> bound;
    for (const auto& r : m_sketch.rules) if (r.kind == Rule::Tangent || r.kind == Rule::Equal) bound.insert(r.items.begin(), r.items.end());
        else for (int i : r.items) if (m_sketch.point(i)) bound.insert(i);
    for (const auto& c : m_sketch.curves) {
        if (c.c) centres[c.c] = centres.count(c.c) ? nullptr : &c;
        if (isBent(c)) { bound.insert({c.a, c.b}); continue; } // its points are there to be dragged
        if (c.kind == CurveKind::Circle) continue;
        const Dot a = m_sketch.at(c.a), b = m_sketch.at(c.b), m = m_sketch.at(c.c);
        const bool line = c.kind == CurveKind::Line;
        ends[c.a].push_back({&c, unit(line ? b - a : normal(a - m))});
        ends[c.b].push_back({&c, unit(line ? a - b : normal(b - m) * -1)});
    }
    m_joints.clear();
    for (const auto& [id, e] : ends) {
        if (e.size() != 2 || id == Sketch::kOrigin || bound.count(id) || bound.count(e[0].curve->id) || bound.count(e[1].curve->id)) continue;
        if (e[0].curve->kind == CurveKind::Line && e[1].curve->kind == CurveKind::Line) continue;
        if (e[0].curve->fixed || e[1].curve->fixed || dot(e[0].way, e[1].way) > -0.9995) continue; // less than 2 degrees
        m_joints.push_back(id);
    }
    const size_t smooth = m_joints.size();
    for (const auto& [id, c] : centres) if (c && c->kind == CurveKind::Arc && !bound.count(id) && !ends.count(id))
        if (std::binary_search(m_joints.begin(), m_joints.begin() + std::ptrdiff_t(smooth), c->a) || std::binary_search(m_joints.begin(), m_joints.begin() + std::ptrdiff_t(smooth), c->b)) m_joints.push_back(id);
    std::sort(m_joints.begin(), m_joints.end());
}
void SketchEditor::selectStrokes() {
    m_areas.clear();
    auto shapes = inkShapes(m_sketch);
    shapes.erase(std::remove_if(shapes.begin(), shapes.end(), [&](const InkShape& k) { return !has(m_inked, k.ink); }), shapes.end());
    for (const auto& r : m_regions) {
        bool inside = false;
        for (const auto& s : m_strokes) if (m_sketch.curve(s.curves[0])) // not undone or deleted
            for (size_t i = 0; i + 1 < s.line.size(); ++i) {
                const Dot a = s.line[i], b = s.line[i + 1], w = b - a;
                if ((a.y > r.inside.y) != (b.y > r.inside.y) && r.inside.x < a.x + w.x * (r.inside.y - a.y) / w.y) inside = !inside; // a loop in a loop is a hole
            }
        // Several strokes can close an area together.
        int first = -1, last = -1;
        const bool drawn = std::all_of(r.outer.begin(), r.outer.end(), [&](const Piece& p) {
            for (size_t i = 0; i < m_strokes.size(); ++i) if (has(m_strokes[i].curves, p.curve)) { if (first < 0) first = int(i); if (int(i) != first) last = int(i); return true; }
            return false;
        });
        if (inside || (drawn && last >= 0) || std::any_of(shapes.begin(), shapes.end(), [&](const InkShape& k) { return k.holds(r.inside); })) m_areas.push_back(r.key);
    }
}
std::vector<Region> SketchEditor::pickedAreas() const {
    std::vector<Region> v;
    for (const auto& k : m_areas) for (const auto& r : m_regions) if (r.key == k) { v.push_back(r); break; }
    return v;
}
std::string SketchEditor::areaAt(Dot p) const {
    if (const auto* t = textAt(p)) return "t" + std::to_string(t->id);
    for (const auto& r : m_regions) if (contains(full(), r, p)) return r.key;
    return {};
}
const SketchText* SketchEditor::textAt(Dot p) const { // also between its letters
    for (auto t = m_sketch.texts.rbegin(); t != m_sketch.texts.rend(); ++t) if (textBox(*t).holds(m_sketch.inText(*t, p))) return &*t;
    return nullptr;
}
const SketchText* SketchEditor::pickedText() const {
    return m_selected.empty() && m_areas.size() == 1 && m_areas[0][0] == 't' ? m_sketch.words(std::atoi(m_areas[0].c_str() + 1)) : nullptr;
}
std::string SketchEditor::setText(SketchText t) {
    Sketch next = m_sketch;
    const auto* old = pickedText();
    t.id = old ? old->id : 0;
    t.at = old ? old->at : Sketch::kOrigin;
    if (t.outline.empty() && old && old->text == t.text && old->font == t.font && old->style == t.style) t.outline = old->outline; // its font is missing
    if (const auto e = next.setText(t, &m_parameters); !e.empty()) return e;
    m_text = std::move(t);
    if (!old) return {};
    if (m_typing == m_text.id && m_typed == m_version) m_redo.clear(); else remember(); // typing a word is one step
    m_sketch = std::move(next);
    changed();
    m_typing = m_text.id;
    m_typed = m_version;
    return {};
}
void SketchEditor::remember() {
    m_undo.push_back(m_sketch);
    if (m_undo.size() > kMaxUndo) m_undo.erase(m_undo.begin());
    m_redo.clear();
}
void SketchEditor::undo() {
    if (m_tool == SketchTool::Spline && !m_placed.empty()) { m_placed.pop_back(); return; } // its last point
    if (m_undo.empty()) return;
    m_redo.push_back(std::move(m_sketch));
    m_sketch = std::move(m_undo.back());
    m_undo.pop_back();
    m_placed.clear();
    changed();
}
void SketchEditor::redo() {
    if (m_redo.empty()) return;
    m_undo.push_back(std::move(m_sketch));
    m_sketch = std::move(m_redo.back());
    m_redo.pop_back();
    m_placed.clear();
    changed();
}
void SketchEditor::replace(Sketch s) { remember(); m_sketch = std::move(s); changed(); }

void SketchEditor::setTool(SketchTool tool, Rule rule) {
    const auto line = [&](int i) { const auto* c = m_sketch.curve(i); return c && c->kind == CurveKind::Line; };
    if (tool == SketchTool::Centreline && m_tool == SketchTool::Select && std::any_of(m_selected.begin(), m_selected.end(), line)) { // the selected lines become centrelines
        remember();
        m_sketch.setCentre(m_selected);
        changed();
        return;
    }
    if (m_tool == SketchTool::Spline) endSpline();
    std::vector<int> pair; // to be measured
    if (tool == SketchTool::Dimension && m_tool == SketchTool::Select && m_selected.size() <= 2 && std::none_of(m_selected.begin(), m_selected.end(), [&](int i) { return m_sketch.rule(i); })) pair = m_selected;
    if (pair.size() == 1 && !m_sketch.curve(pair[0])) pair.clear();
    if (tool != SketchTool::Mirror && tool != SketchTool::Offset) m_selected.clear(); // they need what is selected
    if (tool == SketchTool::Offset) {
        m_selected.erase(std::remove_if(m_selected.begin(), m_selected.end(), [&](int i) { return !m_sketch.curve(i); }), m_selected.end());
        if (m_selected.size() == 1) m_selected = m_sketch.chain(m_selected[0]);
    }
    m_axis = 0;
    if (tool == SketchTool::Mirror) m_selected.erase(std::remove_if(m_selected.begin(), m_selected.end(), [&](int i) { return !m_sketch.curve(i); }), m_selected.end());
    m_onAxis = tool == SketchTool::Mirror && !m_selected.empty();
    m_areas.clear();
    m_strokes.clear();
    m_inked.clear();
    if (tool != m_tool) { m_way = 0; setSizes("", ""); }
    m_tool = tool;
    m_rule = rule;
    cancelStroke();
    m_placed.clear();
    if (!pair.empty()) { m_selected = pair; m_picks[0] = m_picks[1] = m_at; }
    if (pair.size() == 2 && !addPair(m_mm)) m_selected.clear();
}
void SketchEditor::setWay(int way) { if (m_way == way) return; m_way = way; cancelStroke(); m_placed.clear(); setSizes("", ""); }
std::string SketchEditor::setSizes(const std::string& first, const std::string& second) {
    std::string wrong;
    for (int i : {0, 1}) {
        const std::string& text = i ? second : first;
        m_sizeText[i].clear();
        m_size[i] = 0;
        if (text.empty()) continue;
        const Value v = m_parameters.value(text);
        const bool angle = i == 1 && (m_tool == SketchTool::Line || m_tool == SketchTool::Centreline || m_tool == SketchTool::Arc);
        const bool line = angle && m_tool != SketchTool::Arc;
        const bool fine = v.ok() && (line ? std::abs(v.number) <= 360 : angle ? v.number > 0 && v.number < 360 : v.number >= 0.001 && v.number <= 1e5);
        if (!fine) { if (wrong.empty()) wrong = v.ok() ? "This size is not possible." : v.error; continue; }
        m_sizeText[i] = text;
        m_size[i] = v.number + (line ? 720 : 0);
    }
    return wrong;
}
void SketchEditor::sizesDone() {
    if (m_tool == SketchTool::Spline) { endSpline(); return; }
    if (m_placed.empty() || !needed()) return;
    if (m_placed.size() < needed()) {
        if (m_tool != SketchTool::Rectangle || m_way == 2 || !m_size[0] || !m_size[1]) return;
        const Dot a = m_placed[0].at; // to the side where the pointer is
        m_placed.push_back({{a.x + (m_hovering && m_at.x < a.x - kSlop * m_mm ? -1 : 1), a.y + (m_hovering && m_at.y < a.y - kSlop * m_mm ? -1 : 1)}, 0, 0, 0, false, false});
    }
    m_moved = false; // lines go on from the end, as with taps
    create();
}
void SketchEditor::escape() {
    if (m_tool == SketchTool::Spline && m_placed.size() > 1) endSpline();
    else if (!m_placed.empty()) m_placed.clear();
    else if ((m_tool == SketchTool::Dimension || m_tool == SketchTool::Offset || m_tool == SketchTool::Constrain) && !m_selected.empty()) m_selected.clear();
    else if (m_tool != SketchTool::Select) setTool(SketchTool::Select);
    else { m_selected.clear(); m_areas.clear(); }
}
void SketchEditor::cancelStroke() {
    if (m_dragId) { m_sketch = m_before; changed(); }
    m_dragText = false;
    if (m_pressed && m_first && !m_placed.empty()) m_placed.pop_back();
    m_pressed = m_moved = m_first = false;
    m_dragId = 0;
    m_ink.clear();
}

// ---- snapping ---------------------------------------------------------------------

double SketchEditor::gridStep(double mm) const { // at least 14 dp between the points
    const double wanted = 14 * mm, ten = std::pow(10, std::floor(std::log10(wanted)));
    for (double k : {1., 2., 5., 10.}) if (k * ten >= wanted) return k * ten;
    return 10 * ten;
}

SketchEditor::Snap SketchEditor::snap(Dot p, double mm, const Dot* from) const {
    Snap s;
    s.at = p;
    double best = (m_reach + 3) * mm;
    for (const auto& q : m_sketch.points) if (const double d = size(q.at - p); d < best && !std::binary_search(m_joints.begin(), m_joints.end(), q.id) && !crowded(q.id, mm)) { best = d; s = {q.at, q.id, 0, 0, false, false}; }
    if (s.point) return s;
    for (const auto& c : m_sketch.curves) {
        if (c.kind != CurveKind::Line) continue;
        const Dot m = (m_sketch.at(c.a) + m_sketch.at(c.b)) * 0.5;
        if (const double d = size(m - p); d < best) { best = d; s = {m, 0, 0, c.id, false, false}; }
    }
    if (s.middle) return s;
    best = m_reach * mm;
    for (const auto& c : m_sketch.curves) {
        double t = 0;
        if (const double d = distanceTo(m_sketch, c, p, &t); d < best) { best = d; s = {along(m_sketch, c, t), 0, c.id, 0, false, false}; }
    }
    if (s.curve) return s;
    if (m_grid) { const double g = gridStep(mm); s.at = {std::round(p.x / g) * g, std::round(p.y / g) * g}; }
    if (from && size(p - *from) > 3 * kSlop * mm) {
        const Dot d = p - *from;
        if (std::abs(d.y) < std::max(m_reach * mm, 0.05 * std::abs(d.x))) { s.at.y = from->y; s.level = true; }
        else if (std::abs(d.x) < std::max(m_reach * mm, 0.05 * std::abs(d.y))) { s.at.x = from->x; s.upright = true; }
    }
    return s;
}

bool SketchEditor::straightens() const {
    return follows() || m_tool == SketchTool::Spline || m_tool == SketchTool::Polygon || m_tool == SketchTool::Rectangle || (m_tool == SketchTool::Circle && m_way);
}
SketchEditor::Snap SketchEditor::aim(Dot p, double mm) const {
    if (m_placed.empty()) return snap(p, mm);
    const Dot a = m_tool == SketchTool::Arc && m_way ? m_placed[0].at : m_placed.back().at, d = p - a; // an arc around its centre
    const bool any = m_tool == SketchTool::Line || m_tool == SketchTool::Centreline || m_tool == SketchTool::Spline || (m_tool == SketchTool::Arc && m_way);
    if (!m_straight || !straightens() || !(any || m_placed.size() == 1) || size(d) < kSlop * mm) return snap(p, mm, follows() ? &m_placed.back().at : nullptr);
    static const Dot kWays[] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    const double turn = std::atan2(d.y, d.x) / (kPi / 4);
    const bool square = m_tool == SketchTool::Rectangle && m_way != 2; // its opposite corner
    const Dot w = kWays[size_t((square ? 2 * int(std::floor(turn / 2)) + 1 : int(std::lround(turn))) + 8) % 8];
    const Dot q = a + w * (dot(d, w) / dot(w, w));
    Snap s;
    s.at = q;
    s.level = w.y == 0;
    s.upright = w.x == 0;
    double best = (m_reach + 3) * mm; // from here on only what lies on this way
    const auto on = [&](Dot o) { return std::abs(cross(o - a, w)) < 1e-6 && size(o - a) > 1e-6; };
    for (const auto& o : m_sketch.points) if (const double far = size(o.at - q); far < best && on(o.at) && !std::binary_search(m_joints.begin(), m_joints.end(), o.id) && !crowded(o.id, mm)) { best = far; s = {o.at, o.id, 0, 0, s.level, s.upright}; }
    if (s.point) return s;
    for (const auto& c : m_sketch.curves) if (c.kind == CurveKind::Line) {
        const Dot m = (m_sketch.at(c.a) + m_sketch.at(c.b)) * 0.5;
        if (const double far = size(m - q); far < best && on(m)) { best = far; s = {m, 0, 0, c.id, s.level, s.upright}; }
    }
    if (s.middle) return s;
    Track way;
    way.a = a;
    way.d = (q - a) * (1 + best / size(q - a));
    for (const auto& c : m_sketch.curves) if (distanceTo(m_sketch, c, q) < best) for (const auto& k : meetings(way, Track(m_sketch, c))) {
        const Dot m = way.at(k.first);
        if (const double far = size(m - q); far < best && size(m - a) > 1e-6) { best = far; s = {m, 0, c.id, 0, s.level, s.upright}; }
    }
    if (s.curve || !m_grid) return s;
    const double g = gridStep(mm), t = w.x != 0 ? (std::round(q.x / g) * g - a.x) * w.x : (std::round(q.y / g) * g - a.y) * w.y;
    if (t > 1e-6) s.at = a + w * t;
    return s;
}

int SketchEditor::hit(Dot p, double mm) const {
    const bool sizes = m_tool == SketchTool::Select || m_tool == SketchTool::Dimension;
    if (sizes) for (const auto& r : m_sketch.rules) if (isDimension(r.kind)) {
        const Dot d = p - r.label;
        if (std::abs(d.x) < (double(sizeText(r).size()) * 4 + 4 + m_reach) * mm && std::abs(d.y) < (9 + m_reach) * mm) return r.id;
    }
    if (m_areasOnly && m_tool == SketchTool::Select) return 0;
    int best = 0;
    double nearest = (m_reach + 2) * mm;
    for (const auto& q : m_sketch.points) if (const double d = size(q.at - p); d < nearest && !std::binary_search(m_joints.begin(), m_joints.end(), q.id) && !crowded(q.id, mm)) { nearest = d; best = q.id; }
    if (best) return best;
    if (m_tool == SketchTool::Select) for (size_t i = 0; i < m_sketch.rules.size(); ++i) if (!isDimension(m_sketch.rules[i].kind) && size(glyphAt(i, mm) - p) < 8 * mm) return m_sketch.rules[i].id;
    nearest = (m_reach + 2) * mm;
    for (const auto& c : m_sketch.curves) if (const double d = distanceTo(m_sketch, c, p); d < nearest) { nearest = d; best = c.id; }
    if (best || !sizes || (m_tool == SketchTool::Dimension && !m_selected.empty())) return best;
    nearest = m_reach * mm;
    for (const auto& r : m_sketch.rules) if (isDimension(r.kind)) { // the lines of a dimension belong to it
        std::vector<Mark> parts;
        dimension(parts, r.kind, r.items, r.label, "", Ink::Dimension, mm);
        for (const auto& m : parts) if (m.kind == Mark::Line) for (size_t i = 0; i + 1 < m.points.size(); ++i) {
            const Dot a = m.points[i], w = m.points[i + 1] - a;
            const double l = dot(w, w), t = l > 0 ? std::clamp(dot(p - a, w) / l, 0., 1.) : 0;
            if (const double d = size(a + w * t - p); d < nearest) { nearest = d; best = r.id; }
        }
    }
    return best;
}

void SketchEditor::attach(int point, const Snap& s) {
    if (s.point && s.point != point) m_sketch.addRule(Rule::Coincident, {point, s.point});
    else if (s.middle) m_sketch.addRule(Rule::Midpoint, {point, s.middle});
    else if (s.curve) m_sketch.addRule(Rule::PointOn, {point, s.curve});
}
int SketchEditor::pointFor(const Snap& s) {
    if (s.point) return s.point;
    const int p = m_sketch.addPoint(s.at);
    attach(p, s);
    return p;
}

// ---- drawing ------------------------------------------------------------------------

size_t SketchEditor::corners() const {
    switch (m_tool) {
    case SketchTool::Line: case SketchTool::Centreline: case SketchTool::Polygon: case SketchTool::Spline: return 2;
    case SketchTool::Rectangle: case SketchTool::Circle: return m_way == 2 ? 3 : 2;
    case SketchTool::Arc: case SketchTool::Slot: case SketchTool::Ellipse: return 3;
    case SketchTool::Point: case SketchTool::Text: return 1;
    case SketchTool::Svg: return m_svg ? 1 : 0;
    default: return 0;
    }
}
size_t SketchEditor::needed() const {
    const bool one = m_size[0] > 0, both = one && m_size[1] > 0;
    if ((m_tool == SketchTool::Circle && m_way == 0 && one) || (m_tool == SketchTool::Rectangle && m_way == 1 && both) || ((m_tool == SketchTool::Line || m_tool == SketchTool::Centreline) && both)) return 1;
    if (m_tool == SketchTool::Spline) return 100000; // until it is ended
    return (m_tool == SketchTool::Slot || m_tool == SketchTool::Ellipse) && m_size[1] > 0 ? 2 : corners();
}

std::vector<Dot> SketchEditor::fitted(std::vector<Dot> p) const {
    if (p.empty() || corners() < 2) return p;
    const double s = m_size[0], t = m_size[1];
    const Dot a = p[0];
    if (p.size() < 2 && needed() < 2) p.push_back(a + Dot{1, 1}); // the sizes tell the rest
    if (p.size() < 2) return p;
    const Dot d = p[1] - a, u = unit(d);
    const auto like = [](double size, double by) { return size > 0 ? std::copysign(size, by) : by; };
    switch (m_tool) {
    case SketchTool::Line: case SketchTool::Centreline:
        if (t > 0) { const Dot w = around({}, 1, t * kPi / 180); p[1] = a + w * (s > 0 ? s : std::max(dot(d, w), 1e-3)); }
        else if (s > 0) p[1] = a + u * s;
        break;
    case SketchTool::Rectangle:
        if (m_way == 0) p[1] = a + Dot{like(s, d.x), like(t, d.y)};
        else if (m_way == 1) p[1] = a + Dot{like(s / 2, d.x), like(t / 2, d.y)};
        else {
            if (s > 0) p[1] = a + u * s;
            if (p.size() > 2) p[2] = p[1] + normal(u) * like(t, dot(p[2] - a, normal(u)));
        }
        break;
    case SketchTool::Circle: if (s > 0 && m_way < 2) p[1] = a + u * (m_way ? s : s / 2); break;
    case SketchTool::Polygon: if (s > 0) p[1] = a + u * (s / 2); break;
    case SketchTool::Slot:
        if (s > 0) p[1] = a + u * s;
        if (t > 0) { p.resize(3); p[2] = p[1] + normal(u) * (t / 2); }
        break;
    case SketchTool::Ellipse:
        if (s > 0) p[1] = a + u * s;
        if (t > 0) { p.resize(3); p[2] = a + normal(u) * t; }
        break;
    case SketchTool::Arc:
        if (m_way == 0) break;
        if (s > 0) p[1] = a + u * s;
        if (p.size() > 2) {
            const Dot v = p[1] - a, w = p[2] - a;
            const double side = cross(v, w) < 0 ? -1 : 1;
            p[2] = t > 0 ? around(a, size(v), std::atan2(v.y, v.x) + side * (t == 180 ? t - 1e-9 : t) * kPi / 180) : a + unit(w) * size(v); // the side still shows at 180
        }
        break;
    default: break;
    }
    return p;
}

std::string SketchEditor::build(Sketch& s, const std::vector<Dot>& p, const std::function<int(size_t)>& spot, std::vector<int>& made, std::vector<Typed>& sizes) const {
    const Dot a = p[0], b = p[1];
    const double far = size(b - a);
    if (far < 1e-6) return "";
    const auto tell = [&](Rule kind, std::vector<int> items, int which) { sizes.push_back({kind, std::move(items), which}); };
    switch (m_tool) {
    case SketchTool::Line: case SketchTool::Centreline: {
        const int first = spot(0), last = spot(1);
        if (first == last) return "";
        made = {s.addLine(first, last)};
        // also when it ends on something and happens to be level
        if (std::abs(a.y - b.y) < 1e-9) s.addRule(Rule::Horizontal, {made[0]});
        if (std::abs(a.x - b.x) < 1e-9) s.addRule(Rule::Vertical, {made[0]});
        tell(Rule::Distance, {made[0]}, 0);
        break;
    }
    case SketchTool::Rectangle: {
        const bool turned = m_way == 2;
        if (!turned && (std::abs(a.x - b.x) < 1e-6 || std::abs(a.y - b.y) < 1e-6)) return "";
        if (turned && size(p[2] - b) < 1e-6) return "";
        if (m_way == 0) made = s.addRectangle(spot(0), b);
        else if (m_way == 1) {
            const int middle = spot(0);
            made = s.addRectangle(s.addPoint(a * 2 - b), b);
            const int across = s.addLine(s.curve(made[0])->a, s.curve(made[1])->b, true);
            s.addRule(Rule::Midpoint, {middle, across});
        } else {
            const int q[4] = {spot(0), spot(1), s.addPoint(p[2]), s.addPoint(a + p[2] - b)};
            for (int i = 0; i < 4; ++i) made.push_back(s.addLine(q[i], q[(i + 1) % 4]));
            if (std::abs(a.y - b.y) < 1e-9) s.addRule(Rule::Horizontal, {made[0]});
            if (std::abs(a.x - b.x) < 1e-9) s.addRule(Rule::Vertical, {made[0]});
            s.addRule(Rule::Perpendicular, {made[0], made[1]});
            s.addRule(Rule::Parallel, {made[0], made[2]});
            s.addRule(Rule::Parallel, {made[1], made[3]});
        }
        tell(Rule::Distance, {made[0]}, 0);
        tell(Rule::Distance, {made[1]}, 1);
        break;
    }
    case SketchTool::Circle:
        if (m_way == 0) made = {s.addCircle(spot(0), far)};
        else if (m_way == 1) made = {s.addCircle(s.addPoint((a + b) * 0.5), far / 2)};
        else {
            const Dot u = b - a, v = p[2] - a;
            const double d = 2 * cross(u, v);
            if (std::abs(d) < 1e-9 * (dot(u, u) + dot(v, v))) return "The three points are on one line.";
            const Dot c = a + Dot{(v.y * dot(u, u) - u.y * dot(v, v)) / d, (u.x * dot(v, v) - v.x * dot(u, u)) / d};
            made = {s.addCircle(s.addPoint(c), size(c - a))};
        }
        if (m_way < 2) tell(Rule::Diameter, {made[0]}, 0);
        break;
    case SketchTool::Polygon: {
        const int middle = spot(0);
        const double half = kPi / m_sides;
        made = s.addPolygon(middle, m_way ? around(a, far / std::cos(half), std::atan2(b.y - a.y, b.x - a.x) - half) : b, m_sides);
        if (m_way) { // the circle inside touches the sides
            made.push_back(s.addCircle(middle, far, true));
            s.addRule(Rule::Tangent, {made[0], made.back()});
        }
        tell(Rule::Diameter, {made.back()}, 0);
        break;
    }
    case SketchTool::Arc:
        if (m_way == 1) {
            const Dot u = b - a, v = p[2] - a;
            if (size(p[2] - b) < 1e-6) return "";
            const int c = spot(0), from = spot(1), to = s.addPoint(p[2]);
            const double t = m_size[1];
            made = {(cross(u, v) > 0) != (t > 180) ? s.addArc(c, from, to) : s.addArc(c, to, from)};
        } else if (const double r = m_size[0]; r > 0) { // to the side of the pointer
            if (2 * r < far - 1e-9) return "The radius is too small for these ends.";
            const Dot n = normal(unit(b - a)) * (cross(b - a, p[2] - a) < 0 ? 1 : -1);
            const Dot c = (a + b) * 0.5 + n * std::sqrt(std::max(r * r - far * far / 4, 0.));
            const int from = spot(0), to = spot(1);
            made = {cross(b - a, n) > 0 ? s.addArc(s.addPoint(c), from, to) : s.addArc(s.addPoint(c), to, from)};
        } else {
            const int from = spot(0), to = spot(1);
            if (const int id = s.addArc3(from, to, p[2])) made = {id}; else return "The three points are on one line.";
        }
        tell(Rule::Radius, {made[0]}, 0);
        break;
    case SketchTool::Slot: {
        const double r = std::abs(dot(p[2] - a, normal(unit(b - a))));
        if (r < 1e-6) return "";
        const int first = spot(0), last = spot(1);
        made = s.addSlot(first, last, r);
        tell(Rule::Distance, {first, last}, 0);
        if (!made.empty()) tell(Rule::Diameter, {made[0]}, 1);
        break;
    }
    case SketchTool::Ellipse: {
        const double other = std::abs(dot(p[2] - a, normal(unit(b - a))));
        if (other < 1e-6) return "";
        const int middle = spot(0), one = spot(1), two = s.addPoint(a + normal(unit(b - a)) * other);
        made = {s.addEllipse(middle, one, two)};
        tell(Rule::Distance, {middle, one}, 0);
        tell(Rule::Distance, {middle, two}, 1);
        break;
    }
    case SketchTool::Spline: {
        const bool closed = p.size() > 2 && size(p.back() - a) < 1e-9;
        std::vector<int> through;
        for (size_t i = 0; i < p.size(); ++i) if (const int id = closed && i + 1 == p.size() ? through[0] : spot(i); through.empty() || through.back() != id) through.push_back(id);
        if (through.size() < 2) return "";
        if (through.size() == 3 && through[0] == through[2]) return "A closed curve needs three points.";
        made = {s.addSpline(through)};
        break;
    }
    default: break;
    }
    return "";
}

void SketchEditor::press(Dot p, double mm, bool add) {
    m_mm = mm;
    m_pressAt = m_at = p;
    m_pressed = true;
    m_moved = false;
    m_first = false;
    m_hovering = true;
    m_dragId = 0;
    m_add = add;
    m_askNext = 0;
    m_ink.clear();
    if (m_tool == SketchTool::Freehand) m_ink.push_back(p);
    if (needed() && m_placed.empty()) { m_placed.push_back(snap(p, mm)); m_first = true; }
}

void SketchEditor::move(Dot p, double mm) {
    m_mm = mm;
    m_at = p;
    if (!m_pressed) return;
    if (m_tool == SketchTool::Freehand && !m_ink.empty() && size(p - m_ink.back()) > 0.3 * mm && m_ink.size() < 20000) m_ink.push_back(p);
    if (!m_moved && size(p - m_pressAt) > kSlop * mm) {
        m_moved = true;
        if (m_tool == SketchTool::Select || m_tool == SketchTool::Dimension) {
            m_dragId = hit(m_pressAt, mm);
            m_dragText = false;
            if (const auto* t = !m_dragId && m_tool == SketchTool::Select && !m_add ? textAt(m_pressAt) : nullptr) { m_dragId = t->at; m_dragText = true; }
            const auto* label = m_sketch.rule(m_dragId);
            if (label && !isDimension(label->kind)) label = nullptr;
            if (label) m_grab = label->label;
            else if (m_add || m_tool == SketchTool::Dimension) m_dragId = 0;
            m_before = m_sketch;
        }
    }
    if (m_tool == SketchTool::Trim) { m_hoverId = hit(p, mm); return; }
    if (!m_moved || !m_dragId) return;
    m_sketch = m_before; // always from the start, so that the way there does not matter
    for (auto& r : m_sketch.rules) if (r.id == m_dragId) {
        r.label = m_grab + (p - m_pressAt);
        if (r.kind != Rule::Distance && r.kind != Rule::DistanceX && r.kind != Rule::DistanceY) return;
        const auto* c = m_sketch.curve(r.items[0]);
        if (c ? r.items.size() > 1 || c->kind != CurveKind::Line : m_sketch.curve(r.items[1]) != nullptr) return; // between a line and something else
        const Dot a = m_sketch.at(c ? c->a : r.items[0]), b = m_sketch.at(c ? c->b : r.items[1]);
        if (std::abs(a.x - b.x) < 1e-6 || std::abs(a.y - b.y) < 1e-6) return;
        const Rule kind = wayOf(a, b, r.label);
        if (kind == r.kind || (!r.driven && !evaluate(r.text).ok())) return; // what a parameter decides keeps its way
        r.kind = kind;
        r.value = m_sketch.measure(kind, r.items);
        if (!r.driven) r.text = number(r.value);
        return;
    }
    if (m_dragText) p = m_sketch.at(m_dragId) + (p - m_pressAt);
    const Dot to = m_sketch.point(m_dragId) && m_grid ? Dot{std::round(p.x / gridStep(mm)) * gridStep(mm), std::round(p.y / gridStep(mm)) * gridStep(mm)} : p;
    m_sketch.drag(m_dragId, m_pressAt, to);
    if (!m_sketch.texts.empty()) m_full = m_sketch.full();
}

void SketchEditor::release(Dot p, double mm) {
    if (!m_pressed) return;
    move(p, mm);
    m_pressed = false;
    if (m_dragId) {
        turnSize();
        m_dragId = m_tapRule = 0;
        m_dragText = false;
        std::swap(m_sketch, m_before);
        remember();
        m_sketch = std::move(m_before);
        changed();
        return;
    }
    if (m_tool == SketchTool::Freehand) { createStroke(mm); return; }
    if (needed()) {
        if (m_first && !m_moved && needed() > 1) return; // the first point; the next tap goes on
        if (closes(p, mm)) { m_placed.push_back(m_placed[0]); create(); return; }
        if (needed() > 1) place(aim(p, mm));
        if (m_placed.size() >= needed()) create();
        return;
    }
    if (m_tool == SketchTool::Offset) {
        if (m_moved && m_selected.empty()) offsetTap(m_pressAt, mm); // pulled away from the curve
        if (!m_moved || !m_selected.empty()) offsetTap(p, mm);
        return;
    }
    if (!m_moved) { tap(p, mm, m_add); return; }
    if (m_tool == SketchTool::Select) { // a box around things
        const Dot lo{std::min(p.x, m_pressAt.x), std::min(p.y, m_pressAt.y)}, hi{std::max(p.x, m_pressAt.x), std::max(p.y, m_pressAt.y)};
        const auto in = [&](Dot q) { return q.x >= lo.x && q.x <= hi.x && q.y >= lo.y && q.y <= hi.y; };
        if (!m_add) { m_selected.clear(); m_areas.clear(); }
        for (const auto& c : m_sketch.curves) {
            const auto o = outline(c, 0, c.kind == CurveKind::Line ? 1 : sweep(m_sketch, c), 0.2 * mm);
            if (std::all_of(o.begin(), o.end(), in) && !has(m_selected, c.id)) m_selected.push_back(c.id);
        }
    } else if (m_tool == SketchTool::Trim) tap(p, mm, false);
}

void SketchEditor::turnSize() {
    const auto *now = m_sketch.rule(m_dragId), *was = m_before.rule(m_dragId);
    if (!now || !was || now->kind == was->kind) return;
    Sketch next = m_before; // added anew, because it may be free or already decided this way
    const auto at = [&](Sketch& s) { return std::find_if(s.rules.begin(), s.rules.end(), [&](const SketchRule& r) { return r.id == m_dragId; }); };
    const auto place = at(next) - next.rules.begin();
    next.rules.erase(at(next));
    m_message = next.addRule(now->kind, now->items, "", now->label, &m_parameters);
    if (!m_message.empty()) { const Dot label = now->label; m_sketch = m_before; at(m_sketch)->label = label; return; }
    SketchRule r = next.rules.back();
    next.rules.pop_back();
    r.id = m_dragId;
    if (!r.driven) r.text = number(r.value);
    else if (!was->driven) m_message = "Other constraints already decide this size, so it only shows it.";
    next.rules.insert(next.rules.begin() + place, std::move(r));
    m_sketch = std::move(next);
}

void SketchEditor::hover(Dot p, double mm) {
    m_mm = mm;
    m_at = p;
    m_hovering = true;
    if (m_pressed) return;
    m_hoverId = needed() || m_tool == SketchTool::Freehand || (m_tool == SketchTool::Offset && !m_selected.empty()) ? 0 : hit(p, mm);
    m_hoverArea = m_tool == SketchTool::Select && !m_hoverId ? areaAt(p) : std::string();
}

void SketchEditor::place(const Snap& s) {
    if (m_placed.empty() || size(s.at - m_placed.back().at) > 1e-6) { m_placed.push_back(s); return; }
    if (m_tool == SketchTool::Line || m_tool == SketchTool::Centreline) m_placed.clear(); // the same point again ends the line
    if (m_tool == SketchTool::Spline) endSpline();
}
bool SketchEditor::closes(Dot p, double mm) const { return m_tool == SketchTool::Spline && m_placed.size() > 2 && size(p - m_placed[0].at) < (m_reach + 3) * mm; }
void SketchEditor::endSpline() {
    if (m_placed.size() > 1) create(); else m_placed.clear();
}

double SketchEditor::beside(Dot p, double mm) const {
    double d = besideChain(m_sketch, m_selected, p);
    if (m_size[0] > 0) return std::copysign(m_size[0], d);
    if (m_grid) { const double g = gridStep(mm); d = std::copysign(std::max(std::round(std::abs(d) / g), 1.) * g, d); }
    return d;
}
void SketchEditor::offsetTap(Dot p, double mm) {
    if (m_selected.empty() || (m_way == 1 && m_add)) {
        int id = hit(p, mm);
        if (m_sketch.point(id)) { // a point of the curve is as good as the curve
            const Dot at = m_sketch.at(id);
            for (const auto& c : m_sketch.curves) if (distanceTo(m_sketch, c, at) < 1e-6) { id = c.id; break; }
        }
        if (!m_sketch.curve(id)) return;
        if (m_way == 0) m_selected = m_sketch.chain(id);
        else if (has(m_selected, id)) m_selected.erase(std::find(m_selected.begin(), m_selected.end(), id));
        else m_selected.push_back(id);
        return;
    }
    if (std::abs(besideChain(m_sketch, m_selected, p)) < 3 * mm) { m_selected.clear(); return; } // the curve itself again
    Copies c;
    c.before = m_sketch;
    c.ids = m_selected;
    c.type = m_copyType;
    c.label = p;
    c.d[0] = beside(p, mm);
    c.d[1] = -std::copysign(c.type == 1 && m_size[1] > 0 ? m_size[1] : c.d[0], c.d[0]);
    for (int i : {0, 1}) if (m_size[i] > 0) c.text[i] = m_sizeText[i];
    m_message = copy(c);
    if (!m_message.empty()) return;
    m_before = c.before;
    std::swap(m_sketch, m_before);
    remember();
    m_sketch = std::move(m_before);
    m_selected.clear();
    changed();
    c.version = m_version;
    m_editDimension = c.rules[0] ? c.rules[0] : -1;
    if (c.type == 1) m_askNext = c.rules[1] ? c.rules[1] : -2;
    m_copies = std::move(c);
}
std::string SketchEditor::copy(Copies& c) {
    Sketch next = c.before;
    std::vector<int> made;
    c.rules[0] = c.rules[1] = 0;
    if (auto e = next.offset(c.ids, c.d[0], c.text[0], c.label, &m_parameters, made, c.rules[0]); !e.empty()) return e;
    if (c.type) {
        Dot near = c.label; // of the curve; the other number stands across it
        double best = 1e300;
        for (int id : c.ids) { double t = 0; const auto& k = *c.before.curve(id); if (const double d = distanceTo(c.before, k, c.label, &t); d < best) { best = d; near = along(c.before, k, t); } }
        if (auto e = next.offset(c.ids, c.d[1], c.text[c.type == 1], near * 2 - c.label, &m_parameters, made, c.rules[1]); !e.empty()) return e;
    }
    if (c.type == 2) { // one size for both
        const auto at = [&](int id) { return std::find_if(next.rules.begin(), next.rules.end(), [&](const SketchRule& r) { return r.id == id; }); };
        if (c.rules[0] && c.rules[1]) { const auto more = at(c.rules[1])->items; auto& all = at(c.rules[0])->items; all.insert(all.end(), more.begin(), more.end()); }
        else if (c.rules[0]) { next.rules.erase(at(c.rules[0])); c.rules[0] = 0; }
        if (c.rules[1]) next.rules.erase(at(c.rules[1]));
        c.rules[1] = 0;
    }
    m_sketch = std::move(next);
    return {};
}
std::string SketchEditor::copyAgain(int side, const std::string& text) {
    if (m_copies.version != m_version) return "The sketch has changed since. Undo the offset and make it again.";
    const Value v = m_parameters.value(text);
    if (!v.ok()) return v.error;
    if (!(v.number >= 1e-3)) return "This size is not possible.";
    Copies c = m_copies;
    for (int i : {0, 1}) if (i == side || c.type == 2) { c.d[i] = std::copysign(v.number, c.d[i]); c.text[i] = text; }
    if (auto e = copy(c); !e.empty()) return e;
    changed(); // the same step for Undo
    c.version = m_version;
    m_copies = std::move(c);
    if (m_askNext) m_askNext = m_copies.rules[1] ? m_copies.rules[1] : -2;
    return {};
}
std::string SketchEditor::sizeOf(int id) const {
    if (id < 0) { const int side = id == -2; return m_copies.text[side].empty() ? number(std::abs(m_copies.d[side])) : m_copies.text[side]; }
    const auto* r = m_sketch.rule(id);
    return !r || r->driven ? std::string() : r->text;
}

std::string SketchEditor::setSvg(const std::string& file) {
    auto svg = std::make_shared<SvgDrawing>();
    if (auto e = readSvg(file, *svg); !e.empty()) return e;
    m_svgLines.clear();
    for (const auto& c : svg->sketch.curves) {
        const double end = c.kind == CurveKind::Line ? 1 : sweep(svg->sketch, c);
        const int parts = c.kind == CurveKind::Line ? 1 : std::max(4, int(std::ceil(end / 12)));
        std::vector<Dot> row;
        for (int i = 0; i <= parts; ++i) row.push_back(along(svg->sketch, c, end * i / parts));
        m_svgLines.push_back(std::move(row));
    }
    if (svg->texts) m_message = "The texts of this SVG were left out. Turn them into paths to draw them too.";
    m_svg = std::move(svg);
    return {};
}
double SketchEditor::svgScale() const { // by its width, or by its height when it has none
    const double w = std::max(m_svg->size.x, m_svg->size.x > 1e-6 ? 0 : m_svg->size.y);
    return m_size[0] > 0 ? m_size[0] / w : 1;
}

void SketchEditor::create() {
    const Sketch before = m_sketch;
    auto placed = m_placed;
    m_placed.clear();
    std::vector<int> made;
    int text = 0;
    if (m_tool == SketchTool::Point) { const int p = pointFor(placed[0]); for (auto& q : m_sketch.points) if (q.id == p) q.own = true; }
    else if (m_tool == SketchTool::Text) { // it has a point of its own, so that it can come off again
        SketchText t = m_text;
        t.id = 0;
        t.at = m_sketch.addPoint(placed[0].at, true);
        attach(t.at, placed[0]);
        m_message = m_sketch.setText(std::move(t), &m_parameters, &text);
        if (!m_message.empty()) { m_sketch = before; return; }
        m_sketch.frame(text);
    } else if (m_tool == SketchTool::Svg) {
        if (m_sketch.curves.size() + m_svg->sketch.curves.size() > kMaxCurves) { m_message = "There is no room for this in the sketch. Put it into a new one."; return; }
        made = addSvg(m_sketch, m_svg->sketch, {placed[0].at, svgScale()});
        if (m_construction) for (auto& c : m_sketch.curves) if (has(made, c.id)) c.construction = true;
    } else {
        std::vector<Dot> p;
        for (const auto& s : placed) p.push_back(s.at);
        p = fitted(std::move(p));
        placed.resize(p.size());
        for (size_t i = 0; i < p.size(); ++i) if (size(placed[i].at - p[i]) > 1e-9) placed[i] = {p[i], 0, 0, 0, placed[i].level, placed[i].upright};
        std::vector<int> known(p.size());
        std::vector<Typed> sizes;
        m_message = build(m_sketch, p, [&](size_t i) { if (!known[i]) known[i] = pointFor(placed[i]); return known[i]; }, made, sizes);
        if (made.empty()) { m_sketch = before; return; }
        const auto end = [&](size_t i, int point) { if (i < placed.size() && !known[i]) attach(point, placed[i]); };
        const auto touch = [&](size_t i) { if (placed[i].point) m_sketch.addRule(Rule::PointOn, {placed[i].point, made[0]}); };
        if (m_tool == SketchTool::Rectangle && m_way != 1) end(m_way ? 2 : 1, m_sketch.curve(made[1])->b);
        if (m_tool == SketchTool::Circle) for (size_t i = m_way ? 0 : 1; i < p.size(); ++i) touch(i);
        if (m_tool == SketchTool::Slot || m_tool == SketchTool::Ellipse) {
            if (placed[1].level) m_sketch.addRule(Rule::Horizontal, {known[0], known[1]});
            if (placed[1].upright) m_sketch.addRule(Rule::Vertical, {known[0], known[1]});
        }
        const bool centre = m_tool == SketchTool::Centreline;
        if (m_construction || centre) for (auto& c : m_sketch.curves) if (has(made, c.id)) { c.construction = true; c.centre = centre; }
        // The typed sizes become dimensions beside the shape.
        Dot middle;
        for (const Dot& q : p) middle = middle + q * (1. / double(p.size()));
        for (const auto& s : sizes) {
            const std::string& typed = m_sizeText[s.size];
            if (typed.empty()) continue;
            Dot label;
            if (s.kind == Rule::Distance) {
                const auto* c = m_sketch.curve(s.items[0]);
                const Dot from = m_sketch.at(c ? c->a : s.items[0]), to = m_sketch.at(c ? c->b : s.items[1]), n = normal(unit(to - from)), half = (from + to) * 0.5;
                label = half + n * ((dot(middle - half, n) > 1e-6 ? -1 : 1) * (22 * m_mm + (c ? 0 : m_size[1] / 2)));
            } else {
                const auto* c = m_sketch.curve(s.items[0]);
                label = around(m_sketch.at(c->c), c->r + 26 * m_mm, m_tool == SketchTool::Slot ? std::atan2(p[0].y - p[1].y, p[0].x - p[1].x) : kPi / 4);
            }
            m_sketch.addRule(s.kind, s.items, typed, label, &m_parameters);
        }
        if (m_tool == SketchTool::Line && !m_moved && !placed[1].point) m_placed.push_back({m_sketch.at(known[1]), known[1], 0, 0, false, false}); // taps go on from here
        if (m_tool == SketchTool::Line || centre) setSizes("", ""); // the next one is another one
    }
    std::swap(m_sketch, m_before);
    m_sketch = before;
    remember();
    m_sketch = std::move(m_before);
    changed();
    if (m_tool == SketchTool::Svg) { setTool(SketchTool::Select); m_selected = std::move(made); } // a tap on Delete takes it away again
    if (text) { setTool(SketchTool::Select); m_areas = {"t" + std::to_string(text)}; } // and can be changed at once
}

void SketchEditor::createStroke(double mm) {
    std::vector<Dot> ink;
    ink.swap(m_ink);
    if (ink.empty()) return;
    if (m_sketch.curves.size() > kMaxCurves) { m_message = "This sketch is full. Finish it and go on in a new one."; return; }
    const Sketch before = m_sketch;
    std::vector<int> made;
    Stroke stroke;
    const double tolerance = 1.2 * mm, width = m_eraser > 0 ? m_eraser : m_width;
    if (width > 0) {
        FreePath path;
        if (m_moved) path = smoothStroke(ink, std::min(tolerance, width / 4), std::max(10 * mm, width / 2));
        // Without a length it is a dot, as with a real pen.
        const std::vector<FreePath> shapes = path.pieces.empty() ? std::vector<FreePath>{roundDot(ink[0], width)} : outlineStroke(path, width);
        if (m_eraser > 0) {
            std::vector<std::pair<int, int>> parts;
            if (!eraseUnder(m_sketch, shapes, width, &parts)) { m_sketch = before; return; }
            for (const auto& [part, of] : parts) if (has(m_inked, of)) m_inked.push_back(part);
        } else {
            const int number = addInk(m_sketch, shapes);
            for (const auto& c : m_sketch.curves) if (c.ink == number) made.push_back(c.id);
            if (made.empty()) { m_sketch = before; return; }
            m_inked.push_back(number);
            if (m_join && !m_construction) joinInk(m_sketch, number, width);
        }
    } else if (m_moved) {
        const bool grid = m_grid;
        m_grid = false;
        const double reach = m_reach;
        if (m_join) m_reach = std::max(m_reach, kJoinReach);
        const Snap a = snap(ink.front(), mm), b = snap(ink.back(), mm);
        m_reach = reach;
        m_grid = grid;
        // What the stroke has caught pulls its end there, not only the last point.
        const auto pull = [&](Dot to) {
            const Dot by = to - ink.back();
            const double reach = 4 * size(by);
            double gone = 0;
            Dot last = ink.back();
            for (size_t i = ink.size(); i-- > 0;) { gone += size(ink[i] - last); if (gone > reach) break; last = ink[i]; ink[i] = ink[i] + by * (reach > 0 ? 1 - gone / reach : 1); }
            ink.back() = to;
        };
        pull(b.at);
        std::reverse(ink.begin(), ink.end());
        pull(a.at);
        std::reverse(ink.begin(), ink.end());
        const bool apart = (a.point || a.curve || a.middle) && (b.point || b.curve || b.middle) && size(a.at - b.at) > 1e-6;
        const FreePath path = smoothStroke(ink, tolerance, apart ? -1 : 14 * mm);
        if (!path.pieces.empty()) {
            const bool round = path.pieces[0].kind == CurveKind::Circle;
            const int first = round ? 0 : pointFor(path.closed ? Snap{path.pieces[0].a, size(path.pieces[0].a - a.at) < 1e-9 ? a.point : 0} : a);
            const int last = round || path.closed ? 0 : pointFor(b);
            if (round || path.closed || first != last) made = addPath(m_sketch, path, first, last);
            if (path.closed) stroke.line = sampled(path, 0.3 * mm);
        }
    }
    if (made.empty() && !m_eraser) { m_sketch = before; return; }
    for (auto& c : m_sketch.curves) if (has(made, c.id)) { c.hand = !width; c.construction = m_construction; }
    if (!made.empty() && !width && !m_construction) { stroke.curves = made; m_strokes.push_back(std::move(stroke)); }
    m_before = before;
    std::swap(m_sketch, m_before);
    remember();
    m_sketch = std::move(m_before);
    changed();
}

// ---- tapping -------------------------------------------------------------------------

void SketchEditor::sizeTap(int rule) {
    const bool twice = m_tapRule == rule && m_ms - m_tapMs <= kTwiceMs;
    m_selected = {rule};
    m_areas.clear();
    m_tapRule = twice ? 0 : rule;
    m_tapMs = m_ms;
    if (twice) m_editDimension = rule;
}
void SketchEditor::tap(Dot p, double mm, bool add) {
    const int id = hit(p, mm);
    if (id != m_tapRule) m_tapRule = 0;
    switch (m_tool) {
    case SketchTool::Select:
        if (const auto* r = m_sketch.rule(id); r && isDimension(r->kind) && !add) { sizeTap(id); break; }
        if (const auto t = std::find_if(m_sketch.texts.begin(), m_sketch.texts.end(), [&](const SketchText& w) { return w.at == id || m_sketch.framedBy(id) == &w; }); !add && t != m_sketch.texts.end() && pickedText() != &*t) {
            m_selected.clear(); // its point and its rectangle stand for the text; a second tap takes them alone
            m_areas = {"t" + std::to_string(t->id)};
            break;
        }
        if (!id) { // inside an area
            const std::string key = areaAt(p);
            const auto known = std::find(m_areas.begin(), m_areas.end(), key);
            const bool again = known != m_areas.end();
            if (again && add) m_areas.erase(known);
            if (!add) { m_selected.clear(); m_areas.clear(); }
            if (!again && !key.empty()) m_areas.push_back(key);
            break;
        }
        if (!add) { m_selected.clear(); m_areas.clear(); }
        if (has(m_selected, id)) m_selected.erase(std::find(m_selected.begin(), m_selected.end(), id)); else m_selected.push_back(id);
        break;
    case SketchTool::Trim: {
        if (!m_sketch.curve(id)) break;
        remember();
        if (!m_sketch.trim(id, p)) { m_undo.pop_back(); m_message = m_sketch.framedBy(id) ? "The rectangle around a text cannot be changed." : "Edges of the body cannot be changed in a sketch."; }
        changed();
        break;
    }
    case SketchTool::Corner: {
        if (!m_sketch.point(id)) { m_message = "Tap a corner between two lines."; break; }
        remember();
        m_message = m_sketch.roundCorner(id, m_radius);
        if (!m_message.empty()) m_undo.pop_back();
        changed();
        break;
    }
    case SketchTool::Mirror: {
        const auto* c = m_sketch.curve(id);
        if (!c) break;
        const auto known = std::find(m_selected.begin(), m_selected.end(), id);
        if (m_onAxis && c->kind != CurveKind::Line) { m_message = "Select a line to mirror over."; break; }
        if (m_onAxis) { m_axis = id == m_axis ? 0 : id; if (known != m_selected.end()) m_selected.erase(known); break; } // one curve cannot be both
        if (id == m_axis) m_axis = 0;
        if (known != m_selected.end()) m_selected.erase(known); else m_selected.push_back(id);
        break;
    }
    case SketchTool::Dimension: dimensionTap(p, mm); break;
    case SketchTool::Constrain: constrainTap(id); break;
    default: break;
    }
}

bool SketchEditor::ruleFor(Dot label, Rule& kind) const {
    if (m_selected.empty() || m_selected.size() > 2) return false;
    const auto *a = m_sketch.curve(m_selected[0]), *b = m_selected.size() > 1 ? m_sketch.curve(m_selected[1]) : nullptr;
    if (m_selected.size() == 1) {
        if (!a || isBent(*a)) return false;
        if (a->kind != CurveKind::Line) { kind = a->kind == CurveKind::Circle ? Rule::Diameter : Rule::Radius; return true; }
    }
    if (m_selected.size() == 2 && a && b) {
        if (a->kind != CurveKind::Line || b->kind != CurveKind::Line) return false;
        const Dot u = m_sketch.at(a->b) - m_sketch.at(a->a), v = m_sketch.at(b->b) - m_sketch.at(b->a);
        kind = std::abs(cross(u, v)) > 1e-6 * size(u) * size(v) ? Rule::Angle : Rule::Distance;
        return true;
    }
    kind = Rule::Distance;
    if (m_selected.size() == 2 && (a || b)) return (a ? a : b)->kind == CurveKind::Line; // a point and a line
    // Two points or a line: the place of the number tells which distance is meant.
    const Dot p = m_sketch.at(a ? a->a : m_selected[0]), q = m_sketch.at(a ? a->b : m_selected[1]);
    if (std::abs(p.x - q.x) < 1e-6 || std::abs(p.y - q.y) < 1e-6) return true;
    kind = wayOf(p, q, label);
    return true;
}
Rule SketchEditor::wayOf(Dot p, Dot q, Dot label) const { // the one whose number would stand most squarely beside the middle
    const Dot from = label - (p + q) * 0.5, along = unit(q - p);
    const double square = std::abs(dot(from, normal(along))), up = std::abs(from.y), side = std::abs(from.x);
    return square >= up && square >= side ? Rule::Distance : up > side ? Rule::DistanceX : Rule::DistanceY;
}

void SketchEditor::dimensionTap(Dot p, double mm) {
    const int id = hit(p, mm);
    if (const auto* r = m_sketch.rule(id); r && isDimension(r->kind)) { sizeTap(id); return; }
    if (!m_selected.empty() && m_sketch.rule(m_selected[0])) m_selected.clear();
    if (id && !has(m_selected, id) && m_selected.size() < 2) {
        m_picks[m_selected.size()] = p;
        m_selected.push_back(id);
        if (m_selected.size() == 2 && !addPair(mm)) { m_selected = {id}; m_picks[0] = p; } // they do not go together: start again
        return;
    }
    if (const auto* c = m_selected.size() == 1 ? m_sketch.curve(m_selected[0]) : nullptr; c && isBent(*c)) {
        if (c->kind == CurveKind::Spline && c->a && c->b && size(m_sketch.at(c->a) - m_sketch.at(c->b)) > 1e-6) m_selected = {c->a, c->b}; // from end to end
        else { m_selected.clear(); m_message = "Tap two points of this curve to measure them."; return; }
    }
    Rule kind;
    if (!ruleFor(p, kind)) { m_message = m_selected.empty() ? "Tap a line, a circle or two points." : "Tap a second point or a line."; return; }
    addSize(m_selected, kind, p);
}
bool SketchEditor::addPair(double mm) {
    std::vector<int> items = m_selected;
    for (size_t i = 0; i < 2; ++i) if (const auto* c = m_sketch.curve(items[i]); c && c->kind != CurveKind::Line) { // a circle stands for its centre, a spline or an ellipse for its point that is nearest
        if (!isBent(*c)) { items[i] = c->c; continue; }
        const auto far = [&](int a) { return size(m_sketch.at(a) - m_picks[i]); };
        const auto best = std::min_element(c->through.begin(), c->through.end(), [&](int a, int b) { return far(a) < far(b); });
        if (best == c->through.end()) return false;
        items[i] = *best;
    }
    if (items[0] == items[1]) return false;
    if (m_sketch.curve(items[0]) && !m_sketch.curve(items[1])) std::swap(items[0], items[1]); // points first
    std::swap(m_selected, items);
    Rule kind;
    const bool fine = ruleFor({1e300, 1e300}, kind);
    if (!fine || m_sketch.measure(kind, m_selected) < 1e-6) { std::swap(m_selected, items); return false; }
    if (kind == Rule::DistanceX || kind == Rule::DistanceY) kind = Rule::Distance; // the number can be dragged to another way
    items = m_selected;
    addSize(items, kind, placeFor(kind, items, mm));
    return true;
}
Dot SketchEditor::placeFor(Rule kind, const std::vector<int>& items, double mm) const {
    const auto *c0 = m_sketch.curve(items[0]), *c1 = m_sketch.curve(items[1]);
    const double away = 26 * mm;
    Dot lo{1e300, 1e300}, hi{-1e300, -1e300};
    for (const auto& q : m_sketch.points) { lo = {std::min(lo.x, q.at.x), std::min(lo.y, q.at.y)}; hi = {std::max(hi.x, q.at.x), std::max(hi.y, q.at.y)}; }
    const auto outside = [&](Dot from, Dot way) { return from + way * (dot(from - (lo + hi) * 0.5, way) < 0 ? -away : away); };
    if (kind == Rule::Angle) {
        const Dot a = m_sketch.at(c0->a), u = m_sketch.at(c0->b) - a, b = m_sketch.at(c1->a), v = m_sketch.at(c1->b) - b;
        const Dot x = a + u * (cross(b - a, v) / cross(u, v)), way = unit(unit(u) + unit(v));
        const double side = dot((a + b) * 0.5 + (u + v) * 0.25 - x, way);
        return x + way * std::copysign(std::max(1.6 * away, std::min(std::abs(side), 3 * away)), side);
    }
    if (!c1) { const Dot a = m_sketch.at(items[0]), b = m_sketch.at(items[1]); return outside((a + b) * 0.5, normal(unit(b - a))); }
    const Dot p = m_sketch.at(c0 ? c0->a : items[0]), o = m_sketch.at(c1->a), d = unit(m_sketch.at(c1->b) - o), middle = (p + o + d * dot(p - o, d)) * 0.5;
    return c0 ? middle + unit(p - m_sketch.at(c0->b)) * away : outside(middle, d);
}
void SketchEditor::addSize(std::vector<int> items, Rule kind, Dot label) {
    remember();
    m_message = m_sketch.addRule(kind, std::move(items), "", label, &m_parameters);
    if (!m_message.empty()) { m_undo.pop_back(); m_selected.clear(); return; }
    auto& r = m_sketch.rules.back();
    if (!r.driven) { r.text = number(r.value); m_editDimension = r.id; }
    else m_message = "Other constraints already decide this size, so it only shows it.";
    m_selected.clear();
    changed();
}
std::string SketchEditor::setDimension(int rule, const std::string& text) {
    const auto next = [&] { std::swap(m_editDimension, m_askNext); m_askNext = 0; }; // the other side of an offset
    if (rule < 0) { auto e = copyAgain(rule == -2, text); if (e.empty()) { if (rule == -1) next(); else m_askNext = 0; } return e; }
    const int side = m_copies.version != m_version ? -1 : rule == m_copies.rules[0] ? 0 : rule == m_copies.rules[1] ? 1 : -1;
    const Sketch before = m_sketch;
    const std::string e = m_sketch.setDimension(rule, text, &m_parameters);
    if (!e.empty()) return e;
    std::swap(m_sketch, m_before);
    m_sketch = before;
    remember();
    m_sketch = std::move(m_before);
    changed();
    if (side >= 0) {
        m_copies.text[side] = text;
        m_copies.d[side] = std::copysign(m_sketch.rule(rule)->value, m_copies.d[side]);
        m_copies.version = m_version;
        if (side == 0) next();
    }
    return {};
}

std::string SketchEditor::constrain(Rule rule) {
    if (m_tool == SketchTool::Select && !m_selected.empty()) {
        remember();
        const bool on = rule == Rule::Coincident && std::any_of(m_selected.begin(), m_selected.end(), [&](int i) { return m_sketch.curve(i); });
        std::string e = m_sketch.addRule(on ? Rule::PointOn : rule, m_selected);
        if (!e.empty()) m_undo.pop_back(); else m_selected.clear();
        changed();
        if (e.empty()) return e;
        // Not possible with these: maybe the user wants to pick others now
        setTool(SketchTool::Constrain, rule);
        return e;
    }
    setTool(SketchTool::Constrain, rule);
    return {};
}
void SketchEditor::constrainTap(int id) {
    if (!id || m_sketch.rule(id) || has(m_selected, id)) return;
    m_selected.push_back(id);
    const bool line = m_selected.size() == 1 && m_sketch.curve(id) && m_sketch.curve(id)->kind == CurveKind::Line;
    const size_t wanted = m_rule == Rule::Symmetric ? 3 : m_rule == Rule::Fix || ((m_rule == Rule::Horizontal || m_rule == Rule::Vertical) && line) ? 1 : 2;
    if (m_selected.size() < wanted) return;
    const bool on = m_rule == Rule::Coincident && std::any_of(m_selected.begin(), m_selected.end(), [&](int i) { return m_sketch.curve(i); });
    remember();
    m_message = m_sketch.addRule(on ? Rule::PointOn : m_rule, m_selected);
    if (!m_message.empty()) m_undo.pop_back();
    m_selected.clear();
    changed();
}
std::vector<Rule> SketchEditor::possible() const {
    std::vector<Rule> v;
    if (m_selected.empty() || m_selected.size() > 3) return v;
    for (int r = 0; r < int(Rule::Distance); ++r) if (r != int(Rule::PointOn)) {
        Sketch s = m_sketch;
        const bool on = Rule(r) == Rule::Coincident && std::any_of(m_selected.begin(), m_selected.end(), [&](int i) { return m_sketch.curve(i); });
        if (s.addRule(on ? Rule::PointOn : Rule(r), m_selected).empty()) v.push_back(Rule(r));
    }
    return v;
}

void SketchEditor::mirror() {
    if (m_tool != SketchTool::Mirror || !m_axis || m_selected.empty()) return;
    remember();
    m_message = m_sketch.mirror(m_selected, m_axis);
    if (!m_message.empty()) m_undo.pop_back();
    changed();
    if (m_message.empty()) setTool(SketchTool::Select);
}
void SketchEditor::erase() {
    auto ids = m_selected;
    for (const auto& k : m_areas) if (k[0] == 't') ids.push_back(std::atoi(k.c_str() + 1));
    if (ids.empty()) return;
    remember();
    m_sketch.erase(ids);
    m_selected.clear();
    changed();
}
bool SketchEditor::construction() const {
    bool any = false;
    for (int i : m_selected) if (const auto* c = m_sketch.curve(i); c && !m_sketch.framedBy(i)) { if (!c->construction) return false; any = true; }
    return any || (m_construction && std::none_of(m_selected.begin(), m_selected.end(), [&](int i) { return m_sketch.curve(i); }));
}
int SketchEditor::centred() const {
    int is = 0;
    for (int i : m_selected) if (const auto* c = m_sketch.curve(i); c && c->kind == CurveKind::Line && !m_sketch.framedBy(i)) { if (!c->centre) return 1; is = 2; }
    return is;
}
void SketchEditor::toggleConstruction() {
    if (std::none_of(m_selected.begin(), m_selected.end(), [&](int i) { return m_sketch.curve(i); })) { m_construction = !m_construction; return; }
    remember();
    m_sketch.setConstruction(m_selected);
    changed();
}

std::string SketchEditor::hint() const {
    const size_t n = m_placed.size();
    switch (m_tool) {
    case SketchTool::Select: return m_areas.empty() ? "" : pickedText() ? "Drag the text, or tap Extrude to pull it" : "Tap Extrude to pull the selected area";
    case SketchTool::Line: return n ? "Tap the end of the line; tap the same point again to stop" : "Tap or drag to draw a line";
    case SketchTool::Centreline: return n ? "Tap the end of the axis" : "Draw an axis for Revolve, Mirror or Symmetry";
    case SketchTool::Rectangle:
        if (needed() < 2) return "Tap the middle of the rectangle";
        if (m_way == 2) return n == 0 ? "Tap a corner" : n == 1 ? "Tap the next corner" : "Tap to set the height";
        return n ? m_size[0] > 0 && m_size[1] > 0 ? "Tap the side where the rectangle should be" : m_way ? "Tap a corner" : "Tap the opposite corner" : m_way ? "Tap the middle, or drag from it" : "Tap or drag from corner to corner";
    case SketchTool::Circle:
        if (needed() < 2) return "Tap the centre of the circle";
        if (m_way) return n == 0 ? "Tap a point on the circle" : n == 1 && m_way == 1 ? "Tap the opposite point" : n == 1 ? "Tap a second point" : "Tap a third point";
        return n ? "Tap a point on the circle" : "Tap the centre, or drag from it";
    case SketchTool::Arc:
        if (m_way) return n == 0 ? "Tap the centre" : n == 1 ? "Tap the start of the arc" : "Tap where it ends";
        return n == 0 ? "Tap the start of the arc" : n == 1 ? "Tap its end" : m_size[0] > 0 ? "Tap the side to which it bends" : "Tap a point on the arc";
    case SketchTool::Polygon: return n ? m_way ? "Tap the middle of a side" : "Tap a corner" : "Tap the centre, or drag from it";
    case SketchTool::Ellipse: return n == 0 ? "Tap the centre of the ellipse" : n == 1 ? "Tap the end of its first axis" : "Tap to set the other axis";
    case SketchTool::Spline: return n < 2 ? "Tap the points of the curve one after the other" : n < 3 ? "Tap the next point; tap the last one again to stop" : "Tap the last point again to stop, or the first one to close the curve";
    case SketchTool::Offset: return m_selected.empty() ? "Tap the curve to copy, or pull it to a side" : "Tap the side where the copy should be";
    case SketchTool::Svg: return m_svg ? "Tap where the middle of the picture should be" : "Choose an SVG file first";
    case SketchTool::Slot: return n == 0 ? "Tap the centre of one end" : n == 1 ? "Tap the centre of the other end" : "Tap to set the width";
    case SketchTool::Text: return "Tap where the text should stand";
    case SketchTool::Point: return "Tap to add points";
    case SketchTool::Trim: return "Tap the pieces to remove";
    case SketchTool::Corner: return "Tap a corner between two lines";
    case SketchTool::Freehand: if (m_eraser > 0) return "Draw over what you want to erase; only freehand drawing goes away"; return m_areas.empty() ? "Draw with the pen; a pen width makes thick lines that can be extruded" : "Draw more, or tap Extrude to pull what you have drawn";
    case SketchTool::Mirror: return m_onAxis ? m_axis ? m_selected.empty() ? "Choose Objects in the window and tap what to mirror" : "Tap OK to mirror" : "Tap the line to mirror over" : m_selected.empty() ? "Tap what to mirror" : "Tap more, or choose Mirror Line in the window";
    case SketchTool::Dimension: return m_selected.empty() ? "Tap a line, a circle or two points" : m_selected.size() == 1 ? "Tap where the size should stand, or a second item" : "";
    case SketchTool::Constrain: return m_rule == Rule::Symmetric ? "Tap two points, then the line between them" : m_rule == Rule::Fix ? "Tap a point" : m_rule == Rule::Horizontal || m_rule == Rule::Vertical ? "Tap a line, or two points" : "Tap two items";
    }
    return "";
}

// ---- how it looks ----------------------------------------------------------------------

std::vector<Dot> SketchEditor::outline(const SketchCurve& c, double from, double to, double tolerance) const { return polyline(Track(full(), c), from, to, tolerance); }
bool SketchEditor::crowded(int point, double mm) const {
    const auto at = std::lower_bound(m_dense.begin(), m_dense.end(), std::pair<int, double>(point, 0));
    return at != m_dense.end() && at->first == point && at->second < 10 * mm && !has(m_selected, point);
}

std::string SketchEditor::sizeText(const SketchRule& r) const {
    char b[60];
    const char* before = r.kind == Rule::Radius ? "R" : r.kind == Rule::Diameter ? "\u00D8" : "";
    std::snprintf(b, sizeof b, "%s%.4g%s", before, r.value, r.kind == Rule::Angle ? "\u00B0" : "");
    std::string t = b;
    if (r.driven) return "(" + t + ")";
    const bool named = std::any_of(r.text.begin(), r.text.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; });
    return named ? "fx: " + t : t;
}

Dot SketchEditor::glyphAt(size_t rule, double mm) const {
    const SketchRule& r = m_sketch.rules[rule];
    const auto anchor = [&](const SketchRule& q) {
        const auto* c = m_sketch.curve(q.items[0]);
        if (!c && q.items.size() == 1) return m_sketch.at(q.items[0]);
        if (!c && q.kind != Rule::Midpoint && q.kind != Rule::PointOn && q.items.size() > 1) return (m_sketch.at(q.items[0]) + m_sketch.at(q.items[1])) * 0.5;
        if (!c) return m_sketch.at(q.items[0]);
        return along(m_sketch, *c, c->kind == CurveKind::Line ? 0.5 : sweep(m_sketch, *c) / 2);
    };
    const Dot at = anchor(r);
    int before = 0; // others at the same place stand side by side
    for (size_t i = 0; i < rule; ++i) if (!isDimension(m_sketch.rules[i].kind) && size(anchor(m_sketch.rules[i]) - at) < 4 * mm) ++before;
    return at + Dot{(12 + 15. * before) * mm, 12 * mm};
}

void SketchEditor::dimension(std::vector<Mark>& out, Rule kind, const std::vector<int>& items, Dot label, const std::string& text, Ink ink, double mm) const {
    const auto *c0 = m_sketch.curve(items[0]), *c1 = items.size() > 1 ? m_sketch.curve(items[1]) : nullptr;
    const auto line = [&](Dot a, Dot b) { out.push_back({Mark::Line, ink, {a, b}, {}}); };
    const auto arrow = [&](Dot tip, Dot way) { const Dot w = unit(way) * (9 * mm), n = normal(w) * 0.32; out.push_back({Mark::Area, ink, {tip, tip - w + n, tip - w - n}, {}}); };
    if (kind == Rule::Radius || kind == Rule::Diameter) {
        const Dot c = m_sketch.at(c0->c), d = unit(label - c), rim = c + d * c0->r;
        line(kind == Rule::Diameter ? c - d * c0->r : c, size(label - c) > c0->r ? label : rim);
        arrow(rim, size(label - c) > c0->r ? d * -1 : d);
        if (kind == Rule::Diameter && size(label - c) <= c0->r) arrow(c - d * c0->r, d * -1);
    } else if (kind == Rule::Offset) { // beside the pair that is closest to the number
        size_t best = 0;
        double near = 1e300, t = 0;
        for (size_t i = 0; i + 1 < items.size(); i += 2) if (const double d = distanceTo(m_sketch, *m_sketch.curve(items[i + 1]), label); d < near) { near = d; best = i; }
        const auto &o = *m_sketch.curve(items[best]), &copy = *m_sketch.curve(items[best + 1]);
        distanceTo(m_sketch, copy, label, &t);
        const Dot b = along(m_sketch, copy, t);
        Dot n;
        if (o.kind == CurveKind::Line) { const Dot w = normal(unit(m_sketch.at(o.b) - m_sketch.at(o.a))); n = w * dot(m_sketch.at(o.a) - b, w); }
        else { const Dot c = m_sketch.at(o.c); n = unit(b - c) * (o.r - copy.r); }
        const Dot a = b + n;
        line(a, b);
        line(b, label);
        const bool narrow = size(n) < 26 * mm;
        arrow(a, narrow ? n * -1 : n);
        arrow(b, narrow ? n : n * -1);
    } else if (kind == Rule::Angle) {
        const Dot a = m_sketch.at(c0->a), u = m_sketch.at(c0->b) - a, b = m_sketch.at(c1->a), v = m_sketch.at(c1->b) - b;
        const double k = cross(u, v);
        const Dot x = std::abs(k) < 1e-12 ? a : a + u * (cross(b - a, v) / k);
        const double r = std::max(size(label - x), 12 * mm);
        const double from = std::atan2(u.y, u.x), turn = std::atan2(cross(u, v), dot(u, v));
        // The label may stand in the opposite corner.
        const double way = std::remainder(std::atan2(label.y - x.y, label.x - x.x) - from - turn / 2, 2 * kPi), start = std::abs(way) > kPi / 2 ? from + kPi : from;
        std::vector<Dot> arc;
        for (int i = 0; i <= 24; ++i) arc.push_back(around(x, r, start + turn * i / 24));
        arrow(arc.front(), arc[0] - arc[1]);
        arrow(arc.back(), arc[24] - arc[23]);
        out.push_back({Mark::Line, ink, std::move(arc), {}});
    } else {
        Dot a, b, way; // measured along `way`
        if (c1) { // from a line
            const Dot p = m_sketch.at(c0 ? c0->a : items[0]), o = m_sketch.at(c1->a), d = unit(m_sketch.at(c1->b) - o);
            a = p;
            b = o + d * dot(p - o, d);
            way = size(b - a) > 1e-9 ? unit(b - a) : normal(d);
        } else {
            a = m_sketch.at(c0 ? c0->a : items[0]);
            b = m_sketch.at(c0 ? c0->b : items[1]);
            way = kind == Rule::DistanceX ? Dot{1, 0} : kind == Rule::DistanceY ? Dot{0, 1} : unit(b - a);
        }
        const Dot n = normal(way), p = a + n * dot(label - a, n), q = p + way * dot(b - a, way);
        line(a, p + unit(p - a) * (size(p - a) > mm ? 4 * mm : 0));
        line(b, q + unit(q - b) * (size(q - b) > mm ? 4 * mm : 0));
        const double at = dot(label - p, unit(q - p)), l = size(q - p);
        line(at < 0 ? label : p, at > l ? label : q);
        const bool narrow = l < 26 * mm; // the arrows point inwards from outside
        arrow(p, narrow ? q - p : p - q);
        arrow(q, narrow ? p - q : q - p);
    }
    out.push_back({Mark::Text, ink, {label}, text});
}

Mark SketchEditor::band(Ink ink, double width, double mm) const {
    Mark m{Mark::Band, ink, {m_ink[0]}, {}, width};
    const double step = std::max(mm, width / 16);
    for (const Dot& p : m_ink) if (size(p - m.points.back()) > step) m.points.push_back(p);
    m.points.push_back(m_ink.back());
    return m;
}
void SketchEditor::draft(std::vector<Mark>& out, double mm) const {
    if (m_tool == SketchTool::Freehand) {
        const double width = m_eraser > 0 ? m_eraser : m_width;
        const Ink color = m_eraser > 0 ? Ink::Remove : Ink::Draft;
        if (width > 0 && m_hovering) { // how thick the pen is
            Mark ring{Mark::Line, color, {}, {}};
            for (int i = 0; i <= 32; ++i) ring.points.push_back(around(m_at, width / 2, kPi * i / 16));
            out.push_back(std::move(ring));
        }
        if (m_eraser > 0 || m_ink.empty()) return; // marks() shows what is rubbed out
        if (width > 0) out.push_back(band(Ink::PickedArea, width, mm));
        else if (m_ink.size() > 1) out.push_back({Mark::Line, color, m_ink, {}});
        return;
    }
    const auto letters = [&](const SketchText& t, Ink ink) { // hung on the point of its own small sketch
        Sketch s;
        SketchText u = t;
        u.id = 0;
        u.at = s.addPoint(snap(m_at, mm).at);
        if (!s.setText(std::move(u), &m_parameters).empty()) return;
        s.frame(s.texts[0].id);
        Mark box{Mark::Line, Ink::Construction, {}, {}};
        for (int i = 0; i <= 4; ++i) box.points.push_back(s.at(s.texts[0].corner[size_t(i % 4)]));
        out.push_back(std::move(box));
        wordMarks(s.full(), s.texts[0], ink, out);
    };
    if (m_tool == SketchTool::Text) { if (m_hovering && !m_text.outline.empty()) letters(m_text, Ink::Draft); return; }
    if (m_tool == SketchTool::Svg) {
        if (!m_svg || !m_hovering) return;
        const Dot at = snap(m_at, mm).at;
        const double k = svgScale();
        for (const auto& row : m_svgLines) { Mark m{Mark::Line, m_construction ? Ink::Construction : Ink::Draft, row, {}}; for (Dot& p : m.points) p = at + p * k; out.push_back(std::move(m)); }
        return;
    }
    if (m_tool == SketchTool::Offset) {
        if (m_selected.empty() || !m_hovering || std::abs(besideChain(m_sketch, m_selected, m_at)) < 3 * mm) return;
        Sketch s = m_sketch; // only these curves, so that it is quick
        s.texts.clear();
        s.rules.clear();
        s.curves.erase(std::remove_if(s.curves.begin(), s.curves.end(), [&](const SketchCurve& c) { return !has(m_selected, c.id); }), s.curves.end());
        s.erase({});
        std::vector<int> made;
        int rule = 0;
        const double d = beside(m_at, mm), other = m_copyType == 1 && m_size[1] > 0 ? m_size[1] : std::abs(d);
        if (!s.offset(m_selected, d, "", {}, nullptr, made, rule).empty()) return;
        std::vector<int> more;
        if (m_copyType && s.offset(m_selected, -std::copysign(other, d), "", {}, nullptr, more, rule).empty()) made.insert(made.end(), more.begin(), more.end());
        for (int id : made) { std::vector<Dot> v; const auto& c = *s.curve(id); const double end = c.kind == CurveKind::Line ? 1 : sweep(s, c); v = polyline(Track(s, c), 0, end, 0.2 * mm); out.push_back({Mark::Line, Ink::Draft, std::move(v), {}}); }
        char text[40];
        std::snprintf(text, sizeof text, "%.4g", std::abs(d));
        out.push_back({Mark::Text, Ink::Draft, {m_at + Dot{0, 26 * mm}}, text});
        return;
    }
    const bool ready = m_placed.empty() && needed() == 1 && corners() > 1 && m_hovering; // a tap draws it
    if (m_placed.empty() && !ready) return;
    std::vector<Dot> p = pointsNow(mm);
    const Dot a = p[0];
    if (m_tool == SketchTool::Spline) for (const auto& s : m_placed) out.push_back({Mark::Spot, Ink::Draft, {s.at}, {}});
    if (p.size() < 2 || (!m_hovering && m_placed.size() < needed() && m_tool != SketchTool::Spline)) { out.push_back({Mark::Spot, Ink::Draft, {a}, {}}); return; }
    Sketch s; // the shape on its own, only to draw it
    std::vector<int> made, known(p.size());
    std::vector<Typed> sizes;
    const auto spot = [&](size_t i) { if (!known[i]) known[i] = s.addPoint(p[i]); return known[i]; };
    char text[60];
    const double far = m_tool == SketchTool::Spline ? size(p.back() - p[p.size() - 2]) : size(p[1] - a);
    std::snprintf(text, sizeof text, "%.4g", far);
    if (p.size() >= corners()) build(s, p, spot, made, sizes);
    if (made.empty()) s.addLine(spot(0), spot(1));
    else switch (m_tool) {
        case SketchTool::Rectangle: {
            const double k = m_way == 1 ? 2 : 1;
            std::snprintf(text, sizeof text, "%.4g x %.4g", m_way == 2 ? far : std::abs(p[1].x - a.x) * k, m_way == 2 ? size(p[2] - p[1]) : std::abs(p[1].y - a.y) * k);
            break;
        }
        case SketchTool::Circle: std::snprintf(text, sizeof text, "\u00D8%.4g", 2 * s.curve(made[0])->r); break;
        case SketchTool::Polygon: std::snprintf(text, sizeof text, "\u00D8%.4g", 2 * far); break;
        case SketchTool::Arc: std::snprintf(text, sizeof text, "R%.4g", s.curve(made[0])->r); break;
        case SketchTool::Ellipse: std::snprintf(text, sizeof text, "%.4g x %.4g", far, std::abs(dot(p[2] - a, normal(unit(p[1] - a))))); break;
        case SketchTool::Slot: std::snprintf(text, sizeof text, "%.4g", 2 * std::abs(dot(p[2] - a, normal(unit(p[1] - a))))); break;
        default: break;
    }
    for (const auto& c : s.curves) {
        std::vector<Dot> v;
        const double end = c.kind == CurveKind::Line ? 1 : sweep(s, c);
        v = polyline(Track(s, c), 0, end, 0.2 * mm);
        out.push_back({Mark::Line, m_tool == SketchTool::Centreline ? Ink::Centre : m_construction || c.construction ? Ink::Construction : Ink::Draft, std::move(v), {}});
    }
    out.push_back({Mark::Text, Ink::Draft, {p.back() + Dot{0, 26 * mm}}, text});
}
std::vector<Dot> SketchEditor::pointsNow(double mm) const {
    std::vector<Dot> p;
    for (const auto& s : m_placed) p.push_back(s.at);
    if (p.size() < needed() && (m_hovering || m_tool != SketchTool::Spline)) {
        const Dot q = closes(m_at, mm) ? m_placed[0].at : aim(m_at, mm).at;
        if (p.empty() || size(q - p.back()) > 1e-9) p.push_back(q);
    }
    return fitted(std::move(p));
}
void SketchEditor::wordMarks(const Sketch& f, const SketchText& t, Ink ink, std::vector<Mark>& out) { // the curves of a loop follow each other
    std::vector<Dot> row;
    int first = 0;
    for (const auto& c : f.curves) if (c.text == t.id) {
        const double end = c.kind == CurveKind::Line ? 1 : sweep(f, c);
        const int parts = c.kind == CurveKind::Line ? 1 : std::max(1, int(std::ceil(end / 12)));
        const int from = c.back ? c.b : c.a, to = c.back ? c.a : c.b;
        if (!first) first = from;
        for (int i = 0; i <= parts; ++i) row.push_back(along(f, c, end * (c.back ? parts - i : i) / parts));
        if (to == first) { out.push_back({Mark::Line, ink, std::move(row), {}}); row.clear(); first = 0; }
    }
}

std::vector<Mark> SketchEditor::marks(double mm) const {
    std::vector<Mark> out, rubbed;
    const bool rubs = m_tool == SketchTool::Freehand && m_eraser > 0 && !m_ink.empty();
    const auto byHand = [&](const SketchCurve& c) { return m_sketch.erasable(c); };
    for (const auto& r : m_regions) {
        Mark m{Mark::Area, std::find(m_areas.begin(), m_areas.end(), r.key) != m_areas.end() ? Ink::PickedArea : r.key == m_hoverArea ? Ink::HoverArea : Ink::Area, {}, {}};
        const auto add = [&](const Loop& l) {
            const size_t start = m.points.size(); // not l[0].a: while something is dragged, the curves are already somewhere else
            for (const auto& p : l) { const auto o = outline(*full().curve(p.curve), p.from, p.to, 0.2 * mm); m.points.insert(m.points.end(), o.begin(), o.end()); }
            m.points.push_back(Dot(m.points[start]));
        };
        add(r.outer); // even-odd filling: the way to a hole and back cancels out
        for (const auto& h : r.holes) { add(h); m.points.push_back(Dot(m.points[0])); }
        (rubs && std::all_of(r.outer.begin(), r.outer.end(), [&](const Piece& p) { return byHand(*full().curve(p.curve)); }) ? rubbed : out).push_back(std::move(m));
    }
    const Dot o{};
    out.push_back({Mark::Line, Ink::Axis, {o, {40 * mm, 0}}, {}});
    out.push_back({Mark::Line, Ink::Axis, {o, {0, 40 * mm}}, {}});
    const auto free = [&](int id) { return std::binary_search(m_free.begin(), m_free.end(), id); };
    const auto below = std::ptrdiff_t(out.size());
    for (const auto& c : m_sketch.curves) {
        const Ink ink = has(m_selected, c.id) ? Ink::Selected : c.id == m_hoverId && m_tool != SketchTool::Trim ? Ink::Hover : c.centre ? Ink::Centre : c.construction ? Ink::Construction : c.fixed ? Ink::Reference : free(c.id) ? Ink::Free : Ink::Fixed;
        (rubs && byHand(c) ? rubbed : out).push_back({Mark::Line, ink, outline(c, 0, c.kind == CurveKind::Line ? 1 : sweep(m_sketch, c), 0.2 * mm), {}});
    }
    if (rubs) { // it goes away while the pen moves, as it will when the pen is lifted
        rubbed.insert(rubbed.begin(), Mark{Mark::Layer, Ink::Remove, {}, {}});
        rubbed.push_back(band(Ink::Remove, m_eraser, mm));
        out.insert(out.begin() + below, std::make_move_iterator(rubbed.begin()), std::make_move_iterator(rubbed.end()));
    }
    for (const auto& t : m_sketch.texts) wordMarks(full(), t, std::find(m_areas.begin(), m_areas.end(), "t" + std::to_string(t.id)) != m_areas.end() ? Ink::Selected : free(t.at) ? Ink::Free : Ink::Fixed, out);
    if (const auto* c = m_tool == SketchTool::Trim ? m_sketch.curve(m_hoverId) : nullptr) { // what a tap would remove
        double t = 0, from = 0, to = c->kind == CurveKind::Line ? 1 : sweep(m_sketch, *c);
        distanceTo(m_sketch, *c, m_at, &t);
        for (const auto& x : crossings(m_sketch, c->id)) { if (x.t <= t) from = std::max(from, x.t); else to = std::min(to, x.t); }
        out.push_back({Mark::Line, Ink::Remove, outline(*c, from, to, 0.2 * mm), {}});
    }
    for (const auto& p : m_sketch.points) {
        if ((std::binary_search(m_joints.begin(), m_joints.end(), p.id) && !has(m_selected, p.id)) || crowded(p.id, mm)) continue;
        out.push_back({Mark::Spot, has(m_selected, p.id) ? Ink::Selected : p.id == m_hoverId ? Ink::Hover : p.fixed ? Ink::Reference : free(p.id) ? Ink::Free : Ink::Fixed, {p.at}, {}});
    }
    for (size_t i = 0; i < m_sketch.rules.size(); ++i) {
        const auto& r = m_sketch.rules[i];
        const bool marked = has(m_selected, r.id) || r.id == m_hoverId;
        if (isDimension(r.kind)) dimension(out, r.kind, r.items, r.label, sizeText(r), marked ? Ink::Selected : r.driven ? Ink::Driven : Ink::Dimension, mm);
        else out.push_back({Mark::Text, marked ? Ink::Selected : Ink::Glyph, {glyphAt(i, mm)}, glyph(r.kind)});
    }
    if (m_tool == SketchTool::Dimension && !m_selected.empty() && m_hovering) {
        Rule kind;
        if (ruleFor(m_at, kind)) {
            SketchRule r;
            r.kind = kind;
            auto items = m_selected; // points first, as in a finished dimension
            std::stable_sort(items.begin(), items.end(), [&](int a, int b) { return !m_sketch.curve(a) && m_sketch.curve(b); });
            r.value = m_sketch.measure(kind, items);
            dimension(out, kind, items, m_at, sizeText(r), Ink::Draft, mm);
        }
    }
    if (const auto* l = m_tool == SketchTool::Mirror ? m_sketch.curve(m_axis) : nullptr) { // how it will look
        const Dot a = m_sketch.at(l->a), d = unit(m_sketch.at(l->b) - a);
        for (int id : m_selected) if (const auto* c = m_sketch.curve(id)) {
            auto o = outline(*c, 0, c->kind == CurveKind::Line ? 1 : sweep(m_sketch, *c), 0.2 * mm);
            for (Dot& p : o) { const Dot v = p - a; p = a + d * (2 * dot(v, d)) - v; }
            out.push_back({Mark::Line, Ink::Draft, std::move(o), {}});
        }
        out.push_back({Mark::Line, Ink::Snap, {a, m_sketch.at(l->b)}, {}});
    }
    draft(out, mm);
    if (m_hovering && closes(m_at, mm)) out.push_back({Mark::Spot, Ink::Snap, {m_placed[0].at}, "point"});
    else if (m_hovering && needed()) {
        const Snap s = aim(m_at, mm);
        out.push_back({Mark::Spot, Ink::Snap, {s.at}, s.point ? "point" : s.middle ? "middle" : s.curve ? "curve" : ""});
        if (s.level || s.upright) out.push_back({Mark::Text, Ink::Snap, {s.at + Dot{16 * mm, -16 * mm}}, glyph(s.level ? Rule::Horizontal : Rule::Vertical)});
    }
    if (m_tool == SketchTool::Select && m_pressed && m_moved && !m_dragId) out.push_back({Mark::Line, Ink::Hover, {m_pressAt, {m_at.x, m_pressAt.y}, m_at, {m_pressAt.x, m_at.y}, m_pressAt}, {}});
    return out;
}

} // namespace tabcad
