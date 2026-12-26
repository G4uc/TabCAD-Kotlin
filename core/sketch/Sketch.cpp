#include "Bent.h"
#include "Freehand.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kSame = 1e-7; // mm
constexpr size_t kMaxItems = 20000;

// A number with its derivatives by up to twelve variables.
struct Dual {
    double v = 0;
    std::array<double, 12> d{};
};
Dual operator+(Dual a, const Dual& b) { a.v += b.v; for (size_t i = 0; i < 12; ++i) a.d[i] += b.d[i]; return a; }
Dual operator-(Dual a, const Dual& b) { a.v -= b.v; for (size_t i = 0; i < 12; ++i) a.d[i] -= b.d[i]; return a; }
Dual operator*(const Dual& a, const Dual& b) { Dual r; r.v = a.v * b.v; for (size_t i = 0; i < 12; ++i) r.d[i] = a.d[i] * b.v + a.v * b.d[i]; return r; }
Dual operator/(const Dual& a, const Dual& b) { Dual r; r.v = a.v / b.v; for (size_t i = 0; i < 12; ++i) r.d[i] = (a.d[i] - r.v * b.d[i]) / b.v; return r; }
Dual operator*(Dual a, double s) { a.v *= s; for (auto& d : a.d) d *= s; return a; }
Dual operator-(Dual a, double s) { a.v -= s; return a; }
Dual length(const Dual& x, const Dual& y) {
    Dual r;
    r.v = std::sqrt(x.v * x.v + y.v * y.v + 1e-24);
    for (size_t i = 0; i < 12; ++i) r.d[i] = (x.v * x.d[i] + y.v * y.d[i]) / r.v;
    return r;
}
Dual angle(const Dual& y, const Dual& x) {
    Dual r;
    r.v = std::atan2(y.v, x.v);
    const double q = x.v * x.v + y.v * y.v + 1e-24;
    for (size_t i = 0; i < 12; ++i) r.d[i] = (x.v * y.d[i] - y.v * x.d[i]) / q;
    return r;
}
struct DualDot { Dual x, y; };
DualDot operator-(const DualDot& a, const DualDot& b) { return {a.x - b.x, a.y - b.y}; }
Dual cross(const DualDot& a, const DualDot& b) { return a.x * b.y - a.y * b.x; }
Dual dot(const DualDot& a, const DualDot& b) { return a.x * b.x + a.y * b.y; }
Dual length(const DualDot& a) { return length(a.x, a.y); }

double turn(double degrees) { degrees = std::fmod(degrees, 360); return degrees < 0 ? degrees + 360 : degrees; }
double direction(Dot d) { return std::atan2(d.y, d.x) * 180 / kPi; }
Dot polar(Dot c, double r, double degrees) { return {c.x + r * std::cos(degrees * kPi / 180), c.y + r * std::sin(degrees * kPi / 180)}; }
template <class T> int findIndex(const std::vector<T>& v, int id) {
    if (id <= 0) return -1;
    if (size_t(id) <= v.size() && v[size_t(id) - 1].id == id) return id - 1; // nothing was deleted yet
    // Nearly always in order, as new ones go to the end
    const auto near = std::lower_bound(v.begin(), v.end(), id, [](const T& t, int i) { return t.id < i; });
    if (near != v.end() && near->id == id) return int(near - v.begin());
    for (size_t i = 0; i < v.size(); ++i) if (v[i].id == id) return int(i);
    return -1;
}
bool has(const std::vector<int>& v, int id) { return std::find(v.begin(), v.end(), id) != v.end(); }
// The letters of a text for the height 1: the size of the box around them, and where in it the point of the text is.
struct Frame {
    double wide, high;
    Dot at;
    explicit Frame(const SketchText& t) {
        const Box b = textBox(t);
        const Dot middle = (b.low + b.high) * 0.5;
        wide = std::max(b.high.x - b.low.x, 0.02); // even a full stop has a rectangle
        high = std::max(b.high.y - b.low.y, 0.02);
        at = (t.centred ? middle : Dot{}) - middle + Dot{wide / 2, high / 2};
    }
};
std::string sizesOf(SketchText& t, const Parameters* parameters) {
    for (const bool high : {true, false}) {
        if (t.framed() && (high ? t.freeSize : t.freeTurn)) continue;
        const std::string& e = high ? t.height : t.angle;
        const Value v = parameters ? parameters->value(e) : evaluate(e);
        if (!v.ok()) return v.error;
        if (high ? !(v.number >= 0.1 && v.number <= 10000) : !(std::abs(v.number) <= 3600)) return high ? "This height is not possible." : "This angle is not possible.";
        (high ? t.h : t.turn) = v.number;
    }
    return {};
}
constexpr size_t kMostPieces = 5000; // their ids have to fit between two texts
} // namespace

double dot(Dot a, Dot b) { return a.x * b.x + a.y * b.y; }
double cross(Dot a, Dot b) { return a.x * b.y - a.y * b.x; }
double size(Dot a) { return std::sqrt(a.x * a.x + a.y * a.y); } // millimetres are far from where this could overflow

Sketch::Sketch() { points.push_back({kOrigin, {0, 0}, true, true}); }
int Sketch::pointIndex(int id) const { return findIndex(points, id); }
int Sketch::curveIndex(int id) const { return findIndex(curves, id); }
const SketchPoint* Sketch::point(int id) const { const int i = pointIndex(id); return i < 0 ? nullptr : &points[size_t(i)]; }
const SketchCurve* Sketch::curve(int id) const { const int i = curveIndex(id); return i < 0 ? nullptr : &curves[size_t(i)]; }
const SketchText* Sketch::words(int id) const { const int i = findIndex(texts, id); return i < 0 ? nullptr : &texts[size_t(i)]; }
const SketchRule* Sketch::rule(int id) const { const int i = findIndex(rules, id); return i < 0 ? nullptr : &rules[size_t(i)]; }

// ---- drawing --------------------------------------------------------------------

int Sketch::addPoint(Dot at, bool own) { points.push_back({m_next, at, false, own}); return m_next++; }
int Sketch::addLine(int from, int to, bool construction) { curves.push_back({m_next, CurveKind::Line, from, to, 0, 0, construction}); return m_next++; }
int Sketch::addCircle(int centre, double r, bool construction) { curves.push_back({m_next, CurveKind::Circle, 0, 0, centre, r, construction}); return m_next++; }
int Sketch::addArc(int centre, int from, int to, bool construction) {
    curves.push_back({m_next, CurveKind::Arc, from, to, centre, size(at(from) - at(centre)), construction});
    return m_next++;
}
int Sketch::addArc3(int from, int to, Dot through) {
    const Dot a = at(from), u = at(to) - a, v = through - a;
    const double d = 2 * cross(u, v);
    if (std::abs(d) < 1e-9 * (dot(u, u) + dot(v, v)) || size(u) < kSame) return 0;
    const Dot c = a + Dot{(v.y * dot(u, u) - u.y * dot(v, v)) / d, (u.x * dot(v, v) - v.x * dot(u, u)) / d};
    const bool forward = cross(u, v) < 0; // the third point is on the counter-clockwise way
    return addArc(addPoint(c), forward ? from : to, forward ? to : from);
}
std::vector<int> Sketch::addRectangle(int corner, Dot opposite) {
    const Dot a = at(corner);
    const int p[4] = {corner, addPoint({opposite.x, a.y}), addPoint(opposite), addPoint({a.x, opposite.y})};
    std::vector<int> ids;
    for (int i = 0; i < 4; ++i) ids.push_back(addLine(p[i], p[(i + 1) % 4]));
    for (int i = 0; i < 4; ++i) rules.push_back({m_next++, i % 2 ? Rule::Vertical : Rule::Horizontal, {ids[size_t(i)]}, {}, 0, false, {}});
    return ids;
}
std::vector<int> Sketch::addPolygon(int centre, Dot corner, int sides) {
    const Dot c = at(centre);
    const double r = size(corner - c), start = direction(corner - c);
    const int circle = addCircle(centre, r, true);
    std::vector<int> p, ids;
    for (int i = 0; i < sides; ++i) p.push_back(addPoint(polar(c, r, start + 360. * i / sides)));
    for (int i = 0; i < sides; ++i) ids.push_back(addLine(p[size_t(i)], p[size_t((i + 1) % sides)]));
    for (int i = 0; i < sides; ++i) {
        rules.push_back({m_next++, Rule::PointOn, {p[size_t(i)], circle}, {}, 0, false, {}});
        if (i) rules.push_back({m_next++, Rule::Equal, {ids[0], ids[size_t(i)]}, {}, 0, false, {}});
    }
    ids.push_back(circle);
    return ids;
}
std::vector<int> Sketch::addSlot(int from, int to, double r) {
    const Dot a = at(from), b = at(to), d = b - a;
    const double l = size(d);
    if (l < kSame) return {};
    const Dot n = Dot{-d.y, d.x} * (r / l);
    const int a1 = addPoint(a + n), a2 = addPoint(a - n), b1 = addPoint(b + n), b2 = addPoint(b - n);
    const int left = addArc(from, a1, a2), right = addArc(to, b2, b1), top = addLine(a1, b1), bottom = addLine(a2, b2);
    for (const auto& [line, arc] : {std::pair{top, left}, {top, right}, {bottom, left}, {bottom, right}}) rules.push_back({m_next++, Rule::Tangent, {line, arc}, {}, 0, false, {}});
    rules.push_back({m_next++, Rule::Equal, {left, right}, {}, 0, false, {}}); // tangents alone would also allow a taper
    return {left, right, top, bottom};
}

int Sketch::addEllipse(int centre, int major, int minor, int from, int to, bool construction) {
    SketchCurve c{m_next, CurveKind::Ellipse, from, to, centre, 0, construction};
    c.through = {major, minor};
    curves.push_back(std::move(c));
    return m_next++;
}
int Sketch::addSpline(const std::vector<int>& through, bool construction) {
    const bool closed = through.front() == through.back();
    SketchCurve c{m_next, CurveKind::Spline, closed ? 0 : through.front(), closed ? 0 : through.back(), 0, 0, construction};
    c.through = through;
    curves.push_back(std::move(c));
    return m_next++;
}

