#include "Freehand.h"
#include <algorithm>
#include <cmath>

// Texts: how the outlines of letters become lines and arcs, and where they stand in the sketch.
namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr size_t kMostPieces = 5000; // their ids have to fit between two texts
Dot turned(Dot d, double degrees) { const double w = degrees * kPi / 180, c = std::cos(w), s = std::sin(w); return {d.x * c - d.y * s, d.x * s + d.y * c}; }
double areaOf(const std::vector<Dot>& p) { double a = 0; for (size_t i = 0; i < p.size(); ++i) a += cross(p[i] - p[0], p[(i + 1) % p.size()] - p[0]) / 2; return a; }
bool around(const std::vector<Dot>& p, Dot q) {
    bool in = false;
    for (size_t i = 0; i < p.size(); ++i) {
        const Dot a = p[i], b = p[(i + 1) % p.size()];
        if ((a.y > q.y) != (b.y > q.y) && q.x < a.x + (b.x - a.x) * (q.y - a.y) / (b.y - a.y)) in = !in;
    }
    return in;
}
Dot middleOf(const SketchText& t) {
    if (!t.centred || t.outline.empty()) return {};
    const Box b = textBox(t);
    return (b.low + b.high) * 0.5;
}
} // namespace

Box textBox(const SketchText& t) {
    Box b{{1e300, 1e300}, {-1e300, -1e300}};
    for (const auto& path : t.outline) for (const Dot& q : sampled(path, 5e-4)) b = {{std::min(b.low.x, q.x), std::min(b.low.y, q.y)}, {std::max(b.high.x, q.x), std::max(b.high.y, q.y)}};
    return b;
}

std::string Sketch::setText(SketchText t, const Parameters* parameters, int* made) {
    if (t.outline.empty()) return "These letters cannot be drawn.";
    size_t pieces = 0;
    for (const auto& p : t.outline) pieces += p.pieces.size();
    if (pieces > kMostPieces) return "This text is too long.";
    for (const bool high : {true, false}) {
        const std::string& e = high ? t.height : t.angle;
        const Value v = parameters ? parameters->value(e) : evaluate(e);
        if (!v.ok()) return v.error;
        if (high ? !(v.number >= 0.1 && v.number <= 10000) : !(std::abs(v.number) <= 3600)) return high ? "This height is not possible." : "This angle is not possible.";
        (high ? t.h : t.turn) = v.number;
    }
    if (!point(t.at)) return "The text needs a place.";
    if (t.id) {
        const auto old = std::find_if(texts.begin(), texts.end(), [&](const SketchText& o) { return o.id == t.id; });
        if (old == texts.end()) return "This text does not exist any more.";
        *old = std::move(t);
        return {};
    }
    t.id = m_next++;
    if (made) *made = t.id;
    texts.push_back(std::move(t));
    return {};
}

Sketch Sketch::full() const {
    Sketch s = *this;
    for (const auto& t : texts) {
        const Dot o = at(t.at), middle = middleOf(t);
        const auto put = [&](Dot p) { return o + turned((p - middle) * t.h, t.turn); };
        int id = kTextIds + (t.id & 0xFFFF) * 0x4000;
        const auto spot = [&](Dot p) { s.points.push_back({id, p, true, false}); return id++; };
        for (const auto& path : t.outline) {
            const size_t n = path.pieces.size();
            std::vector<int> ends;
            if (path.pieces[0].kind != CurveKind::Circle) for (const auto& q : path.pieces) ends.push_back(spot(put(q.a)));
            for (size_t i = 0; i < n; ++i) {
                const FreePiece& q = path.pieces[i];
                SketchCurve c;
                c.kind = q.kind;
                c.fixed = true;
                c.text = t.id;
                c.back = q.kind != CurveKind::Line && !q.left;
                if (q.kind != CurveKind::Line) { c.c = spot(put(q.c)); c.r = q.r * t.h; }
                if (q.kind != CurveKind::Circle) { c.a = ends[i]; c.b = ends[(i + 1) % n]; if (c.back) std::swap(c.a, c.b); }
                c.id = id++;
                s.curves.push_back(c);
            }
        }
    }
    return s;
}
Dot Sketch::inText(const SketchText& t, Dot p) const { return turned(p - at(t.at), -t.turn) * (1 / t.h) + middleOf(t); }

std::vector<FreePath> textOutline(const std::vector<std::vector<Dot>>& contours) {
    constexpr double kFine = 0.002, kLong = 0.08, kCorner = 25; // of the height, and degrees
    std::vector<std::vector<Dot>> rings;
    for (const auto& c : contours) {
        std::vector<Dot> p;
        for (const Dot& q : c) if (std::isfinite(q.x) && std::isfinite(q.y) && (p.empty() || size(q - p.back()) > 1e-5)) p.push_back(q);
        while (p.size() > 1 && size(p.back() - p.front()) <= 1e-5) p.pop_back();
        if (p.size() > 2 && std::abs(areaOf(p)) > 1e-5) rings.push_back(std::move(p));
    }
    std::vector<FreePath> out;
    for (size_t k = 0; k < rings.size(); ++k) {
        auto p = rings[k];
        size_t depth = 0; // holes lie in an odd number of other outlines
        for (size_t o = 0; o < rings.size(); ++o) if (o != k && around(rings[o], p[0])) ++depth;
        if ((areaOf(p) > 0) == (depth % 2 == 1)) std::reverse(p.begin(), p.end());
        if (auto path = traced(p, kFine, kLong, kCorner); !path.pieces.empty()) out.push_back(std::move(path));
    }
    return out;
}

} // namespace tabcad