void Sketch::erase(const std::vector<int>& ids) {
    std::unordered_set<int> gone(ids.begin(), ids.end());
    gone.erase(kOrigin);
    const auto missing = [&](int id) { return gone.count(id) > 0; };
    for (const auto& t : texts) if (t.framed()) { // a text and its rectangle go together
        bool go = missing(t.id) || missing(t.at);
        for (int i = 0; i < 4; ++i) go = go || missing(t.corner[size_t(i)]) || missing(t.side[size_t(i)]);
        if (!go) continue;
        gone.insert(t.id);
        gone.insert(t.side.begin(), t.side.end());
        for (int id : t.corner) if (std::none_of(curves.begin(), curves.end(), [&](const SketchCurve& c) { return uses(c, id) && !has({t.side.begin(), t.side.end()}, c.id); })) gone.insert(id);
    }
    texts.erase(std::remove_if(texts.begin(), texts.end(), [&](const SketchText& t) { // with the point it hangs on
        const bool go = missing(t.id) || missing(t.at);
        if (go && t.at != kOrigin && !missing(t.at) && std::none_of(curves.begin(), curves.end(), [&](const SketchCurve& c) { return uses(c, t.at); })) gone.insert(t.at);
        return go;
    }), texts.end());
    for (auto& c : curves) if (c.kind == CurveKind::Spline && !missing(c.id)) { // it goes on without the point, while there are enough of them
        auto left = c.through;
        if (isClosed(c)) left.pop_back();
        left.erase(std::remove_if(left.begin(), left.end(), missing), left.end());
        if (left.size() < (isClosed(c) ? 3u : 2u)) { gone.insert(c.id); continue; }
        if (isClosed(c)) left.push_back(left.front()); else { c.a = left.front(); c.b = left.back(); }
        c.through = std::move(left);
    }
    curves.erase(std::remove_if(curves.begin(), curves.end(), [&](const SketchCurve& c) {
        const bool go = missing(c.id) || missing(c.a) || missing(c.b) || missing(c.c) || std::any_of(c.through.begin(), c.through.end(), missing);
        if (go) gone.insert(c.id);
        return go;
    }), curves.end());
    std::unordered_set<int> used;
    for (const auto& c : curves) { for (int id : {c.a, c.b, c.c}) used.insert(id); used.insert(c.through.begin(), c.through.end()); }
    points.erase(std::remove_if(points.begin(), points.end(), [&](const SketchPoint& p) {
        const bool go = p.id != kOrigin && !used.count(p.id) && (missing(p.id) || !p.own);
        if (go) gone.insert(p.id);
        return go;
    }), points.end());
    for (auto& r : rules) if (r.kind == Rule::Offset) { // it goes on with the pairs that are left
        std::vector<int> left;
        for (size_t i = 0; i + 1 < r.items.size(); i += 2) if (!missing(r.items[i]) && !missing(r.items[i + 1])) { left.push_back(r.items[i]); left.push_back(r.items[i + 1]); }
        if (left.empty()) gone.insert(r.id); else r.items = std::move(left);
    }
    rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const SketchRule& r) {
        return missing(r.id) || std::any_of(r.items.begin(), r.items.end(), missing);
    }), rules.end());
    settle();
}
void Sketch::setConstruction(const std::vector<int>& ids) {
    bool all = true;
    for (const auto& c : curves) if (has(ids, c.id) && !framedBy(c.id)) all = all && c.construction;
    for (auto& c : curves) if (has(ids, c.id) && !framedBy(c.id)) { c.construction = !all; c.centre = false; }
}
void Sketch::setCentre(const std::vector<int>& ids) {
    const auto line = [&](const SketchCurve& c) { return c.kind == CurveKind::Line && has(ids, c.id) && !framedBy(c.id); };
    const bool all = std::all_of(curves.begin(), curves.end(), [&](const SketchCurve& c) { return !line(c) || c.centre; });
    for (auto& c : curves) if (line(c)) c.construction = c.centre = !all;
}

// ---- the rectangle around a text ----------------------------------------------------

const SketchText* Sketch::framedBy(int id) const {
    if (id) for (const auto& t : texts) if (t.framed()) for (size_t i = 0; i < 4; ++i) if (t.corner[i] == id || t.side[i] == id) return &t;
    return nullptr;
}
std::string Sketch::setText(SketchText t, const Parameters* parameters, int* made) {
    if (t.outline.empty()) return "These letters cannot be drawn.";
    size_t pieces = 0;
    for (const auto& p : t.outline) pieces += p.pieces.size();
    if (pieces > kMostPieces) return "This text is too long.";
    const int k = t.id ? findIndex(texts, t.id) : -1;
    if (t.id && k < 0) return "This text does not exist any more.";
    if (k >= 0) { // the rectangle stays; a size that comes from it holds until another one is entered
        const SketchText& old = texts[size_t(k)];
        t.corner = old.corner; t.side = old.side;
        t.freeSize = old.freeSize && t.height == old.height;
        t.freeTurn = old.freeTurn && t.angle == old.angle;
        if (t.freeSize) t.h = old.h;
        if (t.freeTurn) t.turn = old.turn;
    }
    if (const auto e = sizesOf(t, parameters); !e.empty()) return e;
    if (!point(t.at)) return "The text needs a place.";
    if (k < 0) {
        t.id = m_next++;
        t.corner = t.side = {};
        t.freeSize = t.freeTurn = false;
        if (made) *made = t.id;
        texts.push_back(std::move(t));
        return {};
    }
    if (!t.framed()) { texts[size_t(k)] = std::move(t); return {}; }
    Sketch next = *this;
    next.texts[size_t(k)] = t;
    next.fit(t);
    if (!next.solve({t.at}, 0.01)) return t.freeSize == texts[size_t(k)].freeSize && t.freeTurn == texts[size_t(k)].freeTurn ? "The dimensions around the text do not leave room for this." : "A dimension or constraint already decides this. Delete it first.";
    *this = std::move(next);
    return {};
}
void Sketch::fit(const SketchText& t) {
    const Frame f(t);
    const double w = t.turn * kPi / 180;
    const Dot u{std::cos(w) * t.h, std::sin(w) * t.h}, v{-u.y, u.x}, low = at(t.at) - u * f.at.x - v * f.at.y;
    const std::array<Dot, 4> q{low, low + u * f.wide, low + u * f.wide + v * f.high, low + v * f.high};
    for (size_t i = 0; i < 4; ++i) points[size_t(pointIndex(t.corner[i]))].at = q[i];
}
void Sketch::frame(int textId) {
    const int k = findIndex(texts, textId);
    if (k < 0 || texts[size_t(k)].framed()) return;
    SketchText& t = texts[size_t(k)];
    for (int& id : t.corner) id = addPoint(at(t.at));
    fit(t);
    for (size_t i = 0; i < 4; ++i) t.side[i] = addLine(t.corner[i], t.corner[(i + 1) % 4], true);
}
void Sketch::settle() {
    for (auto& t : texts) if (t.framed()) for (bool* free : {&t.freeSize, &t.freeTurn}) if (*free) {
        const int before = freedoms();
        *free = false;
        if (freedoms() == before) *free = true; // the rules say it
    }
}
void Sketch::readFrames() {
    for (auto& t : texts) if (t.framed()) {
        const Dot d = at(t.corner[1]) - at(t.corner[0]);
        const auto write = [](double v) { char b[40]; std::snprintf(b, sizeof b, "%.6g", std::abs(v) < 1e-9 ? 0. : v); for (char& c : b) if (c == ',') c = '.'; return std::string(b); };
        if (t.freeSize) { t.h = size(d) / Frame(t).wide; t.height = write(t.h); }
        if (t.freeTurn) { t.turn = std::atan2(d.y, d.x) * 180 / kPi; t.angle = write(t.turn); }
    }
}

// ---- rules -------------------------------------------------------------------------

bool Sketch::valid(Rule kind, const std::vector<int>& items) const {
    if (kind == Rule::Offset) { // pairs: a curve and its copy
        for (size_t i = 0; i < items.size(); i += 2) {
            const auto *c = curve(items[i]), *d = i + 1 < items.size() ? curve(items[i + 1]) : nullptr;
            if (!c || !d || c == d || isBent(*c) || isBent(*d) || (c->kind == CurveKind::Line) != (d->kind == CurveKind::Line) || (c->kind != CurveKind::Line && c->c != d->c)) return false; // a trimmed circle is an arc, and its copy still a circle
        }
        return !items.empty();
    }
    std::string shape; // p = point, l = line, c = circle or arc, e = ellipse, s = spline
    for (size_t i = 0; i < items.size(); ++i) {
        if (std::find(items.begin(), items.begin() + long(i), items[i]) != items.begin() + long(i)) return false;
        const auto* c = curve(items[i]);
        if (!c && !point(items[i])) return false;
        shape += !c ? 'p' : c->kind == CurveKind::Line ? 'l' : c->kind == CurveKind::Ellipse ? 'e' : c->kind == CurveKind::Spline ? 's' : 'c';
    }
    const auto any = [&](std::initializer_list<const char*> list) { return std::any_of(list.begin(), list.end(), [&](const char* s) { return shape == s; }); };
    switch (kind) {
    case Rule::Coincident: return any({"pp"});
    case Rule::PointOn: return any({"pl", "pc", "pe", "ps"});
    case Rule::Horizontal: case Rule::Vertical: return any({"l", "pp"});
    case Rule::Parallel: case Rule::Perpendicular: case Rule::Collinear: case Rule::Angle: return any({"ll"});
    case Rule::Equal: return any({"ll", "cc"});
    case Rule::Tangent: return any({"lc", "cc", "le", "ls", "ce", "ec", "cs", "sc", "ee", "es", "se", "ss"});
    case Rule::Midpoint: return any({"pl"});
    case Rule::Symmetric: return any({"ppl"});
    case Rule::Concentric: return any({"cc", "ce", "ec", "ee"});
    case Rule::Fix: return any({"p"});
    case Rule::Distance: return any({"pp", "l", "pl", "ll"});
    case Rule::DistanceX: case Rule::DistanceY: return any({"pp", "l"});
    case Rule::Radius: case Rule::Diameter: return any({"c"});
    case Rule::Offset: case Rule::Count: break;
    }
    return false;
}

bool Sketch::commonEnd(const SketchCurve& a, const SketchCurve& b, int& ofA, int& ofB) const {
    for (int p : {a.a, a.b}) for (int q : {b.a, b.b}) {
        if (!p || !q) continue;
        if (p == q || std::any_of(rules.begin(), rules.end(), [&](const SketchRule& r) { return r.kind == Rule::Coincident && has(r.items, p) && has(r.items, q); })) { ofA = p; ofB = q; return true; }
    }
    return false;
}

std::vector<double> Sketch::variables() const {
    std::vector<double> x;
    for (const auto& p : points) { x.push_back(p.at.x); x.push_back(p.at.y); }
    for (const auto& c : curves) x.push_back(c.r);
    return x;
}
void Sketch::take(const std::vector<double>& x) {
    size_t i = 0;
    for (auto& p : points) { p.at = {x[i], x[i + 1]}; i += 2; }
    for (auto& c : curves) c.r = x[i++];
}
std::vector<double> Sketch::eases() const {
    std::vector<double> e;
    for (const auto& p : points) {
        const bool fixed = p.fixed || std::any_of(rules.begin(), rules.end(), [&](const SketchRule& r) { return r.kind == Rule::Fix && r.items[0] == p.id; });
        e.insert(e.end(), 2, fixed ? 0. : 1.);
    }
    for (const auto& c : curves) e.push_back(c.kind == CurveKind::Line || isBent(c) || c.fixed ? 0 : 1);
    return e;
}

// Several rules have two solutions, such as a tangent on either side. The drawing as it
// is now decides which one is meant, and the solver must not switch on its way.
std::vector<double> Sketch::branches() const {
    std::vector<double> b;
    const auto sign = [](double v) { return v < 0 ? -1. : 1.; };
    for (const auto& r : rules) {
        const auto* c0 = r.items.empty() ? nullptr : curve(r.items[0]);
        const auto* c1 = r.items.size() < 2 ? nullptr : curve(r.items[1]);
        double s = 1;
        if (r.kind == Rule::Tangent && c0->kind == CurveKind::Line) s = sign(cross(at(c0->b) - at(c0->a), at(c1->c) - at(c0->a)));
        else if (r.kind == Rule::Tangent) { // 1: outside each other, 2 and 3: one inside the other
            const double d = size(at(c0->c) - at(c1->c));
            s = std::abs(d - c0->r - c1->r) <= std::abs(d - std::abs(c0->r - c1->r)) ? 1 : c0->r > c1->r ? 2 : 3;
        } else if (r.kind == Rule::Distance && c1 && c1->kind == CurveKind::Line) s = sign(cross(at(c1->b) - at(c1->a), at(c0 ? c0->a : r.items[0]) - at(c1->a)));
        else if (r.kind == Rule::DistanceX || r.kind == Rule::DistanceY) {
            const Dot d = c0 ? at(c0->b) - at(c0->a) : at(r.items[1]) - at(r.items[0]);
            s = sign(r.kind == Rule::DistanceX ? d.x : d.y);
        } else if (r.kind == Rule::Angle) { const Dot u = at(c0->b) - at(c0->a), v = at(c1->b) - at(c1->a); s = sign(cross(u, v)); }
        b.push_back(s);
    }
    return b;
}

void Sketch::equations(const std::vector<double>& x, const std::vector<double>& branch, std::vector<Equation>& out) const {
    out.clear();
    std::vector<int> local;
    const auto variable = [&](int index) {
        Dual d;
        d.v = x[size_t(index)];
        auto i = std::find(local.begin(), local.end(), index);
        if (i == local.end()) { local.push_back(index); i = local.end() - 1; }
        d.d[size_t(i - local.begin())] = 1;
        return d;
    };
    const auto P = [&](int id) { const int i = pointIndex(id); return DualDot{variable(2 * i), variable(2 * i + 1)}; };
    const auto R = [&](int id) { return variable(int(points.size()) * 2 + curveIndex(id)); };
    const auto emit = [&](const Dual& f) {
        Equation e;
        e.value = f.v;
        for (size_t i = 0; i < local.size(); ++i) if (f.d[i] != 0) e.slope.push_back({local[i], f.d[i]});
        out.push_back(std::move(e));
    };
    for (const auto& c : curves) if (c.kind == CurveKind::Arc && !c.fixed) {
        local.clear();
        const DualDot centre = P(c.c);
        const Dual r = R(c.id);
        emit(length(P(c.a) - centre) - r);
        emit(length(P(c.b) - centre) - r);
    }
    // On an ellipse: how far out, as a part of its size
    const auto beyond = [&](const DualDot& p, const DualDot& c, const DualDot& u, const DualDot& v) { const DualDot d = p - c; return (length(dot(d, u) / dot(u, u), dot(d, v) / dot(v, v)) - 1) * length(u); };
    for (const auto& c : curves) if (c.kind == CurveKind::Ellipse && !c.fixed) for (int p : {0, c.a, c.b}) {
        local.clear();
        const DualDot m = P(c.c), u = P(c.through[0]) - m, v = P(c.through[1]) - m;
        if (p) emit(beyond(P(p), m, u, v)); else emit(dot(u, v) / length(u));
        if (isClosed(c)) break;
    }
    constexpr int kNear = 12, kFewSpans = 30;
    // What has no formula: how the value changes is measured. `on` are all points and radii that matter.
    std::vector<double> y;
    const auto measured = [&](const std::vector<int>& on, const std::function<double(const std::vector<double>&)>& f) {
        y = x;
        Equation e;
        e.value = f(y);
        constexpr double h = 1e-5;
        for (int i : on) {
            const double was = y[size_t(i)];
            y[size_t(i)] = was + h;
            const double up = f(y);
            y[size_t(i)] = was - h;
            const double d = (up - f(y)) / (2 * h);
            y[size_t(i)] = was;
            if (std::abs(d) > 1e-9) e.slope.push_back({i, d});
        }
        out.push_back(std::move(e));
    };
    const auto places = [&](const SketchCurve& c) { // the variables of its shape
        std::vector<int> v;
        std::unordered_set<int> seen;
        const auto add = [&](int p) { if (p && seen.insert(p).second) { const int i = 2 * pointIndex(p); v.push_back(i); v.push_back(i + 1); } };
        for (int p : c.through) add(p);
        add(c.a); add(c.b); add(c.c);
        return v;
    };
    std::unordered_map<int, size_t> spots; // of the points, looked up once
    const auto spot = [&](const std::vector<double>& v, int p) {
        if (spots.empty()) for (size_t i = 0; i < points.size(); ++i) spots[points[i].id] = 2 * i;
        const size_t i = spots[p];
        return Dot{v[i], v[i + 1]};
    };
    const auto shapeOf = [&](const std::vector<double>& v, const SketchCurve& c) {
        if (c.kind == CurveKind::Ellipse) return Bent(spot(v, c.c), spot(v, c.through[0]), spot(v, c.through[1]), nullptr, nullptr);
        std::vector<Dot> p;
        for (int id : c.through) p.push_back(spot(v, id));
        return Bent(p, isClosed(c));
    };
    const auto wayAt = [&](const std::vector<double>& v, const SketchCurve& c, int end) { // the direction at one of its ends
        Dot d;
        if (c.kind == CurveKind::Line) d = spot(v, c.b) - spot(v, c.a);
        else if (!isBent(c)) { const Dot w = spot(v, end) - spot(v, c.c); d = {-w.y, w.x}; }
        else { const Bent b = shapeOf(v, c); d = b.way(b.round() ? b.angleOf(spot(v, end)) : end == c.a ? 0 : b.end() - 1e-9); }
        return d * (1 / std::max(size(d), 1e-12));
    };
    for (const auto& t : texts) if (t.framed()) { // the rectangle keeps the shape of the letters, and the point of the text its place in it
        const Frame f(t);
        std::array<int, 5> at{};
        for (size_t i = 0; i < 4; ++i) at[i] = 2 * pointIndex(t.corner[i]);
        at[4] = 2 * pointIndex(t.at);
        const auto X = [&](int i) { return x[size_t(at[size_t(i)])]; };
        const auto Y = [&](int i) { return x[size_t(at[size_t(i)]) + 1]; };
        const double dx = X(1) - X(0), dy = Y(1) - Y(0);
        // point `i` stands at point `from` + d * u + (d turned left) * v
        const auto stands = [&](int i, int from, double u, double v) {
            Equation e, g;
            e.value = X(i) - X(from) - dx * u + dy * v;
            g.value = Y(i) - Y(from) - dy * u - dx * v;
            const auto add = [](Equation& q, int variable, double slope) {
                if (slope == 0) return;
                for (auto& s : q.slope) if (s.first == variable) { s.second += slope; return; }
                q.slope.push_back({variable, slope});
            };
            const int a = at[0], b = at[1], p = at[size_t(i)], o = at[size_t(from)];
            add(e, p, 1); add(e, o, -1); add(e, b, -u); add(e, a, u); add(e, b + 1, v); add(e, a + 1, -v);
            add(g, p + 1, 1); add(g, o + 1, -1); add(g, b + 1, -u); add(g, a + 1, u); add(g, b, -v); add(g, a, v);
            out.push_back(std::move(e));
            out.push_back(std::move(g));
        };
        stands(2, 1, 0, f.high / f.wide);
        stands(3, 0, 0, f.high / f.wide);
        stands(4, 0, f.at.x / f.wide, f.at.y / f.wide);
        const double l = std::max(std::hypot(dx, dy), 1e-12), w = t.turn * kPi / 180, c = std::cos(w), s = std::sin(w);
        if (!t.freeSize && !t.freeTurn) { // straight equations with one solution
            out.push_back({dx - f.wide * t.h * c, {{at[0], -1}, {at[1], 1}}});
            out.push_back({dy - f.wide * t.h * s, {{at[0] + 1, -1}, {at[1] + 1, 1}}});
        } else if (!t.freeSize) out.push_back({l - f.wide * t.h, {{at[0], -dx / l}, {at[0] + 1, -dy / l}, {at[1], dx / l}, {at[1] + 1, dy / l}}});
        else if (!t.freeTurn) out.push_back({c * dy - s * dx, {{at[0], s}, {at[0] + 1, -c}, {at[1], -s}, {at[1] + 1, c}}});
    }
    for (size_t k = 0; k < rules.size(); ++k) {
        const SketchRule& r = rules[k];
        if (r.driven || r.kind == Rule::Fix) continue;
        local.clear();
        const auto item = [&](size_t i) { return curve(r.items[i]); };
        const auto isLine = [&](size_t i) { const auto* c = i < r.items.size() ? item(i) : nullptr; return c && c->kind == CurveKind::Line; };
        const auto along = [&](size_t i) { const auto* c = item(i); return P(c->b) - P(c->a); };
        const auto pair = [&] { return item(0) ? along(0) : P(r.items[1]) - P(r.items[0]); };
        // Distance of a point from line i, positive on its left
        const auto beside = [&](const DualDot& p, size_t i) { const DualDot d = along(i); return cross(d, p - P(item(i)->a)) / length(d); };
        const double s = branch[k];
        switch (r.kind) {
        case Rule::Coincident: { const DualDot d = pair(); emit(d.x); emit(d.y); break; }
        case Rule::PointOn:
            if (isLine(1)) emit(beside(P(r.items[0]), 1));
            else if (item(1)->kind == CurveKind::Ellipse) { const DualDot m = P(item(1)->c), u = P(item(1)->through[0]) - m, v = P(item(1)->through[1]) - m; emit(beyond(P(r.items[0]), m, u, v)); }
            else if (item(1)->kind == CurveKind::Spline) {
                const SketchCurve& c = *item(1);
                const auto now = shapeOf(x, c);
                const double t = now.nearest(spot(x, r.items[0])); // beyond an end it goes straight on
                const Dot w = now.way(t), n = Dot{-w.y, w.x} * (1 / std::max(size(w), 1e-12));
                const int p = 2 * pointIndex(r.items[0]);
                std::vector<int> on;
                const int spans = int(c.through.size()) - 1;
                if (spans <= kFewSpans) {
                    on = places(c);
                    for (int i : {p, p + 1}) if (!has(on, i)) on.push_back(i);
                    measured(on, [&](const std::vector<double>& v) { return dot(spot(v, r.items[0]) - shapeOf(v, c).at(t), n); });
                    break;
                }
                // Each point farther along the spline matters about a quarter as much, so a part of it tells the slopes
                const int here = std::clamp(int(t / Bent::kSpan), 0, spans - 1), low = isClosed(c) ? here - kNear : std::max(here - kNear, 0), high = isClosed(c) ? here + 1 + kNear : std::min(here + 1 + kNear, spans);
                std::vector<int> part; // places in x
                for (int i = low; i <= high; ++i) part.push_back(2 * pointIndex(c.through[size_t((i + spans) % spans == 0 && !isClosed(c) ? i : (i + spans) % spans)]));
                for (int i : part) { on.push_back(i); on.push_back(i + 1); }
                for (int i : {p, p + 1}) if (!has(on, i)) on.push_back(i);
                std::vector<Dot> q(part.size());
                measured(on, [&](const std::vector<double>& v) {
                    for (size_t i = 0; i < part.size(); ++i) q[i] = {v[size_t(part[i])], v[size_t(part[i]) + 1]};
                    return dot(spot(v, r.items[0]) - Bent(q, false).at(t - low * Bent::kSpan), n);
                });
                out.back().value = dot(spot(x, r.items[0]) - now.at(t), n);
            }
            else emit(length(P(r.items[0]) - P(item(1)->c)) - R(r.items[1]));
            break;
        case Rule::Horizontal: emit(pair().y); break;
        case Rule::Vertical: emit(pair().x); break;
        case Rule::Parallel: { const DualDot u = along(0), v = along(1); emit(cross(u, v) / length(v)); break; }
        case Rule::Perpendicular: { const DualDot u = along(0), v = along(1); emit(dot(u, v) / length(v)); break; }
        case Rule::Equal: if (isLine(0)) emit(length(along(0)) - length(along(1))); else emit(R(r.items[0]) - R(r.items[1])); break;
        case Rule::Tangent: {
            // Where the curves meet in a common end, "touches" alone would leave the end loose:
            // there the directions have to agree.
            int p = 0, q = 0;
            const bool meet = commonEnd(*item(0), *item(1), p, q);
            if (meet && (isBent(*item(0)) || isBent(*item(1)))) {
                auto on = places(*item(0));
                for (int i : places(*item(1))) if (!has(on, i)) on.push_back(i);
                measured(on, [&](const std::vector<double>& v) { return cross(wayAt(v, *item(0), p), wayAt(v, *item(1), q)) * 10; });
                break;
            }
            if (item(1)->kind == CurveKind::Ellipse && isLine(0)) { // the distance of the centre is the one of a tangent
                const DualDot d = along(0), m = P(item(1)->c), u = P(item(1)->through[0]) - m, v = P(item(1)->through[1]) - m;
                emit(cross(d, m - P(item(0)->a)) / length(d) * s - length(cross(d, u) / length(d), cross(d, v) / length(d)));
                break;
            }
            if (isBent(*item(0)) || isBent(*item(1))) break; // their common end is gone
            if (meet) {
                const DualDot v = P(q) - P(item(1)->c);
                if (isLine(0)) { const DualDot u = along(0); emit(dot(u, v) / length(u)); }
                else { const DualDot u = P(p) - P(item(0)->c); emit(cross(u, v) / length(u)); }
                break;
            }
            if (isLine(0)) emit(beside(P(item(1)->c), 0) - R(r.items[1]) * s);
            else {
                const Dual d = length(P(item(0)->c) - P(item(1)->c)), a = R(r.items[0]), b = R(r.items[1]);
                emit(s == 1 ? d - a - b : s == 2 ? d - a + b : d + a - b);
            }
            break;
        }
        case Rule::Midpoint: { const auto* l = item(1); const DualDot p = P(r.items[0]), a = P(l->a), b = P(l->b); emit(p.x - (a.x + b.x) * 0.5); emit(p.y - (a.y + b.y) * 0.5); break; }
        case Rule::Symmetric: {
            const DualDot p = P(r.items[0]), q = P(r.items[1]), a = P(item(2)->a), d = along(2);
            emit(dot(q - p, d) / length(d));
            emit(cross(d, DualDot{(p.x + q.x) * 0.5, (p.y + q.y) * 0.5} - a) / length(d));
            break;
        }
        case Rule::Collinear: { const auto* l = item(0); emit(beside(P(l->a), 1)); emit(beside(P(l->b), 1)); break; }
        case Rule::Concentric: { const DualDot d = P(item(0)->c) - P(item(1)->c); emit(d.x); emit(d.y); break; }
        case Rule::Distance:
            if (r.items.size() == 2 && isLine(1)) emit(beside(P(isLine(0) ? item(0)->a : r.items[0]), 1) * s - r.value);
            else emit(length(pair()) - r.value);
            break;
        case Rule::DistanceX: emit(pair().x * s - r.value); break;
        case Rule::DistanceY: emit(pair().y * s - r.value); break;
        case Rule::Radius: emit(R(r.items[0]) - r.value); break;
        case Rule::Diameter: emit(R(r.items[0]) - r.value / 2); break;
        case Rule::Angle: { // measured from the wanted direction, so it never jumps at 180 degrees
            const DualDot u = along(0), v = along(1);
            const double w = r.value * kPi / 180 * s, co = std::cos(w), si = std::sin(w);
            const DualDot turned{u.x * co - u.y * si, u.x * si + u.y * co};
            emit(angle(cross(turned, v), dot(turned, v)) * 10);
            break;
        }
        case Rule::Offset:
            for (size_t i = 0; i < r.items.size(); i += 2) { // each copy stays on the side where it is
                const double side = (isLine(i) ? cross(at(item(i)->b) - at(item(i)->a), at(item(i + 1)->a) - at(item(i)->a)) : item(i + 1)->r - item(i)->r) < 0 ? -1 : 1;
                if (isLine(i)) {
                    for (int p : {item(i + 1)->a, item(i + 1)->b}) { local.clear(); emit(beside(P(p), i) * side - r.value); }
                } else { local.clear(); emit((R(r.items[i + 1]) - R(r.items[i])) * side - r.value); }
            }
            break;
        case Rule::Fix: case Rule::Count: break;
        }
    }
}

bool Sketch::solve(const std::vector<int>& held, double heldEase) {
    auto x = variables();
    auto e = eases();
    for (size_t i = 0; i < points.size(); ++i) if (has(held, points[i].id)) { e[2 * i] *= heldEase; e[2 * i + 1] *= heldEase; }
    for (size_t i = 0; i < curves.size(); ++i) if (has(held, curves[i].id)) e[2 * points.size() + i] *= heldEase;
    const auto branch = branches();
    const auto result = solveEquations(x, e, [&](const std::vector<double>& v, std::vector<Equation>& out) { equations(v, branch, out); });
    if (!result.ok) return false;
    // Nothing may shrink to a point or turn inside out.
    Sketch next = *this;
    next.take(x);
    for (const auto& c : next.curves) {
        if (c.kind == CurveKind::Ellipse) { if (size(next.at(c.through[0]) - next.at(c.c)) < kSame || size(next.at(c.through[1]) - next.at(c.c)) < kSame) return false; }
        else if (c.kind == CurveKind::Spline) { for (size_t i = 0; i + 1 < c.through.size(); ++i) if (size(next.at(c.through[i + 1]) - next.at(c.through[i])) < kSame) return false; }
        else if (c.kind == CurveKind::Line ? size(next.at(c.b) - next.at(c.a)) < kSame : c.r < kSame) return false;
    }
    for (const auto& t : texts) if (t.framed()) {
        const Dot now = t.freeTurn ? at(t.corner[1]) - at(t.corner[0]) : Dot{std::cos(t.turn * kPi / 180), std::sin(t.turn * kPi / 180)};
        if (dot(next.at(t.corner[1]) - next.at(t.corner[0]), now) <= 0) return false;
    }
    take(x);
    readFrames();
    for (auto& r : rules) if (r.driven) r.value = measure(r.kind, r.items);
    return true;
}

std::string Sketch::addRule(Rule kind, std::vector<int> items, const std::string& text, Dot label, const Parameters* parameters) {
    bool driven = false;
    Sketch plain = *this;
    const std::string why = plain.tryRule(kind, items, text, label, parameters, driven);
    if (!why.empty() || driven) for (const auto& [size, turn] : {std::pair{true, false}, {false, true}, {true, true}}) {
        Sketch other = *this;
        bool any = false;
        for (auto& t : other.texts) if (t.framed()) {
            any = any || (size && !t.freeSize) || (turn && !t.freeTurn);
            t.freeSize = t.freeSize || size;
            t.freeTurn = t.freeTurn || turn;
        }
        bool still = false;
        if (!any || !other.tryRule(kind, items, text, label, parameters, still).empty() || still) continue;
        other.settle();
        *this = std::move(other);
        return {};
    }
    if (why.empty()) *this = std::move(plain);
    return why;
}
std::string Sketch::tryRule(Rule kind, std::vector<int> items, const std::string& text, Dot label, const Parameters* parameters, bool& driven) {
    const auto rank = [&](int id) { const auto* c = curve(id); return !c ? 0 : c->kind == CurveKind::Line ? 1 : 2; };
    if (kind != Rule::Symmetric) std::stable_sort(items.begin(), items.end(), [&](int a, int b) { return rank(a) < rank(b); }); // points first
    if (!valid(kind, items)) return "This does not work with the selected items.";
    if (kind == Rule::Fix && point(items[0])->fixed) return "The origin cannot move anyway.";
    if (kind == Rule::Tangent && (isBent(*curve(items[0])) || isBent(*curve(items[1])))) {
        const auto *a = curve(items[0]), *b = curve(items[1]);
        int p = 0, q = 0;
        if (!(a->kind == CurveKind::Line && b->kind == CurveKind::Ellipse) && !commonEnd(*a, *b, p, q)) return "These two have to end in the same point for this.";
    }
    SketchRule r{m_next, kind, std::move(items), text, 0, false, label};
    if (isDimension(kind)) {
        if (kind == Rule::Distance && r.items.size() == 2 && rank(r.items[0]) == 1) { // parallel first, like in every other CAD
            const auto *a = curve(r.items[0]), *b = curve(r.items[1]);
            const Dot u = at(a->b) - at(a->a), v = at(b->b) - at(b->a);
            if (std::abs(cross(u, v)) > 1e-6 * size(u) * size(v)) return "The lines are not parallel.";
        }
        if (text.empty()) r.value = measure(kind, r.items);
        else {
            const Value v = parameters ? parameters->value(text) : evaluate(text);
            if (!v.ok()) return v.error;
            r.value = v.number;
        }
        if (kind == Rule::Angle ? !(r.value > 0 && r.value <= 180) : (kind == Rule::Radius || kind == Rule::Diameter) ? !(r.value > 0) : !(r.value >= 0)) return "This size is not possible.";
    }
    Sketch next = *this;
    const int before = next.freedoms();
    next.m_next++;
    next.rules.push_back(r);
    if (!next.solve()) {
        next.rules.back().driven = isDimension(kind);
        if (!isDimension(kind) || before != 0) return "This does not fit the other constraints.";
        next.rules.back().value = measure(kind, r.items);
    } else if (next.freedoms() == before && kind != Rule::Fix) { // says nothing new
        if (!isDimension(kind)) return "The other constraints already say this.";
        next.rules.back().driven = true;
    } else if (kind == Rule::Fix && next.freedoms() == before) return "This point cannot move anyway.";
    driven = next.rules.back().driven;
    *this = std::move(next);
    return {};
}
std::string Sketch::setDimension(int ruleId, const std::string& text, const Parameters* parameters) {
    const int i = findIndex(rules, ruleId);
    if (i < 0 || !isDimension(rules[size_t(i)].kind)) return "This is not a dimension.";
    if (rules[size_t(i)].driven) return "Other constraints already decide this size.";
    const Value v = parameters ? parameters->value(text) : evaluate(text);
    if (!v.ok()) return v.error;
    Sketch next = *this;
    SketchRule& r = next.rules[size_t(i)];
    const double from = r.value;
    if (r.kind == Rule::Angle ? !(v.number > 0 && v.number <= 180) : !(v.number > 0)) return "This size is not possible.";
    r.text = text;
    // A big change in small steps keeps the shape recognisable.
    bool ok = false;
    const auto held = next.originals({ruleId});
    for (const bool hold : {true, false}) for (int parts : {1, 8, 40}) { // a copy moves, and not what it was made of, if that is possible
        if (ok || (hold && held.empty())) continue;
        Sketch trial = next;
        ok = true;
        for (int k = 1; ok && k <= parts; ++k) { trial.rules[size_t(i)].value = from + (v.number - from) * k / parts; ok = hold ? trial.solve(held, 0) : trial.solve(); }
        if (ok) next = std::move(trial);
    }
    if (!ok) return "The sketch cannot have this size.";
    next.rules[size_t(i)].value = v.number;
    *this = std::move(next);
    return {};
}
std::vector<int> Sketch::originals(const std::vector<int>& of) const {
    std::vector<int> ids, copies;
    for (int id : of) if (const auto* r = rule(id); r && r->kind == Rule::Offset) for (size_t i = 1; i < r->items.size(); i += 2) copies.push_back(r->items[i]);
    for (int id : of) if (const auto* r = rule(id); r && r->kind == Rule::Offset) for (size_t i = 0; i < r->items.size(); i += 2) if (const auto* c = curve(r->items[i]); c && !has(copies, c->id)) for (int p : {c->id, c->a, c->b, c->c}) if (p) ids.push_back(p);
    return ids;
}
std::string Sketch::update(const Parameters& parameters) {
    Sketch next = *this;
    bool changed = false;
    std::vector<int> sizes;
    for (auto& r : next.rules) if (isDimension(r.kind) && !r.driven && !r.text.empty()) {
        const Value v = parameters.value(r.text);
        if (!v.ok()) return v.error;
        if (std::abs(v.number - r.value) > 1e-12) { changed = true; sizes.push_back(r.id); }
        r.value = v.number;
    }
    for (auto& t : next.texts) {
        const double h = t.h, turn = t.turn;
        if (const auto e = sizesOf(t, &parameters); !e.empty()) return e;
        changed = changed || (t.framed() && (std::abs(t.h - h) > 1e-12 || std::abs(t.turn - turn) > 1e-12));
    }
    if (!changed) { texts = std::move(next.texts); return {}; }
    const auto held = next.originals(sizes);
    if ((held.empty() || !next.solve(held, 0)) && !next.solve()) { // in small steps, all together
        const auto written = std::move(next.texts);
        next = *this;
        for (size_t i = 0; i < texts.size(); ++i) { next.texts[i].height = written[i].height; next.texts[i].angle = written[i].angle; }
        for (int k = 1; k <= 20; ++k) {
            for (size_t i = 0; i < rules.size(); ++i) if (isDimension(rules[i].kind) && !rules[i].driven && !rules[i].text.empty())
                next.rules[i].value = rules[i].value + (parameters.value(rules[i].text).number - rules[i].value) * k / 20;
            for (size_t i = 0; i < texts.size(); ++i) {
                if (!texts[i].freeSize) next.texts[i].h = texts[i].h + (written[i].h - texts[i].h) * k / 20;
                if (!texts[i].freeTurn) next.texts[i].turn = texts[i].turn + (written[i].turn - texts[i].turn) * k / 20;
            }
            if (!next.solve()) return "The sketch cannot have these sizes.";
        }
    }
    *this = std::move(next);
    return {};
}

double Sketch::measure(Rule kind, const std::vector<int>& items) const {
    if (!valid(kind, items)) return 0;
    const auto *c0 = curve(items[0]), *c1 = items.size() > 1 ? curve(items[1]) : nullptr;
    const Dot d = c0 && c0->kind == CurveKind::Line ? at(c0->b) - at(c0->a) : items.size() > 1 && !c1 ? at(items[1]) - at(items[0]) : Dot();
    switch (kind) {
    case Rule::Distance: {
        if (!c1) return size(d);
        const Dot u = at(c1->b) - at(c1->a);
        return std::abs(cross(u, at(c0 ? c0->a : items[0]) - at(c1->a))) / std::max(size(u), 1e-12);
    }
    case Rule::DistanceX: return std::abs(d.x);
    case Rule::DistanceY: return std::abs(d.y);
    case Rule::Radius: return c0->r;
    case Rule::Diameter: return 2 * c0->r;
    case Rule::Offset: return c0->kind == CurveKind::Line ? std::abs(cross(d, at(c1->a) - at(c0->a))) / std::max(size(d), 1e-12) : std::abs(c1->r - c0->r);
    case Rule::Angle: { const Dot v = at(c1->b) - at(c1->a); return std::abs(std::atan2(cross(d, v), dot(d, v))) * 180 / kPi; }
    default: return 0;
    }
}

int Sketch::freedoms() const {
    const auto e = eases();
    std::vector<Equation> q;
    equations(variables(), branches(), q);
    return int(std::count_if(e.begin(), e.end(), [](double v) { return v > 0; })) - freedom(int(e.size()), e, q).rank;
}
std::vector<int> Sketch::movable(int* freedoms) const {
    std::vector<Equation> q;
    equations(variables(), branches(), q);
    const auto e = eases();
    const Freedom f = freedom(int(e.size()), e, q);
    if (freedoms) *freedoms = int(std::count_if(e.begin(), e.end(), [](double v) { return v > 0; })) - f.rank;
    std::vector<int> ids;
    const auto moves = [&](int id) { const int i = pointIndex(id); return i >= 0 && (f.free[size_t(2 * i)] || f.free[size_t(2 * i + 1)]); };
    for (const auto& p : points) if (moves(p.id)) ids.push_back(p.id);
    for (size_t i = 0; i < curves.size(); ++i) {
        const auto& c = curves[i];
        if (moves(c.a) || moves(c.b) || moves(c.c) || std::any_of(c.through.begin(), c.through.end(), moves) || f.free[2 * points.size() + i]) ids.push_back(c.id);
    }
    return ids;
}

void Sketch::drag(int id, Dot from, Dot to) {
    Sketch next = *this;
    std::vector<int> held;
    const auto move = [&](int p, Dot by) { const int i = pointIndex(p); if (i >= 0 && !points[size_t(i)].fixed) { next.points[size_t(i)].at = at(p) + by; held.push_back(p); } };
    const auto word = std::find_if(texts.begin(), texts.end(), [&](const SketchText& t) { return t.framed() && (t.at == id || framedBy(id) == &t); });
    if (word != texts.end()) { // all of it goes along; only what the pen holds decides where to
        const Dot by = point(id) ? to - at(id) : to - from;
        for (int p : {word->at, word->corner[0], word->corner[1], word->corner[2], word->corner[3]}) move(p, by);
        const auto* c = curve(id);
        held = c ? std::vector<int>{c->a, c->b} : std::vector<int>{id};
    } else if (point(id)) move(id, to - at(id));
    else if (const auto* c = curve(id)) {
        if (c->kind == CurveKind::Line) { move(c->a, to - from); move(c->b, to - from); }
        else if (isBent(*c)) {
            for (int p : {c->c, c->a, c->b}) move(p, to - from);
            for (int p : c->through) move(p, to - from);
        } else {
            const double r = size(to - at(c->c));
            if (r < kSame) return;
            next.curves[size_t(curveIndex(id))].r = r;
            held.push_back(id);
            if (c->kind == CurveKind::Arc) for (int p : {c->a, c->b}) next.points[size_t(pointIndex(p))].at = at(c->c) + (at(p) - at(c->c)) * (r / c->r);
        }
    } else return;
    if (eases()[pointIndex(id) >= 0 ? size_t(2 * pointIndex(id)) : 0] == 0 && point(id)) return;
    if (!next.solve(held, 0.03)) return;
    // The held point gave way a little. Where it can go all the way, it should.
    if (const Dot reach = to; point(id)) for (int i = 0; i < 3; ++i) {
        const double off = size(next.at(id) - reach);
        if (off < 1e-9 || off > 0.02 * size(reach - at(id))) break;
        Sketch closer = next;
        closer.points[size_t(pointIndex(id))].at = reach;
        if (!closer.solve(held, 0.03) || size(closer.at(id) - reach) >= off) break;
        next = std::move(closer);
    }
    *this = std::move(next);
}

// ---- geometry ------------------------------------------------------------------------

double sweep(const Sketch& s, const SketchCurve& c) {
    if (isBent(c)) return bentOf(s, c)->end();
    if (c.kind != CurveKind::Arc) return 360;
    const double a = turn(direction(s.at(c.b) - s.at(c.c)) - direction(s.at(c.a) - s.at(c.c)));
    return a < 1e-9 ? 360 : a;
}
Dot along(const Sketch& s, const SketchCurve& c, double t) {
    if (c.kind == CurveKind::Line) return s.at(c.a) + (s.at(c.b) - s.at(c.a)) * t;
    if (isBent(c)) return bentOf(s, c)->at(t);
    return polar(s.at(c.c), c.r, (c.kind == CurveKind::Arc ? direction(s.at(c.a) - s.at(c.c)) : 0) + t);
}
double lengthOf(const Sketch& s, const SketchCurve& c, double from, double to) {
    if (isBent(c)) return bentOf(s, c)->length(from, to);
    return std::abs(to - from) * (c.kind == CurveKind::Line ? size(s.at(c.b) - s.at(c.a)) : c.r * kPi / 180);
}
double distanceTo(const Sketch& s, const SketchCurve& c, Dot p, double* where) {
    if (isBent(c)) {
        const auto b = bentOf(s, c);
        const double t = b->nearest(p);
        if (where) *where = t;
        return size(b->at(t) - p);
    }
    double t;
    if (c.kind == CurveKind::Line) {
        const Dot a = s.at(c.a), d = s.at(c.b) - a;
        t = std::clamp(dot(p - a, d) / std::max(dot(d, d), 1e-24), 0., 1.);
    } else {
        t = turn(direction(p - s.at(c.c)) - (c.kind == CurveKind::Arc ? direction(s.at(c.a) - s.at(c.c)) : 0));
        const double all = sweep(s, c);
        if (t > all) t = t - all < 360 - t ? all : 0; // the nearer end
    }
    if (where) *where = t;
    return size(along(s, c, t) - p);
}

Box boxOf(const Sketch& s, const SketchCurve& c) {
    constexpr double kMore = 1e-5;
    if (isBent(c)) { const Box b = bentOf(s, c)->box(); return {b.low - Dot{kMore, kMore}, b.high + Dot{kMore, kMore}}; }
    if (c.kind == CurveKind::Circle) { const Dot m = s.at(c.c), r{c.r + kMore, c.r + kMore}; return {m - r, m + r}; }
    const Dot a = s.at(c.a), b = s.at(c.b);
    Box box{{std::min(a.x, b.x), std::min(a.y, b.y)}, {std::max(a.x, b.x), std::max(a.y, b.y)}};
    if (c.kind == CurveKind::Arc) {
        const Dot m = s.at(c.c), d = b - a;
        for (const Dot w : {Dot{c.r, 0}, Dot{0, c.r}, Dot{-c.r, 0}, Dot{0, -c.r}}) {
            const Dot q = m + w; // on the arc, when it is on the right of the straight way from a to b
            if (size(d) > 1e-6 && cross(d, q - a) > 1e-6 * size(d)) continue;
            box = {{std::min(box.low.x, q.x), std::min(box.low.y, q.y)}, {std::max(box.high.x, q.x), std::max(box.high.y, q.y)}};
        }
    }
    return {box.low - Dot{kMore, kMore}, box.high + Dot{kMore, kMore}};
}

std::vector<Crossing> crossings(const Sketch& s, int curveId, const std::vector<Box>* boxes) {
    std::vector<Crossing> out;
    const auto* c = s.curve(curveId);
    if (!c) return out;
    const Box box = boxOf(s, *c);
    for (size_t i = 0; i < s.curves.size(); ++i) {
        const auto& o = s.curves[i];
        if (o.id == c->id || !box.meets(boxes ? (*boxes)[i] : boxOf(s, o))) continue;
        const Box other = boxes ? (*boxes)[i] : boxOf(s, o);
        std::vector<Dot> hits;
        const auto lineCircle = [&](Dot a, Dot b, Dot m, double r) {
            const Dot d = b - a, f = a - m;
            const double A = dot(d, d), B = dot(f, d), C = dot(f, f) - r * r, q = B * B - A * C;
            if (A < 1e-24 || q < -1e-9 * A) return;
            const double w = std::sqrt(std::max(q, 0.));
            hits.push_back(a + d * ((-B - w) / A));
            if (w > 1e-9 * std::sqrt(A)) hits.push_back(a + d * ((-B + w) / A));
        };
        const bool cl = c->kind == CurveKind::Line, ol = o.kind == CurveKind::Line;
        if (isBent(*c) || isBent(o)) {
            const Track x(s, *c), y(s, o);
            for (const auto& m : meetings(x, y)) hits.push_back(x.at(m.first));
        } else if (cl && ol) {
            const Dot a = s.at(c->a), u = s.at(c->b) - a, b = s.at(o.a), v = s.at(o.b) - b;
            const double k = cross(u, v);
            if (std::abs(k) > 1e-12 * size(u) * size(v)) hits.push_back(a + u * (cross(b - a, v) / k));
        } else if (cl) lineCircle(s.at(c->a), s.at(c->b), s.at(o.c), o.r);
        else if (ol) lineCircle(s.at(o.a), s.at(o.b), s.at(c->c), c->r);
        else {
            const Dot m = s.at(c->c), d = s.at(o.c) - m;
            const double l = size(d);
            if (l > 1e-9) {
                const double a = (l * l + c->r * c->r - o.r * o.r) / (2 * l), q = c->r * c->r - a * a;
                if (q > -1e-9 * c->r) {
                    const double h = std::sqrt(std::max(q, 0.));
                    const Dot e = d * (1 / l), n{-e.y, e.x};
                    hits.push_back(m + e * a + n * h);
                    if (h > 1e-9) hits.push_back(m + e * a - n * h);
                }
            }
        }
        // Two curves that go on smoothly into each other meet only there. Rounding would find that place
        // a little beside it, or a second one.
        hits.erase(std::remove_if(hits.begin(), hits.end(), [&](Dot h) { return !box.holds(h) || !other.holds(h); }), hits.end());
        if (hits.empty()) continue;
        std::vector<Dot> joints;
        if (!isClosed(*c) && !isClosed(o) && !(cl && ol)) for (int p : {c->a, c->b}) for (int q : {o.a, o.b}) {
            const Dot at = s.at(p);
            if (size(at - s.at(q)) > 1e-6) continue;
            const auto way = [&](const SketchCurve& k) { const Dot w = isBent(k) ? Track(s, k).way(size(at - s.at(k.a)) < 1e-6 ? 0 : sweep(s, k) - 1e-9) : k.kind == CurveKind::Line ? s.at(k.b) - s.at(k.a) : Dot{s.at(k.c).y - at.y, at.x - s.at(k.c).x}; return w * (1 / size(w)); };
            if (std::abs(cross(way(*c), way(o))) < 1e-4) joints.push_back(at);
        }
        for (const Dot& h : hits) {
            if (std::any_of(joints.begin(), joints.end(), [&](Dot j) { return size(h - j) < 0.01; })) continue;
            double t = 0;
            if (distanceTo(s, *c, h, &t) < 1e-6 && distanceTo(s, o, h) < 1e-6) out.push_back({h, t, o.id});
        }
    }
    std::sort(out.begin(), out.end(), [](const Crossing& a, const Crossing& b) { return a.t < b.t; });
    return out;
}

// A point where a trimmed curve ends: an existing one, or a new one that stays on the cutter.
int Sketch::cutPoint(Dot where, int cutter) {
    const auto* c = curve(cutter);
    for (int p : {c->a, c->b}) if (p && size(at(p) - where) < 1e-6) return p;
    for (int p : c->through) if (size(at(p) - where) < 1e-6) return p;
    const int p = addPoint(where);
    rules.push_back({m_next++, Rule::PointOn, {p, cutter}, {}, 0, false, {}});
    return p;
}

bool Sketch::trim(int curveId, Dot near) {
    const auto* found = curve(curveId);
    if (!found || found->fixed || framedBy(curveId)) return false;
    const SketchCurve c = *found;
    const double end = c.kind == CurveKind::Line ? 1 : sweep(*this, c);
    const double tiny = 1e-6 * end / std::max(lengthOf(*this, c, 0, end), 1e-9);
    double t = 0;
    distanceTo(*this, c, near, &t);
    auto cuts = crossings(*this, curveId);
    const bool closed = isClosed(c);
    if (!closed) cuts.erase(std::remove_if(cuts.begin(), cuts.end(), [&](const Crossing& x) { return x.t < tiny || x.t > end - tiny; }), cuts.end());
    const Crossing *before = nullptr, *after = nullptr;
    for (const auto& x : cuts) { if (x.t <= t) before = &x; else if (!after) after = &x; }
    if (closed) {
        if (cuts.size() < 2 || std::abs(cuts.front().t - cuts.back().t) < tiny) { erase({curveId}); return true; }
        if (!before) before = &cuts.back();
        if (!after) after = &cuts.front();
        const int a = cutPoint(after->at, after->with), b = cutPoint(before->at, before->with);
        if (c.kind == CurveKind::Spline) {
            auto part = partOf(c, after->t, before->t > after->t ? before->t : before->t + end, a, b);
            auto& k = curves[size_t(curveIndex(curveId))];
            k.through = std::move(part);
            k.a = a;
            k.b = b;
            erase({});
            return true;
        }
        auto& k = curves[size_t(curveIndex(curveId))];
        if (c.kind == CurveKind::Circle) k.kind = CurveKind::Arc;
        k.a = a;
        k.b = b;
        return true;
    }
    if (!before && !after) { erase({curveId}); return true; }
    const int left = before ? cutPoint(before->at, before->with) : 0, right = after ? cutPoint(after->at, after->with) : 0;
    if (c.kind == CurveKind::Spline) { // the parts get points of their own where they need them to keep their shape
        const auto first = before ? partOf(c, 0, before->t, c.a, left) : std::vector<int>(), second = after ? partOf(c, after->t, end, right, c.b) : std::vector<int>();
        auto& k = curves[size_t(curveIndex(curveId))];
        k.through = before ? first : second;
        k.a = k.through.front();
        k.b = k.through.back();
        if (before && after) addSpline(second, c.construction);
        erase({});
        return true;
    }
    auto& k = curves[size_t(curveIndex(curveId))];
    if (before && after) {
        k.b = left;
        if (c.kind == CurveKind::Line) {
            const int rest = addLine(right, c.b, c.construction);
            curves.back().centre = c.centre;
            rules.push_back({m_next++, Rule::Collinear, {rest, curveId}, {}, 0, false, {}});
        } else if (c.kind == CurveKind::Ellipse) addEllipse(c.c, c.through[0], c.through[1], right, c.b, c.construction);
        else addArc(c.c, right, c.b, c.construction);
        curves.back().hand = c.hand;
    } else if (before) k.b = left;
    else k.a = right;
    // Rules about a length that is gone, and points nobody uses
    forgetLengths(c);
    erase({});
    return true;
}
std::vector<int> Sketch::partOf(const SketchCurve& c, double from, double to, int first, int last) {
    const auto b = bentOf(*this, c);
    const double tiny = 1e-3 * Bent::kSpan;
    std::vector<double> known;
    std::vector<int> ids;
    for (int i = 0; i < 2 * int(c.through.size()); ++i) { // twice round, when it is closed
        const double t = i * Bent::kSpan;
        if (t < from + tiny || t > to - tiny || (!isClosed(c) && t > b->end())) continue;
        known.push_back((t - from) / (to - from));
        ids.push_back(c.through[size_t(isClosed(c) ? i % int(c.through.size() - 1) : i)]);
    }
    std::vector<double> places;
    for (double tolerance = 1e-4; places.empty() && tolerance < 1e3; tolerance *= 10) places = splineThrough([&](double f) { return b->at(from + (to - from) * f); }, known, false, tolerance);
    std::vector<int> out{first};
    for (double f : places) {
        if (f <= 0 || f >= 1) continue;
        const auto k = std::find_if(known.begin(), known.end(), [&](double v) { return std::abs(v - f) < 1e-9; });
        out.push_back(k != known.end() ? ids[size_t(k - known.begin())] : addPoint(b->at(from + (to - from) * f)));
    }
    out.push_back(last);
    return out;
}
void Sketch::forgetLengths(const SketchCurve& c) {
    rules.erase(std::remove_if(rules.begin(), rules.end(), [&](const SketchRule& r) {
        return c.kind == CurveKind::Line && has(r.items, c.id) && (r.kind == Rule::Equal || r.kind == Rule::Midpoint || (isDimension(r.kind) && r.items.size() == 1));
    }), rules.end());
}

void Sketch::cut(int curveId, const std::vector<std::pair<double, double>>& keep) {
    const auto* found = curve(curveId);
    if (!found || found->fixed || framedBy(curveId) || isBent(*found)) return;
    const SketchCurve c = *found;
    if (keep.empty()) { erase({curveId}); return; }
    const bool line = c.kind == CurveKind::Line, closed = c.kind == CurveKind::Circle;
    const double end = line ? 1 : sweep(*this, c);
    std::vector<std::pair<int, int>> ends;
    for (const auto& [from, to] : keep) {
        const Dot p = along(*this, c, from), q = along(*this, c, to);
        const int a = !closed && from <= 0 ? c.a : addPoint(p), b = !closed && to >= end ? c.b : addPoint(q);
        ends.push_back({a, b});
    }
    auto& k = curves[size_t(curveIndex(curveId))];
    if (closed) k.kind = CurveKind::Arc;
    k.a = ends[0].first;
    k.b = ends[0].second;
    for (size_t i = 1; i < ends.size(); ++i) {
        const int rest = line ? addLine(ends[i].first, ends[i].second, c.construction) : addArc(c.c, ends[i].first, ends[i].second, c.construction);
        curves.back().ink = c.ink;
        curves.back().hand = c.hand;
        curves.back().centre = c.centre;
        if (line && !c.ink && !c.hand) rules.push_back({m_next++, Rule::Collinear, {rest, curveId}, {}, 0, false, {}});
    }
    forgetLengths(c);
    erase({});
}

std::string Sketch::roundCorner(int pointId, double r) {
    std::vector<int> ends;
    for (const auto& c : curves) if (uses(c, pointId)) ends.push_back(c.id);
    if (ends.size() != 2 || curve(ends[0])->kind != CurveKind::Line || curve(ends[1])->kind != CurveKind::Line) return "Select a corner between two lines.";
    if (curve(ends[0])->fixed || curve(ends[1])->fixed) return "Edges of the body cannot be changed in a sketch.";
    if (framedBy(ends[0]) || framedBy(ends[1])) return "The rectangle around a text cannot be changed.";
    if (!(r > 0)) return "Radius must be greater than zero.";
    Sketch next = *this;
    const Dot p = at(pointId);
    const auto away = [&](int id) { const auto* l = curve(id); const Dot d = at(l->a == pointId ? l->b : l->a) - p; return d; };
    const Dot u = away(ends[0]), v = away(ends[1]), eu = u * (1 / size(u)), ev = v * (1 / size(v));
    const double half = std::atan2(std::abs(cross(eu, ev)), dot(eu, ev)) / 2;
    if (half < 1e-3 || half > kPi / 2 - 1e-3) return "The lines are parallel.";
    const double back = r / std::tan(half);
    if (back > size(u) - kSame || back > size(v) - kSame) return "The radius is too large for this corner.";
    const Dot mid = (eu + ev) * (1 / size(eu + ev));
    const int a = next.addPoint(p + eu * back), b = next.addPoint(p + ev * back), c = next.addPoint(p + mid * (r / std::sin(half)));
    for (int k = 0; k < 2; ++k) { auto& l = next.curves[size_t(next.curveIndex(ends[size_t(k)]))]; (l.a == pointId ? l.a : l.b) = k ? b : a; }
    const bool left = cross(next.at(a) - next.at(c), next.at(b) - next.at(c)) > 0;
    const int arc = next.addArc(c, left ? a : b, left ? b : a);
    for (int id : ends) next.rules.push_back({next.m_next++, Rule::Tangent, {id, arc}, {}, 0, false, {}});
    next.rules.erase(std::remove_if(next.rules.begin(), next.rules.end(), [&](const SketchRule& q) { // lengths up to the old corner
        return (q.kind == Rule::Equal || (q.kind == Rule::Distance && q.items.size() == 1)) && (has(q.items, ends[0]) || has(q.items, ends[1]));
    }), next.rules.end());
    next.erase({});
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << r;
    next.addRule(Rule::Radius, {arc}, text.str(), p);
    if (!next.solve()) return "The corner cannot be rounded.";
    *this = std::move(next);
    return {};
}

std::string Sketch::mirror(const std::vector<int>& ids, int axis) {
    const auto* l = curve(axis);
    if (!l || l->kind != CurveKind::Line) return "Select a line to mirror over.";
    Sketch next = *this;
    const Dot o = at(l->a), d = (at(l->b) - o) * (1 / size(at(l->b) - o));
    std::vector<std::pair<int, int>> twins;
    const auto twin = [&](int p) {
        if (!p) return 0;
        for (const auto& [from, to] : twins) if (from == p) return to;
        const Dot v = at(p) - o, m = o + d * (2 * dot(v, d)) - v;
        const int q = std::abs(cross(d, v)) < 1e-6 ? p : next.addPoint(m);
        if (q != p) next.rules.push_back({next.m_next++, Rule::Symmetric, {p, q, axis}, {}, 0, false, {}});
        twins.push_back({p, q});
        return q;
    };
    int made = 0;
    for (int id : ids) {
        const auto* c = curve(id);
        if (!c || id == axis) continue;
        const int a = twin(c->a), b = twin(c->b), m = twin(c->c);
        if (c->kind == CurveKind::Line) { next.addLine(a, b, c->construction); next.curves.back().centre = c->centre; }
        else if (c->kind == CurveKind::Ellipse) next.addEllipse(m, twin(c->through[0]), twin(c->through[1]), b, a, c->construction);
        else if (c->kind == CurveKind::Spline) {
            std::vector<int> p;
            for (int q : c->through) p.push_back(twin(q));
            next.addSpline(p, c->construction);
        } else {
            const int n = c->kind == CurveKind::Circle ? next.addCircle(m, c->r, c->construction) : next.addArc(m, b, a, c->construction);
            if (c->kind == CurveKind::Circle) next.rules.push_back({next.m_next++, Rule::Equal, {id, n}, {}, 0, false, {}});
        }
        ++made;
    }
    if (!made) return "Select what to mirror, and then the line.";
    if (!next.solve()) return "This cannot be mirrored.";
    *this = std::move(next);
    return {};
}

// ---- file --------------------------------------------------------------------------------

std::string Sketch::text() const {
    std::ostringstream o;
    o.imbue(std::locale::classic());
    o.precision(17);
    const bool inked = std::any_of(curves.begin(), curves.end(), [](const SketchCurve& c) { return c.ink != 0; }); // older versions of the app can read all others
    const bool bent = std::any_of(curves.begin(), curves.end(), isBent) || std::any_of(rules.begin(), rules.end(), [](const SketchRule& r) { return r.kind == Rule::Offset; }); // since 4.4
    const auto drawn = [](const auto& v) { return size_t(std::count_if(v.begin(), v.end(), [](const auto& i) { return i.id < kTextIds; })); }; // not what full() has added
    o << "sketch " << (bent ? 4 : !texts.empty() ? 3 : inked ? 2 : 1) << ' ' << m_next << ' ' << drawn(points) << ' ' << drawn(curves) << ' ' << rules.size() << '\n';
    for (const auto& p : points) if (p.id < kTextIds) o << p.id << ' ' << p.at.x << ' ' << p.at.y << ' ' << p.fixed << ' ' << p.own << '\n';
    for (const auto& c : curves) { // a line has no radius; older versions show a centreline as a construction line
        if (c.id >= kTextIds) continue;
        const double r = c.kind != CurveKind::Line ? c.r : c.centre ? 1 : 0;
        o << c.id << ' ' << int(c.kind) << ' ' << c.a << ' ' << c.b << ' ' << c.c << ' ' << r << ' ' << c.construction << ' ' << c.fixed; if (bent || inked || !texts.empty()) o << ' ' << c.ink;
        if (isBent(c)) { o << ' ' << c.through.size(); for (int id : c.through) o << ' ' << id; }
        o << '\n';
    }
    for (const auto& r : rules) {
        o << r.id << ' ' << int(r.kind) << ' ' << r.value << ' ' << r.driven << ' ' << r.label.x << ' ' << r.label.y << ' ' << r.items.size();
        for (int i : r.items) o << ' ' << i;
        o << ' ' << r.text.size() << ' ' << r.text << '\n';
    }
    // At the end, where older versions of the app do not look
    std::vector<int> hand;
    const auto frames = [&] {
        for (const auto& t : texts) if (t.framed()) {
            o << "frame " << t.id << ' ' << t.freeSize << ' ' << t.freeTurn;
            for (int id : t.corner) o << ' ' << id;
            for (int id : t.side) o << ' ' << id;
            o << '\n';
        }
    };
    for (const auto& c : curves) if (c.hand && c.id < kTextIds) hand.push_back(c.id);
    const auto drawnByHand = [&] { if (handUnknown) return; o << "hand " << hand.size(); for (int id : hand) o << ' ' << id; o << '\n'; };
    if (texts.empty() && !bent) { drawnByHand(); return o.str(); }
    o << texts.size() << '\n';
    for (const auto& t : texts) {
        o << t.id << ' ' << t.at << ' ' << t.style << ' ' << t.centred << ' ' << t.h << ' ' << t.turn;
        for (const auto* w : {&t.text, &t.font, &t.height, &t.angle}) o << ' ' << w->size() << ' ' << *w;
        o << ' ' << t.outline.size() << '\n';
        o.precision(9);
        for (const auto& path : t.outline) { // each piece starts where the one before it ends
            const auto& first = path.pieces[0];
            o << path.pieces.size() << ' ' << first.a.x << ' ' << first.a.y;
            for (const auto& q : path.pieces) {
                o << ' ' << (q.kind == CurveKind::Line ? 0 : q.kind == CurveKind::Circle ? 3 : 1) + (q.kind != CurveKind::Line && q.left);
                if (q.kind != CurveKind::Circle) o << ' ' << q.b.x << ' ' << q.b.y;
                if (q.kind != CurveKind::Line) o << ' ' << q.c.x << ' ' << q.c.y;
                if (q.kind == CurveKind::Circle) o << ' ' << q.r;
            }
            o << '\n';
        }
        o.precision(17);
    }
    drawnByHand();
    frames();
    return o.str();
}
bool Sketch::read(const std::string& text, Sketch& out) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    std::string word;
    int version = 0;
    size_t np = 0, nc = 0, nr = 0;
    Sketch s;
    s.points.clear();
    if (!(in >> word >> version >> s.m_next >> np >> nc >> nr) || word != "sketch" || version < 1 || version > 4 || np > kMaxItems || nc > kMaxItems || nr > kMaxItems) return false;
    std::vector<int> ids;
    const auto fine = [](double v) { return std::isfinite(v) && std::abs(v) < 1e7; };
    const auto fresh = [&](int id) { if (id < 1 || id >= s.m_next) return false; ids.push_back(id); return true; };
    for (size_t i = 0; i < np; ++i) {
        SketchPoint p;
        if (!(in >> p.id >> p.at.x >> p.at.y >> p.fixed >> p.own) || !fine(p.at.x) || !fine(p.at.y) || !fresh(p.id)) return false;
        s.points.push_back(p);
    }
    if (!np || s.points[0].id != kOrigin) return false;
    s.points[0] = {kOrigin, {0, 0}, true, true};
    for (size_t i = 0; i < nc; ++i) {
        SketchCurve c;
        int kind = 0;
        if (!(in >> c.id >> kind >> c.a >> c.b >> c.c >> c.r >> c.construction >> c.fixed) || kind < 0 || kind > (version > 3 ? 4 : 2) || !fine(c.r) || !fresh(c.id)) return false;
        if (version > 1 && (!(in >> c.ink) || c.ink < 0 || c.ink > int(kMaxItems))) return false;
        c.kind = CurveKind(kind);
        if (isBent(c)) {
            size_t n = 0;
            if (!(in >> n) || n < 2 || n > kMaxItems) return false;
            for (int id = 0; n; --n) { if (!(in >> id) || !s.point(id)) return false; c.through.push_back(id); }
            const auto apart = [&](int p, int q) { return p != q && size(s.at(p) - s.at(q)) > 0; };
            if (c.r != 0 || (c.a && !s.point(c.a)) || (c.b && !s.point(c.b)) || !c.a != !c.b) return false;
            if (c.kind == CurveKind::Ellipse) { if (c.through.size() != 2 || !s.point(c.c) || !apart(c.c, c.through[0]) || !apart(c.c, c.through[1]) || (c.a && !apart(c.a, c.b))) return false; }
            else {
                const bool round = c.through.front() == c.through.back();
                if (c.c || (round ? c.a || c.through.size() < 4 : c.a != c.through.front() || c.b != c.through.back())) return false;
                for (size_t k = 0; k + 1 < c.through.size(); ++k) if (!apart(c.through[k], c.through[k + 1])) return false;
            }
            s.curves.push_back(std::move(c));
            continue;
        }
        if (c.kind == CurveKind::Line) { c.centre = c.construction && c.r > 0; c.r = 0; }
        const bool ends = s.point(c.a) && s.point(c.b), centre = s.point(c.c) && c.r > 0;
        if (c.kind == CurveKind::Line ? !ends : c.kind == CurveKind::Circle ? !centre : !(ends && centre)) return false;
        s.curves.push_back(c);
    }
    for (size_t i = 0; i < nr; ++i) {
        SketchRule r;
        int kind = 0;
        size_t items = 0, length = 0;
        if (!(in >> r.id >> kind >> r.value >> r.driven >> r.label.x >> r.label.y >> items) || kind < 0 || kind >= int(Rule::Count) || items > (Rule(kind) == Rule::Offset ? kMaxItems : 4) || !fine(r.value) || !fine(r.label.x) || !fine(r.label.y) || !fresh(r.id)) return false;
        r.kind = Rule(kind);
        r.items.resize(items);
        for (int& id : r.items) if (!(in >> id)) return false;
        if (!(in >> length) || length > 500 || in.get() != ' ') return false;
        r.text.resize(length);
        if (length && !in.read(&r.text[0], std::streamsize(length))) return false;
        if (!s.valid(r.kind, r.items)) return false;
        s.rules.push_back(std::move(r));
    }
    size_t nt = 0;
    if (version > 2 && (!(in >> nt) || nt > 1000)) return false;
    for (size_t i = 0; i < nt; ++i) {
        SketchText t;
        size_t paths = 0, all = 0;
        if (!(in >> t.id >> t.at >> t.style >> t.centred >> t.h >> t.turn) || !fresh(t.id) || !s.point(t.at) || !(t.h > 0) || !fine(t.h) || !fine(t.turn)) return false;
        for (auto* w : {&t.text, &t.font, &t.height, &t.angle}) {
            size_t length = 0;
            if (!(in >> length) || length > 2000 || in.get() != ' ') return false;
            w->resize(length);
            if (length && !in.read(&(*w)[0], std::streamsize(length))) return false;
        }
        if (!(in >> paths) || !paths || paths > 5000) return false;
        for (size_t k = 0; k < paths; ++k) {
            FreePath path;
            path.closed = true;
            size_t pieces = 0;
            Dot last;
            if (!(in >> pieces >> last.x >> last.y) || !pieces || (all += pieces) > 5000) return false;
            const Dot first = last;
            for (size_t j = 0; j < pieces; ++j) {
                FreePiece q;
                int what = 0;
                if (!(in >> what) || what < 0 || what > 4 || (what > 2 && pieces != 1)) return false;
                q.kind = what == 0 ? CurveKind::Line : what > 2 ? CurveKind::Circle : CurveKind::Arc;
                q.left = what == 2 || what == 4;
                q.a = last;
                if (what < 3 && !(in >> q.b.x >> q.b.y)) return false;
                if (what > 0 && !(in >> q.c.x >> q.c.y)) return false;
                if (what > 2) { if (!(in >> q.r)) return false; q.a = q.b = q.c; }
                else if (what > 0) q.r = size(q.a - q.c);
                if (what < 3 && j + 1 == pieces) q.b = first;
                if (!fine(q.a.x) || !fine(q.a.y) || !fine(q.b.x) || !fine(q.b.y) || !fine(q.c.x) || !fine(q.c.y) || (what > 0 && !(q.r > 0 && fine(q.r)))) return false;
                last = q.b;
                path.pieces.push_back(q);
            }
            t.outline.push_back(std::move(path));
        }
        s.texts.push_back(std::move(t));
    }
    std::sort(ids.begin(), ids.end());
    if (std::adjacent_find(ids.begin(), ids.end()) != ids.end()) return false;
    size_t hand = 0;
    s.handUnknown = true;
    while (in >> word) {
        if (word == "hand") {
            s.handUnknown = false;
            if (!(in >> hand) || hand > s.curves.size()) return false;
            for (int id = 0; hand; --hand) { if (!(in >> id) || s.curveIndex(id) < 0) return false; s.curves[size_t(s.curveIndex(id))].hand = true; }
        } else if (word == "frame") {
            int id = 0;
            SketchText f;
            if (!(in >> id >> f.freeSize >> f.freeTurn)) return false;
            for (int& i : f.corner) if (!(in >> i) || !s.point(i)) return false;
            for (int& i : f.side) if (!(in >> i)) return false;
            const int at = findIndex(s.texts, id);
            if (at < 0 || s.texts[size_t(at)].framed()) return false;
            for (size_t i = 0; i < 4; ++i) { // exactly this rectangle, and no other text has it
                const auto* c = s.curve(f.side[i]);
                if (!c || c->kind != CurveKind::Line || c->a != f.corner[i] || c->b != f.corner[(i + 1) % 4] || s.framedBy(f.side[i]) || f.corner[i] == kOrigin || s.framedBy(f.corner[i])) return false;
                for (size_t k = 0; k < i; ++k) if (f.corner[k] == f.corner[i]) return false;
            }
            auto& t = s.texts[size_t(at)];
            if (t.outline.empty() || has({f.corner.begin(), f.corner.end()}, t.at)) return false;
            t.corner = f.corner; t.side = f.side; t.freeSize = f.freeSize; t.freeTurn = f.freeTurn;
        } else break; // of a later version
    }
    out = std::move(s);
    return true;
}

} // namespace tabcad
